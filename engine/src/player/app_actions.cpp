// ---------------------------------------------------------------------------
// app_actions.cpp -- the BODIES of the ForestApp methods declared in player/app_actions.inl.
//
// The class is still declared in platform/app.h with player/app_actions.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include <random>   // the hip fire's spread

namespace v2 {

void ForestApp::drainVitals() {
    if (!vitHomeSet_) {
        vitHome_ = player_.pos;
        vitHomeSet_ = true;
    }
    // -- THE FLECKS COME OFF YOUR OWN BODY --------------------------
    //
    // v1's vitBodyBurst, and its argument for the distance: these are the
    // same 10 cm voxels a struck creature throws, and at arm's reach
    // perspective blows each one into a slab across the view. It authors
    // them 2.2 voxels forward of the chest and 3.2 down from the eye --
    // 22 cm and 32 cm here -- which puts them out where the eye reads them
    // as coming off the player rather than hanging in front of the camera.
    //
    // THE SAME CALL A STRUCK CREATURE MAKES, aimed at the player instead.
    // THE DITHER'S SEED, RE-ROLLED ON THE BLOW AND ONLY ON THE BLOW --
    // see shaders/Vitals.ps.slang, where a per-frame hash would sizzle
    // instead of fade.
    if (vitals_.hp != vitLastHp_) {
        if (vitals_.hp < vitLastHp_) vitSeed_ = (vitSeed_ * 1103515245 + 12345) & 0x7FFFFFF, vitHurtMs_ = simMs_;
        vitLastHp_ = vitals_.hp;
    }
    // -- IN A LEVEL THE BODY HEALS ITSELF (fps.bat, 2026-11-09: "LET the player automatically heal after taking
    //    damage" -> "make it mimic call of duties damage and heal timings"): the shooter's 100 and its heal -- see
    //    fightHealYou (player/app_bot.cpp). The wood's own healing stays hunger's (eat, the starvation tick) -- untouched.
    {
        const float dtS = float(std::clamp((simMs_ - vitHealAtMs_) * 0.001, 0.0, 0.1));   // (vitHealAtMs_: the last call)
        vitHealAtMs_ = simMs_;
        if (world_.levelOn()) {
            fightHealYou(dtS);
            vitLastHp_ = vitals_.hp;
        }
    }
    if (vitals_.redBursts > 0) {
        const float cp = cosf(pitch_);
        const Vec3 chest{pos_.x + sinf(yaw_) * cp * 0.22f, pos_.y - 0.32f,
                         pos_.z + cosf(yaw_) * cp * 0.22f};
        for (int i = 0; i < vitals_.redBursts; ++i) particles_.hitSparks(chest, simMs_, true);
        vitals_.redBursts = 0;
        // ...AND IT SOUNDS (user 2026-10-19: "add a damage sound to the player") -- once a drain, however many points
        toolSfx_.playerHurt();
    }
    // -- ...AND A HUNGER POINT THROWS THE SAME FOUR IN GOLD -----------
    //
    // (user 2026-09-19: "I also need a gold burst like the red voxels when
    //  taking hunger damage.")
    //
    // NO NEW COLOUR WAS NEEDED, which is why this is one line. The spark
    // pool already has two materials: kSparkRedRgb for blood and
    // kSparkRgb -- (255, 208, 112) -- which is a warm GOLD and is what the
    // burst uses whenever `red` is false. So v1's "render the same except
    // gold" is literally the same call with the flag cleared, and the
    // palette pays nothing ([[v2-palette-is-full]]).
    //
    // NO SOUND AND NO SCREEN KICK, which is v1's rule and its reason: a
    // hunger point is a slow drain, not a blow -- there is no blow to hear.
    if (vitals_.goldBursts > 0) {
        const float cp = cosf(pitch_);
        const Vec3 chest{pos_.x + sinf(yaw_) * cp * 0.22f, pos_.y - 0.32f,
                         pos_.z + cosf(yaw_) * cp * 0.22f};
        for (int i = 0; i < vitals_.goldBursts; ++i)
            particles_.hitSparks(chest, simMs_, /*red=*/false);
        std::printf("  vitals   hunger %d/%d%s\n", vitals_.food, kVitFoodMax,
                    vitals_.food == 0 ? "  -- STARVING" : "");
        std::fflush(stdout);
        vitals_.goldBursts = 0;
    }
    // -- AND ONE DEATH, ONE THRESHOLD -------------------------------
    //
    // v1 hands this to a game-over screen. There is no such screen here, so
    // death is the smallest honest thing: say what killed you, put the bars
    // back, and stand the body up where the run began. Somewhere ELSE
    // matters -- respawning on the spot would hand you straight back to
    // whatever did it, which for a cobra is a loop.
    // -- ...AND THE RUN ENDS ON A SCREEN, NOT INSTANTLY ---------------
    //
    // (user 2026-09-19: "create a game over screen on death.")
    //
    // The respawn used to happen on the frame the bar emptied, which gave
    // the player no frame in which they were dead -- the world simply
    // jumped. Now death opens the curtain (see drawGameOver) and the body
    // gets up when it closes, kGameOverHoldMs later.
    if (vitals_.deathWhy && deathAtMs_ < 0.0) {
        std::printf("v2: you died -- %s\n", vitals_.deathWhy);
        std::fflush(stdout);
        v2::crumbAction("the player died -- %s", vitals_.deathWhy);
        deathWhy_ = vitals_.deathWhy;
        deathAtMs_ = simMs_;
        vitals_.deathWhy = nullptr;
        toolSfx_.died();   // the 8-bit "try again" (user 2026-10-13: "play this sound on death")
        // (THE VOXEL MEMORY IS KEPT NOW -- user 2026-11-24: "on respawn, make sure the player keeps his inventory, what ever
        //  is in it". It was lost with the body since 2026-10-12, "when you die, you lose all your bits in inventory")
        // -- THE BODY LETS GO AND SO DOES THE PACK ------------------
        //
        // (user 2026-09-21: "have the player start floating upwards ...
        //  have all of the items in his inventory drop on the ground,
        //  levitating".)
        //
        // THE RISE is Player::dead -- no gravity, no ground, no jump --
        // and the input gate above it leaves only WASD, so the last few
        // seconds are a body drifting up with the camera still yours.
        //
        // THE DROPS ARE ALREADY LEVITATING and that is not new work: a
        // spilled item's arc "ends at the HOVER LINE, not at the ground"
        // -- see Drops::step, which is where fruit and wheat already come
        // to rest. Every carried tool is spilled on a bearing of its own
        // so the pack opens in a ring rather than stacking into one pile.
        player_.dead = true;
        // -- ...AND THE BODY BREAKS INTO MEAT, AS THE LIFE DOES (user 2026-10-18: "keep the ragdoll physics in memory, but
        //    I want you to try another system. when the player dies, have the exact same effect happen to the player as
        //    the animals on death. the player should break apart into red meat chunks, just like the life") -- the body
        //    as it was last drawn, baked into one volume (PlayerBody::bakeVolume), comes apart through the animals' own
        //    shatter (World::shatterVolume: the same tree-sized pieces, the same pop, the same marbled red, the same
        //    burst); then he is not drawn, and the camera rising off the spot looks down at it.
        // THE RAGDOLL STAYS IN THE CODE, OFF: V2_RAGDOLL=1 lies him down instead (below).
        static const bool kRagdoll = std::getenv("V2_RAGDOLL") != nullptr;
        // ...IN A LEVEL, THE RAGDOLL (user 2026-11-14, fps.bat's team deathmatch: "make sure that the players are ragdolls
        // like the zombies"): you go down as the fighters and the zombies do, on the level's floor where you fell
        const bool levelRag = world_.levelOn();
        if (!kRagdoll && !levelRag) {
            std::vector<uint8_t> vol;
            int vx = 0, vy = 0, vz = 0;
            Vec3 at;
            float yaw = 0.0f;
            if (playerBody_.bakeVolume(&vol, &vx, &vy, &vz, &at, &yaw)) {
                // ...IN TREE-SIZED PIECES (user 2026-10-21: "When the player dies, can you make the chunks smaller. they need
                // to match the shunk size of the trees"): a ~360-voxel body is under the partition's two-piece floor
                // (2 x kFellChunkVox) and broke in OCTANTS -- 3 pieces of a third of you. At kPlayerChunkVox it goes through
                // the trees' own partition and comes apart in the ~20-70 voxel pieces a felled tree's run.log reports
                static constexpr int kPlayerChunkVox = 45;
                lastPieces_ = world_.shatterVolume(physics_, vol, vx, vy, vz, 0u, at, yaw, at, simMs_, kDebrisSoft, kPlayerChunkVox);
                particles_.deathBurst(at, simMs_);
                playerBody_.shattered(at);
                std::printf("v2: the body broke into %d piece(s) of meat\n", lastPieces_);
            }
        }
        // -- (THE RAGDOLL, kept: user 2026-10-18: "can you implement a ragdoll on death. then when the player starts
        //    floating upwards, the camera is looking at the body") -- the limbs let go where they stood and fall over
        //    backwards, onto the ground they died on (groundWorld: the terrain and its edits, as the animals walk it --
        //    not walkWorld, whose colliders follow the rising player); the camera rises off it, looking down at it
        //    (onFrameRender, camPos). Without a posed body: the death clip, as before.
        else {
            const Vec3 f = forward();
            const float fl = sqrtf(f.x * f.x + f.z * f.z);
            const Vec3 back = fl > 1e-4f ? Vec3(-f.x / fl, 0.0f, -f.z / fl) : Vec3(0.0f, 0.0f, 1.0f);
            if (levelRag) {   // (the level's floor under you -- the zombies' ragdoll's ground; the wood's walk has none here)
                const float gy0 = levelGroundY(player_.pos.x, player_.pos.z, player_.pos.y);
                const float floorY = std::isfinite(gy0) ? gy0 : player_.pos.y;
                playerBody_.ground = [floorY](float, float) { return floorY; };
            } else {
                const WalkWorld gw = groundWorld();
                playerBody_.ground = [gw](float x, float z) { return walkGroundM(gw, x, z); };
            }
            if (!playerBody_.startRagdoll(Vec3(0.0f, minf(0.0f, player_.vy), 0.0f), back * 2.4f))
                std::printf("v2: your body could not ragdoll (no posed body) -- the death clip\n");
        }
        // ...AND NOTHING KEEPS CHASING A BODY: the provoked bear (or moose,
        // musk ox) stands down -- see Bunnies::provoke
        bunnies_.calmAll();
        // -- ...AND WHAT FELL IS NO LONGER CARRIED (user 2026-09-28: "on
        //    death and I respawn, I seem to respawn with another set of
        //    tools in inventory") ------------------------------------------
        // The pack was SPILLED and never taken out of the kit, so the body
        // got up still holding everything while a second set lay where it
        // fell -- walk back and the pickups stacked onto the first. Now the
        // slot is stowed as it spills (stowPile keeps a stack's count for
        // the one drop that stands for it): what you carry after the
        // respawn is what you go back for.
        // -- ...EXCEPT THE KIT (user 2026-09-30: "when you die have the
        //    player spawn back with the axe and rifle again") -----------
        // -- ...NOT ANY MORE (user 2026-10-14: "when I died I respawned with a rifle. on death the player should have no
        //    items"): the axe and the rifle spill with the rest, and the body gets up with an empty hand.
        // THE POOL HOLDS kDropSlots: past that a spill would recycle one already on the ground, so the rest of the pack
        // is lost with the body -- nothing is carried through a death.
        // -- ...AND NOW NOTHING SPILLS AT ALL (user 2026-11-24: "on respawn, make sure the player keeps his inventory,
        //    what ever is in it"): every tool, stack and food stays carried through the death; the body gets up with the
        //    same wheel and the same thing in hand. V2_DEATH_SPILL=1: the pack spills where you fell, as before
        static const bool kDeathSpill = std::getenv("V2_DEATH_SPILL") != nullptr;
        int spilled = 0, lost = 0;
        // (IN A LEVEL nothing spills -- the fight's guns are handed back on the respawn, fps.bat 2026-11-09)
        if (world_.levelOn())
            for (int i = 0; i < held_.count(); ++i) held_.stow(i);
        for (int i = 0; i < held_.count() && !world_.levelOn() && kDeathSpill; ++i) {
            const Tool &t = held_.tool(i);
            if (!t.carried || t.models.empty()) continue;
            if (spilled >= kDropSlots) {
                held_.stow(i);
                ++lost;
                continue;
            }
            const float bearing = 6.2831853f * float(spilled) / 8.0f;
            drops_.spill(i, t.models[0], t.sx, t.sy, dropPivotSz(t),
                         Vec3(player_.pos.x, player_.pos.y + 0.9f, player_.pos.z), bearing);
            held_.stowPile(i);
            ++spilled;
        }
        held_.shown = false;   // nothing in the hand while the body drifts up
        if (spilled)
            std::printf("v2: dropped %d item(s) where you fell%s\n", spilled, lost ? " (the drop pool is full: the rest are lost)" : "");
        // ...AND WHERE YOU WILL GET UP: a new random spot round the start (the standing rule, as refreshWorld's), picked
        // now so it can be loaded while the curtain is down (see respawnPicked_)
        respawnPicked_ = respawnMoved_ = false;
        respawnHasY_ = false;
        respawnSettled_ = 0;
        // ...THE CABIN FIRST, as /home has it (user 2026-10-31: "when the player dies have them spawn in the cabin at
        // /home"): the newest one placed, on its floor, looking out of its window
        // ...AND WITHOUT ONE, EXACTLY WHERE /home GOES TOO (user 2026-10-31, see HomeSpot) -- not a random spot round it.
        // ...THE PLAYERS' BUILD TOO since 2026-11-01 (user: "on death, the player still does not tp to the cabin. fix this"):
        // its shipped cabin is homeSpot's first answer there as well
        HomeSpot hs;
        if (clip_.ok && !world_.levelOn() && homeSpot(&hs)) {
            respawnPicked_ = true;
            respawnHasY_ = hs.hasY;
            respawnWX_ = clip_.originX + double(hs.feet.x), respawnWZ_ = clip_.originZ + double(hs.feet.z);
            respawnY_ = hs.feet.y;
            respawnYaw_ = hs.yaw;
        } else if (clip_.ok && !world_.levelOn() && pickFirstSpawn()) {
            respawnPicked_ = true;
            respawnWX_ = clip_.originX + double(opt_.camX), respawnWZ_ = clip_.originZ + double(opt_.camZ);
            respawnYaw_ = opt_.yaw;
        }
    }
    // THE VIEW GOES AHEAD, under the full curtain: the streaming follows the eye, so the respawn's ground, mesh and trees
    // come in while the game-over screen holds (drawGameOver darkens it all the way once this has moved)
    // (AT THE RISE'S END now, not a second in: the rise is watched in the wood, not under a curtain -- drawGameOver)
    if (deathAtMs_ >= 0.0 && respawnPicked_ && !respawnMoved_ && simMs_ - deathAtMs_ >= kGameOverHoldMs) {
        respawnMoved_ = true;
        const float lx = float(respawnWX_ - clip_.originX), lz = float(respawnWZ_ - clip_.originZ);
        const float gy = respawnHasY_ ? respawnY_ - 0.5f : clip_.topAt(lx, lz);
        player_.pos = Vec3(lx, gy > -1e29f ? gy + 0.5f : player_.pos.y, lz);
        player_.vy = 0.0f;
        pos_ = player_.eyePosition();
        yaw_ = respawnYaw_, pitch_ = 0.0f;
        tracer_.resetHistory();
        std::printf("v2: respawn -- loading the ground round (%.0f, %.0f) under the curtain\n", respawnWX_, respawnWZ_);
        std::fflush(stdout);
    }
    if (respawnMoved_ && deathAtMs_ >= 0.0) {   // settled: the ground's levels, its mesh and every wanted tree region in
        const bool settled = clip_.settled && gmesh_.queued == 0 && trees_.pendingRegions == 0 && trees_.grassReady();
        respawnSettled_ = settled ? respawnSettled_ + 1 : 0;
    }
    const bool respawnReady = !respawnMoved_ || respawnSettled_ >= 10 ||
                              (deathAtMs_ >= 0.0 && simMs_ - deathAtMs_ >= kGameOverHoldMs + kRespawnCapMs);
    if (deathAtMs_ >= 0.0 && simMs_ - deathAtMs_ >= kGameOverHoldMs && respawnReady) {
        if (respawnMoved_)
            std::printf("v2: respawn -- the world loaded %.1f s after the death (%s)\n", (simMs_ - deathAtMs_) * 0.001,
                        respawnSettled_ >= 10 ? "settled" : "gave up waiting");
        deathAtMs_ = -1.0;
        deathWhy_.clear();
        // ...AND THE BODY IS SOLID AGAIN. Cleared before placeOnGround, or
        // the place lands a body that still refuses to be on the ground.
        player_.dead = false;
        // ...AND ON earth.bat THE AXE AND THE HUNTING RIFLE AGAIN (user 2026-11-18: "even on death... spawn the player with
        // a axe and hunting rifle"): --start-kit's two (kitTool) back in the wheel as you get up -- what spilled where you
        // died stays there to be found. (The bare hand still in front, as the opening kit has it)
        // (...AND IN THE PLAYERS' GAME TOO -- user 2026-11-24: "when they die they respawn with the starter kit (stone
        //  pickaxe, fishing rod, hunting rifle)": the shipped launch has no --start-kit, so a death there gave nothing back;
        //  what was carried stays carried either way)
        // (...AND NOW NOTHING, ANYWHERE -- user 2026-12-02: "have the player now spawn with nothing" + "clear everyones
        //  inventory": a respawn hands back no kit, in the players' game or on earth.bat (its --start-kit is gone too); what
        //  was carried stays carried. kNothingOnRespawn false brings 11-24's starter kit back)
        constexpr bool kNothingOnRespawn = true;
        if (!kNothingOnRespawn && (opt_.startKit || opt_.playerBuild) && !world_.levelOn())
            for (int i = 0; i < held_.count(); ++i)
                if (kitTool(i)) held_.give(i);
        if (respawnPicked_) {   // where it was loaded (see respawnPicked_)
            player_.fly = false;
            if (respawnHasY_) {   // on the cabin's floor, as /home puts you (placeOnGround would find the ground under it)
                player_.pos = Vec3(float(respawnWX_ - clip_.originX), respawnY_ + 0.02f, float(respawnWZ_ - clip_.originZ));
                player_.vy = 0.0f, player_.onGround = true;
                // (held there until the walk has the floor -- app_capture's houseHold)
                houseHoldMs_ = simMs_, houseHoldOk_ = 0;
                houseHoldWX_ = respawnWX_, houseHoldWZ_ = respawnWZ_, houseHoldY_ = respawnY_ + 0.02f;
            } else {
                player_.placeOnGround(walkWorld(), float(respawnWX_ - clip_.originX), float(respawnWZ_ - clip_.originZ));
            }
            yaw_ = respawnYaw_, pitch_ = 0.0f;
            if (physics_.available()) rebuildGroundPatch();
            tracer_.resetHistory();
        } else {
            // IN A LEVEL, A NEW SPOT EACH TIME (user 2026-11-09: "improve the spawns. your spawning me in the same spot
            // over and over again"): open floor far from the bot, never where you came back last, facing the middle
            Vec3 at;
            float yawDeg = 0.0f;
            const Vec3 avoid = bot_.on ? bot_.walker.pos : vitHome_;
            // (TEAM DEATHMATCH: back at red's end, out of the greens' sight -- player/app_team.cpp)
            if (teamOn_ && teamSpawnSpot(0, &at)) {
                player_.pos = at + Vec3(0.0f, 0.05f, 0.0f);
                player_.vy = 0.0f;
                yaw_ = std::atan2(teamBase_[1].x - at.x, -(teamBase_[1].z - at.z)) * 57.29578f, pitch_ = 0.0f;
                tracer_.resetHistory();
                std::printf("v2: respawn -- red's end (%.1f, %.1f)\n", double(at.x), double(at.z));
            } else if (world_.levelOn() && fightSpawnPick(avoid, vitHome_.y, fightLastSpawn_, &at, &yawDeg)) {
                fightLastSpawn_ = at;
                bot_.holdFireUntilMs = std::max(bot_.holdFireUntilMs, simMs_ + 2000.0);   // (spawn protection: 2 s before he may fire)
                player_.pos = at + Vec3(0.0f, 0.05f, 0.0f);
                player_.vy = 0.0f;
                yaw_ = yawDeg, pitch_ = 0.0f;
                tracer_.resetHistory();
                std::printf("v2: respawn -- the level's spot (%.1f, %.1f), facing %.0f\n", double(at.x), double(at.z), double(yawDeg));
            } else {
                player_.placeOnGround(walkWorld(), vitHome_.x, vitHome_.z);
            }
        }
        respawnPicked_ = respawnMoved_ = respawnHasY_ = false;
        pos_ = player_.eyePosition();
        vitals_.reset(player_.pos);
        vitLastHp_ = kVitHpMax;
        // AN EMPTY HAND (user 2026-10-14: "on death the player should have no items"): the bare arm up, nothing else
        // ...NOT ANY MORE (user 2026-11-24: "make sure the player keeps his inventory, what ever is in it"): what was in the
        // hand stays there -- the bare arm only with V2_DEATH_SPILL=1 (the pack spilled, as before)
        static const bool kDeathSpillR = std::getenv("V2_DEATH_SPILL") != nullptr;
        if (!world_.levelOn()) {
            for (int i = 0; i < held_.count() && kDeathSpillR; ++i)
                if (held_.tool(i).bare >= 0) {
                    held_.give(i);
                    held_.select(i);
                    break;
                }
            held_.shown = true;
        } else {
            // ...IN A LEVEL, THE FIGHT'S KIT AGAIN (fps.bat, 2026-11-09: "the player can die" -- and gets up to fight on):
            // the assault rifle in the hand, the pistol one scroll up, both loaded -- standInLevel's hand-over
            for (int i = 0; i < held_.count(); ++i) held_.stow(i);
            if (opt_.levelNoGuns) levelBareHand();   // (earth.bat: the bare hand again -- standInLevel)
            else if (rifleTool_ >= 0) {
                held_.give(rifleTool_);
                held_.select(rifleTool_);
                rifleAmmo_ = kRifleMag;
                held_.cancelReload();
            }
            if (pistolTool_ >= 0 && !opt_.levelNoGuns) {
                held_.give(pistolTool_);
                pistolAmmo_ = kPistolMag;
            }
            held_.shown = true;
        }
        int carried = 0;
        for (int i = 0; i < held_.count(); ++i)
            if (held_.tool(i).carried && !held_.tool(i).models.empty()) ++carried;
        std::printf("v2: respawned -- %d item(s) carried; the rest wait where you fell\n", carried);
        for (int i = 0; i < held_.count(); ++i)   // one of each -- see Held::stacks
            if (held_.tool(i).carried && !held_.tool(i).models.empty())
                std::printf("v2:   carried %-14s x%d\n", held_.tool(i).name, held_.tool(i).stack);
        std::fflush(stdout);
    }
}

void ForestApp::publishLife() {
    flock_.publish(world_);
    birds_.publish(world_);
    lake_.publish(world_);
    flock2_.publish(world_, kButterflySlots + kBirdSlots + kLakeSlots);
    bunnies_.publish(world_, kBunnySlot0);
    bunnies_.publishSkunks(world_, kMarchSlot0);
    bees_.publish(world_, kBeeSlot0);
    critters_.publish(world_, kCritterSlot0);
    world_.flushFlyerInstances();
}

void ForestApp::warmLife(const Vec3 &at, int seconds, const std::function<void()> &each) {
    // THE SAME FLOOR THE FRAME LOOP HANDS THEM -- a warm-up that settles
    // the life onto a different surface from the one it will walk is a
    // warm-up that has to be undone.
    const WalkWorld gw = groundWorld();
    const auto groundAt = [&gw](float x, float z) { return walkGroundM(gw, x, z); };
    world_.collidersNear(at, kBirdKeepM, &perches_);
    world_.decorNear(5, at, kBeeHiveM, &hivesNear_);
    world_.decorNear(2, at, kBeeHiveM + kBeeFlowerM, &bloomsNear_);
    const float dt = 1.0f / 60.0f;
    for (int i = 0; i < seconds * 60; ++i) {
        flock_.update(dt, world_, at);
        birds_.update(dt, perches_, at);
        lake_.update(dt, world_.terrain, at);
        flock2_.update(dt, at, groundAt, &perches_);
        bunnies_.update(dt, at, groundAt,
                        [this](float x, float z) { return wetColumnAt(x, z); }, perches_,
                        [this](float x, float z) { return world_.terrain.woodBit(x, z); },
                        // ...AND NOT ON THE BEACH -- see Bunnies::blocked.
                        [this](float x, float z) { return sandAt(x, z); });
        bees_.update(dt, at, hivesNear_, bloomsNear_, &perches_);
        lake_.bankSpots(uint32_t(frameTick_), 8, &banksNear_);
        critters_.update(dt, at, groundAt,
                         [this](float x, float z) { return wetColumnAt(x, z); },
                         [this](float x, float z) { return world_.terrain.woodBit(x, z); }, banksNear_,
                         perches_, isNight(), Vec3(0.0f, 0.0f, 0.0f),
                         [this](float x, float z) { return waterTopAt(x, z); });
        if (each) each();
    }
}

bool ForestApp::plantSeed() {
    if (seedsTool_ < 0 || !held_.ready()) return false;
    if (held_.selected() != seedsTool_) return false;
    if (!held_.tool(seedsTool_).carried) return false;

    const Vec3 eye = player_.eyePosition(), dir = forward();
    const Swing aim = swingRay(walkWorld(), eye, dir);
    // TILLED ONLY, NOT SEEDED. A bed that already has a seed in it is not
    // a bed to put a second one in -- and saying so here is what stops a
    // held stack draining into one square metre of dirt.
    // (the streamed ground's turned earth is a mark on its column, not a material -- ClipGround::tilledAt)
    if (!aim.hit || aim.kind != Swing::Ground) return false;
    if (aim.material != mat::TILLED && !(clip_.ok && clip_.tilledAt(aim.point.x, aim.point.z))) return false;
    // (wheat grown on the bed is harvested before the bed is sown again -- ui/app_room.cpp harvestCrop)
    if (cropNear(aim.point, kTillRadiusM)) {
        parrotNote_ = "harvest the wheat first";
        parrotNoteAtMs_ = simMs_;
        return false;
    }

    const bool wet = waterWithin(aim.point, kSeedWaterM);
    const size_t held = world_.plantAt(aim.point, kTillRadiusM, wet);
    if (!held) return false;

    // ONE SEED PER PLANTING, taken through the same door a drop leaves by:
    // dropSelected is what decrements a stack and gives the slot up when
    // the last one goes. See HeldItem::take.
    held_.dropSelected();
    std::printf("v2: planted at (%.1f, %.1f, %.1f) -- %s, %zu columns\n", aim.point.x,
                aim.point.y, aim.point.z,
                wet ? "water in reach, the bed keeps" : "NO WATER, it will grow back over",
                held);
    std::fflush(stdout);
    // THE FIRST SEED IN THE GROUND IS A DISCOVERY (user 2026-10-17: "create an advancement for when the player plants
    // the seeds in the ground. call the discovery agriculture") -- the banner, the trophy and the jingle, once (unlockAch)
    unlockAch("agriculture", "agriculture");
    return true;
}

bool ForestApp::waterWithin(const Vec3 &at, float reachM) {
    for (float r = 0.0f; r <= reachM; r += 0.5f) {
        const int steps = (r < 0.5f) ? 1 : maxi(8, int(2.0f * PI * r / 0.5f));
        for (int k = 0; k < steps; ++k) {
            const float a = float(k) / float(steps) * 2.0f * PI;
            if (wetColumnAt(at.x + cosf(a) * r, at.z + sinf(a) * r)) return true;
        }
    }
    return false;
}

// -- RIDING (user 2026-10-20: "let the player right click the horse to ride ontop of it. now when pressing the wasds,
//    they can go. the speed travels at twice the speed the player does when the player is riding the horse. make the
//    3rd person model looks right when riding the horse") ------------------------------------------------------------
// The RIGHT button's press, on a horse within the crosshair's reach (lifeHits_.aim, kLifeReachM), puts you on its back:
// the horse leaves its own step (Bunnies::mount) and every frame stands under you (tickRide) -- you walk as ever on
// WASD, at TWICE your pace (Player::walk, sprint and all), and it goes where you go, turning to your travel, its legs
// on the walk or the run by your speed. Your eye rides kRideLiftM up (Player::rideLift), and in F5 you sit on the
// saddle, kRideSeatM over its hooves, astride (PlayerBody::poseRide). The same press again -- or flying, swimming,
// dying -- sets you down beside it, and it goes back to its grazing.
// FILE SCOPE (gRideTh, gRidePrev*): the horse's heading and your last place, which tickRide differences for your pace
// (user 2026-10-20, a screenshot: "the player is too far up on the horse" -- he sat over the withers, 0.4 m ahead of the
//  box's middle, which the head and neck pull forward of the barrel: now 0.2 m BEHIND it, on the saddle's place, and a
//  hand lower)
static constexpr float kRideSeatM = 2.50f;   // its back over its hooves (the bake's withers are 2.8 m)
static constexpr float kRideLiftM = 1.75f;   // your eye over where it stands on foot: the seat, less your hips' 0.7 + 2.0 eye
// ...AND FURTHER BACK, TO THE MIDDLE OF ITS BACK (user 2026-10-21, a screenshot: "make the player sit towards the
// middle of the horse. currently the players position is riding the horse neck. also make sure all the horses have the
// same exact player positions"): measured off the bake (every coat is the bay's voxels, one 23 x 77 x 37 box for every
// clip): the head is the box's front, the forelegs rows 33-38, the hind legs 52-58 -- the back's middle is row ~45.5,
// 7 voxels behind the box's middle (38.5). -0.2 sat at row 40.5, where the neck meets the withers. One number, so
// every horse seats you the same.
static constexpr float kRideFwdM = -0.70f;   // you sit this far ahead of its box's middle (behind it: the saddle)
// THE REINS (user 2026-10-20: "in third person when riding the horse, the w and s button are backwards"): the horse
// went where you LOOKED, turning to your travel -- so with the camera swung round in F5, W rode it the way the camera
// faced, back past its own tail. Now the keys drive the HORSE: W on along its heading, S back (kRideBackMul of the
// pace), A and D turn it (kRideSteer rad/s); the mouse only looks. See rideMove.
static constexpr float kRideSteer = 2.2f, kRideBackMul = 0.5f;
static float gRideTh = 0.0f;
static double gRidePrevX = 1e30, gRidePrevZ = 1e30;
// ON AND OFF SMOOTHLY (user 2026-10-21: "when left clicking on a horse to ride them, have the transition smooth instead
// of instant. same thing for when dismounting as well"): the eye and the body were put on the saddle (or beside the
// horse) in one frame. Now the jump is kept as an offset -- where you were less where you went -- that eases out over
// kRideEaseSec, so the view and the body glide there while the walk and the horse are already where they belong
static constexpr float kRideEaseSec = 0.45f;
static Vec3 gRideEaseOff{0.0f, 0.0f, 0.0f};
static float gRideEaseT = -1.0f;

bool ForestApp::rideClick() {
    if (bunnies_.ridden() >= 0) {
        dismountHorse();
        return true;
    }
    if (player_.fly || player_.swimming() || player_.dead || world_.levelOn()) return false;
    const int slot = lifeHits_.aim(world_, pos_, forward(), -1);
    if (slot < kMarchSlot0 || slot >= kMarchSlot0 + kMarchSlots) return false;
    return rideMount(slot - kMarchSlot0);
}

bool ForestApp::rideMount(int i) {
    Vec3 at;
    float th = 0.0f;
    const Vec3 eyeWas = pos_;   // (the view as it was -- see gRideEaseOff)
    if (!bunnies_.marchPose(i, &at, &th) || !bunnies_.mount(i)) return false;
    gRideTh = th;
    player_.pos.x = at.x + std::sin(th) * kRideFwdM;
    player_.pos.z = at.z + std::cos(th) * kRideFwdM;
    player_.pos.y = at.y;
    player_.vy = 0.0f;
    player_.walk = opt_.speed * 2.0f;   // TWICE YOUR PACE ("the speed travels at twice the speed the player does")
    player_.rideLift = kRideLiftM;
    gRidePrevX = 1e30;
    pos_ = player_.eyePosition() + rideSeatShift();
    gRideEaseOff = eyeWas - pos_;
    gRideEaseT = 0.0f;
    pos_ = eyeWas;
    std::printf("v2: on the horse (marcher %d) -- right click again or caps to get down%c", i, 10);
    std::fflush(stdout);
    return true;
}

void ForestApp::dismountHorse() {
    const int i = bunnies_.ridden();
    if (i < 0) return;
    const Vec3 eyeWas = pos_;   // (the view on the saddle -- it glides down from here: gRideEaseOff)
    // DOWN ON ITS LEFT (or its right, if that side is a tree), a body's width clear of its flank
    const float sx = std::cos(gRideTh), sz = -std::sin(gRideTh);   // its left, as it faces (sin th, cos th)
    const WalkWorld w = walkWorld();
    for (float sideSign : {1.0f, -1.0f}) {
        const float x = player_.pos.x + sx * 1.4f * sideSign, z = player_.pos.z + sz * 1.4f * sideSign;
        if (!player_.blocked(w, x, z)) {
            player_.pos.x = x, player_.pos.z = z;
            break;
        }
    }
    bunnies_.dismount();
    player_.walk = opt_.speed;
    player_.rideLift = 0.0f;
    pos_ = player_.eyePosition();
    gRideEaseOff = eyeWas - pos_;
    gRideEaseT = 0.0f;
    pos_ = eyeWas;
    std::printf("v2: off the horse%c", 10);
    std::fflush(stdout);
}

void ForestApp::tickRide(float dt) {
    if (bunnies_.ridden() < 0) return;
    if (player_.dead || player_.fly || player_.swimming() || world_.levelOn()) {
        dismountHorse();
        return;
    }
    // YOUR PACE, off your own travel -- a jump of more than kRideJumpM (a teleport, the frame re-basing) is no pace
    static constexpr float kRideJumpM = 20.0f;
    const double wx = clip_.originX + double(player_.pos.x), wz = clip_.originZ + double(player_.pos.z);
    float speed = 0.0f;
    if (gRidePrevX < 1e29 && dt > 0.0f) {
        const float dx = float(wx - gRidePrevX), dz = float(wz - gRidePrevZ);
        const float d = std::sqrt(dx * dx + dz * dz);
        if (d < kRideJumpM) speed = d / dt;   // (the heading is the reins' -- rideMove)
    }
    gRidePrevX = wx, gRidePrevZ = wz;
    {   // V2_RIDE_LOG: a TEST knob -- the look, the travel, the heading and the DRAWN turn, the ridden horse beside a free one
        static const bool kLog = std::getenv("V2_RIDE_LOG") != nullptr;
        static int n = 0;
        // ...and the worst jolt of the horse's height in the last 30 frames: |second difference|, raw feet vs eased
        static float rawP[2] = {0, 0}, smP[2] = {0, 0}, rawJ = 0.0f, smJ = 0.0f;
        if (kLog) {
            const float raw = player_.pos.y, sm = player_.pos.y + player_.stepLag();
            if (n > 2) rawJ = std::fmax(rawJ, std::fabs(raw - 2.0f * rawP[0] + rawP[1])), smJ = std::fmax(smJ, std::fabs(sm - 2.0f * smP[0] + smP[1]));
            rawP[1] = rawP[0], rawP[0] = raw, smP[1] = smP[0], smP[0] = sm;
            if ((n % 30) == 0) std::printf("[ride] height jolt over 30 frames: raw feet %.3f m, the horse now %.3f m%c", rawJ, smJ, 10), rawJ = smJ = 0.0f;
        }
        if (kLog && (n++ % 30) == 0) {
            const Vec3 f = forward();
            const int rs = kMarchSlot0 + bunnies_.ridden();
            const Vec3 sh = rideSeatShift();
            std::printf("[ride] look (%.2f %.2f)  speed %.1f  th (%.2f %.2f)  drawn yaw %.2f  th %.2f  seat shift (%.2f %.2f %.2f)",
                        f.x, f.z, speed, std::sin(gRideTh), std::cos(gRideTh), world_.flyerYaw(rs), gRideTh, sh.x, sh.y, sh.z);
            for (int i = 0; i < kMarchSlots; ++i) {
                Vec3 at;
                float th = 0.0f;
                if (i == bunnies_.ridden() || !bunnies_.marchPose(i, &at, &th)) continue;
                const LifeKind lk = lifeKindAt(kMarchSlot0 + i);
                if (!lk.name || std::strcmp(lk.name, "horse") != 0) continue;
                std::printf("  | free horse th %.2f drawn yaw %.2f", th, world_.flyerYaw(kMarchSlot0 + i));
                break;
            }
            std::printf("%c", 10);
        }
    }
    static const std::function<float(float, float)> kGround = [this](float x, float z) { return lifeGroundM(x, z); };
    // ...ON THE EYE'S SMOOTH GROUND, NOT THE FEET'S STEPS (user 2026-10-21: "make riding the horse a smoother experience
    // when navigating terrain. its very jittery ... while the player walking on the terrain is smooth"): the walk's feet
    // drop and climb the ground's 10 cm columns a step at a time and only the EYE eases over them (Player::stepLag);
    // the horse stood on the raw feet, so at twice the walk's pace it jolted 10 cm a column under a smooth view. It
    // stands where the eye's ride puts the feet now -- the seat (rideSeatShift) and the body (app_frame) with it
    const float feetY = player_.pos.y + player_.stepLag();
    bunnies_.rideTo(player_.pos.x - std::sin(gRideTh) * kRideFwdM, feetY,
                    player_.pos.z - std::cos(gRideTh) * kRideFwdM, gRideTh, std::fmin(speed, 40.0f), dt, &kGround);
}
// THE SADDLE AS THE HORSE STANDS, less where the walk keeps you (straight over your feet): zero on flat ground, up to a
// metre along its back on a hill -- see Bunnies::riddenSeat. Added to the eye and the body while you ride.
Vec3 ForestApp::rideSeatShift() const {
    Vec3 seat;
    if (bunnies_.ridden() < 0 || !bunnies_.riddenSeat(-kRideFwdM, kRideSeatM, &seat)) return Vec3(0.0f, 0.0f, 0.0f);
    return seat - (player_.pos + Vec3(0.0f, kRideSeatM + player_.stepLag(), 0.0f));   // (the eye carries stepLag already)
}
// ...and the eased mount / dismount on top: how far the view and the body still lag where they belong (gRideEaseOff)
Vec3 ForestApp::rideViewShift(float dt) {
    Vec3 off = rideSeatShift();
    if (gRideEaseT >= 0.0f) {
        gRideEaseT += dt;
        const float k = std::fmin(1.0f, gRideEaseT / kRideEaseSec), e = 1.0f - k * k * (3.0f - 2.0f * k);
        off = off + gRideEaseOff * e;
        if (k >= 1.0f) gRideEaseT = -1.0f;
    }
    return off;
}
// THE KEYS ON A HORSE -- see kRideSteer: the walk's `move` (world, horizontal) from W/S along the horse's heading, and
// the heading turned by A/D first. Increasing th turns it LEFT ((sin th, cos th) turns toward (cos th, -sin th) -- the
// walk's -right), so D takes it down.
Vec3 ForestApp::rideMove(bool w, bool s, bool a, bool d, float dt) {
    if (a) gRideTh += kRideSteer * dt;
    if (d) gRideTh -= kRideSteer * dt;
    const Vec3 f(std::sin(gRideTh), 0.0f, std::cos(gRideTh));
    return f * ((w ? 1.0f : 0.0f) - (s ? kRideBackMul : 0.0f));
}
// (the seat and the heading for the body in F5 -- app_frame.cpp's body block)
float rideSeatM() { return kRideSeatM; }
float rideHeading() { return gRideTh; }

// A BUNNY SHOT WITH AN ARROW RUNS OFF BEFORE IT DIES (user 2026-12-08: "keep it one hit still, but instead of dying
// immediatly, it runs off for a few seconds before dying and turning into chunks" + "keep the blood spilling effect"):
// the one arrow is a wound -- it bleeds where it went in, bolts (hearShot) and leaves its trail (app_frame's bloodTrail)
// -- and kBleedOutMs later it drops where it has got to, in chunks, as the arrow's kill would have left it. A second
// arrow on the way kills it at once. Globals, not members (blink: the class keeps its size)
constexpr int kBleedOuts = 16;
constexpr double kBleedOutMs = 3000.0;
int gBleedSlot[kBleedOuts] = {};        // the slot + 1; 0 free
double gBleedAtMs[kBleedOuts] = {};     // when it drops
static bool bleedsOut(const char *name) {
    return name && (std::strstr(name, "bunny") || std::strstr(name, "rabbit"));
}
void ForestApp::bunnyBleedOutTick() {
    for (int i = 0; i < kBleedOuts; ++i) {
        if (gBleedSlot[i] == 0 || simMs_ < gBleedAtMs[i]) continue;
        const int slot = gBleedSlot[i] - 1;
        gBleedSlot[i] = 0;
        Vec3 at{0.0f, 0.0f, 0.0f};
        float r = 0.0f;
        const LifeKind kind = lifeKindAt(slot);
        // (still the one shot: alive, still wounded, still a bunny -- not a slot that moved on to another animal)
        if (!kind.alive() || !bleedsOut(kind.name) || lifeHits_.hitsOn(slot) <= 0 || lifeHits_.dying(slot) ||
            !world_.flyerAt(slot, &at, &r))
            continue;
        toolSfx_.lifeKilled();
        lastPieces_ = world_.shatterFlyer(physics_, slot, at, simMs_);
        particles_.deathBurst(at, simMs_);
        killLifeAt(slot);
        lifeHits_.clear(slot);
        std::printf("v2: the %s bled out -- %d pieces of meat%c", kind.name, lastPieces_, 10);
        std::fflush(stdout);
    }
}

int ForestApp::arrowKill(const Vec3 &from, const Vec3 &p, bool certain, int shots) {
    if (!world_.flyersLoaded()) return -1;
    if (deckCow()) return -1;   // (asseteditor.bat's animals cannot be killed -- user 2026-11-18: "dont let me be able to kill the life")
    const int slot = lifeHits_.along(world_, from, p);
    if (slot < 0) return -1;
    const LifeKind kind = lifeKindAt(slot);
    if (!kind.alive()) return -1;
    // ONE SHOT, WHATEVER IT IS, was v1's arrow; now the draw's worth -- see bowShots (a round: roundsToKill)
    // (an armadillo curled in its shell takes two -- Bunnies::armadilloShut)
    const bool shell = slot >= kMarchSlot0 && slot < kMarchSlot0 + kMarchSlots && bunnies_.armadilloShut(slot - kMarchSlot0);
    // (a bunny's first arrow: a wound that bleeds out -- see bunnyBleedOutTick)
    bool armed = false;
    for (int i = 0; i < kBleedOuts && !armed; ++i) armed = gBleedSlot[i] == slot + 1;
    const bool bleedOut = !certain && shots != LifeHits::kSpearShots && bleedsOut(kind.name) && !armed &&
                          lifeHits_.hitsOn(slot) <= 0;
    const LifeHits::Blow b = lifeHits_.strike(world_, slot, kind, /*oneBlow=*/true, simMs_, /*arrow=*/true, certain,
                                              certain ? 0 : shots, shell ? 2 : bleedOut ? 2 : 0);
    if (bleedOut && b.landed && !b.killed)
        for (int i = 0; i < kBleedOuts; ++i)
            if (gBleedSlot[i] == 0) {
                gBleedSlot[i] = slot + 1, gBleedAtMs[i] = simMs_ + kBleedOutMs;
                break;
            }
    if (shell) std::printf("v2: shot an armadillo in its shell -- hit %d of %d%s\n", b.hits, b.needed, b.killed ? " (killed)" : "");
    if (!b.landed) return -1;
    if (slot >= kMarchSlot0 && slot < kMarchSlot0 + kMarchSlots && bunnies_.ridden() == slot - kMarchSlot0) {   // (an arrow
        dismountHorse();                                                                                  //  or a round in
        player_.vy = 5.5f;                                                                                //  your own horse:
        std::printf("v2: the horse threw you%c", 10);                                                    //  it throws you too)
    }
    if (slot >= kMarchSlot0 && slot < kMarchSlot0 + kMarchSlots && bunnies_.provoke(slot - kMarchSlot0)) {
        // ...AND IT ROARS AT YOU as it rears -- see LifeVoices::roar
        Vec3 at{0, 0, 0};
        float rr = 0.0f;
        if (world_.flyerAt(slot, &at, &rr)) lifeVoices_.roar(at, length(at - pos_), kind.name);
    }
    particles_.hitSparks(b.at, simMs_, /*red=*/true);
    // ...AND THE DEER RUN (user 2026-10-20: "when the player shoots an arrow at deer, make sure the deer runaway, much
    // like they do with a rifle shot"): the struck one and the herd round it, as Bunnies::hearShot sends them from a
    // shot -- from where the arrow went in, and only kArrowHeardM round it (a bowstring is no rifle: the wood past
    // that does not hear it). A round has already been heard from the muzzle (fire).
    if (!certain && !world_.levelOn()) {
        static constexpr float kArrowHeardM = 30.0f;
        const int ran = bunnies_.hearShot(b.at, kArrowHeardM);
        if (ran > 0 && opt_.swingLog) std::printf("v2: the arrow sent %d animal(s) running\n", ran);
    }
    // ...AND THE SWARM ANSWERS A SHOT BEE TOO (user 2026-10-29: "when killing a bee, the rest of the nearby bees
    // should attack the player"): only strikeLife's blow woke them, so a bee taken by an arrow, a round or a thrown
    // spear died alone -- the same anger, from where it was hit
    if (kind.name && std::strcmp(kind.name, "bee") == 0) {
        const int woke = bees_.anger(b.at, kBeeAngerM);
        if (woke > 1)
            std::printf("v2: the swarm is up -- %d bees\n", woke);
    }
    // SWINGING IS HOW AN ACTIVE PLAYER GETS HUNGRY -- v1's vitOnAttack, on
    // every landed blow. See player/vitals.h.
    vitals_.onAttack();
    if (!b.killed) {
        toolSfx_.lifeHit();
        hitMark(false);   // (the hitmarker -- an animal struck too)
        // ...AND IT BLEEDS (user 2026-11-21: "WHEN SHOOTING a life that takes multiple shots to kill... have the life bleed
        // red voxels... drop on the floor where they will stay there for 30 seconds"): from where the shot went in, onto
        // the ground the animals walk -- Particles::bleed. (A round or an arrow; the hand's blow does not)
        particles_.bleed(b.at, [this](float x, float z) { return lifeGroundM(x, z); }, simMs_, 6);
        // (EVERY WOUND SAID, 2026-12-07: a shot mouse that "did not die" left no line at all)
        {
            std::printf("v2: %s hit the %s -- %d of %d\n", certain ? "a round" : "an arrow", kind.name, b.hits, b.needed);
            std::fflush(stdout);
        }
        return slot;
    }
    toolSfx_.lifeKilled();
    hitMark(true);
    v2::crumbAction("killing the %s (%s) at (%.1f, %.1f, %.1f)", kind.name, certain ? "round" : "arrow",
                    p.x, p.y, p.z);
    lastPieces_ = world_.shatterFlyer(physics_, slot, p, simMs_);
    // NO STEAK (user 2026-10-12: "instead of life dropping meat, just drop the red chunks"): the pieces just made ARE
    // the meat -- see World::spawnCorpsePiece
    particles_.deathBurst(b.at, simMs_);
    killLifeAt(slot);
    lifeHits_.clear(slot);
    std::printf("v2: %s killed the %s -- %d pieces of meat\n", certain ? "a round" : "an arrow", kind.name, lastPieces_);
    std::fflush(stdout);
    return -2;
}

bool ForestApp::reloadGun() {
    const int tool = heldGun();
    if (tool < 0) return false;
    if (gunAmmoOf(tool) >= gunMagOf(tool) || held_.reloading()) return false;
    // -- HOW MANY TURNS OF THE STRIP THIS IS ---------------------------
    //
    // (user 2026-09-18: "it needs to play multiple times depending on how
    // many shots have been powered. its a standard revolver with 6
    // rounds.")
    //
    // ONE PER EMPTY CHAMBER for a gun whose strip loads rounds
    // (Tool::reloadRounds), and exactly one for a gun whose strip is a
    // magazine change. That is the only place the two kinds differ: the
    // clock, the frames, the key and the badge are all the same code.
    //
    // COUNTED HERE, BEFORE THE FIRST TURN, so the animation and the
    // magazine cannot disagree -- and so that reloading with two rounds
    // left is two turns rather than six.
    const int per = held_.tool(tool).reloadRounds;
    const int missing = gunMagOf(tool) - gunAmmoOf(tool);
    const int cycles = per > 0 ? (missing + per - 1) / per : 1;
    if (!held_.startReload(cycles)) return false;
    playerBody_.act("pistol_reload", true);   // the body works the gun too (F5)
    if (opt_.swingLog) {
        std::printf("v2: %s reload started -- %d of %d rounds left, %d turn(s)\n",
                    held_.tool(tool).name, gunAmmoOf(tool), gunMagOf(tool), cycles);
        std::fflush(stdout);
    }
    return true;
}

bool ForestApp::fireGun() {
    if (car_.on) return false;   // (at the wheel: no shooting -- player/app_car.cpp)
    // WHICH GUN, ASKED ONCE AT THE TOP. Everything below spends THIS
    // slot's magazine, at this slot's rate -- see heldGun.
    const int tool = heldGun();
    if (tool < 0) return false;
    // -- NOTHING COMES OUT OF A GUN THAT IS BEING RELOADED ---------------
    //
    // FIRST, BEFORE THE AMMO TEST, because the magazine is still empty for
    // the whole of the cycle -- the rounds arrive at the end. Test the
    // count first and an empty gun re-arms its own reload on every trigger
    // frame, restarting the animation five times a second and never
    // finishing it. (startReload refuses a second one, so the visible
    // symptom would have been a gun that simply never reloaded.)
    if (held_.reloading()) return false;
    // -- ...AND AN EMPTY ONE RELOADS INSTEAD OF FIRING ------------------
    //
    // (user 2026-09-18: "the number goes down until 0, where the gun then
    // reloads".)
    //
    // TWO ROADS TO THE SAME CALL, and they are not the same moment. This is
    // the trigger being pulled on an empty gun; the one at the bottom of
    // this function is the shot that EMPTIED it, which starts the cycle
    // straight away rather than making the player pull once more to
    // discover there is nothing left.
    if (gunAmmoOf(tool) <= 0) {
        reloadGun();
        return false;
    }
    setGunAmmo(tool, gunAmmoOf(tool) - 1);
    // -- DOWN THE SIGHTS IT GOES WHERE THE CROSSHAIR IS; FROM THE HIP IT SPRAYS ROUND IT (user
    //    2026-10-11: "the bullets should be 100% accurate. the hipfire should be innacurate. make
    //    the bullet spread around the crosshair when hip firing like in traditional fps games")
    // A random direction in a cone round the view axis, uniform over its disc, kHipSpreadDeg
    // wide standing and kHipMoveSpreadDeg on the move or in the air; it closes with the sights'
    // own blend (fully up: exact). Everything below -- the animal under it, the ground under
    // it, the drop -- is asked along THAT line, so a round lands where it was thrown.
    Vec3 aim = forward();
    {
        static constexpr float kHipSpreadDeg = 2.5f, kHipMoveSpreadDeg = 4.5f;
        const bool moving = player_.speed() > 1.0f || !player_.onGround;
        const float coneDeg = (moving ? kHipMoveSpreadDeg : kHipSpreadDeg) * (1.0f - held_.adsAmount());
        if (coneDeg > 0.01f) {
            static std::minstd_rand rng(std::random_device{}());
            std::uniform_real_distribution<float> u01(0.0f, 1.0f);
            const float r = std::tan(coneDeg * PI / 180.0f) * std::sqrt(u01(rng));
            const float a = 2.0f * PI * u01(rng);
            const Vec3 side = normalize(cross(aim, Vec3(0.0f, 1.0f, 0.0f)));
            const Vec3 up = cross(side, aim);
            aim = normalize(aim + side * (r * std::cos(a)) + up * (r * std::sin(a)));
        }
    }
    Vec3 from = pos_;
    // The same camera the frame is about to be drawn with, built the way
    // onFrameRender builds it -- the muzzle is a point in the VIEW's frame,
    // so anything else here would put the round somewhere the player is not
    // looking.
    Camera cam;
    cam.origin = pos_;
    cam.target = pos_ + forward() * 50.0f;   // (the view, not the spread round)
    cam.fovDeg = viewFov();
    cam.aperture = 0.0f;
    cam.focusDist = 40.0f;
    const V6Camera gcam = cam.gpu(tracer_.width(), tracer_.height());
    Vec3 tip{0, 0, 0};
    const bool gotTip = held_.muzzle(gcam, player_.bobPhase, player_.bobAmp, &tip);
    if (gotTip) from = tip;
    // -- AND IT FLIES TO WHERE YOU ARE POINTING, NOT PARALLEL TO IT ------
    //
    // (user 2026-09-17: "make sure the bullets are coming directily out of
    // the tip of the gun".)
    //
    // The round is BORN at the barrel and used to travel along the view's
    // own forward vector -- which is 70 cm to the left of it and 35 cm up.
    // Two parallel lines: the tracer left the muzzle correctly and then ran
    // beside the crosshair for ever, which from behind the gun reads as a
    // round that came out of somewhere else.
    //
    // So it is aimed at a point ON the view axis, kBulletConvergeM away.
    // The line now starts at the barrel and passes through the crosshair,
    // which is what a sighted-in weapon does and what the eye expects.
    // -- ...AT THE ANIMAL UNDER THE CROSSHAIR, IF THERE IS ONE (user
    //    2026-09-29, the hunting rifle: "make the rifle kill all of life in
    //    1 hit") -----------------------------------------------------------
    // A fixed 60 m point is right for a wall across a map and wrong for a
    // porcupine at 8: the round is still 87% of the muzzle's offset off the
    // view axis there, and --hunt-test put five rounds past one without a
    // hit. So the view ray is asked first; if it meets a living thing, the
    // round converges ON it, and it goes where the crosshair is.
    float convergeM = kBulletConvergeM;
    int aimSlot = -1;
    float aimLocal[3] = {0, 0, 0};
    if (world_.flyersLoaded()) {
        const int s = lifeHits_.along(world_, pos_, pos_ + aim * kBulletRangeM);
        Vec3 at{0, 0, 0};
        float r = 0.0f;
        if (s >= 0 && world_.flyerAt(s, &at, &r)) {
            // THE POINT OF THE BODY THE CROSSHAIR IS ON, not its middle: a
            // big animal's own voxels where it has them, else its centre
            Vec3 hit = at;
            float t = 0.0f;
            if (world_.flyerRayBody(s, pos_, pos_ + aim * kBulletRangeM, &t)) hit = pos_ + aim * (kBulletRangeM * t);
            convergeM = maxf(1.0f, length(hit - pos_));
            if (world_.flyerLocalVox(s, hit, aimLocal, nullptr)) aimSlot = s;
        }
    }
    // -- ...OR A ZOMBIE ON IT (user 2026-11-19: "double check the hitmarkers when shooting a zombie.. I feel like im
    //    shooting the zombie but its not registering"): a zombie is no flyer the life test sees, so the round crossed the
    //    view axis kBulletConvergeM out -- at 10 m still ~58 cm left of the crosshair, past a body 45 cm round. The view
    //    ray walked against them (zombieAt, the head too) and the round converges on the first one it meets
    if (aimSlot < 0) {
        for (float d = 0.5f; d < convergeM; d += 0.1f)
            if (zombieAt(pos_ + aim * d) >= 0) {
                convergeM = maxf(1.0f, d + 0.15f);   // (a hand into him: the line crosses inside his body)
                break;
            }
    }
    // -- ...OR THE GROUND UNDER IT, AND ZEROED FOR THE DROP (user
    //    2026-09-30: every object under one gravity -- core/physrules.h) --
    // A round falls now, so the gun is sighted in on what the crosshair is
    // actually on: the view ray is marched against the ground (every 0.5 m
    // out to where it would already have met the animal or the fixed
    // point), and the launch is tipped up by the drop over that flight,
    // 1/2 g t^2, so the arc lands where you point.
    // -- ...OR WHATEVER ELSE THE CROSSHAIR IS ON (user 2026-11-21: "the bullet doesnt seem to break off the chunk the gun
    //    is directly aiming at. fix this"): a boulder, a trunk or a loose piece under the crosshair was not asked, so the
    //    round crossed the view axis at kBulletConvergeM (60 m) -- at 5 m still ~60 cm off the point aimed at, and the
    //    chunk came out of the stone beside it. And the ground was marched on the OLD terrain's heights (heightVox) every
    //    0.5 m: the streamed ground's own top (walkGroundM, as you walk it), 0.25 m steps, then halved down to ~1 cm.
    //    The round now converges on the first of them the view ray meets
    {
        const WalkWorld aw = wideWalkWorld(kBulletSolidsM);
        for (int i = 0; i < aw.solidCount; ++i) {   // the boulders and the trunks, by their own voxels
            const Solid &so = aw.solids[i];
            if (so.hx <= 0.0f || so.hz <= 0.0f || so.modelKind == kStructureKind || !hasVol(so)) continue;
            float t = 0.0f;
            if (rayModelVoxels(so, pos_, aim, convergeM, VOXEL_M, &t) && t > 0.3f && t < convergeM) convergeM = t;
        }
        DebrisHit dh;   // the loose bodies: a felled trunk, its pieces, a chip
        if (world_.debrisRay(pos_, aim, convergeM, &dh) && dh.t > 0.3f && dh.t < convergeM) convergeM = dh.t;
        if (!world_.levelOn() && aw.terrain) {   // (the arcade is a level, not the terrain)
            float prev = 0.5f;
            for (float d = 0.75f; d < convergeM; d += 0.25f) {
                const Vec3 p = pos_ + aim * d;
                if (p.y > walkGroundM(aw, p.x, p.z)) { prev = d; continue; }
                float lo = prev, hi = d;   // (above at lo, in the ground at hi)
                for (int k = 0; k < 5; ++k) {
                    const float m = 0.5f * (lo + hi);
                    const Vec3 q = pos_ + aim * m;
                    (q.y > walkGroundM(aw, q.x, q.z) ? lo : hi) = m;
                }
                convergeM = hi;
                break;
            }
        }
    }
    Vec3 converge = pos_ + aim * convergeM;
    const bool hunt = tool == huntTool_;
    const float muzzle = hunt ? kMuzzleHunt : tool == pistolTool_ ? kMuzzlePistol : kMuzzleRifle;   // (real speeds -- bullets.h)
    {
        const float t = length(converge - from) / muzzle;
        converge.y += 0.5f * kBulletDrop * t * t;
    }
    Vec3 dir = converge - from;
    if (lengthSq(dir) < 1e-6f) dir = aim;
    // THE HUNTING RIFLE'S CRATER IS TWICE THE ASSAULT RIFLE'S (user
    // 2026-09-29: "double the size of the sphere of the chunk the hunting
    // rifle bullet takes out of the terrain").
    // ...THE HAND'S CHUNK NOW (user 2026-11-19: "MAKE the hunting rifle bullet chuck smaller. make it the same size as a
    // hand taking out a chunk"): kBulletChipVox, 2 -- the bare hand's kHandRadiusVox (app_capture.cpp)
    (void)hunt;
    const int round = bullets_.launch(from, dir, kBulletChipVox, muzzle);
    // ...AND IT FOLLOWS THAT ANIMAL -- see Bullets::steer and steerRounds
    if (round >= 0 && round < kBulletRounds) {
        RoundAim &ra = roundAim_[size_t(round)];
        ra.slot = aimSlot;
        for (int k = 0; k < 3; ++k) ra.local[k] = aimLocal[k];
        ra.kind = aimSlot >= 0 ? lifeKindAt(aimSlot).name : nullptr;
        static const bool kSayAim = std::getenv("V2_HUNT_TEST") != nullptr;
        if (kSayAim) {
            std::printf("v2: aim -- %s%s, converging at %.1f m\n", aimSlot >= 0 ? "on the " : "on nothing",
                        aimSlot >= 0 ? ra.kind : "", double(convergeM));
            std::fflush(stdout);
        }
    }
    // -- THE MUZZLE FLASH (user 2026-09-30: "also add muzzleflash to the
    //    guns") -- a cone of glowing embers out of the barrel for a few
    //    frames, lighting what is round it -- see Particles::muzzleFlash.
    particles_.muzzleFlash(from, normalize(dir), simMs_, hunt);
    // ...AND EVERY DEER IN EARSHOT HEARS IT -- a miss sends them running
    // (see Bunnies::hearShot). Not in the arcade, which has no life.
    if (!world_.levelOn()) {
        const int heard = bunnies_.hearShot(pos_, kShotHeardM);
        birds_.startle(pos_, kShotHeardM);   // ...and the perched birds flush (user 2026-09-30, point 4; 45 m until 11-19)
        static const bool kSay = std::getenv("V2_HUNT_TEST") != nullptr;
        if (heard > 0 && (opt_.swingLog || kSay)) {
            std::printf("v2: the shot sent %d animal(s) running\n", heard);
            std::fflush(stdout);
        }
    }
    held_.kick();
    playerBody_.act("pistol_shoot", true);   // ...and the body's own kick (F5 -- see PlayerBody::act)
    // THE BANG GOES WITH THE ROUND, on the frame it leaves the barrel and
    // not with the click -- everything above this line can still refuse the
    // shot (dry, reloading, inside the repeat interval), and a gun that
    // cracked on a trigger pull that fired nothing would be the one way
    // this could lie about what happened. See ToolSounds::gunFired.
    toolSfx_.gunFired();
    vb::duckAmbience(1.0f);   // (the beds step back for the bang)
    // ONE LINE PER ROUND UNDER --swing-log, exactly as the arrow's flight
    // reports under the same flag. A tracer at 120 m/s is gone in a frame
    // or two, so this is the only way to see that the muzzle is where it
    // should be without photographing it.
    if (opt_.swingLog) {
        std::printf("v2: round from (%.2f %.2f %.2f) eye (%.2f %.2f %.2f) %s  %d/%d left\n",
                    from.x, from.y, from.z, pos_.x, pos_.y, pos_.z,
                    gotTip ? "MUZZLE" : "NO MUZZLE -- fell back to the eye",
                    gunAmmoOf(tool), gunMagOf(tool));
        std::fflush(stdout);
    }
    // -- ...AND THE VIEW CLIMBS A LITTLE --------------------------------
    //
    // A gun that kicks the model and not the camera reads as a toy. This is
    // deliberately small -- kRifleClimbDeg is a third of a degree, so a
    // ten-round burst walks the aim up about three and a half -- and it is
    // NOT decayed back down on purpose: pulling the muzzle back onto the
    // target is the player's job, which is the whole of what recoil means
    // in a game. Clamped through the same limiter the mouse goes through so
    // sustained fire cannot flip the camera over backwards.
    pitch_ = clampf(pitch_ + kRifleClimbDeg, -89.0f, 89.0f);
    // -- ...AND THE ROUND THAT EMPTIED IT STARTS THE NEXT MAGAZINE ------
    //
    // (user 2026-09-18: "the number goes down until 0, where the gun then
    // reloads".)
    //
    // AT THE BOTTOM, AFTER THE SHOT HAS BEEN FIRED AND REPORTED. The last
    // round is a round like any other -- it leaves the barrel, chips what
    // it hits and climbs the view -- and only then is the gun empty.
    if (gunAmmoOf(tool) <= 0) reloadGun();
    return true;
}

void ForestApp::publishSparkLights() {
    tracer_.bulbGain.assign(tracer_.bulbs.size(), 1.0f);
    if (!particles_.ready() && bullets_.inFlight() <= 0 && !critters_.sharesSpark()) return;
    // (in a cave too: a spark's light is ADDED to the cave's bulb now -- TraceLights' sampleBulbSplit takes the best lamp
    //  and the best ember apart, user 2026-10-27; it used to take one of them, and printed a dark disc round every blow)

    // The nearest few, by distance from the eye -- a spark across the wood
    // lights nothing anybody is looking at, and the slots are scarce.
    // ROOM FOR THE EMBERS LYING ON THE GROUND TOO (user 2026-12-03: "when the flint and steel create more sparks, the
    // emmisveness dissapears from the ground and resets"): three slots, the nearest first, and every strike's new embers --
    // in the air at the hand, nearer than those already down -- took all three, so the ground went dark the moment the
    // next strike threw. Ten of the twelve now (kBulbSlots; the flint's own spark and a spare after them), so every ember
    // alive keeps its light until it goes out (kParticleEmbers is twelve, ~6-12 down at a time while striking)
    constexpr int kSparkSlots = 10;
    static_assert(kSparkSlots >= kSparkLightSlots, "more ember lights, never fewer");
    struct Near { float d2; Vec3 p; };
    Near best[kSparkSlots];
    // (...in the wood only -- where the list is all fire. Under a roof's lamps (bulbMtl set) the old three, so a room keeps
    //  its pendants)
    const int cap = tracer_.bulbMtl == 0xFFFFFFFFu ? kSparkSlots : kSparkLightSlots;
    int have = 0;
    const Vec3 eye = pos_;
    auto offer = [&](const Vec3 &p) {
        const float dx = p.x - eye.x, dy = p.y - eye.y, dz = p.z - eye.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        // Past this an ember contributes less than a thousandth of what it
        // does at arm's length, and the fog march rejects it anyway.
        if (d2 > 576.0f) return;
        int at = have;
        if (have < cap) ++have;
        else if (d2 >= best[cap - 1].d2) return;
        else at = cap - 1;
        while (at > 0 && best[at - 1].d2 > d2) { best[at] = best[at - 1]; --at; }
        best[at] = Near{d2, p};
    };
    // THE EMBERS. Smoke is skipped: it wears its own material and is a puff
    // of grey, not a light -- see the note over kSmokeEmit.
    Vec3 sp{0.0f, 0.0f, 0.0f};
    bool smoke = false;
    for (int i = 0; i < kParticleSlots; ++i)
        if (particles_.at(i, &sp, &smoke, simMs_) && !smoke) offer(sp);
    // ...AND THE ROUNDS IN FLIGHT, which are the same voxel travelling.
    for (int i = 0; i < kBulletRounds; ++i)
        if (bullets_.at(i, &sp)) offer(sp);
    // ...AND THE FIREFLIES, once they wear that voxel too (user 2026-09-17:
    // "have the lightning bug at night share the same lit voxel as the
    // spark voxel"). Sharing the material makes one DRAW the same; sharing
    // this list is what makes it LIGHT the same, which is the half a
    // material cannot carry.
    if (critters_.sharesSpark())
        for (int i = 0; i < critters_.fireflySlots(); ++i)
            if (critters_.fireflyAt(i, &sp)) offer(sp);
    if (have <= 0) return;

    // Room at the end of the array, taken from the lamps only now that
    // there is something to put there.
    const size_t keep =
        size_t(maxi(0, int(kBulbSlots) - have));
    if (tracer_.bulbs.size() > keep) tracer_.bulbs.resize(keep);
    tracer_.bulbGain.assign(tracer_.bulbs.size(), 1.0f);
    for (int i = 0; i < have; ++i) {
        tracer_.bulbs.push_back(best[i].p);
        tracer_.bulbGain.push_back(kSparkLightGain);
    }
    // IN THE WOOD THE ARRAY IS ALL EMBER, so it gets the ember's own
    // colour and its own switch. bulbMtl stays kNoBulb -- there is no glass
    // out here and the material test must not fire on a pine -- which is
    // exactly why sampleBulbSplit is gated on the LIST rather than on the
    // material now.
    if (tracer_.bulbMtl == 0xFFFFFFFFu) {
        tracer_.bulbRadiance = Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]);
        tracer_.bulbRadius = 0.05f;   // a 10 cm fleck, so half of one
        tracer_.bulbPos = tracer_.bulbs.front();
    }
}

bool ForestApp::shootFruit(const Vec3 &at, const Vec3 &dir) {
    if (appleTool_ < 0 && orangeTool_ < 0) return false;
    Vec3 fat{0.0f, 0.0f, 0.0f};
    const Vec3 from{at.x - dir.x * kFruitShotBackM, at.y - dir.y * kFruitShotBackM,
                    at.z - dir.z * kFruitShotBackM};
    const int kind = world_.takeFruitAlong(from, dir, kFruitShotBackM * 2.0f, &fat);
    if (kind < 0) return false;
    const int slot = (kind == 1) ? orangeTool_ : appleTool_;
    if (slot < 0) return false;
    const Tool &t = held_.tool(slot);
    if (t.models.empty()) return false;
    drops_.spill(slot, t.models[0], t.sx, t.sy, t.sz, fat, std::atan2(fat.x, fat.z));
    std::printf("v2: %s shot down at (%.1f, %.1f, %.1f)\n", t.name, fat.x, fat.y, fat.z);
    std::fflush(stdout);
    return true;
}

void ForestApp::refreshWorld(bool respawn) {
        const auto t0 = std::chrono::steady_clock::now();
        bunnies_.despawnAll();
        bunnies_.publish(world_, kBunnySlot0);
        bunnies_.publishSkunks(world_, kMarchSlot0);
        bees_.despawnAll();
        bees_.publish(world_, kBeeSlot0);
        critters_.despawnAll();
        critters_.publish(world_, kCritterSlot0);
        drops_.clearAll();
        world_.reloadWorld();
        // -- ...AND THE PLAYER IS PUT BACK TOO -----------------------
        //
        // (user 2026-09-17: "when pressing g is seems to just reset the
        //  player. I want the world reset and the player respawned.")
        //
        // IT WAS DOING THE OPPOSITE OF WHAT IT LOOKED LIKE. The world WAS
        // being rebuilt -- edits dropped, life re-scattered -- and the
        // player was left standing exactly where they were, which from
        // inside the game is indistinguishable from nothing having
        // happened to the world and something having happened to you.
        //
        // chooseSpawn IS THE SAME FUNCTION THE GAME OPENS WITH, so a
        // refresh lands you the way a fresh start does: a glade, open to
        // the sun, clear of the shore. It writes opt_.camX/camZ, which is
        // what placeOnGround then reads -- the identical two lines onLoad
        // runs, in the identical order.
        //
        // BEFORE primeBlocking, because priming builds the ring around a
        // position and that position has just changed. Priming the old
        // spot and then teleporting is how you arrive somewhere with no
        // ground under you.
        // WHERE THE REBUILD IS CENTRED. Respawning picks a new place and
        // primes around it; staying put primes around the place you are,
        // which is the same two lines with the choosing left out.
        if (respawn && !opt_.camGiven) chooseSpawn();
        if (respawn && opt_.randomSpawn) pickRandomSpawn();   // a new random spot each respawn
        else if (respawn && clip_.ok) pickFirstSpawn();       // ...or a new random spot round the start (user 2026-10-13)
        const float atX = respawn ? opt_.camX : pos_.x;
        const float atZ = respawn ? opt_.camZ : pos_.z;
        world_.primeBlocking(Vec3(atX, pos_.y, atZ));
        if (world_.terrain.groundless && clip_.ok) {
            // THE STREAMED GROUND: back on it, walking
            player_.fly = false;
            player_.placeOnGround(walkWorld(), atX, atZ);
        } else if (world_.terrain.groundless) {
            // NO GROUND: back in the air, flying -- see kSpawnAirM
            player_.fly = true;
            player_.pos = Vec3(atX, kSpawnAirM, atZ);
        } else {
            player_.placeOnGround(walkWorld(), atX, atZ);
            nudgeOutOfSolids();
        }
        pos_ = player_.eyePosition();
        if (physics_.available()) rebuildGroundPatch();
        // The denoiser's history describes a world that no longer exists,
        // which is exactly what Tracer::resetHistory is for -- see its
        // note, and note it lists a teleport as the other case.
        tracer_.resetHistory();
        tracer_.resetAccumulation();
        std::printf("v2: world reloaded in %.0f ms -- edits dropped, life re-scattered, "
                    "%s at (%.0f, %.0f)\n",
                    std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - t0)
                        .count(),
                    respawn ? "respawned" : "stayed put", double(pos_.x), double(pos_.z));
        std::fflush(stdout);
}

// -- THE GROUND'S OWN COLOUR, FOR ITS CHUNKS (user 2026-10-18: "still, when I hit the dirt with my fist, the chunks color
//    does not match the terrains color. fix this") ------------------------------------------------------------------
// A chunk was filled with the palette's mat::DIRT / GRASS_0 / MOSS / STONE_0, and the ground is not drawn in those: the
// shader (TraceGround.slang, groundHit) leans each voxel toward the aerial photograph's colour, deals the granite's grus
// by a 9 m patch, a 1.5 m mottle and a hash a voxel, darkens a meadow's floor to thatch... so a fistful of dirt came out a
// different brown from the spot it left. groundAlbedo is that same arithmetic on the CPU, voxel for voxel (its hashes
// are the shader's, so the chunk carries the very grains it had in the ground); the column's TOP voxel wears the
// surface, every voxel under it the subsoil (what a dig shows of it). The chunk's voxels then take the nearest of
// kEarthShades shades -- a swatch model clustered at load from the formula itself (buildEarthSwatch) -- on that model's
// own table. Sand and snow keep their palette materials (the voxel memory tells them apart by id).
namespace {
struct EarthLook {
    bool ok = false;
    int model = -1;
    std::vector<Vec3> lin;      // the swatch's linear albedos, entry by entry
    std::vector<uint8_t> ids;   // ...and their material ids on its table
    uint32_t matBase = 0;
    bool granite = false;
    bool havePhoto = false;
    Vec3 photo[8];              // gPhoto, linear
    Vec3 base[7];               // each family's ramp, averaged (the shader's groundShade deals within it)
    int roadFirst = 1 << 30;    // the first of the ROAD's shades (asphalt, the lines) -- only earthRoadNearest reads them
};
EarthLook gEarth;
constexpr int kEarthShades = 250;
enum EarthFam { kEfRock, kEfSand, kEfSoil, kEfGrass, kEfMoss, kEfLitter, kEfTilled, kEfSubsoil };

float earthHash(int x, int y, int z, float a, float b, float c, float m = 43758.5453f) {
    const float s = std::sin(float(x) * a + float(y) * b + float(z) * c) * m;
    return s - std::floor(s);
}
// the shader's value noise over a grid of `cellM` metres, its hashes on (ha, hb) * m
float earthValue(float x, float z, float cellM, float ha, float hb, float m) {
    const float qx = x / cellM, qz = z / cellM, ix = std::floor(qx), iz = std::floor(qz);
    const float fx = qx - ix, fz = qz - iz, sx = fx * fx * (3.0f - 2.0f * fx), sz = fz * fz * (3.0f - 2.0f * fz);
    auto h = [&](float a, float b) {
        const float s = std::sin(a * ha + b * hb) * m;
        return s - std::floor(s);
    };
    const float h00 = h(ix, iz), h10 = h(ix + 1.0f, iz), h01 = h(ix, iz + 1.0f), h11 = h(ix + 1.0f, iz + 1.0f);
    return (h00 + (h10 - h00) * sx) + ((h01 + (h11 - h01) * sx) - (h00 + (h10 - h00) * sx)) * sz;
}
Vec3 earthLerp(const Vec3 &a, const Vec3 &b, float t) { return a + (b - a) * t; }

// THE SHADER'S COLOUR OF ONE GROUND VOXEL: family, photograph entry q (-1 none), the voxel (x, y, z) in LOCAL 10 cm
// voxels (the shader's floor(pv / cell)), and its middle in LOCAL metres for the patch noises
Vec3 groundAlbedo(int fam, int q, int vx, int vy, int vz, float px, float pz) {
    if (fam == kEfSubsoil) {
        const float vj = earthHash(vx, vy, vz, 47.53f, 13.37f, 91.11f), vk = std::fmod(vj * 13.17f + 0.37f, 1.0f);
        if (vk > 0.95f) return Vec3(0.11f, 0.10f, 0.09f);
        return earthLerp(Vec3(0.048f, 0.032f, 0.021f), Vec3(0.066f, 0.044f, 0.028f), vj) * (0.85f + 0.3f * vk);
    }
    if (fam == kEfTilled) {
        const float vj = earthHash(vx, vy, vz, 61.13f, 17.91f, 29.37f);
        return Vec3(0.30f, 0.17f, 0.07f) * (0.82f + 0.3f * vj) * ((vz & 1) != 0 ? 0.78f : 1.0f);
    }
    Vec3 L = gEarth.base[fam];
    if (gEarth.havePhoto && q >= 0 && q < 8) {
        const float jit = 0.88f + 0.24f * earthHash(vx, vy, vz, 12.9898f, 78.233f, 37.719f);
        const float k = fam == kEfSand ? 0.0f : fam == kEfRock ? 0.45f : (fam == kEfLitter || fam == kEfMoss) ? 0.15f : 0.6f;
        L = earthLerp(L, gEarth.photo[q] * (0.5f * jit), k);
        if (fam == kEfLitter) L = L * (1.0f + (jit * jit - 1.0f) * 0.7f);
    }
    if (fam == kEfGrass) {   // the floor between the blades: thatch and earth
        const float vj = earthHash(vx, vy, vz, 17.231f, 63.977f, 5.413f);
        L = earthLerp(L, Vec3(0.12f, 0.10f, 0.055f) * (0.8f + 0.4f * vj), 0.5f);
    } else if (fam == kEfMoss) {
        const float vj = earthHash(vx, vy, vz, 53.17f, 19.73f, 71.29f);
        const Vec3 moss = earthLerp(Vec3(0.035f, 0.075f, 0.022f), Vec3(0.07f, 0.12f, 0.035f), vj);
        const float f7 = vj * 7.0f - std::floor(vj * 7.0f);
        L = earthLerp(L, moss * (0.85f + 0.3f * f7), 0.75f);
    } else if (fam == kEfSoil) {
        const float pn = earthValue(px, pz, 9.0f, 269.5f, 183.3f, 43758.5453f);
        const float vj = earthHash(vx, vy, vz, 39.346f, 11.135f, 83.155f);
        Vec3 dirt = gEarth.granite
                        ? earthLerp(Vec3(0.20f, 0.185f, 0.16f), Vec3(0.24f, 0.205f, 0.165f), pn) * (0.85f + 0.3f * vj)
                        : earthLerp(Vec3(0.105f, 0.085f, 0.066f), Vec3(0.15f, 0.085f, 0.055f), pn) * (0.8f + 0.4f * vj);
        dirt = dirt * (0.82f + 0.32f * earthValue(px, pz, 1.5f, 127.1f, 311.7f, 24634.6345f));
        const float fl = earthHash(vx, vy, vz, 71.13f, 23.71f, 9.97f, 37851.237f);
        if (fl < 0.07f) dirt = Vec3(0.045f, 0.032f, 0.022f) * (0.8f + 2.0f * fl);
        else if (fl > 0.955f) dirt = gEarth.granite ? Vec3(0.36f, 0.35f, 0.33f) : Vec3(0.22f, 0.19f, 0.15f);
        L = earthLerp(L, dirt, 0.8f);
    }
    return L;
}

uint8_t earthNearest(const Vec3 &c) {
    // compared as the eye does, near enough: in sRGB-ish space (the square root of linear)
    const Vec3 s(std::sqrt(std::max(c.x, 0.0f)), std::sqrt(std::max(c.y, 0.0f)), std::sqrt(std::max(c.z, 0.0f)));
    int best = 0;
    float bd = 1e30f;
    for (size_t i = 0; i < gEarth.lin.size() && int(i) < gEarth.roadFirst; ++i) {   // (never a road's shade: earthRoadNearest)
        const Vec3 &l = gEarth.lin[i];
        const float dx = std::sqrt(l.x) - s.x, dy = std::sqrt(l.y) - s.y, dz = std::sqrt(l.z) - s.z;
        const float d = dx * dx + dy * dy + dz * dz;
        if (d < bd) bd = d, best = int(i);
    }
    return gEarth.ids[size_t(best)];
}
// ...AND A ROAD'S (user 2026-11-22: "when shooting the terrain.... the chunk is changing color.... it should keep the color
// of whatever its shooting" -- a round into the asphalt threw a pale chunk: the road is the shader's paint (TraceGround
// roadPaint) over plain soil and rock, so the chip wore the soil): the nearest of the swatch's road shades only
uint8_t earthRoadNearest(const Vec3 &c) {
    const Vec3 s(std::sqrt(std::max(c.x, 0.0f)), std::sqrt(std::max(c.y, 0.0f)), std::sqrt(std::max(c.z, 0.0f)));
    int best = -1;
    float bd = 1e30f;
    for (size_t i = size_t(std::max(0, gEarth.roadFirst)); i < gEarth.lin.size(); ++i) {
        const Vec3 &l = gEarth.lin[i];
        const float dx = std::sqrt(l.x) - s.x, dy = std::sqrt(l.y) - s.y, dz = std::sqrt(l.z) - s.z;
        const float d = dx * dx + dy * dy + dz * dz;
        if (d < bd) bd = d, best = int(i);
    }
    return best < 0 ? earthNearest(c) : gEarth.ids[size_t(best)];
}
}  // namespace

// THE SWATCH, once the ground's photograph and the palette's ramps are known (app_load, before its last table top-up):
// the formula sampled over every family, photograph entry and a spread of voxels, clustered to kEarthShades (k-means in
// the square-root space earthNearest compares in), and registered as one kept model on its own table
void buildEarthSwatch(World &w, const ClipGround &clip, bool granite) {
    gEarth = EarthLook{};
    gEarth.granite = granite;
    gEarth.havePhoto = clip.rampCount >= 8 && !std::getenv("V2_NO_PHOTO");
    auto lin = [](uint8_t c) {
        const float s = float(c) / 255.0f;
        return s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f);
    };
    for (int q = 0; q < 8 && gEarth.havePhoto; ++q)
        gEarth.photo[q] = Vec3(lin(clip.ramp[q * 3]), lin(clip.ramp[q * 3 + 1]), lin(clip.ramp[q * 3 + 2]));
    const auto &tab = w.palette.table();
    auto ramp = [&](uint32_t b, uint32_t n) {
        Vec3 s(0.0f, 0.0f, 0.0f);
        for (uint32_t i = 0; i < n; ++i)
            if (b + i < tab.size()) s = s + tab[b + i].albedo;
        return s * (1.0f / float(n));
    };
    gEarth.base[kEfRock] = ramp(kStone0, kStoneCount);
    gEarth.base[kEfSand] = ramp(kSand0, kSandCount);
    gEarth.base[kEfSoil] = ramp(kSoil0, kSoilCount);
    gEarth.base[kEfGrass] = ramp(kGrass0, kGrassCount);
    gEarth.base[kEfMoss] = gEarth.base[kEfGrass];
    gEarth.base[kEfLitter] = ramp(kLitter0, kLitterCount);
    // THE SAMPLES: every family on every photograph entry, at voxels spread over a few hundred metres
    std::vector<Vec3> pts;
    uint32_t rng = 0x9E3779B9u;
    auto rnd = [&]() { rng ^= rng << 13, rng ^= rng >> 17, rng ^= rng << 5; return rng; };
    for (int fam = kEfRock; fam <= kEfSubsoil; ++fam) {
        if (fam == kEfSand) continue;
        const int qn = (fam == kEfTilled || fam == kEfSubsoil || !gEarth.havePhoto) ? 1 : 8;
        for (int q = 0; q < qn; ++q)
            for (int s = 0; s < 160; ++s) {
                const int vx = int(rnd() % 6000u) - 3000, vy = int(rnd() % 400u), vz = int(rnd() % 6000u) - 3000;
                const Vec3 c = groundAlbedo(fam, qn == 1 ? -1 : q, vx, vy, vz, (float(vx) + 0.5f) * VOXEL_M,
                                            (float(vz) + 0.5f) * VOXEL_M);
                pts.emplace_back(std::sqrt(std::max(c.x, 0.0f)), std::sqrt(std::max(c.y, 0.0f)), std::sqrt(std::max(c.z, 0.0f)));
            }
    }
    // k-means, seeded on an even spread of the samples
    const int k = std::min(kEarthShades, int(pts.size()));
    std::vector<Vec3> cen(static_cast<size_t>(k), Vec3(0.0f, 0.0f, 0.0f));
    for (int i = 0; i < k; ++i) cen[size_t(i)] = pts[size_t(i) * pts.size() / size_t(k)];
    std::vector<int> owner(pts.size(), 0);
    for (int it = 0; it < 12; ++it) {
        for (size_t p = 0; p < pts.size(); ++p) {
            float bd = 1e30f;
            for (int c = 0; c < k; ++c) {
                const Vec3 d = pts[p] - cen[size_t(c)];
                const float dd = dot(d, d);
                if (dd < bd) bd = dd, owner[p] = c;
            }
        }
        std::vector<Vec3> sum(size_t(k), Vec3(0.0f, 0.0f, 0.0f));
        std::vector<int> cnt(size_t(k), 0);
        for (size_t p = 0; p < pts.size(); ++p) sum[size_t(owner[p])] = sum[size_t(owner[p])] + pts[p], ++cnt[size_t(owner[p])];
        for (int c = 0; c < k; ++c)
            if (cnt[size_t(c)] > 0) cen[size_t(c)] = sum[size_t(c)] * (1.0f / float(cnt[size_t(c)]));
    }
    // ...AND THE ROAD'S SHADES AFTER THEM (see earthRoadNearest): the shader's asphalt (0.060, 0.060, 0.064) at three of its
    // worn levels, the yellow middle line, the white edge -- the swatch's last five entries (250 + 5 = 255, the table's room)
    static const Vec3 kRoadShades[5] = {Vec3(0.050f, 0.050f, 0.053f), Vec3(0.060f, 0.060f, 0.064f), Vec3(0.071f, 0.071f, 0.076f),
                                        Vec3(0.60f, 0.41f, 0.034f), Vec3(0.60f, 0.60f, 0.58f)};
    const int kRoad = std::min(5, 255 - k);
    for (int i = 0; i < kRoad; ++i) cen.push_back(Vec3(std::sqrt(kRoadShades[i].x), std::sqrt(kRoadShades[i].y), std::sqrt(kRoadShades[i].z)));
    const int kAll = k + kRoad;
    // THE MODEL: a row of k voxels, one shade each (the palette is sRGB bytes)
    VoxModel sw;
    sw.sx = kAll, sw.sy = 1, sw.sz = 1;
    sw.m.resize(size_t(kAll));
    auto srgb = [](float l) {
        l = std::clamp(l, 0.0f, 1.0f);
        const float s = l <= 0.0031308f ? l * 12.92f : 1.055f * std::pow(l, 1.0f / 2.4f) - 0.055f;
        return uint8_t(std::lround(s * 255.0f));
    };
    for (int i = 0; i < kAll; ++i) {
        const Vec3 l(cen[size_t(i)].x * cen[size_t(i)].x, cen[size_t(i)].y * cen[size_t(i)].y, cen[size_t(i)].z * cen[size_t(i)].z);
        sw.m[size_t(i)] = uint8_t(i + 1);
        sw.pal[size_t(i)] = {srgb(l.x), srgb(l.y), srgb(l.z), 255};
    }
    int sx = 0, sy = 0, sz = 0;
    gEarth.model = w.addFlyerModel(sw, "earth shades", &sx, &sy, &sz, /*keepVoxels=*/true, 0);
    if (gEarth.model < 0) return;
    // (the table is given by the load's top-up just after this; the ids are read then -- earthReady)
    gEarth.lin.resize(size_t(kAll));
    gEarth.roadFirst = k;
    for (int i = 0; i < kAll; ++i) {   // what the palette byte will decode to, so the match is against what is drawn
        const auto &p = sw.pal[size_t(i)];
        gEarth.lin[size_t(i)] = Vec3(lin(p[0]), lin(p[1]), lin(p[2]));
    }
    std::printf("  earth    %d shades of the ground clustered from %zu samples (granite %d, photo %d)\n", k, pts.size(),
                int(granite), int(gEarth.havePhoto));
}
// ...AFTER the model tables are given: its ids, on its table (false: the chunks keep the palette's materials)
bool earthReady(World &w) {
    if (gEarth.model < 0) return false;
    uint32_t base = 0;
    if (!w.modelVoxelIds(gEarth.model, &gEarth.ids, &base) || gEarth.ids.size() != gEarth.lin.size()) return false;
    gEarth.matBase = base;
    w.earthMatBase = base;
    gEarth.ok = true;
    return true;
}

// THE STREAMED GROUND'S CHIP (user 2026-10-12: "bring back the bullet impact when hitting objects. import from
// v1.6. same thing for arrows"): the clipmap's dig takes the voxels out of the ground and throws nothing
// (World::dig: "no spoil body yet"), so a round or a shaft into the ground left a hole and no impact. This is
// v1.6's spoil, read off the clipmap BEFORE the dig takes it: the (2r+1)^3 cube round the struck voxel,
// x + z*n + y*n*n, each solid voxel of the sphere as its ground's material (the level-0 texel's family, the
// peaks' snow), centred on that voxel. Returns the centre voxel's material (0: nothing solid there).
// (not static: the swing reads it too -- app_capture.cpp, user 2026-10-13: "the players hand is still not taking out
//  chunks of stone/rock")
// `matBase` (optional): the table the vol's ids are on -- the earth swatch's when the chunk wears the ground's own
// colours (see groundAlbedo), 0 for the palette's materials. The RETURN is always the semantic material (stone, soil...).
uint8_t clipSpoil(const ClipGround &clip, const Vec3 &p, int r, std::vector<uint8_t> *vol, int *n, Vec3 *at,
                  uint32_t *matBase = nullptr) {
    if (matBase) *matBase = 0u;
    if (!clip.ok || r < 0) return 0;
    const float cell = ClipGround::kCell0;
    const int ci = int(std::floor(p.x / cell)), cj = int(std::floor(p.z / cell));
    const int cy = int(std::floor((p.y - clip.datumY) / cell));
    const int64_t oi = std::llround(clip.originX / cell), oj = std::llround(clip.originZ / cell);
    const int side = 2 * r + 1;
    vol->assign(size_t(side) * size_t(side) * size_t(side), mat::AIR);
    *n = side;
    *at = Vec3{(float(ci) + 0.5f) * cell, clip.datumY + (float(cy) + 0.5f) * cell, (float(cj) + 0.5f) * cell};
    auto matOf = [&](int i, int j) -> uint8_t {
        uint32_t v = 0;
        if (!clip.texel0(oi + i, oj + j, &v)) return mat::DIRT;
        if (ClipGround::texelSnow(v)) return mat::SNOW_0;
        switch ((v >> 19) & 7u) {
        case ClipGround::Grass: return mat::GRASS_0;
        case ClipGround::Rock: return mat::STONE_0;
        case ClipGround::Sand: return mat::SAND_0;
        case ClipGround::Moss: return mat::MOSS;
        case ClipGround::Soil: {
            // BARE GRANITE WEARING SOIL'S FAMILY IS STONE (user 2026-10-18: "not all stone that is in the terrain can be
            // mined"): only a slope past 40 deg or a boulder is the Rock family, so the bare granite pavement of the
            // basins -- level enough to be "soil" -- is soil drawn 60% in the photograph's colour (TraceGround), and
            // where that colour is a light GREY the eye sees stone. Taken as stone there: a grey a pick breaks.
            const uint32_t q = v >> 29;
            if (int(q) < clip.rampCount && int(q) < 8) {
                const int r0 = clip.ramp[q * 3], g0 = clip.ramp[q * 3 + 1], b0 = clip.ramp[q * 3 + 2];
                const int mx = std::max(r0, std::max(g0, b0)), mn = std::min(r0, std::min(g0, b0));
                if ((r0 + g0 + b0) / 3 >= 100 && mx - mn <= 20) return mat::STONE_0;
            }
            return mat::DIRT;
        }
        default: return mat::DIRT;   // the needle duff (litter barely wears the photograph)
        }
    };
    uint8_t centre = 0;
    int recoloured = 0, kept = 0;
    std::vector<std::pair<size_t, uint8_t>> semantic;   // each voxel's palette material, should the chunk go back to it
    for (int dz = -r; dz <= r; ++dz)
        for (int dx = -r; dx <= r; ++dx) {
            const int top = clip.topVox(ci + dx, cj + dz);   // the column's highest solid voxel
            // ...ONLY WHAT THE DIG TAKES (user 2026-10-18: "the chunks mined in the stone are still falling through" /
            // "does the chunking mechanics of the stone in the terrain match the chunking mechanics everywhere else?"):
            // ClipGround::dig lowers a column only when its top is IN the sphere -- a column cannot hold a hole, so one
            // standing taller than the bite (the wall behind a blow at a steep face) is left whole -- and no lake. The
            // chunk took every voxel of the sphere under each top, those tall columns too: it carried stone still
            // standing in the face, was born inside it, shoved out and fell through. Now the dig's own rule, so the chunk
            // is exactly the voxels that left the ground -- as a model's chip is exactly what its carve took.
            // (r 0 is the swing's material probe, not a chunk: no rule.)
            if (r > 0) {
                const double cyd = double(p.y - clip.datumY) / double(cell);   // dig's sphere middle, unfloored
                const double h = std::sqrt(double(r * r - (dx * dx + dz * dz)));
                if (dx * dx + dz * dz > r * r || double(top + 1) > cyd + h + 1.0) continue;   // dig: top > cy + h + 1
                if (clip.lakeTopVox(ci + dx, cj + dz) != ClipGround::kNoLake) continue;      // dig: a lake is not dug
            }
            const uint8_t m = matOf(ci + dx, cj + dz);
            // ...AND ITS COLOUR, AS THE SHADER DRAWS IT (groundAlbedo): the column's family and photograph entry, its
            // top voxel the surface (unless it was dug: then all of it is the subsoil a dig shows), under it the subsoil
            // (only for a caller that takes the table: without it the ids would be read on the wood's)
            uint32_t tv = 0;
            const bool haveTv = matBase && r > 0 && gEarth.ok && clip.texel0(oi + ci + dx, oj + cj + dz, &tv);
            int fam = -1;
            if (haveTv && !ClipGround::texelSnow(tv)) {
                if ((tv >> 25) & 1u) fam = kEfTilled;
                else switch ((tv >> 19) & 7u) {
                    case ClipGround::Grass: fam = kEfGrass; break;
                    case ClipGround::Rock: fam = kEfRock; break;
                    case ClipGround::Moss: fam = kEfMoss; break;
                    case ClipGround::Soil: fam = kEfSoil; break;
                    case ClipGround::Litter: fam = kEfLitter; break;
                    default: fam = -1; break;   // sand, water: the palette's
                }
            }
            const bool dugCol = haveTv && ClipGround::texelDug(tv);
            // ON A ROAD THE CHUNK IS ASPHALT (earthRoadNearest's note): the whole column -- the shader paints its sides too
            const bool roadCol = matBase && r > 0 && gEarth.ok && gEarth.roadFirst < int(gEarth.lin.size()) &&
                                 clip.onRoad(clip.originX + (double(ci + dx) + 0.5) * cell, clip.originZ + (double(cj + dz) + 0.5) * cell);
            for (int dy = -r; dy <= r; ++dy) {
                if (dx * dx + dy * dy + dz * dz > r * r || cy + dy > top) continue;
                uint8_t put = m;
                if (roadCol) {
                    const float vj = earthHash(ci + dx, cy + dy, cj + dz, 17.31f, 61.97f, 29.53f);
                    put = earthRoadNearest(Vec3(0.060f, 0.060f, 0.064f) * (0.97f * (0.92f + 0.16f * vj)));
                    ++recoloured;
                } else if (fam >= 0) {
                    // (rock stays rock all the way down; turned earth's top is its own, the rest subsoil)
                    const bool surface = cy + dy == top && !dugCol;
                    const int f = fam == kEfRock ? kEfRock : surface ? fam : kEfSubsoil;
                    const float wy = clip.datumY + (float(cy + dy) + 0.5f) * cell;   // the voxel's middle, LOCAL metres
                    const int vx = ci + dx, vz = cj + dz, vy = int(std::floor(wy / cell));
                    put = earthNearest(groundAlbedo(f, int(tv >> 29), vx, vy, vz, (float(vx) + 0.5f) * cell, (float(vz) + 0.5f) * cell));
                    ++recoloured;
                } else if (m != mat::AIR) {
                    ++kept;   // sand, snow: the palette's -- and then the whole chunk keeps the palette (below)
                }
                (*vol)[size_t(dx + r) + size_t(dz + r) * size_t(side) + size_t(dy + r) * size_t(side) * size_t(side)] = put;
                semantic.push_back({size_t(dx + r) + size_t(dz + r) * size_t(side) + size_t(dy + r) * size_t(side) * size_t(side), m});
                if (dx == 0 && dy == 0 && dz == 0) centre = m;
            }
        }
    // ONE TABLE A CHUNK: a sand or snow voxel in it (the voxel memory knows those by id) puts the whole chunk back on
    // the palette's materials
    if (recoloured > 0 && kept > 0)
        for (const auto &s : semantic) (*vol)[s.first] = s.second;
    else if (recoloured > 0 && matBase)
        *matBase = gEarth.matBase;
    return centre;
}

// A ROUND'S IMPACT SOUND (user 2026-11-22: "when I shoot the hunting rifle into something play the correct sound effect"):
// the gain the bullets' drain (app_frame.cpp) sets round each round's arrowChip -- 0 for an arrow's, which lands with its
// own thud (arrowLanded). Whatever the round met sounds as the fist's blow on it: blowAt with the hand's own take
float gBulletChipGain = 0.0f;
// ...THE TAKE IT SOUNDS AS: the fist's own rule (app_capture.cpp's handAs) -- a trunk wood, a boulder stone (a soft one or a
// bush wood), a loose body as what it is, the ground stone or soil by its material (bedrock and ore stone)
static Takes roundTakes(const Swing &s) {
    if (!s.hit) return Takes::Nothing;
    switch (s.kind) {
        case Swing::Trunk: return Takes::Wood;
        case Swing::Rock: return (s.soft || s.anyTool) ? Takes::Wood : Takes::Stone;
        case Swing::Loose: return s.takesAs != Takes::Nothing ? s.takesAs : Takes::Stone;
        case Swing::Ground:
            if (s.material == mat::BEDROCK || s.ore) return Takes::Stone;
            return isStoneMat(s.material) ? Takes::Stone : Takes::Soil;
        default: return Takes::Nothing;
    }
}

void ForestApp::arrowChip(const Vec3 &at, const Vec3 &dir, int chipVox) {
    const float sg = gBulletChipGain;
    // THE FRUIT IN FRONT OF THE WOOD COMES FIRST. A round that knocked an
    // apple loose has spent itself on the apple; chipping the branch behind
    // it as well would pay out twice for one shot.
    if (shootFruit(at, dir)) {
        if (sg > 0.0f) toolSfx_.leafAt(sg);
        return;
    }
    // -- ...AND SO DO THE FOLIAGE AND THE FLOWERS -----------------------
    // (user 2026-11-23: "my bullets are not effecting these plants" -> "all foilage and flowers should be hittable"): the
    // round passed through them -- no solid to it -- and chipped the ground behind. The understory and the flowers along
    // its path are asked (TreeStream::cutPlant): the player's own round its whole way from the eye (the impact on the
    // line from it), anything else's the last 3 m; the nearest one is knocked out and the round is spent on it
    if (clip_.ok) {
        const Vec3 toAt = at - pos_;
        const float along = toAt.x * dir.x + toAt.y * dir.y + toAt.z * dir.z;
        const Vec3 perp = toAt - dir * along;
        const float back = (along > 0.0f && length(perp) < 2.0f) ? std::min(along, 120.0f) : 3.0f;
        Vec3 pat{0.0f, 0.0f, 0.0f};
        float pd = 0.0f;
        // ...BITTEN, NOT KNOCKED OUT (user 2026-11-24: "nothing should instantly dissapear"): a plant that bites
        // (plantAlong) takes the round as the chip at it -- this function again, from just short of it, where the
        // re-probe's ray meets it (gPlantChip: once)
        static bool gPlantChip = false;
        Solid pso;
        if (!gPlantChip && trees_.plantAlong(at - dir * back, dir, back + 0.3f, &pso, &pd)) {
            gPlantChip = true;
            arrowChip(at - dir * back + dir * (pd + 0.05f), dir, chipVox);
            gPlantChip = false;
            return;
        }
        if (trees_.cutPlant(world_, at - dir * back, dir, back + 0.3f, &pat, &pd)) {
            if (sg > 0.0f) toolSfx_.leafAt(sg);
            if (opt_.swingLog) std::printf("v2: a round knocked out a plant at (%.1f %.1f %.1f)%c", pat.x, pat.y, pat.z, 10);
            return;
        }
    }
    // -- ...AND SO DOES A LAMP ------------------------------------------
    //
    // (user 2026-09-17: "when the player shoots the lightbulb, it goes out.
    //  this is what should happen.")
    //
    // THE MACHINERY WAS ALREADY HERE AND NOTHING CALLED IT. World::
    // removeLevelBulbNear takes a pendant out of the light list and
    // re-meshes the map without it, which is exactly "it goes out" -- and
    // its only caller was the left button with the LAMP in hand, a placing
    // tool. A round did nothing at all.
    //
    // SAME REASON AS THE FRUIT for being before the carve: the glass is in
    // front of the ceiling it hangs from, and a shot that broke a bulb
    // should not also chip the slab behind it.
    //
    // kBulbPickM IS THE PICK'S OWN RADIUS, reused deliberately. A bulb you
    // can shoot out and a bulb you can pick up should be the same bulb --
    // two radii would be two answers to one question about the same object.
    if (world_.levelOn() &&
        world_.takeLevelBulbNear(&physics_, at, kBulbPickM, simMs_, /*shatter=*/true)) {
        std::printf("v2: bulb shot out -- %zu left\n", world_.levelBulbs().size());
        std::fflush(stdout);
        return;
    }
    // -- THE LEVEL IS CARVED THROUGH ITS OWN DOOR -----------------------
    //
    // (user 2026-09-17, three times: "the bullets are not making impact on
    // the terrain".)
    //
    // AND THIS IS WHERE IT WAS FAILING. Everything below classifies the hit
    // with swingRay and then hands it to carveDebris, carveModel or dig --
    // and the level is none of those three. It is not a chunk, so `dig` has
    // no terrain to cut; it is not a decor instance, so `carveModel` sees
    // `decorSlot < 0` and returns false on its first line. A round landed,
    // the impact was reported, this function ran, and nothing happened --
    // silently, three times.
    //
    // World::carveLevel is the fourth case and the level's own: it cuts
    // both grids, re-meshes only the blocks that changed, and fixes the
    // column tops so a hole in a floor is a hole you can fall through.
    if (world_.levelOn()) {
        // ONE CALL, AND THAT IS THE POINT. The carve and the body used to
        // be two statements here and the second one was deleted by a
        // concurrent edit on 2026-09-17, which put the map straight back to
        // holes that nothing comes out of. See the RULE block over
        // kMinBodyVoxels in gpu/world.h: they are fused now, so there is no
        // spawn line left to lose.
        int nOut = 0;
        Vec3 spoilAt{0.0f, 0.0f, 0.0f};
        lastChipSlot_ = world_.carveLevelToBody(physics_, at, chipVox, simMs_, kArrowAbsorbM,
                                                &nOut, &spoilAt);
        lastChipAt_ = spoilAt;
        lastChipN_ = nOut;
        if (sg > 0.0f) toolSfx_.rockAt(sg);   // (a level is its walls' stone and concrete)
        return;
    }
    // -- WHAT IT WAS, ASKED THE WAY A SWING ASKS ------------------------
    //
    // Backing off along the shaft and re-probing, rather than inventing a
    // second classifier. swingRay is what decides rock-or-trunk-or-ground
    // for every blow in the game, and a chip that classified its own
    // material would be a second opinion to keep in step with the first --
    // which is the shape of every material bug in this file.
    //
    // 0.4 m BACK because that is comfortably more than the 24 cm substep
    // the impact point was found on, so the ray starts outside the surface
    // whatever angle the shaft came in at; and swingRay's reach is metres,
    // so a target 40 cm ahead is never out of range.
    // -- NOTHING IS CHIPPED OUT FROM UNDER WATER ------------------------
    //
    // (user 2026-09-18: "shooting an arrow at the water caused a black
    // square to appear in the water.")
    //
    // WATER IS NOT SOLID TO A SHAFT. insideWorld tests walkTopVox, which is
    // the walkable top and deliberately ignores water, so an arrow loosed
    // at a lake flies straight through the surface and reports its impact
    // on the BED. Everything below then treats that exactly like a hit on
    // dry ground: swingRay classifies it, `dig` cuts a chip-sized hole, and
    // the edit layer's AIR wins over the water the mesher would otherwise
    // fill the column with. The result is a cubic void inside the lake,
    // which is the black square -- not a shading bug at all, a hole.
    //
    // THE GUARD IS ON THE IMPACT POINT, NOT ON THE CLASSIFIER, because by
    // the time swingRay has answered "ground" the fact that there were five
    // metres of water over it has already been thrown away.
    //
    // IT STILL LANDS AND IT STILL SPARKS -- the caller has already done
    // both. What it does not do is excavate. A splash belongs here
    // eventually; a hole never did.
    if (wetColumnAt(at.x, at.z) && at.y < waterTopAt(at.x, at.z)) return;
    const Vec3 from = at - dir * 0.4f;
    // A HOUSE FIRST (user 2026-11-17: "make the buildings able to be hit with tools, just like the environment"): the
    // map's buildings are voxels of their own (world/app_bridge.cpp) -- a round, a car's bumper or a tool that meets
    // one within the probe's reach takes its bite out of the house
    {
        Vec3 hp;
        float hd = 0.0f;
        if (houseRay(from, dir, 1.2f, &hp, &hd)) {
            const int n = houseChip(hp, dir, chipVox);
            if (sg > 0.0f) toolSfx_.woodAt(sg);   // (the map's houses: their walls' wood)
            if (n > 0) {
                lastChipSlot_ = -1;
                lastChipAt_ = hp;
                lastChipN_ = n;
                return;
            }
        }
    }
    // ...AND A [B] HOUSE (user 2026-11-19: "bullet from the rifle dont seem to take chunks out of the cabin"): the probe
    // above is the map's buildings only -- a placed cabin or tower is its own voxels (houseSwing), bitten as the hand's
    // bite is (houseCarve), the chip on the model's table
    {
        Swing hs;
        houseSwingFrom(&hs, from, dir, 1.2f);
        if (hs.hit && houseHit_.on) {
            if (sg > 0.0f) {   // (a [B] house: as the fist's blow on it)
                const Takes ht = roundTakes(hs);
                toolSfx_.blowAt(ht != Takes::Nothing ? ht : held_.takes(), hs, sg);
            }
            const uint32_t base = world_.flyerMatBase(houseKinds_[size_t(houses_[size_t(houseHit_.house)].kind)].model);
            std::vector<uint8_t> hvol;
            int hn = 0;
            Vec3 hat{0.0f, 0.0f, 0.0f};
            float hyaw = 0.0f;
            const bool hdug = houseCarve(chipVox, &hvol, &hn, &hat, &hyaw);
            if (hdug && hn > 0) {
                const Vec3 kNoVelH{0.0f, 0.0f, 0.0f};
                lastChipSlot_ = world_.spawnDebris(physics_, hvol, hn, hat, kNoVelH, kNoVelH, simMs_, hyaw, nullptr,
                                                   uint8_t(kDebrisWood), kArrowAbsorbM, base);
                lastChipAt_ = hat;
                lastChipN_ = hn;
                // (what the bite cut loose falls as a body, the swing's way)
                const std::vector<uint8_t> *gv = nullptr;
                int gn = 0;
                Vec3 gat{0.0f, 0.0f, 0.0f};
                float gyaw = 0.0f;
                if (world_.takeHangers(&gv, &gn, &gat, &gyaw))
                    world_.spawnHangerBody(physics_, *gv, gn, gat, gyaw, uint8_t(kDebrisWood), false, simMs_, base);
            }
            if (opt_.swingLog) std::printf("v2: chip  [B] house %d voxel (%d %d %d) dug %d%c", houseHit_.house, houseHit_.x, houseHit_.y,
                                           houseHit_.z, int(hdug), 10);
            houseHit_ = HouseHit{};
            return;
        }
        houseHit_ = HouseHit{};
    }
    Swing sw = swingRay(wideWalkWorld(kArrowSolidsM), from, dir);
    plantSwing(from, dir, sw.hit ? sw.dist : 1.2f, &sw);   // (a flower-layer plant nearer than what it met -- plantAlong)
    // -- ...OR A LOOSE BODY, which swingRay cannot see (user 2026-09-29:
    //    "make sure the bullet can damage everything") -- a felled trunk,
    //    its pieces, a chip. Asked the way the axe asks, nearer wins.
    {
        DebrisHit dh;
        if (world_.debrisRay(from, dir, 1.2f, &dh)) {
            const Swing ls = looseSwing(dh, from, dir);
            if (!sw.hit || ls.dist < sw.dist) {
                sw = ls;
                lastDebris_ = dh;
            }
        }
    }
    if (!sw.hit) {
        if (opt_.swingLog) std::printf("v2: chip  the re-probe found nothing at (%.2f %.2f %.2f)%c", at.x, at.y, at.z, 10);
        return;
    }
    // THE ROUND'S IMPACT, AS THE FIST'S BLOW ON THE SAME THING: a trunk or a log the wood, a boulder the rock, the ground
    // its dirt, a plant its leaves (the hand's take for it -- handAs, as the fist's own blow asks)
    // (A MUSHROOM SHOT SOUNDS LIKE ITS BOUNCE -- user 2026-11-23: "when shooting a mushroom have it play the mushroom sound
    //  when jumping on it" -- as the fist's blow on one already does, app_capture's mushHit)
    const bool mushShot = sw.kind != Swing::Loose &&
                          (sw.solid.bouncy || (sw.solid.ownerChunk == World::kStreamTreeOwner && trees_.isMushroomKind(sw.solid.modelIndex)));
    if (sg > 0.0f && mushShot && feet_.ready() && feet_.hasBounce()) {
        feet_.bounce(0.0f);
    } else if (sg > 0.0f) {
        const Takes bt = roundTakes(sw);
        const Blow b = toolSfx_.blowAt(bt != Takes::Nothing ? bt : held_.takes(), sw, sg);
        if (opt_.swingLog) std::printf("v2: round's impact sound: %d (kind %d, material %u)%c", int(b), int(sw.kind), unsigned(sw.material), 10);
    }
    // A HIVE SHOT IS A HIVE STRUCK -- the axe's own rule
    if ((sw.kind == Swing::Rock || sw.kind == Swing::Trunk) && sw.solid.modelKind == 5)
        bees_.anger(sw.point, kBeeAngerM);

    // The swing's own three arms, at the chip's radius. Braced exactly as
    // they are there, and for the reason written over them: an else that
    // takes only the assignment, or a test squeezed between the arms, has
    // broken that chain twice.
    std::vector<uint8_t> vol;
    int n = 0;
    Vec3 spoilAt{0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;
    bool dug = false;
    // THE CHIP'S COLOUR TABLE, as the swing's (gSpoilBase, app_capture.cpp) -- user 2026-11-21: "when shooting the terrain
    // with a bullet,, the terrain chantes colors... make sure the terrain stays the same texture when it breaks off": the
    // shaft and the round asked clipSpoil for the palette's DIRT / STONE (no table) and spawned on it, so a chunk shot out
    // of the ground came out a different brown from the ground it left -- the fist's has worn the ground's own colours
    // (the earth swatch, groundAlbedo) since 10-18. A loose piece keeps its body's; a rock or a trunk the wood's, as there
    uint32_t chipBase = 0u;
    if (sw.kind == Swing::Loose) {
        chipBase = world_.debrisMatBase(lastDebris_.slot);
        dug = world_.carveDebris(physics_, lastDebris_, chipVox, simMs_, &vol, &n,
                                 &spoilAt, &yaw);
    } else if (sw.kind == Swing::Rock || sw.kind == Swing::Trunk) {
        dug = world_.carveModel(sw.solid, sw.eye, sw.dir, sw.reach, chipVox, &vol, &n,
                                &spoilAt, &yaw);
    } else {
        yaw = 0.0f;   // terrain is not turned
        // the streamed ground's spoil, read before the dig takes it (see clipSpoil) -- and its material, so the
        // chip is soil or stone as v1.6's was
        if (clip_.ok) {
            const uint8_t m = clipSpoil(clip_, sw.point, chipVox, &vol, &n, &spoilAt, &chipBase);
            if (m) sw.material = m;
        }
        dug = world_.dig(sw.point, chipVox, &vol, &n, &spoilAt);
        // ...and the swaying blades over the hole with it (TreeStream::grassDug -- the swing's own note)
        if (dug && clip_.ok)
            trees_.grassDug(world_, clip_, clip_.originX + double(sw.point.x), clip_.originZ + double(sw.point.z),
                            float(chipVox) * VOXEL_M + 0.1f);
    }
    // -- ...AND IF THAT CUT IT THROUGH, THE TREE COMES DOWN -------------
    //
    // (user 2026-09-18: "an arrow should be able to fell trees but its not.
    // im splitting a tree in half with an arrow and the tree is not
    // falling.")
    //
    // THE SWING HAS ALWAYS ASKED AND THE SHAFT NEVER DID. app_capture.inl
    // calls World::fellTree after every carve on a Trunk or a Rock, and
    // dropUndermined after one on Ground. arrowChip carved through exactly
    // the same three doors and then asked nothing -- so a shaft could take
    // the last voxel of a trunk out and leave the tree standing on the
    // air where its stem used to be. The rifle inherits the fix, because
    // its rounds come through this same function.
    //
    // BEFORE THE `n <= 0` RETURN, deliberately. fellTree is about what is
    // still CONNECTED, not about what came off: a blow that severs a trunk
    // while producing no loose spoil is precisely the blow that fells, and
    // returning early on an empty chip would skip the one case that
    // matters. The swing guards on `dug` alone for the same reason.
    if (dug && physics_.available()) {
        if (sw.kind == Swing::Trunk || sw.kind == Swing::Rock) {
            felled_ = world_.fellTree(physics_, sw.solid, sw.dir, simMs_);
            if (felled_) birds_.startle(sw.point, 30.0f);   // the crash flushes the wood round it
        } else if (sw.kind == Swing::Ground)
            world_.dropUndermined(physics_, sw.point, simMs_);
    }
    if (!dug || n <= 0) {
        if (opt_.swingLog) std::printf("v2: chip  kind %d struck, NOTHING DUG (dug %d n %d)%c", int(sw.kind), int(dug), n, 10);
        return;
    }

    // ...AND THE CHIP IS A BODY, exactly as a swing's is: dropped where it
    // came from with no throw and no spin, stopped by the voxels it was cut
    // out of, then collected off the ground. See the long note over the
    // swing's own spawnDebris for why nothing pushes it anywhere.
    const Vec3 kNoVel{0.0f, 0.0f, 0.0f};
    const Solid *srcRock =
        (sw.kind == Swing::Rock || sw.kind == Swing::Trunk) ? &sw.solid : nullptr;
    const uint8_t takesAs = sw.kind == Swing::Loose  ? lastDebris_.takes
                            : sw.soft                ? uint8_t(kDebrisSoft)
                            : sw.kind == Swing::Trunk ? uint8_t(kDebrisWood)
                            : sw.kind == Swing::Rock  ? uint8_t(kDebrisStone)
                            : isSoilMat(sw.material)  ? uint8_t(kDebrisSoil)
                                                      : uint8_t(kDebrisStone);
    // ...AND IT LIES THERE UNTIL YOU WALK UP TO IT. The last argument is
    // the whole of that: see kArrowAbsorbM, and v1's note on why a piece
    // knocked off from across the clearing must be no easier to collect
    // than one you cut standing over it.
    lastChipSlot_ = world_.spawnDebris(physics_, vol, n, spoilAt, kNoVel, kNoVel, simMs_,
                                       yaw, srcRock, takesAs, kArrowAbsorbM, chipBase);
    // (A CHUNK OF THE STREAMED GROUND stands on its window's voxels, never on the coarse patch -- as the swing's, see
    //  v2PatchVsGroundChip in physics.h)
    if (lastChipSlot_ >= 0 && clip_.ok && sw.kind == Swing::Ground) physics_.markGroundChip(world_.debrisBody(lastChipSlot_));
    lastChipAt_ = spoilAt;
    lastChipN_ = n;   // --kill-test reads these two; nothing else does
    if (opt_.swingLog) {
        int solid = 0;
        for (uint8_t v : vol) solid += v != mat::AIR;
        std::printf("v2: chip  kind %d (0 none 1 ground 2 trunk 3 rock 4 loose) dug %d  %d voxels out -> debris slot %d\n",
                    int(sw.kind), int(dug), solid, lastChipSlot_);
        std::fflush(stdout);
    }
}

void ForestApp::dropMeatAt(const Vec3 &at, int count) {
    if (steakTool_ < 0) return;
    const Tool &st = held_.tool(steakTool_);
    if (st.models.empty()) return;
    // -- ...AND A FISH LEAVES ITS MEAT ON THE SURFACE -------------------
    //
    // (user 2026-09-15: "when killing a fish have the raw steak float above
    // the water. just like in v1".)
    //
    // v1 SPECIAL-CASES THIS AND SAYS WHY: every other kill drops at the
    // ground height of the column, and for a fish that is the SEABED -- so
    // the meat sinks out of sight under however many voxels it was swimming
    // in, and "the one drop the player cannot walk to is the one they have
    // to swim down for".
    //
    // BY THE WATER RATHER THAN BY THE SPECIES, which is the same rule said
    // in terms this engine can check anywhere: if there is water over the
    // point the animal died at, the meat belongs on top of it. That covers
    // the fish, and it also covers a duck shot over a lake and a frog on a
    // bank, none of which had to be named.
    // MOVING THE LAUNCH WAS NOT ENOUGH, and that is the whole of why the
    // first cut of this still put the steak on the seabed. A spill FLIES,
    // and Drops ended every arc at the terrain height -- so lifting the
    // start to the waterline just meant the meat was released at the
    // surface and fell through it. The floor is the half that matters; see
    // Drops::Item::floorY.
    Vec3 p = at;
    const float top = waterTopAt(at.x, at.z);
    float floorY = -1e9f;
    if (top > at.y) {
        p.y = top;
        floorY = top;
    }
    drops_.spill(steakTool_, st.models[0], st.sx, st.sy, st.sz, p, 0.0f, floorY, count);
}

auto ForestApp::lifeKindAt(int slot) const -> LifeKind {
    LifeKind k = lifeAtSlot(slot);
    // A PERCHED BIRD BY ITS SPECIES (2026-10-02): the tropics' toucans and
    // parrots are not songbirds -- the hit message, /cinema's follow, the name
    if (k.alive() && slot >= kButterflySlots && slot < kButterflySlots + kBirdSlots) {
        k.name = birdCensusName(birds_.speciesAt(slot - kButterflySlots));
        return k;
    }
    if (!k.alive() || slot < kMarchSlot0 || slot >= kMarchSlot0 + kMarchSlots) return k;
    switch (bunnies_.marchKindAt(slot - kMarchSlot0)) {
        case kMarchSkunk:      return {"skunk", true, false};
        case kMarchArmadillo:  return {"armadillo", true, false};
        case kMarchPorcupine:  return {"porcupine", true, false};
        case kMarchMouse:      return {"mouse", true, false};
        // v1's WORM band: one hit, and nothing left behind.
        case kMarchWorm:       return {"worm", false, true};
        case kMarchSnake:      return {"snake", true, false};
        // -- ...AND THE FOUR THAT FELL THROUGH TO `default` -------------
        //
        // (user 2026-09-19: "the desert life is not killable. let it be
        //  killable".)
        //
        // A DEFAULT THAT MEANS "NOT ALIVE" IS A TRAP FOR A NEW ROW. Every
        // species added to kMarchSpec after this switch was written --
        // the desert's three and the blossom's flamingo -- landed on
        // `return {}`, and LifeKind::alive() is false for that, so an
        // arrow passed straight through them. They were not tough, they
        // were not life.
        //
        // MEAT, ALL FOUR. v1's DES_MEAT is
        // `{desert_mouse, cobra, scorpion, gecko, grass_snake, frog}`, so
        // the three desert rows are its own answer; the flamingo is not in
        // that band over there at all -- it rides with the mammals, and
        // every mammal on this switch drops meat.
        //
        // NOT FRAIL. `frail` is v1's one-hit rule and it belongs to the
        // WORM, which is the row above and the only thing here small
        // enough for it.
        // NO MEAT FROM A GECKO, either of them (user 2026-09-30: "dont let
        // the gecko drop any meat") -- the green one is named here too,
        // or the default below would hand it a steak.
        case kMarchGecko:      return {"gecko", false, false};
        case kMarchGreenGecko: return {"gecko", false, false};
        case kMarchCobra:      return {"cobra", true, false};
        case kMarchScorpion:   return {"scorpion", true, false};
        case kMarchFlamingo:   return {"flamingo", true, false};
        // ...AND THE PENGUIN, ON THE SAME ROW OF RULES -- listed here so it
        // can die at all: the default below means "not alive", which is
        // what made the desert's three arrow-proof on the day they landed.
        case kMarchPenguin:    return {"penguin", true, false};
        // A chick is a mouthful, not a meal -- the minnow's rule.
        case kMarchPenguinChick: return {"penguin chick", false, false};
        // THE SWAMP'S AND THE DESERT'S BIG TWO (user 2026-09-28: "the
        // alligator can not be hit at all") -- the trap the note above
        // describes, a third time: the alligator landed on `default`.
        case kMarchAlligator:  return {"alligator", true, false};
        case kMarchTurtle:     return {"turtle", true, false};
        case kMarchCottonmouth: return {"cottonmouth", true, false};
        // THE BIG THREE (user 2026-09-28): three arrows, three axe blows,
        // TEN of anything else -- see LifeKind::arrows / axe / tough.
        // ...and each leaves TWO steaks, as one stack (user 2026-09-28).
        case kMarchCamel:      return {"camel", true, false, 10, 3, 2, 2};   // two axe blows (user 2026-09-30)
        case kMarchCamelCalf:  return {"camel calf", true, false, 10, 2, 1, 1};   // (the calf, 2026-11-23: smaller, one steak)
        case kMarchDeer:       return {"deer", true, false, 10, 3, 3, 2};
        case kMarchBuck:       return {"buck", true, false, 10, 3, 3, 2};
        case kMarchBear:       return {"bear", true, false, 10, 3, 3, 2};
        // A cub leaves no meat (user 2026-09-29: "dont have the bear cubs
        // drop any meat").
        case kMarchBearCub:    return {"bear cub", false, false};
        // THE ARCTIC'S BIG TWO take the big three's rules; the fox the
        // default's.
        case kMarchCaribou:    return {"caribou", true, false, 10, 3, 3, 2};
        // THE FOXES, ONE HIT -- whatever hits them (user 2026-10-19: "have the fox one hit"); still a steak each
        case kMarchRedFox:     return {"red fox", true, true};
        case kMarchFox:        return {"arctic fox", true, true};
        case kMarchMuskOx:     return {"muskox", true, false, 10, 3, 3, 2};
        case kMarchPolarBear:  return {"polar bear", true, false, 10, 3, 3, 2};
        case kMarchWalrus:     return {"walrus", true, false, 10, 3, 3, 2};
        // THE MOOSE (user 2026-09-29: "make the moose 3 hits to kill. 10 hits
        // if its not the axe or arrow") -- the big three's rules exactly.
        case kMarchMoose:      return {"moose", true, false, 10, 3, 3, 2};
        // THE ELK (2026-10-02): the big game's rules, as the moose
        case kMarchElk:        return {"elk", true, false, 10, 3, 3, 2};
        case kMarchMountainGoat: return {"mountain goat", true, false, 8, 2, 2, 2};   // (the deer's rules, a smaller animal -- 2026-11-20)
        case kMarchHorse:      return {"horse", true, false, 10, 3, 3, 2};   // (the big game's rules, as the elk -- 2026-10-19)
        case kMarchChicken:    return {"chicken", true, true};   // one blow, one steak (2026-10-04)
        case kMarchRooster:    return {"rooster", true, true};
        case kMarchChick:      return {"chick", false, true};   // one blow; no meat on it
        case kMarchRaccoon:    return {"raccoon", true, false};
        case kMarchTurkey:     return {"turkey", true, true};   // one blow, one steak, as the chicken (2026-11-18)
        case kMarchCow:        return {"cow", true, false};
        // THE BOUNDARY WATERS' (2026-09-30): the whitetail is a deer by the
        // deer's rules; the wolf is big enough for them too; the beaver,
        // hare and grouse are a meal each; a chipmunk is a mouthful.
        case kMarchWhitetail:     return {"deer", true, false, 10, 3, 3, 2};
        case kMarchWhitetailBuck: return {"buck", true, false, 10, 3, 3, 2};
        case kMarchWolf:          return {"wolf", true, false, 10, 3, 3, 2};
        case kMarchWolfPup:       return {"wolf pup", true, false};
        case kMarchBeaver:        return {"beaver", true, true};   // one shot (user 2026-10-14: "make the beaver one shot")
        case kMarchHare:          return {"hare", true, false};
        case kMarchSnowBunny:     return {"snow bunny", true, false};
        case kMarchRabbit:        return {"rabbit", true, false};   // (the WildMesh one, earth.bat's, 2026-12-08)
        case kMarchGrouse:        return {"grouse", true, false};
        case kMarchChipmunk:      return {"chipmunk", false, false};
        case kMarchMonkey:        return {"monkey", false, false};   // (the tropics', 2026-10-01: no meat)
        // THE TROPICS' APES AND CATS (2026-10-02): ONE STEAK each (user: "make all
        // of the life you just added drop 1 steak. no steak for the parrots. the
        // baby gorillas dont drop anything"); the silverback and the cats take a
        // bear's blows
        case kMarchSilverback:    return {"silverback", true, false, 10, 3, 3, 1};
        case kMarchGorilla:       return {"gorilla", true, false, 8, 2, 2, 1};
        case kMarchGorillaBaby:   return {"baby gorilla", false, false};
        case kMarchOrangutan:     return {"orangutan", true, false, 6, 2, 2, 1};
        case kMarchJaguar:        return {"jaguar", true, false, 10, 3, 3, 1};
        case kMarchPanther:       return {"panther", true, false, 10, 3, 3, 1};
        case kMarchCrab:          return {"crab", true, false, 0, 0, 0, 1};
        // THE IGUANA AND THE WILD BOAR (2026-10-02): a steak each; the boar,
        // the deer's size, takes the deer's blows
        case kMarchIguana:        return {"iguana", true, false, 0, 0, 0, 1};
        case kMarchWildBoar:      return {"wild boar", true, false, 8, 2, 2, 1};
        // ...AND THE TRAP IS CLOSED. A row that exists in kMarchSpec is an
        // animal: it is alive and it leaves meat unless a case above says
        // otherwise. Only an index past the table is "not life".
        default: {
            const int mk = bunnies_.marchKindAt(slot - kMarchSlot0);
            if (mk >= 0 && mk < kMarchKinds) return {kMarchSpec[mk].name, true, false};
            return {};
        }
    }
}

bool ForestApp::killLifeAt(int slot) {
    if (slot < 0 || slot >= kFlyerInstances) return false;
    int s = slot;
    if (s < kButterflySlots) return flock_.killSlot(s);
    s -= kButterflySlots;
    if (s < kBirdSlots) return birds_.killSlot(s);
    s -= kBirdSlots;
    if (s < kLakeSlots) return lake_.killSlot(s);
    s -= kLakeSlots;
    if (s < kFlockSlots) return flock2_.killSlot(s);
    s -= kFlockSlots;
    if (s < kBunnySlots) return bunnies_.killSlot(s);
    s -= kBunnySlots;
    if (s < kMarchSlots) return bunnies_.killMarcher(s);
    s -= kMarchSlots;
    if (s < kBeeSlots) return bees_.killSlot(s);
    s -= kBeeSlots;
    if (s < kButtonSlots) return false;   // a button is not alive
    s -= kButtonSlots;
    if (s < kCritterSlots) return critters_.killSlot(s);
    // ...and the eagles, at the very end of the band (ai/eagles.h)
    if (slot >= kEagleSlot0 && slot < kEagleSlot0 + kEagleSlots) return eagles_.killSlot(slot - kEagleSlot0);
    // ...and a cave's mouse (world/app_cave.cpp -- user 2026-10-27: "hitting rats in the caves dont work"): marked dead,
    // its slot hidden (the shatter already made its meat)
    if (gCaveMiceSlot0 >= 0 && slot >= gCaveMiceSlot0 && slot < gCaveMiceSlot0 + gCaveMiceN) {
        const size_t i = size_t(slot - gCaveMiceSlot0);
        if (i >= caveMice_.size() || caveMice_[i].dead) return false;
        caveMice_[i].dead = true;
        world_.publishProp(slot, false, caveMouseFrames_.empty() ? -1 : caveMouseFrames_[0], caveMouseDims_[0], caveMouseDims_[1],
                           caveMouseDims_[2], Vec3(0.0f, -1.0e4f, 0.0f), Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));
        return true;
    }
    return false;   // the particles
}

bool ForestApp::strikeLife() {
    if (deckCow()) return false;   // (asseteditor.bat's animals cannot be killed -- see arrowKill)
    if (!world_.flyersLoaded()) return false;
    // ...WITH THE ANIMAL THAT WAS UNDER THE CROSSHAIR A MOMENT AGO -- see
    // kStickyM in ai/lifehit.h.
    const int sticky = (recentAim_ >= 0 && simMs_ - recentAimMs_ <= kStickyMs) ? recentAim_ : -1;
    const int slot = lifeHits_.aim(world_, pos_, forward(), sticky);
    if (slot < 0) return false;
    const LifeKind kind = lifeKindAt(slot);
    if (!kind.alive()) return false;
    const bool axe = held_.ready() && held_.carrying() && held_.takes() == Takes::Wood;
    // THE STONE SPEAR KILLS ANY LIFE IN ONE BLOW (user 2026-10-24: "have the spear one hit all life"): struck as a
    // one-shot arrow (arrowShots 1 -- `need` is 1 for every kind, a bear's and a shark's too; the rifle's `certain` is
    // NOT, it keeps roundsToKill's 2s and 3s). It takes nothing from the trees.
    const bool spear = held_.ready() && held_.carrying() && spearTool_ >= 0 && held_.selected() == spearTool_;
    // THE DIAMOND KNIFE ONE-HITS THE SMALL LIFE (user 2026-12-12: "the diamond knife should 1 hit all the small animals"):
    // struck as a full-draw arrow (arrowShots 1) -- strike's `little` (frail, the bunny's size, or a small-life kind) dies
    // to it in one, the bigger life in kBigArrowHits, as an arrow
    const bool knife = held_.ready() && held_.carrying() && held_.selected() >= 0 && held_.tool(held_.selected()).name &&
                       std::strcmp(held_.tool(held_.selected()).name, "diamond knife") == 0;
    const LifeHits::Blow b = spear ? lifeHits_.strike(world_, slot, kind, true, simMs_, /*arrow*/ true, false, LifeHits::kSpearShots)
                             : knife ? lifeHits_.strike(world_, slot, kind, true, simMs_, /*arrow*/ true, false, 1)
                                     : lifeHits_.strike(world_, slot, kind, axe, simMs_);
    lastKilled_ = b.killed;
    if (!b.landed) return false;
    // HIT THE HORSE YOU RIDE AND IT THROWS YOU (user 2026-11-20: "if you hit the horse it should knock you off"): down
    // beside it with a toss up, and it bolts (the struck horse runs -- herdOf / provoke, as any horse struck)
    if (slot >= kMarchSlot0 && slot < kMarchSlot0 + kMarchSlots && bunnies_.ridden() == slot - kMarchSlot0) {
        dismountHorse();
        player_.vy = 5.5f;
        std::printf("v2: the horse threw you%c", 10);
    }
    // ...AND A BEAR ANSWERS IT -- see Bunnies::provoke.
    if (slot >= kMarchSlot0 && slot < kMarchSlot0 + kMarchSlots && bunnies_.provoke(slot - kMarchSlot0)) {
        // ...AND IT ROARS AT YOU as it rears -- see LifeVoices::roar
        Vec3 at{0, 0, 0};
        float rr = 0.0f;
        if (world_.flyerAt(slot, &at, &rr)) lifeVoices_.roar(at, length(at - pos_), kind.name);
    }

    // ---- every blow: the red embers ----------------------------------
    //
    // v1 fires these above its own wound/kill split and says why: "SPARKS
    // ON EVERY BLOW -- the same embers a shaft already threw, now on any
    // hit, wounding or killing. Fired here, before the wound/kill split, so
    // hits one, two and three all show it."
    particles_.hitSparks(b.at, simMs_, /*red=*/true);
    // SWINGING IS HOW AN ACTIVE PLAYER GETS HUNGRY -- v1's vitOnAttack, on
    // every landed blow. See player/vitals.h.
    vitals_.onAttack();
    // -- AND THE SWARM ANSWERS -------------------------------------
    //
    // (user 2026-09-16: "when attacking a bee or the beehive, have all of
    // the bees near start attacking the player".)
    //
    // ON THE BLOW, NOT ON THE KILL, which is the user's own word --
    // "attacking". A bee dies to one hit so for the bee the two are the
    // same instant; for the HIVE they are not, and putting the trigger here
    // means either one brings them. It also means a swing that MISSES the
    // kill still provokes, which a kill-only trigger would lose in silence.
    if (kind.name && std::strcmp(kind.name, "bee") == 0) {
        const int woke = bees_.anger(b.at, kBeeAngerM);
        if (woke > 1)
            std::printf("v2: the swarm is up -- %d bees\n", woke);
    }
    if (!b.killed) {
        toolSfx_.lifeHit();
        hitMark(false);   // (the hitmarker -- an animal struck too)
        std::printf("v2: hit the %s -- %d of %d\n", kind.name, b.hits, b.needed);
        std::fflush(stdout);
        return true;
    }

    // ---- ...and the one that kills -----------------------------------
    //
    // IN v1'S ORDER, WHICH MATTERS FOR THE FIRST TWO. The corpse comes
    // apart AT THE HIT, not when the flash ends: "shattering at reap meant
    // the animal stayed whole for the entire half-second of red and only
    // burst once the red was over, so the two never shared a frame." The
    // pieces are in the air while the red is still running.
    // NAMED BEFORE THE SHATTER, NOT AFTER IT. The corpse is what builds
    // geometry and touches the solver, so a crash in the shatter itself
    // must already be carrying the name of the animal that caused it.
    toolSfx_.lifeKilled();
    hitMark(true);
    v2::crumbAction("killing the %s (melee) at (%.1f, %.1f, %.1f)", kind.name, pos_.x,
                    pos_.y, pos_.z);
    const int pieces = world_.shatterFlyer(physics_, slot, pos_, simMs_);
    lastPieces_ = pieces;
    particles_.deathBurst(b.at, simMs_);   // (no steak: the pieces are the meat -- see arrowKill)
    killLifeAt(slot);
    lifeHits_.clear(slot);
    std::printf("v2: killed the %s -- %d pieces of meat\n", kind.name, pieces);
    std::fflush(stdout);
    return true;
}

// THE SPIDER, STILL (user 2026-10-13: "the spiders animation is broken. just remove the animation and make it static, but
// make it move around the web"): spider.vox's two parts as its clip's first frame has them -- the leg's cell one along the
// body's x before it, one under it -- moved whole along the threads, kSpiderCellsPerS.
static constexpr float kSpiderLegX = -1.0f, kSpiderCellsPerS = 8.0f;   // (4 -> 8, user 2026-10-13: "2x the spider speed")

void ForestApp::breakWebAt(size_t q) {
    if (q >= websNear_.size()) return;
    const TreeStream::Web w = websNear_[q];
    if (!trees_.breakWeb(world_, physics_, w, simMs_)) return;
    websNear_.erase(websNear_.begin() + std::ptrdiff_t(q));
    // ...AND ITS SPIDER DROPS (nothing floats): from where it was drawn last
    const auto sp = spiders_.find({w.k, w.i});
    if (sp != spiders_.end()) sp->second.falling = true, sp->second.vy = 0.0f;
    toolSfx_.loosed();
    std::printf("v2: broke a spider web -- %d silk voxels in pieces\n", w.silk);
    std::fflush(stdout);
}

void ForestApp::tickWebs() {
    const float dt = std::clamp(float((simMs_ - websMs_) * 0.001), 0.0f, 0.1f);
    websMs_ = simMs_;
    // A FELLED TREE'S WEB COMES DOWN WITH IT (user 2026-10-21: "make sure the web comes down with the tree if the player
    // fells it" / "make sure they get the string voxels stored" -- TreeStream::takeWebsDown): broken where it hung, as a
    // blow breaks it -- its silk falls in pieces you absorb as STRING, and its spider drops dead
    if (trees_.ok)
        for (const TreeStream::Web &w : trees_.takeWebsDown()) {
            if (!trees_.breakWeb(world_, physics_, w, simMs_)) continue;
            const auto sp = spiders_.find({w.k, w.i});
            if (sp != spiders_.end()) sp->second.falling = true, sp->second.vy = 0.0f;
            std::printf("v2: a felled tree brought its spider web down -- %d silk voxels in pieces%c", w.silk, 10);
            std::fflush(stdout);
        }
    if (!clip_.ok || !trees_.ok) {
        websNear_.clear();
    } else if (frameTick_ % 15 == 3) {
        trees_.websNear(clip_.originX + double(pos_.x), clip_.originZ + double(pos_.z), kSpiderSeeM, clip_.originX, clip_.originZ,
                        &websNear_);
        std::sort(websNear_.begin(), websNear_.end(), [&](const TreeStream::Web &a, const TreeStream::Web &b) {
            return (a.x - pos_.x) * (a.x - pos_.x) + (a.z - pos_.z) * (a.z - pos_.z) < (b.x - pos_.x) * (b.x - pos_.x) + (b.z - pos_.z) * (b.z - pos_.z);
        });
    }
    tickSpiders(dt);
}

void ForestApp::tickSpiders(float dt) {
    const int body = trees_.spiderBodyModel, leg = trees_.spiderLegModel;
    if (body < 0 || leg < 0) return;
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    const int W = trees_.webMaskW, H = trees_.webMaskH;
    const std::vector<uint8_t> &mask = trees_.webMask;
    auto silk = [&](int u, int v) { return u >= 0 && v >= 0 && u < W && v < H && mask[size_t(u) + size_t(v) * size_t(W)] != 0; };
    // ...AND THE CAVES' WEBS, THE SAME ORB (user 2026-10-27: "also make sure to put spiders in the web like in the pine
    // forest"): each a TreeStream::Web of its own frame (CaveLive::webAt) -- k -1 - the cave, i its plant -- the corner and
    // the quarter turn whose out (U) is the orb's u and whose through (N) the face the spider walks; the nearest of
    // them and the trees' share the kSpiderMax spiders
    std::vector<TreeStream::Web> webs = websNear_;
    {
        const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
        for (size_t ci = 0; ci < caves_.size(); ++ci) {
            const CaveLive &c = caves_[ci];
            for (const CaveLive::WebAt &wa : c.webAt) {
                if (wa.plant < 0 || wa.plant >= int(c.plants.size()) || c.plants[size_t(wa.plant)].gone) continue;
                // U (c, 0, -s), N (s, 0, c): turn 0 U +x, 1 U -z, 2 U -x, 3 U +z
                const int turn = wa.ux > 0 ? 0 : wa.uz < 0 ? 1 : wa.ux < 0 ? 2 : 3;
                const float tc = kC[turn], ts = kS[turn];
                const Vec3 Uv(tc, 0.0f, -ts), Nv(ts, 0.0f, tc);
                const Vec3 cell0(float((double(c.ci0 + wa.x) + 0.5) * double(VOXEL_M) - ox), 0.0f,
                                 float((double(c.cj0 + wa.z) + 0.5) * double(VOXEL_M) - oz));
                const Vec3 corner = cell0 - Uv * (0.5f * VOXEL_M) - Nv * (0.5f * VOXEL_M);
                const float dx = corner.x - pos_.x, dz = corner.z - pos_.z;
                if (dx * dx + dz * dz > kSpiderSeeM * kSpiderSeeM) continue;
                TreeStream::Web w;
                w.x = corner.x, w.z = corner.z, w.y = clip_.datumY + float(c.baseVox + wa.y) * VOXEL_M;
                w.turn = uint8_t(turn);
                w.w = float(W) * VOXEL_M, w.h = float(H) * VOXEL_M, w.d = VOXEL_M;
                w.k = int64_t(-1 - int64_t(ci)), w.i = int32_t(wa.plant);
                webs.push_back(w);
            }
        }
        std::sort(webs.begin(), webs.end(), [&](const TreeStream::Web &a, const TreeStream::Web &b) {
            return (a.x - pos_.x) * (a.x - pos_.x) + (a.z - pos_.z) * (a.z - pos_.z) < (b.x - pos_.x) * (b.x - pos_.x) + (b.z - pos_.z) * (b.z - pos_.z);
        });
    }
    // the drawn webs' spiders: born resting on the hub, kept while their web is round you
    const int n = std::min(int(webs.size()), kSpiderMax);
    for (int q = 0; q < n; ++q) {
        const TreeStream::Web &w = webs[size_t(q)];
        SpiderWalk &s = spiders_[{w.k, w.i}];
        if (s.seen == 0) {
            s.u = float(trees_.webHubU), s.v = float(trees_.webHubV);
            s.rng = uint32_t(uint64_t(w.k) * 2654435761ull) ^ uint32_t(w.i) * 40503u ^ 0x5B1Du;
            s.wait = 0.5f + 2.5f * float((s.rng >> 8) & 255u) / 255.0f;
        }
        s.web = w;
        s.seen = frameTick_ + 1;
    }
    // WALK: rest a while, then pick a cell of silk (the hub as often as not) and go there thread by thread
    for (auto it = spiders_.begin(); it != spiders_.end();) {
        SpiderWalk &s = it->second;
        const bool held = s.seen == frameTick_ + 1;
        if (!held && !s.falling) {   // its web out of reach: it goes with it
            it = spiders_.erase(it);
            continue;
        }
        // ITS WEB BROKE: IT FALLS DEAD TO THE GROUND (user 2026-10-21: "when I knocked down a spider web, the spider was
        // floating. make the spider die fall down on the ground when the player hits the web"): it dropped to the web's
        // FOOT, which was the ground while the web was a triangle hung from it -- an orb in a tree's boughs has its foot
        // in the air. Now down to the ground under it, where it lies flat (drawn below), and is gone after kSpiderDeadSec
        if (s.falling) {
            // ...AND ON THE GROUND IT RUNS (user 2026-11-24: "when the spider lands on the ground have it scurry away on the
            // ground away from the player instead of just staying still on the ground"): upright, away from you along
            // the ground at kSpiderRunMs with a little zig-zag, gone once kSpiderGoneM off (or kSpiderRunSec on)
            static constexpr float kSpiderRunMs = 1.5f, kSpiderGoneM = 15.0f, kSpiderRunSec = 12.0f;
            if (s.restT > 0.0f) {
                Vec3 away(s.at.x - pos_.x, 0.0f, s.at.z - pos_.z);
                const float ad = std::sqrt(away.x * away.x + away.z * away.z);
                away = ad > 1e-3f ? away * (1.0f / ad) : Vec3(1.0f, 0.0f, 0.0f);
                const float wig = 0.45f * std::sin(7.0f * s.restT + float(s.rng & 255u));   // (the zig-zag, radians)
                const float cw = std::cos(wig), sw = std::sin(wig);
                s.run = Vec3(away.x * cw - away.z * sw, 0.0f, away.x * sw + away.z * cw);
                s.at.x += s.run.x * kSpiderRunMs * dt, s.at.z += s.run.z * kSpiderRunMs * dt;
                s.vy = 0.0f;
                if (ad > kSpiderGoneM || s.restT > kSpiderRunSec) {
                    it = spiders_.erase(it);
                    continue;
                }
            }
            s.vy -= 9.8f * dt;
            s.at.y += s.vy * dt;
            float g = lifeGroundM(s.at.x, s.at.z) + 0.5f * VOXEL_M;   // (its body's middle, lying, on the ground)
            if (s.web.k < 0) {   // (a cave's web: the cave's floor under it, not the hillside over the cave)
                const int top = caveBodyTopVox(int(std::floor(s.at.x / VOXEL_M)), int(std::floor(s.at.z / VOXEL_M)),
                                               int(std::floor(s.at.y / VOXEL_M)));
                if (top != INT_MIN) g = float(top + 1) * VOXEL_M + 0.5f * VOXEL_M;
            }
            if (s.at.y <= g || s.restT > 0.0f) {   // (landed: it keeps to the ground as it runs, up and down)
                if (s.restT == 0.0f)
                    std::printf("v2: a spider fell to the ground at (%.1f, %.1f, %.1f), from its web %.1f m up -- it runs%c", s.at.x, g,
                                s.at.z, double(s.web.y - g), 10);
                s.at.y = g, s.vy = 0.0f, s.restT += std::max(dt, 1e-4f);
            }
            ++it;
            continue;
        }
        if (s.wait > 0.0f) {
            s.wait -= dt;
        } else if (s.path.empty()) {
            // a target: any silk cell, or the hub
            s.rng = s.rng * 1664525u + 1013904223u;
            int tu = trees_.webHubU, tv = trees_.webHubV;
            if ((s.rng >> 28) & 1u)
                for (int tries = 0; tries < 40; ++tries) {
                    s.rng = s.rng * 1664525u + 1013904223u;
                    const int u = int((s.rng >> 8) % uint32_t(W)), v = int((s.rng >> 20) % uint32_t(H));
                    if (silk(u, v)) {
                        tu = u, tv = v;
                        break;
                    }
                }
            // breadth-first along the threads (eight ways), from the cell it is on
            const int su = int(std::lround(s.u)), sv = int(std::lround(s.v));
            std::vector<int> from(size_t(W) * size_t(H), -2);
            std::vector<int> open{su + sv * W};
            if (silk(su, sv)) from[size_t(su + sv * W)] = -1;
            for (size_t h = 0; h < open.size() && from[size_t(tu + tv * W)] == -2; ++h) {
                const int c = open[h], cu = c % W, cv = c / W;
                for (int dv = -1; dv <= 1; ++dv)
                    for (int du = -1; du <= 1; ++du) {
                        const int u = cu + du, v = cv + dv;
                        if ((du || dv) && silk(u, v) && from[size_t(u + v * W)] == -2) from[size_t(u + v * W)] = c, open.push_back(u + v * W);
                    }
            }
            if (from[size_t(tu + tv * W)] != -2 && (tu != su || tv != sv)) {
                for (int c = tu + tv * W; c >= 0 && c != su + sv * W; c = from[size_t(c)]) s.path.push_back(c);
                std::reverse(s.path.begin(), s.path.end());
            } else {
                s.wait = 1.0f;
            }
        } else {
            const int c = s.path.front();
            const float tu = float(c % W), tv = float(c / W);
            const float du = tu - s.u, dv = tv - s.v, d = std::sqrt(du * du + dv * dv);
            {   // facing: a few cells ahead, so a diagonal thread's stair steps do not turn it a quarter each step
                const int ahead = s.path[std::min(s.path.size() - 1, size_t(3))];
                const float au = float(ahead % W) - s.u, av = float(ahead / W) - s.v;
                if (std::fabs(au) >= std::fabs(av)) s.fu = au >= 0.0f ? 1 : -1, s.fv = 0;
                else s.fu = 0, s.fv = av >= 0.0f ? 1 : -1;
            }
            const float step = kSpiderCellsPerS * dt;
            if (d <= step) {
                s.u = tu, s.v = tv;
                s.path.erase(s.path.begin());
                if (s.path.empty()) {
                    s.rng = s.rng * 1664525u + 1013904223u;
                    s.wait = 0.8f + 3.2f * float((s.rng >> 8) & 255u) / 255.0f;   // a rest where it got to
                }
            } else {
                s.u += du / d * step, s.v += dv / d * step;
            }
        }
        ++it;
    }
    // DRAW: its body flat on the web's front face, turned along the thread, the leg where the clip's frame puts it
    int slot = 0;
    for (auto &kv : spiders_) {
        if (slot >= kSpiderMax) break;
        SpiderWalk &s = kv.second;
        const TreeStream::Web &w = s.web;
        const float c = kC[w.turn & 3], sn = kS[w.turn & 3];
        const Vec3 U(c, 0.0f, -sn), V(0.0f, 1.0f, 0.0f), N(sn, 0.0f, c);   // the web's out, up, and through
        // its HEAD the way it walks (user 2026-10-13: "the spider is going backwards"): the model's +x is its tail, so
        // it is drawn turned half round in the web's plane (both axes negated -- a turn, not a mirror)
        const Vec3 F = U * float(-s.fu) + V * float(-s.fv), Sd = U * float(s.fv) + V * float(-s.fu);
        if (!s.falling)
            s.at = Vec3(w.x, w.y, w.z) + U * ((s.u + 0.5f) * VOXEL_M) + V * ((s.v + 0.5f) * VOXEL_M) + N * (w.d + 0.5f * VOXEL_M);
        // ...DOWN, ON ITS FEET AND RUNNING: its body turned out of the web's plane onto the ground, its back to the sky,
        // its head the way it runs (the model's +x is its tail: -run; bF x bS straight down -- a turn, not a mirror)
        const bool lying = s.falling && s.restT > 0.0f;
        const Vec3 rF(-s.run.x, 0.0f, -s.run.z), rS(s.run.z, 0.0f, -s.run.x);
        const Vec3 bF = lying ? rF : F, bS = lying ? rS : Sd, bN = lying ? Vec3(0.0f, -1.0f, 0.0f) : N;
        const Vec3 legAt = s.at + bF * ((kSpiderLegX - 0.5f) * VOXEL_M) + bS * (-1.5f * VOXEL_M);
        world_.publishProp(kSpiderSlot0 + 2 * slot, true, body, 2, 2, 1, s.at, bF, bS, bN, false);
        world_.publishProp(kSpiderSlot0 + 2 * slot + 1, true, leg, 1, 1, 1, legAt, bF, bS, bN, false);
        ++slot;
    }
    for (int q = slot; q < spidersShown_; ++q) {   // (the ones gone since last frame, hidden)
        world_.publishProp(kSpiderSlot0 + 2 * q, false, body, 2, 2, 1, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        world_.publishProp(kSpiderSlot0 + 2 * q + 1, false, leg, 1, 1, 1, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
    }
    if (slot > 0 || spidersShown_ > 0) world_.flushFlyerInstances();
    spidersShown_ = slot;
    static const bool kLog = std::getenv("V2_SPIDER_LOG") != nullptr;   // a TEST knob: the nearest web's spider, ~2 a second
    if (kLog && frameTick_ % 30 == 0 && !websNear_.empty()) {
        const auto sp = spiders_.find({websNear_[0].k, websNear_[0].i});
        if (sp != spiders_.end())
            std::printf("[spider] cell (%.1f, %.1f) facing (%d, %d), %s, %zu cells to go%c", double(sp->second.u),
                        double(sp->second.v), sp->second.fu, sp->second.fv,
                        sp->second.falling ? "FALLING" : sp->second.wait > 0.0f ? "resting" : "walking", sp->second.path.size(), 10),
                std::fflush(stdout);
    }
}

void ForestApp::breakWebsAlong(const Vec3 &a, const Vec3 &b) {
    if (websNear_.empty()) return;
    const Vec3 d = b - a;
    const float len = length(d);
    if (len < 1e-4f) return;
    const Vec3 u = d * (1.0f / len);
    // (each web near: its middle within the segment's reach first -- a web is a few metres across -- then the 10 cm
    //  march strikeWeb uses, within 15 cm of its silk)
    for (size_t q = 0; q < websNear_.size();) {
        const TreeStream::Web &w = websNear_[q];
        const Vec3 mid(w.x, a.y, w.z);
        const float along = std::clamp(dot(Vec3(w.x - a.x, 0.0f, w.z - a.z), Vec3(u.x, 0.0f, u.z)), 0.0f, len);
        const Vec3 closest = a + u * along;
        if ((closest.x - mid.x) * (closest.x - mid.x) + (closest.z - mid.z) * (closest.z - mid.z) > 25.0f) { ++q; continue; }
        bool hit = false;
        for (float t = 0.0f; t <= len && !hit; t += 0.1f) hit = TreeStream::webHolds(w, a + u * t, 0.15f);
        if (hit) {
            breakWebAt(q);   // (erases it from websNear_ -- q now names the next one)
            continue;
        }
        ++q;
    }
}

bool ForestApp::strikeWeb() {
    if (websNear_.empty()) return false;
    const Vec3 dir = forward();
    float reach = swingReachM(dir);
    if (lastSwing_.hit) reach = std::min(reach, length(lastSwing_.point - pos_) + 0.1f);   // nearer than what it hit
    // march the crosshair's ray (10 cm steps) -- the first web it passes within 15 cm of
    for (float d = 0.2f; d <= reach; d += 0.1f) {
        const Vec3 p = pos_ + dir * d;
        for (size_t q = 0; q < websNear_.size(); ++q)
            if (TreeStream::webHolds(websNear_[q], p, 0.15f)) {
                breakWebAt(q);
                return true;
            }
    }
    return false;
}

// THE FOLIAGE AND THE FLOWERS TAKE A BLOW (user 2026-11-23: "my fists do nothing either.. make them hittable" -> "all
// foilage and flowers should be hittable"): a fern, a huckleberry, beargrass, a flower -- the flower layer, which no swing
// could find -- in front of whatever the swing struck, within its reach: knocked out (TreeStream::cutPlant), the leaves'
// sound, the blow spent on it
bool ForestApp::plantSwing(const Vec3 &from, const Vec3 &dir, float within, Swing *sw) {
    if (!clip_.ok || !sw) return false;
    Solid so;
    float d = 0.0f;
    if (!trees_.plantAlong(from, dir, within, &so, &d)) return false;
    if (sw->hit && d >= sw->dist) return false;
    world_.decorateStreamSolid(so);   // (a bitten one: its own carved voxels)
    Swing s;
    s.hit = true;
    s.kind = Swing::Trunk;
    s.solid = so;
    s.eye = from;
    s.dir = dir;
    s.reach = d + 2.0f;   // (through the plant: the carve walks the ray to its voxels)
    s.soft = true;
    s.anyTool = true;     // a bush takes any tool -- see toolTakes
    s.foliage = true;     // ...and sounds of leaves, not of the tool's stone (as a cave's fern -- Swing::foliage)
    s.material = mat::AIR;
    s.dist = d;
    s.point = from + dir * d;
    *sw = s;
    return true;
}

bool ForestApp::strikePlant() {
    if (!clip_.ok) return false;
    const Vec3 dir = forward();
    float reach = swingReachM(dir);
    if (lastSwing_.hit) reach = std::min(reach, length(lastSwing_.point - pos_) + 0.1f);   // nearer than what it hit
    Vec3 at{0.0f, 0.0f, 0.0f};
    float d = 0.0f;
    if (!trees_.cutPlant(world_, pos_, dir, reach, &at, &d)) return false;
    toolSfx_.leafAt(1.0f);
    if (opt_.swingLog) std::printf("v2: swing knocked out a plant %.2f m off at (%.1f %.1f %.1f)%c", double(d), at.x, at.y, at.z, 10);
    return true;
}

bool ForestApp::tillGround() {
    if (held_.takes() != Takes::Earth) return false;
    if (!lastSwing_.hit || lastSwing_.kind != Swing::Ground) return false;
    const size_t n = world_.till(lastSwing_.point, kTillRadiusM, simMs_ * 0.001);
    if (!n) return false;
    // ...AND THE GRASS ON IT GOES NOW, not when the pool next re-picks (TreeStream::grassCut)
    if (clip_.ok)
        trees_.grassCut(world_, clip_.originX + double(lastSwing_.point.x), clip_.originZ + double(lastSwing_.point.z),
                        kTillRadiusM + 0.08f);
    // THE SHOVEL'S DIRT TAKE (user 2026-09-24: "also when the hoe tills
    // dirt/grass as well") -- only once a column has turned, so a hoe on
    // ground it has already been over stays silent.
    toolSfx_.soil();
    if (opt_.swingLog) {
        std::printf("v2: [f%d] tilled %zu columns at (%.1f, %.1f, %.1f), %zu still turned\n",
                    frameTick_, n, lastSwing_.point.x, lastSwing_.point.y,
                    lastSwing_.point.z, world_.tilledCount());
        std::fflush(stdout);
    }
    return true;
}

bool ForestApp::pickFruit() {
    if (appleTool_ < 0 && orangeTool_ < 0) return false;
    Vec3 at{0.0f, 0.0f, 0.0f};
    float missed = -1.0f;
    const int kind = world_.takeFruitAlong(pos_, forward(), kFruitReachM, &at, &missed);
    if (kind < 0) {
        // WHY IT MISSED, WHEN THERE WAS SOMETHING TO MISS. "picking fruit
        // is not working" was reported twice, and from in front of the
        // screen a pick that finds nothing and a pick that is never called
        // look the same. This says which: silence means no fruit was in
        // range at all, a number means the aim was off by that much.
        if (missed >= 0.0f) {
            std::printf("v2: no fruit taken -- nearest was %.2f m off the aim (gate %.2f)\n",
                        double(missed), double(kFruitAimM));
            std::fflush(stdout);
        }
        return false;
    }
    // WHICH FRUIT, BY THE ORDER loadFruit REGISTERED THEM -- apple then
    // orange, which is fruit.json's own order and the order the two kit
    // slots are added in. Both halves read the same list, so they cannot
    // drift apart without the file changing under them.
    const int slot = (kind == 1) ? orangeTool_ : appleTool_;
    if (slot < 0) return false;
    const Tool &t = held_.tool(slot);
    if (t.models.empty()) return false;
    // -- STRAIGHT INTO THE HAND, NOT ONTO THE GROUND ------------------
    //
    // (user 2026-09-17: "when the player right clicks on a apple or orange,
    //  the model appears in the right hand".)
    //
    // THE DROP WAS THE WRONG HALF OF THE MECHANIC. Spilling made the pick
    // identical to the wheat: the fruit flew out, landed, and was absorbed
    // a second later by walking over it. That is right for something you
    // CUT off a plant and leave lying, and wrong for something you PICK --
    // it is already in your hand, and putting it on the floor first is a
    // detour the player then has to chase.
    //
    // give() AND THEN select(), because give only takes the hand when the
    // hand is empty -- see its note, which is the rule that stops walking
    // over a pick from swapping out the axe you are mid-swing with. A pick
    // is deliberate and aimed, so it is one of the few things allowed to
    // override that.
    // -- IT FLIES IN; IT DOES NOT TELEPORT ----------------------------
    //
    // (user 2026-09-17: "have the item smoothly go to the players hand
    //  position".)
    //
    // See Drops::grabFrom. The kit slot is handed over when it ARRIVES, by
    // the same loop that pays out a dropped axe you walked over -- so this
    // function no longer gives anything, it only starts the journey.
    //
    // AND IT IS SELECTED ON ARRIVAL, which give() alone will not do: give
    // only takes the hand when the hand is empty, and a pick is deliberate.
    // The slot is remembered rather than acted on, because the hand must
    // not change until the fruit is actually in it.
    if (!drops_.grabFrom(slot, t.models[0], t.sx, t.sy, t.sz, at)) {
        // The drop band is full. Fall back to the old instant hand-over
        // rather than losing the fruit -- the flight is the polish, the
        // fruit is the mechanic.
        held_.give(slot);
        held_.select(slot);
        held_.spendEatPress();
        std::printf("v2: %s picked (no drop slot -- straight to hand)\n", t.name);
        std::fflush(stdout);
        return true;
    }
    selectOnArrive_ = slot;
    // -- AND THE PRESS THAT PICKED IS NOT ALSO A BITE -----------------
    //
    // (user: "if Im holding an apple/orange in hand, then right click to
    //  pick up another one from a tree, it eats the fruit.")
    //
    // BOTH CLAIMS LIVE ON THE RIGHT BUTTON and they are read in two
    // different places: the pick is an EVENT (this function, off
    // ButtonDown) and the bite is POLLED in processInput a moment later in
    // the same frame. So one press reached both -- it picked the fruit off
    // the tree AND started a 900 ms bite on the one already in the hand.
    //
    // spendEatPress is exactly the primitive for it: wantEat opens a bite
    // on the RISING EDGE only, so marking the edge as already spent means
    // this press cannot open one. Release and press again to eat, which is
    // the behaviour a fruit in the hand should have had all along.
    //
    // -- AND IT HAS TO BE SPENT *HERE*, NOT ON ARRIVAL -----------------
    //
    // The arrival path in app_frame.inl already calls spendEatPress, and
    // that is why this was thought fixed on 2026-09-17. It is not the same
    // moment: grabFrom starts a 360 ms FLIGHT, so arrival is a third of a
    // second after the button went down. Poll-time is now.
    //
    // With an EMPTY hand that gap is harmless -- there is no food to bite,
    // wantEat falls out on holdingFood() and the press is spent by the time
    // the fruit lands. With a fruit ALREADY IN HAND there is something to
    // bite on the press frame, so the bite opens immediately and the
    // arrival's spend lands 360 ms into a 900 ms mouthful it cannot stop.
    // That is the whole difference between the two reports, and it is why
    // the earlier fix looked complete.
    //
    // THE FALLBACK BRANCH ABOVE ALREADY DID THIS -- the instant hand-over
    // taken when the drop band is full -- which is why this only showed
    // with a drop slot free, i.e. very nearly always.
    held_.spendEatPress();
    std::printf("v2: %s picked at (%.1f, %.1f, %.1f) -- in hand\n", t.name, at.x, at.y, at.z);
    std::fflush(stdout);
    return true;
}

// [\]: THE GAME AS IT OPENS (see app_spawn.inl) -- the first session's spawn, full bars, the bare hand and an empty
// voxel memory, every discovery to make again, the clock at the start time with the weather's from zero (no snow lying,
// the sky clear), and no campfire standing.
// ...AND THE WORLD AS THE DATA HAS IT (user 2026-10-21: "can you reset this as well? only apply this to developer and
// run.bat"): every dig, turned bed and seed undone (ClipGround::clearEdits), every felled or cut tree, bush, rock, web
// and mushroom standing again (TreeStream::forgetWork -- the regions stream back in round you, nearest first).
void ForestApp::resetToFirstBoot() {
    if (!clip_.ok || world_.levelOn() || deathAtMs_ >= 0.0 || travelT0_ >= 0.0) return;   // (not mid-death or mid-jump)
    // where it opens: /home itself (user 2026-10-31, see HomeSpot) -- the command's own path, so the two cannot drift
    // apart; the players' build (no /home) at its start, home 2 facing south
    if (!opt_.playerBuild) {
        player_.fly = false;
        runCommand("home");
    } else if (pickFirstSpawn(/*exact=*/true)) {
        player_.fly = false;
        teleportTo(opt_.camX, opt_.camZ);
        yaw_ = opt_.yaw;
        pitch_ = 0.0f;
    }
    vitals_.reset(player_.pos);
    // the kit: the bare arm alone (app_load's opening kit), nothing in the voxel memory
    int bareSlot = -1;
    for (int i = 0; i < held_.count(); ++i) {
        if (held_.tool(i).bare >= 0) bareSlot = i;
        else held_.stow(i);
    }
    if (bareSlot >= 0) held_.select(bareSlot);
    if (rodKit()) giveRodKit();   // ...the fishing rod and the spear on run.bat / developer.bat (user 2026-10-24)
    for (int k = 0; k < kVoxKinds; ++k) world_.setVoxMem(k, 0);
    // the discoveries, every one to make again (the banner up now goes too)
    achFired_.clear();
    achLabel_.clear();
    achAtMs_ = -1.0;
    // the clock and the weather from the top
    clock_.tday = opt_.timeOfDay;
    clock_.cycleSpeed = opt_.cycleSpeed;
    clock_.paused = false;
    clock_.days = 0.0f;
    snowWeatherClock_ = 0.0f;
    snowWeatherWas_ = snowOn_ = false;
    snowLain_ = 0.0f;
    if (snowSky_ > 0.0f && snowSkyBaseCut_ >= 0.0f) {   // (the overcast put straight back, not eased)
        if (clouds_.available() && clouds_.filled() && clouds_.cut != snowSkyBaseCut_) {
            clouds_.cut = snowSkyBaseCut_;
            clouds_.rebuild();
        }
        world_.sky.sunScale = snowSkyBaseSun_;
        applySun(true);
    }
    snowSky_ = 0.0f;
    campfires_.clear();
    const size_t dug = clip_.editColumns(), worked = trees_.ok ? trees_.workedCount() : 0;
    clip_.clearEdits();
    if (trees_.ok) trees_.forgetWork();
    world_.clearLoose(physics_);   // every felled tree, stump, chunk and loose body -- falling or lying
    drops_.clearAll();             // ...and every item on the ground
    bees_.clearAll();              // ...and every bee, an angry swarm too (the hives send theirs out again, calm)
    bees_.publish(world_, kBeeSlot0);
    drops_.publish(world_);
    if (physics_.available()) rebuildGroundPatch();
    tracer_.resetHistory();
    parrotNote_ = "a fresh start";
    parrotNoteAtMs_ = simMs_;
    std::printf("v2: reset -- a fresh start at %.0f, %.0f, %02d:%02d (%zu dug columns and %zu worked plants undone)%c",
                double(clip_.originX + player_.pos.x), double(clip_.originZ + player_.pos.z), int(opt_.timeOfDay * 24.0f),
                int(opt_.timeOfDay * 1440.0f) % 60, dug, worked, 10);
    std::fflush(stdout);
}

void ForestApp::loadBuildHouse() {
    // ONLY run.bat's (--build-mode), never a players' build
    // ...AND THE PLAYERS' BUILD SINCE 2026-11-01 (user: "put the cabin in the player build"): it stands where the shipped
    // game/assets/build/houses.txt says (housesFile) -- [B] still places none there, and nothing is saved
    // ...NOT AT ALL 2026-10-27 to 10-29 (user: "remove the cottage from the b keybind"); THE CABIN SINCE (user
    // 2026-10-29: "take cabin.vox in downloads... and put it on the b keybind to place" -- a fire lookout on a stone
    // foundation, flattened by tools/flatten_vox.py into game/assets/build/cabin.vox). V2_BUILD_COTTAGE=1: the cottage.
    if (!opt_.buildMode && !opt_.playerBuild) return;
    const bool cottage = std::getenv("V2_BUILD_COTTAGE") != nullptr;
    const char *houseName = cottage ? "cottage" : "cabin";
    const std::string houseFile = std::string("game/assets/build/") + houseName + ".vox";
    VoxModel mo;
    std::string err;
    if (!voxLoad(v2::asset(houseFile), &mo, &err)) {
        std::printf("  build: %s did not load (%s) -- [B] has nothing to place%c", houseFile.c_str(), err.c_str(), 10);
        return;
    }
    HouseKind lookout;
    if (!addHouseKind(mo, houseName, kStructureFootVox, &lookout)) {
        std::printf("  build: the %s did not load as a model -- [B] has nothing to place%c", houseName, 10);
        return;
    }
    houseKinds_.assign(1, lookout);
    buildKind_ = 0;
    houseModel_ = lookout.model, houseSx_ = lookout.sx, houseSy_ = lookout.sy, houseSz_ = lookout.sz;
    houseColTop_ = lookout.colTop;
    houseSnowModel_ = lookout.snowModel, houseSnowSy_ = lookout.snowSy;
    findHouseSpot(world_.flyerVoxels(houseModel_));
    // ...AND THE COZY LOG CABIN, the wheel's second (see houseKinds_): on a stone foundation 10 voxels high (user
    // 2026-11-02: "put stone foundation under the cabin. make it 10 voxels high") -- 2 of them go in
    if (!cottage) {
        VoxModel cm;
        std::string cerr;
        HouseKind cozy;
        if (voxLoad(v2::asset("game/assets/build/cozy_cabin.vox"), &cm, &cerr) && addHouseKind(cm, "cozy cabin", 2, &cozy)) {
            loadHouseDoor(&cozy, "game/assets/build/cozy_cabin_door.vox", "game/assets/build/cozy_cabin_door.txt");
            houseKinds_.push_back(cozy);
            std::printf("  build: cozy cabin %d x %d x %d voxels%s -- the wheel in [B]%c", cozy.sx, cozy.sy, cozy.sz,
                        cozy.snowModel >= 0 ? " (+ its snow)" : "", 10);
        } else {
            std::printf("  build: no cozy cabin (cozy_cabin.vox: %s)%c", cerr.c_str(), 10);
        }
    }
    // ...AND A MAP'S OWN BUILDINGS (user 2026-11-11, Washington Pass on earth.bat: "make the buildings more detailed.
    // also there are no doors. the player cant go inside the buildings"): V2_HOUSE_KINDS names a file of kinds,
    // "name|model.vox|footVox|door.vox|door.txt" a line (the door's two optional), appended from index 2 on -- the
    // launcher's V2_HOUSES_FILE stands them (tools/wapass_buildings.py writes both). Hollow models with rooms: the walk
    // goes in through the doorways, each front door swings on LMB (loadHouseDoor)
    if (const char *kf = std::getenv("V2_HOUSE_KINDS"); kf && *kf) {
        while (houseKinds_.size() < 2) houseKinds_.push_back(houseKinds_.front());   // (the indices the file counts from)
        if (FILE *f = std::fopen(v2::asset(kf).c_str(), "r")) {
            char line[1024];
            while (std::fgets(line, sizeof line, f)) {
                if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
                std::string s(line);
                while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
                std::vector<std::string> fl;
                for (size_t a = 0;;) {
                    const size_t b = s.find('|', a);
                    fl.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
                    if (b == std::string::npos) break;
                    a = b + 1;
                }
                if (fl.size() < 2) continue;
                VoxModel km;
                std::string kerr;
                HouseKind kk;
                const int foot = fl.size() >= 3 ? std::atoi(fl[2].c_str()) : 0;
                if (!voxLoad(v2::asset(fl[1]), &km, &kerr) || !addHouseKind(km, fl[0], foot, &kk)) {
                    std::printf("  build: map building %s did not load (%s)%c", fl[0].c_str(), kerr.c_str(), 10);
                    continue;
                }
                if (fl.size() >= 5) loadHouseDoor(&kk, fl[3], fl[4]);
                houseKinds_.push_back(kk);
                std::printf("  build: map building %d, %s, %d x %d x %d voxels%s%c", int(houseKinds_.size()) - 1, fl[0].c_str(),
                            kk.sx, kk.sy, kk.sz, kk.doorModel >= 0 ? " with its door" : "", 10);
            }
            std::fclose(f);
        } else {
            std::printf("  build: V2_HOUSE_KINDS %s did not open%c", kf, 10);
        }
    }
    // ...AND THE AXE ON ITS TABLE (see houseAxeModel_) -- the cabin's only
    if (!cottage) {
        VoxModel am;
        std::string aerr;
        int at[3] = {0, 0, 0};
        FILE *af = std::fopen(v2::asset("game/assets/build/cabin_axe.txt").c_str(), "r");
        bool placed = false;
        if (af) {
            char line[256];
            while (!placed && std::fgets(line, sizeof line, af))
                placed = line[0] != '#' && std::sscanf(line, "%d %d %d", &at[0], &at[1], &at[2]) == 3;
            std::fclose(af);
        }
        if (placed && voxLoad(v2::asset("game/assets/build/cabin_axe.vox"), &am, &aerr)) {
            houseAxeModel_ = world_.addFlyerModel(am, "cabin axe", &houseAxeSx_, &houseAxeSy_, &houseAxeSz_, false, 0);
            houseAxeAt_[0] = at[0], houseAxeAt_[1] = at[1], houseAxeAt_[2] = at[2];
            std::printf("  build: the cabin's axe on its table, %dx%dx%d at voxel %d %d %d%c", houseAxeSx_, houseAxeSy_, houseAxeSz_,
                        at[0], at[1], at[2], 10);
        } else {
            std::printf("  build: no axe on the cabin's table (cabin_axe.vox / .txt: %s)%c", placed ? aerr.c_str() : "no place", 10);
        }
    }
    std::printf("  build: %s %d x %d x %d voxels%s -- [B] to place%c", houseName, houseSx_, houseSy_, houseSz_,
                houseSnowModel_ >= 0 ? " (+ its snow)" : "", 10);
    loadHouses();   // (and the ones you put down last time -- saveHouses)
}

// ONE BUILDING FOR [B] (see houseKinds_): the model with its voxels KEPT -- the hologram is drawn from them
// (setBuildModel) and the walls are them (houseSolids); exact colours (matchTol 0), as the campfire's: it has its own
// table -- each column's top, and its snow copy
bool ForestApp::addHouseKind(const VoxModel &mo, const std::string &name, int footVox, HouseKind *k) {
    *k = HouseKind{};
    k->name = name;
    k->footVox = footVox;
    k->model = world_.addFlyerModel(mo, name, &k->sx, &k->sy, &k->sz, /*keepVoxels=*/true, 0);
    if (k->model < 0) return false;
    const std::vector<uint8_t> &v = world_.flyerVoxels(k->model);
    if (v.size() != size_t(k->sx) * size_t(k->sy) * size_t(k->sz)) return false;
    const size_t plane = size_t(k->sx) * size_t(k->sz);
    k->colTop.assign(plane, 0);
    for (int y = 0; y < k->sy; ++y)
        for (size_t q = 0; q < plane; ++q)
            if (v[q + size_t(y) * plane] != 0) k->colTop[q] = int16_t(y + 1);
    // ...AND ITS SNOW (user 2026-10-21: "let snow land and accumulate on the blue cottage just like everything else"):
    // the trees' dressed copy -- up to 3 voxels of snow on every roof, sill and step the sky sees -- drawn in place of
    // the bare one; its snow voxels come with the ground's cover a voxel at a time, as a tree's do (treeSnowHidden, the
    // house slots' treeFlags bit 16 -- World::setFlyerInstance). The hologram and the walls stay the bare one
    // ITS PALETTE MAY BE FULL -- the cabin's: all 255 entries authored, 126 of them used -- and the dresser takes the
    // snow's three colours from free ones: three no voxel wears are freed in a copy first
    VoxModel room = mo;
    {
        bool used[256] = {};
        for (uint8_t e : room.m) used[e] = true;
        for (int e = 255, freed = 0; e >= 1 && freed < 3; --e)
            if (!used[e] && room.pal[size_t(e - 1)][3]) room.pal[size_t(e - 1)][3] = 0, ++freed;
    }
    const VoxModel snowy = treeSnowDressed(room, 0x5A0D0000u, 3);
    int sx = 0, sy = 0, sz = 0;
    const size_t forcedWas = world_.forcedColour_.size();
    forceTreeSnowColours(world_);
    // (avoidFoliage TRUE, as the bare one's -- user 2026-10-30, a video of the placed cabin: "the roof is artifacting":
    //  false let the shingles' browns take a pine's foliage entries of the same colour, and foliage is drawn
    //  see-through, so the roof stood as a checkerboard of holes; the snow's own colours are forced either way)
    const int m = snowy.sx > 0 ? world_.addFlyerModel(snowy, name + " snow", &sx, &sy, &sz, false, 0, /*avoidFoliage=*/true) : -1;
    world_.forcedColour_.resize(forcedWas);
    if (m >= 0 && sx == k->sx && sz == k->sz && sy >= k->sy) k->snowModel = m, k->snowSy = sy;
    else std::printf("  build: the %s's snow did not load -- it stays bare%c", name.c_str(), 10);
    return true;
}

Vec3 ForestApp::houseCornerAt(float x, float z) {
    const HouseKind &bk = houseKinds_[size_t(buildKind_)];
    const float w = float(bk.sx) * VOXEL_M, d = float(bk.sz) * VOXEL_M;
    // ON THE GROUND GRID (as the rocks are): the local origin is on it
    const float x0 = std::floor((x - 0.5f * w) / VOXEL_M) * VOXEL_M, z0 = std::floor((z - 0.5f * d) / VOXEL_M) * VOXEL_M;
    // NOTHING FLOATS: the LOWEST ground under the footprint, every metre and its edges -- on a slope the high side's
    // foundation goes into the hill rather than the low side's standing on air. (It was the middle column's ground
    // before the terrain rip.)
    const WalkWorld g = groundWorld();
    float low = 1e30f;
    const int nu = int(std::ceil(w)) + 1, nv = int(std::ceil(d)) + 1;
    for (int a = 0; a <= nu; ++a)
        for (int b = 0; b <= nv; ++b) {
            const float px = x0 + std::min(w - 0.5f * VOXEL_M, std::max(0.5f * VOXEL_M, w * float(a) / float(nu)));
            const float pz = z0 + std::min(d - 0.5f * VOXEL_M, std::max(0.5f * VOXEL_M, d * float(b) / float(nv)));
            low = std::min(low, walkGroundM(g, px, pz));
        }
    // THE WHOLE FOUNDATION STANDS, ITS FOOT 5 VOXELS IN THE GROUND (user 2026-10-04: "give me all of the foundation and
    // push it down like 5 voxels into the sand") -- and the wheel's lift on top
    // (each building its own depth -- HouseKind::footVox: the lookout's 5, the cozy cabin's 1)
    return Vec3(x0, low - float(bk.footVox) * VOXEL_M + float(buildLiftVox_) * VOXEL_M, z0);
}

// RUN.BAT'S BARREL IN THE LOOKOUT (user 2026-11-19: "on run.bat you can find the tower with the barrel and axe on the table.
// can you port in that version into my earth.bat"): Tahoe's tower (voxelbit-houses-dev.txt: corner -7309.20, 10154.70, base
// 1039.85) has barrel 1 standing on its floor at -7305.55, 10157.45, 1061.00 (voxelbit-barrels-dev.txt, the same datum,
// turn 0) -- 3.65 m in, 2.75 m across, 21.15 m up from the corner. Every lookout put down gets that barrel there
static constexpr double kTowerBarrelDx = 3.65, kTowerBarrelDz = 2.75;
static constexpr float kTowerBarrelDy = 21.15f;
static bool nearTowerSpot(double bx, double bz, float by, int kind, double hx, double hz, float hy) {
    return kind == 0 && std::abs(bx - (hx + kTowerBarrelDx)) < 0.3 && std::abs(bz - (hz + kTowerBarrelDz)) < 0.3 &&
           std::abs(by - (hy + kTowerBarrelDy)) < 0.6f;
}
void ForestApp::addTowerBarrel(const House &h) {
    if (h.kind != 0 || barrelModel_[0] < 0) return;
    const auto isTowerBarrel = [](const PlacedBarrel &b, const House &hh) {
        return nearTowerSpot(b.wx, b.wz, b.y, b.kind, hh.wx, hh.wz, hh.baseY);
    };
    const auto towerBarrel = [](const House &hh) {
        PlacedBarrel b;
        b.wx = hh.wx + kTowerBarrelDx, b.wz = hh.wz + kTowerBarrelDz;
        b.y = hh.baseY + kTowerBarrelDy;
        b.yaw = 0.0f, b.kind = 0;
        b.onGround = false;   // (on the cabin's floor: it stays where it was put)
        return b;
    };
    for (const PlacedBarrel &b : barrels_)
        if (isTowerBarrel(b, h)) return;
    if (int(barrels_.size()) >= kBarrelSlots - 1) closeBarrel(), barrels_.erase(barrels_.begin());   // (the oldest goes)
    barrels_.push_back(towerBarrel(h));
    barrelDirty_ = true;
    saveBarrels();
}
void ForestApp::dropTowerBarrel(const House &h) {
    if (h.kind != 0) return;
    const auto isTowerBarrel = [](const PlacedBarrel &b, const House &hh) {
        return nearTowerSpot(b.wx, b.wz, b.y, b.kind, hh.wx, hh.wz, hh.baseY);
    };
    for (size_t i = 0; i < barrels_.size(); ++i)
        if (isTowerBarrel(barrels_[i], h) && barrels_[i].items.empty()) {   // (one with things stored in it stays)
            closeBarrel();
            barrels_.erase(barrels_.begin() + ptrdiff_t(i));
            barrelDirty_ = true;
            saveBarrels();
            return;
        }
}

// NO TREE THROUGH A [B] BUILDING (user 2026-11-19: "theres a tree in the towers steps... remove that tree"): its footprint,
// grown kHouseTreeClearM every way so a crown beside it cannot reach into its stairs, is a no-place mask for the streamed
// trees and plants -- the bridges' own (TreeStream::addNoPlace; the regions already filled are filled again without them).
// Put on as it is put down or loaded, taken off when it is undone
void ForestApp::houseClearTrees(const House &h, bool on) {
    constexpr float kHouseTreeClearM = 3.0f;
    const HouseKind &k = houseKind(h);
    const int g = int(std::lround(kHouseTreeClearM / VOXEL_M));
    const int64_t i0 = int64_t(std::floor(h.wx / VOXEL_M)) - g, j0 = int64_t(std::floor(h.wz / VOXEL_M)) - g;
    if (!on) {
        trees_.removeNoPlace(i0, j0);
        return;
    }
    const int w = k.sx + 2 * g, d = k.sz + 2 * g;
    trees_.removeNoPlace(i0, j0);   // (never twice over one spot)
    trees_.addNoPlace(i0, j0, w, d, std::vector<uint8_t>(size_t(w) * size_t(d), 1));
}

void ForestApp::placeHouse() {
    if (houseModel_ < 0) return;
    if (int(houses_.size()) >= kHouseSlots) {   // (the oldest goes)
        if (houses_.front().hurt) housesGone_.push_back(houses_.front().hurt);
        houses_.erase(houses_.begin());
    }
    House h;
    h.wx = (clip_.ok ? clip_.originX : 0.0) + double(buildCorner_.x);
    h.wz = (clip_.ok ? clip_.originZ : 0.0) + double(buildCorner_.z);
    h.baseY = buildCorner_.y;
    h.kind = buildKind_;
    houses_.push_back(h);
    housesRedo_.clear();   // (a new placement: nothing left to redo)
    housesDirty_ = true;
    saveHouses();
    addTowerBarrel(h);   // (run.bat's barrel on its floor -- towerBarrel)
    houseClearTrees(h, true);   // (and no tree through it)
}

bool ForestApp::undoHouse() {
    if (houses_.empty()) return false;
    if (houses_.back().hurt) housesGone_.push_back(houses_.back().hurt);   // (a chip may stand on its voxels)
    housesRedo_.push_back(houses_.back());   // (kept for Ctrl+Shift+Z: where it stood, its bites, its door)
    dropTowerBarrel(houses_.back());   // (its barrel with it -- unless something is stored in it)
    houseClearTrees(houses_.back(), false);   // (the trees may stand there again)
    houses_.pop_back();
    housesDirty_ = true;
    saveHouses();
    return true;
}

// CTRL+SHIFT+Z PUTS IT BACK (user 2026-11-02: "also give me a ctrl + shift + z to redo something"): the newest undone house
// up again where it stood, as it was -- undo after redo after undo, as far back as the undos went
bool ForestApp::redoHouse() {
    if (housesRedo_.empty()) return false;
    if (int(houses_.size()) >= kHouseSlots) {   // (the oldest goes, as a placement's)
        if (houses_.front().hurt) housesGone_.push_back(houses_.front().hurt);
        houses_.erase(houses_.begin());
    }
    houses_.push_back(housesRedo_.back());
    housesRedo_.pop_back();
    addTowerBarrel(houses_.back());
    houseClearTrees(houses_.back(), true);
    housesDirty_ = true;
    saveHouses();
    return true;
}

void ForestApp::findHouseSpot(const std::vector<uint8_t> &v) {
    houseSpotOk_ = false;
    const int sx = houseSx_, sy = houseSy_, sz = houseSz_;
    const size_t plane = size_t(sx) * size_t(sz);
    auto at = [&](int x, int y, int z) {
        return x >= 0 && z >= 0 && y >= 0 && x < sx && z < sz && y < sy && v[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane] != 0;
    };
    // the top floor: the highest layer more than half solid
    int yf = -1;
    for (int y = sy - 1; y >= 0 && yf < 0; --y) {
        size_t n = 0;
        for (size_t k = 0; k < plane; ++k) n += v[k + size_t(y) * plane] != 0;
        if (n * 2 > plane) yf = y;
    }
    if (yf < 0) return;
    constexpr int kHead = 19, kEye = 16, kBody = 3;   // voxels: headroom, the eye, the body's reach each way
    const int dx4[4] = {1, -1, 0, 0}, dz4[4] = {0, 0, 1, -1};
    const float yaw4[4] = {90.0f, -90.0f, 180.0f, 0.0f};   // +x east, -x west, +z south, -z north (yaw = atan2(x, -z))
    float best = -1e30f;
    for (int z = kBody; z < sz - kBody; ++z)
        for (int x = kBody; x < sx - kBody; ++x) {
            bool ok = true;
            for (int c = -kBody; c <= kBody && ok; ++c)
                for (int r = -kBody; r <= kBody && ok; ++r) {
                    if (!at(x + r, yf, z + c)) ok = false;
                    for (int h = 1; h <= kHead && ok; ++h) ok = !at(x + r, yf + h, z + c);
                }
            if (!ok) continue;
            // ...ON THE PLATFORM (user 2026-10-31: "the spawn points is still putting me on the stairs in the cabin instead
            // of the platform when typing /home"): the open deck round the top room -- out past the room's wall, under the
            // eaves, the rail in front. It was a spot INSIDE the room, a step back from a window, and the best of those
            // stood at the stairwell's mouth. Now: a cell with the room's wall at its back (low, 0.4-0.8 m up: the posts
            // between the deck's rails are not walls) and, the other way, the floor running out to the deck's edge and
            // nothing at the eye to the model's edge -- the view
            for (int d = 0; d < 4; ++d) {
                int back = 0;   // the room's wall behind, within 2 m (the deck is 1.2 m wide)
                for (int s = 1; s <= 20 && !back; ++s)
                    for (int h = yf + 4; h <= yf + 8 && !back; ++h)
                        if (at(x - dx4[d] * s, h, z - dz4[d] * s)) back = s;
                if (!back) continue;
                int edge = 0;   // the deck's edge in front (the rail's foot), within 3 m
                for (int s = 1; s <= 30 && !edge; ++s)
                    if (!at(x + dx4[d] * s, yf, z + dz4[d] * s)) edge = s;
                if (!edge) continue;
                // ...THE OUTSIDE EDGE: no floor again out to the model's edge (the stairwell's hole ends the floor too, and
                // its far side has floor -- the first try of this rule faced the stairs from inside the room)
                bool outside = true;
                for (int s = edge;; ++s) {
                    const int px = x + dx4[d] * s, pz = z + dz4[d] * s;
                    if (px < 0 || pz < 0 || px >= sx || pz >= sz) break;
                    if (at(px, yf, pz)) { outside = false; break; }
                }
                if (!outside) continue;
                // ...and nothing at the knee on the way there (a room's wall is solid to 1.1 m; the rail's posts stand on
                // the deck's last cells) -- a spot in the room facing a window, its floor running on out of the door, is not
                // on the deck
                bool open = true;
                for (int s = 1; s < edge - 2 && open; ++s)
                    for (int h = yf + 4; h <= yf + 8 && open; ++h)
                        if (at(x + dx4[d] * s, h, z + dz4[d] * s)) open = false;
                if (!open) continue;
                bool clear = true;
                for (int s = 1; clear; ++s) {
                    const int px = x + dx4[d] * s, pz = z + dz4[d] * s;
                    if (px < 0 || pz < 0 || px >= sx || pz >= sz) break;
                    if (at(px, yf + kEye, pz) || at(px, yf + kEye - 3, pz) || at(px, yf + kEye + 3, pz)) clear = false;
                }
                if (!clear) continue;
                // centred across the deck (the wall to the edge), in its side's middle; the east side a little ahead (the
                // view the old spot faced)
                const float lat = d < 2 ? std::fabs(float(z) - 0.5f * float(sz)) : std::fabs(float(x) - 0.5f * float(sx));
                const float score = -std::fabs(float(back - edge)) - 0.25f * lat + (d == 0 ? 2.0f : 0.0f);
                if (score > best) {
                    best = score;
                    houseSpotX_ = (float(x) + 0.5f) * VOXEL_M, houseSpotZ_ = (float(z) + 0.5f) * VOXEL_M;
                    houseSpotYaw_ = yaw4[d];
                }
            }
        }
    // ...EXACTLY WHERE THE USER SAID (user 2026-10-31: "spawn me at 888 1428 1967 exactly on spawn"): the coords readout's
    // local 888, 1967 under the cabin's origin (-8192, 8192) -- world -7304.0, 10159.0, the placed cabin's corner
    // (-7309.2, 10154.7) + 5.2, 4.3 m -- the eye at 1428 (feet on the top floor, 21.1 m up), facing east as before. Taken
    // whenever that cell is floor with headroom; the platform search above stays for any other cabin model
    {
        constexpr float kUserX = 5.2f, kUserZ = 4.3f, kUserYaw = 90.0f;
        const int ux = int(kUserX / VOXEL_M), uz = int(kUserZ / VOXEL_M);
        bool ok = at(ux, yf, uz);
        for (int h = 1; h <= kHead && ok; ++h) ok = !at(ux, yf + h, uz);
        if (ok) best = 1e30f, houseSpotX_ = kUserX, houseSpotZ_ = kUserZ, houseSpotYaw_ = kUserYaw;
    }
    if (best <= -1e29f) return;
    houseSpotY_ = float(yf + 1) * VOXEL_M;
    houseSpotOk_ = true;
    std::printf("  build: its spawn %.1f, %.1f m in, on the floor %.1f m up, facing %.0f\n", double(houseSpotX_),
                double(houseSpotZ_), double(houseSpotY_), double(houseSpotYaw_));
}

bool ForestApp::cabinSpot(const House &h, Vec3 *feet, float *yaw) const {
    if (!houseSpotOk_ || h.kind != 0) return false;   // (the lookout's spot: the cozy cabin has none)
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    *feet = Vec3(float(h.wx - ox) + houseSpotX_, h.baseY + houseSpotY_, float(h.wz - oz) + houseSpotZ_);
    *yaw = houseSpotYaw_;
    return true;
}

// (THE PLAYERS' BUILD READS THE SHIPPED ONE -- the developer's cabin, copied: game/assets/build/houses.txt -- and never
//  writes it; see loadBuildHouse)
static std::string housesFile(bool player = false) {
    // ...OR A LAUNCHER'S OWN (user 2026-11-08, fps.bat's forest map: the logging camp's lookouts and cabins, written by
    // engine/tools/arcade_compose.py --buildings): V2_HOUSES_FILE, a full path -- read for the map's buildings, and where
    // [B] saves on that map, so run.bat's own cabins file is never touched
    if (const char *e = std::getenv("V2_HOUSES_FILE"); e && *e) return std::string(e);
    if (player) return v2::asset("game/assets/build/houses.txt");
    const char *base = std::getenv("LOCALAPPDATA");
    return base && *base ? std::string(base) + "\\voxelbit-houses-dev.txt" : std::string();
}

void ForestApp::saveHouses() {
    const std::string path = housesFile();
    if (path.empty() || opt_.playerSaves) return;
    std::string keep;
    if (FILE *f = std::fopen(path.c_str(), "rb")) {   // every other place's houses
        char line[256];
        while (std::fgets(line, sizeof line, f)) {
            char name[128] = {};
            if (std::sscanf(line, "%127s", name) == 1 && place().name != name) keep += line;
        }
        std::fclose(f);
    }
    for (const House &h : houses_) {
        char line[160];
        // (...and which building: its kind's index, a line without one is the lookout -- houseKinds_)
        std::snprintf(line, sizeof line, "%s %.2f %.2f %.2f %.3f %d\n", place().name.c_str(), h.wx, h.wz, double(h.baseY),
                      clip_.ok ? double(clip_.demTiles().datum) : kLegacyTahoeDatumAsl, h.kind);   // (its datum -- loadHouses)
        keep += line;
    }
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        std::fputs(keep.c_str(), f);
        std::fclose(f);
    }
}

void ForestApp::loadHouses() {
    const std::string path = housesFile(opt_.playerSaves);
    FILE *f = path.empty() || houseModel_ < 0 ? nullptr : std::fopen(path.c_str(), "rb");
    if (!f) return;
    // ...EACH ON THE DATUM IT WAS SAVED ON (user 2026-10-31, the canyon merged into Tahoe took the datum 514.7 m down:
    // world y is metres over it, so a house's base moves by the difference) -- a line without one is tahoe80N..Q's
    char line[256];
    while (std::fgets(line, sizeof line, f)) {
        char name[128] = {};
        House h;
        double datum = kLegacyTahoeDatumAsl;
        if (std::sscanf(line, "%127s %lf %lf %f %lf %d", name, &h.wx, &h.wz, &h.baseY, &datum, &h.kind) < 4) continue;
        if (h.kind < 0 || h.kind >= int(houseKinds_.size())) h.kind = 0;
        if (clip_.ok) h.baseY += float(datum - double(clip_.demTiles().datum));
        if (place().name == name && int(houses_.size()) < kHouseSlots) {
            houses_.push_back(h);
            houseClearTrees(h, true);
        }
    }
    std::fclose(f);
    if (!houses_.empty()) {
        housesDirty_ = true;
        std::printf("  build: %zu %s(s) standing where you left them (%s)%c", houses_.size(), "cabin", path.c_str(), 10);
    }
}

// The newest cabin this map keeps, as loadHouses will put it up -- read straight off its file, because a launch picks
// where to start (pickHomeSpawn) before the cabins are loaded: /home goes to that cabin, so the ground streams in there
bool ForestApp::savedCabin(double *wx, double *wz) const {
    if (!opt_.buildMode && !opt_.playerBuild) return false;   // (loadBuildHouse's: run.bat's, and the players' shipped one)
    // (a launcher's own buildings -- V2_HOUSES_FILE, fps.bat's camp -- are the MAP's, not a home: the spawn stays the
    //  place's own, spawn A)
    if (const char *e = std::getenv("V2_HOUSES_FILE"); e && *e) return false;
    const std::string path = housesFile(opt_.playerSaves);
    FILE *f = path.empty() ? nullptr : std::fopen(path.c_str(), "rb");
    if (!f) return false;
    bool got = false;
    int n = 0;
    char line[256];
    while (std::fgets(line, sizeof line, f)) {
        char name[128] = {};
        double x = 0.0, z = 0.0, y = 0.0, datum = 0.0;
        int kind = 0;
        const int got6 = std::sscanf(line, "%127s %lf %lf %lf %lf %d", name, &x, &z, &y, &datum, &kind);
        if (got6 < 3 || place().name != name) continue;
        // (the last lookout loadHouses keeps -- lookoutHouse(); a cozy cabin is no /home)
        if (n++ < kHouseSlots && kind == 0) *wx = x, *wz = z, got = true;
    }
    std::fclose(f);
    return got;
}

void ForestApp::tickHouses() {
    if (houseModel_ < 0 || bootLoading_) return;
    const bool swapped = pumpHouseMeshes();   // (a struck house's new mesh, when it is made)
    tickHouseDoors();                         // (the cozy cabins' doors, swinging)
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    // ...AND AGAIN WHEN THE LOCAL FRAME RE-BASES (2026-10-30: the houses kept between launches -- loadHouses -- were put
    // up at load, under the origin before the spawn's; the frame moved and they stood kilometres off, out of sight)
    static double shownOx = 1e300, shownOz = 1e300;
    // ...AND ONCE MORE THE NEXT FRAME (user 2026-10-30: "the tower is still not rendering correctly. it should render
    // like everything else"): an instance's motion is where it is less where it was LAST PUBLISHED (World::place), and a
    // house is published only on a change -- after a re-base that was "it moved 4096 m", kept every frame after, and Ray
    // Reconstruction threw its history away every frame (the tower alone shimmered and crawled). The second publish, in
    // the same place, sets it back to still
    static int settle = 0;
    if (ox != shownOx || oz != shownOz) housesDirty_ = true, shownOx = ox, shownOz = oz, settle = 2;
    else if (settle > 0 && --settle == 0) housesDirty_ = true;
    // ...AND WHEN A SNOWFALL STARTS TO LIE OR HAS MELTED (user 2026-11-25: "the cabin too" -- see publishHouses' snowy):
    // the cabins change copies then
    {
        static bool wasSnowy = false;
        const bool snowy = snowLain_ > 0.0f;
        if (snowy != wasSnowy) housesDirty_ = true, wasSnowy = snowy;
    }
    // ...AND AFTER A STRUCK HOUSE'S MESH IS SWAPPED IN (user 2026-10-30: "when hitting the house, it started to shimmer"):
    // the same settling publish, so its motion is still again
    if (swapped) settle = 2;
    // ...AND A FEW TIMES MORE IN THE FIRST SECONDS: a house put up on the first frame (loaded) was lost to the band's
    // first builds -- one placed at frame 40 stood (the campfires redraw every flame frame, so never met it)
    static int ticks = 0;
    ++ticks;
    if (ticks == 30 || ticks == 120 || ticks == 300) housesDirty_ = true;
    // A TEST TRACE, ONCE (2026-10-30, user: "the tower is still not rendering correctly. it should render like everything
    // else"): any of the cabin's entries whose material GLOWS -- a flyer hit is the one kind allowed to emit, so a colour
    // that fell on a spark's, ember's or bulb's id lights up
    static bool glowChecked = false;
    if (!glowChecked && std::getenv("V2_HOUSE_GLOW")) {
        glowChecked = true;
        const std::vector<uint8_t> *ids = world_.flyerEntryIds(houseSnowModel_ >= 0 ? houseSnowModel_ : houseModel_);
        const std::vector<uint8_t> &v = world_.flyerVoxels(houseModel_);
        bool used[256] = {};
        for (uint8_t e : v) used[e] = true;
        int glow = 0, n = 0;
        for (int e = 1; ids && e < 256 && e < int(ids->size()); ++e) {
            if (!used[e]) continue;
            ++n;
            const uint8_t id = (*ids)[size_t(e)];
            bool hot = uint32_t(id) == tracer_.bulbMtl;
            for (const auto &em : tracer_.emitters) hot = hot || (em.mtl >= 0.0f && int(em.mtl + 0.5f) == int(id));
            for (int k = 0; k < 5; ++k) hot = hot || (world_.behaviourMtl(k) != 0 && world_.behaviourMtl(k) == id);
            if (hot) ++glow, std::printf("houseglow: entry %d -> id %d GLOWS\n", e, int(id));
        }
        std::printf("houseglow: %d of %d used entries on a glowing material\n", glow, n);
        std::fflush(stdout);
    }
    if (std::getenv("V2_HOUSE_GLOW") && !houses_.empty() && (shotFrames_ % 60) == 0) {   // (the same test: its motion)
        const Vec3 mv = world_.flyerMotion(kHouseSlot0);
        std::printf("housemotion: frame %d moved (%.2f, %.2f, %.2f) m\n", shotFrames_, double(mv.x), double(mv.y), double(mv.z));
        std::fflush(stdout);
    }
    if (!housesDirty_) return;
    housesDirty_ = false;
    houseAxesDirty_ = true;   // (the axes on their tables with them -- tickHouseAxes)
    if (std::getenv("V2_HOUSE_LOG"))
        std::printf("houses: %zu published under origin %.0f %.0f (frame %d)\n", houses_.size(), ox, oz, shotFrames_), std::fflush(stdout);
    // the snowy copy when it loaded: the same footprint, its snow on top, so it stands on the same bottom corner
    static const bool kBare = std::getenv("V2_HOUSE_BARE") != nullptr;   // (a TEST: the bare model, no snow copy)
    const int n = int(houses_.size());
    for (int i = 0; i < kHouseSlots; ++i) {
        if (i < n) {
            const House &h = houses_[size_t(i)];
            const HouseKind &k = houseKind(h);   // (each its own building)
            // ...ONLY OVER THE SNOW LINE (user 2026-11-19, the lookout's roof on Diablo at ~720 m, a white speckle down one
            // slope: "on the roof of the cabin... there seems to be some artifacting... this has been a long standing issue"):
            // the snow-dressed copy was worn everywhere, snow or none; now only where its roof stands over the place's
            // snow line (ASL = the datum + its local height + its own height), else the bare model
            const double datumAsl = clip_.ok ? double(clip_.demTiles().datum) : kLegacyTahoeDatumAsl;
            // ...OR WHILE A SNOWFALL LIES ANYWHERE (user 2026-11-25, a cabin in the valley bare in the falling snow: "the
            // cabin too"): its snow voxels then come with the ground's cover, a voxel at a time, as the trees' do
            const bool snowy = k.snowModel >= 0 && !kBare &&
                               (snowLain_ > 0.0f ||
                                datumAsl + double(h.baseY) + double(k.sy) * double(VOXEL_M) >= double(place().snowLineAsl));
            const int model = snowy ? k.snowModel : k.model;
            const int sy = snowy ? k.snowSy : k.sy;
            // (a struck one: its own carved copy, bare -- the snow-dressed copy is the untouched model's)
            const bool own = h.hurt && h.hurt->model >= 0;
            const int hm = own ? h.hurt->model : model, hsy = own ? k.sy : sy;
            const float hh = 0.5f * float(hsy) * VOXEL_M;
            const Vec3 mid(float(h.wx - ox) + 0.5f * float(k.sx) * VOXEL_M, h.baseY + hh, float(h.wz - oz) + 0.5f * float(k.sz) * VOXEL_M);
            world_.publishProp(kHouseSlot0 + i, true, hm, k.sx, hsy, k.sz, mid, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));
        } else if (i < housesShown_) {
            world_.publishProp(kHouseSlot0 + i, false, houseModel_, houseSx_, houseSy_, houseSz_, pos_, Vec3(1, 0, 0),
                               Vec3(0, 1, 0), Vec3(0, 0, 1));
        }
    }
    housesShown_ = n;
}

// -- THE AXE ON THE CABIN'S TABLE (see houseAxeModel_) -------------------------------------------------------------------
// its middle in the world, local metres: the cabin's corner + its corner in the cabin's voxels + half its size
Vec3 ForestApp::houseAxeMid(const House &h) const {
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    return Vec3(float(h.wx - ox) + (float(houseAxeAt_[0]) + 0.5f * float(houseAxeSx_)) * VOXEL_M,
                h.baseY + (float(houseAxeAt_[1]) + 0.5f * float(houseAxeSy_)) * VOXEL_M,
                float(h.wz - oz) + (float(houseAxeAt_[2]) + 0.5f * float(houseAxeSz_)) * VOXEL_M);
}

// on the tables (re-published with the cabins, tickHouses), and the one flying: up off the table and round into the hand
// over kAxeFlyMs on a lifted arc, turning from lying flat to the hand's way up -- then the stone axe is in the hand
void ForestApp::tickHouseAxes() {
    if (houseAxeModel_ < 0) return;
    // (the smoother, longer glide down into the view's corner with the hand's swap started early -- user 2026-11-01,
    //  "the animation is cut" -- was taken back the same night: "revert the recent axe to hand change")
    constexpr double kAxeFlyMs = 520.0;
    const int n = std::min(int(houses_.size()), kHouseAxeSlots);
    if (houseAxeFly_.house >= 0) {
        const int i = houseAxeFly_.house;
        const float u = float(std::clamp((simMs_ - houseAxeFly_.t0) / kAxeFlyMs, 0.0, 1.0));
        // (BACK to the table, hand -> table: the same arc and turn run the other way -- e from 1 to 0 -- so it leaves the hand
        //  standing and lands lying flat, exactly the table's own frame, where the table's draw takes over)
        const bool back = houseAxeFly_.back;
        const float ue = back ? 1.0f - u : u;
        const float e = ue * ue * (3.0f - 2.0f * ue);
        const Vec3 f = forward();
        const Vec3 fr = normalize(cross(f, Vec3(0.0f, 1.0f, 0.0f))), fu = cross(fr, f);
        const Vec3 fflat = normalize(Vec3(f.x, 0.0f, f.z));
        // (the hand's place, low on the right -- where the inventory's items fly to: tickCraft)
        const Vec3 to = player_.eyePosition() + fflat * 0.9f + fr * 0.45f - fu * 0.5f;
        const Vec3 at = houseAxeFly_.from + (to - houseAxeFly_.from) * e + Vec3(0.0f, 0.35f * sinf(3.14159265f * u), 0.0f);
        // its frame: lying on the table (the model's own axes) -> standing in the hand (its long side up the view, its
        // flat face towards you), each axis blended and squared up again
        const Vec3 r = normalize(Vec3(1.0f, 0.0f, 0.0f) * (1.0f - e) + fu * e);
        Vec3 in = normalize(Vec3(0.0f, 0.0f, 1.0f) * (1.0f - e) + fr * e);
        const Vec3 up = normalize(cross(in, r));
        in = cross(r, up);
        if (i < n) world_.publishProp(kHouseAxeSlot0 + i, u < 1.0f, houseAxeModel_, houseAxeSx_, houseAxeSy_, houseAxeSz_, at, r, up, in);
        if (u >= 1.0f && back) {   // (on the table again: its own draw, the same frame it landed in)
            houseAxeFly_ = HouseAxeFlight{};
            if (i < int(houses_.size())) houses_[size_t(i)].axeTaken = false;
            houseAxesDirty_ = true;
            toolSfx_.knock();
            std::printf("v2: the cabin's axe is back on its table%c", 10);
            std::fflush(stdout);
            tickHouseAxes();   // (this frame -- no frame without it)
            return;
        }
        if (u >= 1.0f) {
            houseAxeFly_ = HouseAxeFlight{};
            toolSfx_.pickedUp();
            for (int t = 0; t < held_.count(); ++t)
                if (std::string(held_.tool(t).name) == "stone axe") {
                    held_.give(t);
                    held_.select(t);
                    held_.shown = true;
                    break;
                }
            std::printf("v2: the cabin's axe is in the hand%c", 10);
            std::fflush(stdout);
        }
        return;
    }
    if (!houseAxesDirty_ && n == houseAxesShown_) return;
    houseAxesDirty_ = false;
    for (int i = 0; i < kHouseAxeSlots; ++i) {
        const bool show = i < n && !houses_[size_t(i)].axeTaken && houses_[size_t(i)].kind == 0;   // (the lookout's table)
        if (show || i < houseAxesShown_)
            world_.publishProp(kHouseAxeSlot0 + i, show, houseAxeModel_, houseAxeSx_, houseAxeSy_, houseAxeSz_,
                               i < n ? houseAxeMid(houses_[size_t(i)]) : pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));
    }
    houseAxesShown_ = n;
}

// LEFT CLICK ON IT: the crosshair's ray against each table's axe (its box, a few cm of slack -- it is one voxel thin),
// within 4 m; it leaves the table for the hand (tickHouseAxes)
int ForestApp::houseAxeUnderCrosshair(bool taken, float slackM) const {
    if (houseAxeModel_ < 0) return -1;
    const Vec3 eye = player_.eyePosition(), dir = forward();
    const float half[3] = {0.5f * float(houseAxeSx_) * VOXEL_M + slackM, 0.5f * float(houseAxeSy_) * VOXEL_M + slackM,
                           0.5f * float(houseAxeSz_) * VOXEL_M + slackM};
    int best = -1;
    float bestT = 4.0f;
    for (int i = 0; i < std::min(int(houses_.size()), kHouseAxeSlots); ++i) {
        if (houses_[size_t(i)].axeTaken != taken || houses_[size_t(i)].kind != 0) continue;
        const Vec3 rel = eye - houseAxeMid(houses_[size_t(i)]);
        const float o[3] = {rel.x, rel.y, rel.z}, d[3] = {dir.x, dir.y, dir.z};
        float t0 = 0.0f, t1 = bestT;
        bool hit = true;
        for (int a = 0; a < 3 && hit; ++a) {
            if (fabsf(d[a]) < 1e-6f) {
                hit = o[a] >= -half[a] && o[a] <= half[a];
                continue;
            }
            float ta = (-half[a] - o[a]) / d[a], tb = (half[a] - o[a]) / d[a];
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta), t1 = std::min(t1, tb);
            hit = t0 <= t1;
        }
        if (hit && t0 < bestT) bestT = t0, best = i;
    }
    return best;
}

bool ForestApp::pickUpHouseAxe() {
    if (houseAxeModel_ < 0 || houseAxeFly_.house >= 0) return false;
    const int best = houseAxeUnderCrosshair(false, 0.06f);
    if (best < 0) return false;
    houses_[size_t(best)].axeTaken = true;
    houseAxeFly_.house = best, houseAxeFly_.t0 = simMs_, houseAxeFly_.from = houseAxeMid(houses_[size_t(best)]);
    toolSfx_.uiHover();
    std::printf("v2: the cabin's axe off its table%c", 10);
    std::fflush(stdout);
    return true;
}

// RIGHT CLICK ON ITS EMPTY PLACE WITH THE STONE AXE IN HAND (see HouseAxeFlight::back): within 4 m, the place's box with a
// hand's slack (the axe is not there to aim at -- the table top under it is); the axe leaves the hand as Q's drop takes
// it and glides back (tickHouseAxes). False: not the axe in hand, or no empty place on the crosshair
bool ForestApp::putBackHouseAxe() {
    if (houseAxeModel_ < 0 || houseAxeFly_.house >= 0 || !held_.ready() || !held_.carrying()) return false;
    const int sel = held_.selected();
    if (std::string(held_.tool(sel).name ? held_.tool(sel).name : "") != "stone axe") return false;
    const int i = houseAxeUnderCrosshair(true, 0.18f);
    if (i < 0) return false;
    if (held_.dropSelected() < 0) return false;   // (out of the hand -- the wheel moves on, as Q's)
    // (from the hand's place, the very point the pick-up flew to -- tickHouseAxes' `to`)
    houseAxeFly_.house = i, houseAxeFly_.t0 = simMs_, houseAxeFly_.from = houseAxeMid(houses_[size_t(i)]);
    houseAxeFly_.back = true;
    toolSfx_.uiHover();
    std::printf("v2: the cabin's axe on its way back to its table%c", 10);
    std::fflush(stdout);
    return true;
}

// -- THE COZY CABIN'S DOOR (see HouseKind::doorModel) ------------------------------------------------------------------
void ForestApp::loadHouseDoor(HouseKind *k, const std::string &voxFile, const std::string &txtFile) {
    int at[3] = {0, 0, 0};
    bool placed = false;
    if (FILE *f = std::fopen(v2::asset(txtFile).c_str(), "r")) {
        char line[256];
        while (!placed && std::fgets(line, sizeof line, f))
            placed = line[0] != '#' && std::sscanf(line, "%d %d %d", &at[0], &at[1], &at[2]) == 3;
        std::fclose(f);
    }
    VoxModel dm;
    std::string err;
    if (!placed || !voxLoad(v2::asset(voxFile), &dm, &err)) {
        std::printf("  build: the %s has no door (%s: %s)%c", k->name.c_str(), voxFile.c_str(), placed ? err.c_str() : "no place", 10);
        return;
    }
    k->doorModel = world_.addFlyerModel(dm, k->name + " door", &k->doorSx, &k->doorSy, &k->doorSz, false, 0);
    if (k->doorModel < 0) return;
    for (int a = 0; a < 3; ++a) k->doorAt[a] = at[a];
    // ...SHUT, THE WALK MEETS IT: the cabin's voxels with the door's box filled back in
    const std::vector<uint8_t> &v = world_.flyerVoxels(k->model);
    const size_t plane = size_t(k->sx) * size_t(k->sz);
    k->closedVol = v;
    k->closedColTop = k->colTop;
    for (int y = at[1]; y < std::min(k->sy, at[1] + k->doorSy); ++y)
        for (int z = at[2]; z < std::min(k->sz, at[2] + k->doorSz); ++z)
            for (int x = at[0]; x < std::min(k->sx, at[0] + k->doorSx); ++x) {
                const size_t q = size_t(x) + size_t(z) * size_t(k->sx);
                k->closedVol[q + size_t(y) * plane] = 1;
                k->closedColTop[q] = std::max<int16_t>(k->closedColTop[q], int16_t(y + 1));
            }
    std::printf("  build: the %s's door, %d x %d x %d at voxel %d %d %d -- LMB opens it%c", k->name.c_str(), k->doorSx,
                k->doorSy, k->doorSz, at[0], at[1], at[2], 10);
}

// its frame now: the hinge on the door's inside left edge, the door turned in about it by doorAngle (0: in its frame, the
// model's own axes)
void ForestApp::houseDoorFrame(const House &h, Vec3 *mid, Vec3 *r, Vec3 *in) const {
    const HouseKind &k = houseKind(h);
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const float w = float(k.doorSx) * VOXEL_M, hgt = float(k.doorSy) * VOXEL_M, d = float(k.doorSz) * VOXEL_M;
    const Vec3 hinge(float(h.wx - ox) + float(k.doorAt[0]) * VOXEL_M, h.baseY + float(k.doorAt[1]) * VOXEL_M,
                     float(h.wz - oz) + float(k.doorAt[2]) * VOXEL_M + d);
    const float c = std::cos(h.doorAngle), s = std::sin(h.doorAngle);
    *r = Vec3(c, 0.0f, s);     // its width, swung from +x round toward +z: into the room
    *in = Vec3(-s, 0.0f, c);   // r x up
    *mid = hinge + *r * (0.5f * w) - *in * (0.5f * d) + Vec3(0.0f, 0.5f * hgt, 0.0f);
}

// LEFT CLICK ON A DOOR (user 2026-11-02: "make the door in the cabin be able to be opened by left clicking on it" ... "then
// left click again to close"): the crosshair's ray against each door's box as it stands now, within 5 m -- and an open
// one's doorway too (its box shut): swung in against the wall, the door is out of the way of a click from the porch
bool ForestApp::toggleHouseDoor() {
    const Vec3 eye = player_.eyePosition(), dir = forward();
    int best = -1;
    float bestT = 5.0f;
    for (size_t j = 0; j < houses_.size() * 2; ++j) {
        const size_t i = j / 2;
        const HouseKind &k = houseKind(houses_[i]);
        if (k.doorModel < 0 || (j % 2 == 1 && !houses_[i].doorOpen)) continue;
        House shut = houses_[i];
        if (j % 2 == 1) shut.doorAngle = 0.0f;   // (the doorway)
        Vec3 mid, ax[3];
        houseDoorFrame(shut, &mid, &ax[0], &ax[2]);
        ax[1] = Vec3(0.0f, 1.0f, 0.0f);
        const float half[3] = {0.5f * float(k.doorSx) * VOXEL_M + 0.03f, 0.5f * float(k.doorSy) * VOXEL_M + 0.03f,
                               0.5f * float(k.doorSz) * VOXEL_M + 0.05f};
        const Vec3 rel = eye - mid;
        float t0 = 0.0f, t1 = bestT;
        bool hit = true;
        for (int a = 0; a < 3 && hit; ++a) {
            const float o = rel.x * ax[a].x + rel.y * ax[a].y + rel.z * ax[a].z;
            const float dd = dir.x * ax[a].x + dir.y * ax[a].y + dir.z * ax[a].z;
            if (fabsf(dd) < 1e-6f) {
                hit = o >= -half[a] && o <= half[a];
                continue;
            }
            float ta = (-half[a] - o) / dd, tb = (half[a] - o) / dd;
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta), t1 = std::min(t1, tb);
            hit = t0 <= t1;
        }
        if (hit && t0 < bestT) bestT = t0, best = int(i);
    }
    if (best < 0) return false;
    House &h = houses_[size_t(best)];
    h.doorOpen = !h.doorOpen;
    houseDoorsDirty_ = true;
    Swing s;   // (a knock of wood)
    s.hit = true, s.kind = Swing::Trunk;
    toolSfx_.blow(Takes::Wood, s);
    std::printf("v2: the %s's door %s%c", houseKind(h).name.c_str(), h.doorOpen ? "opens" : "shuts", 10);
    std::fflush(stdout);
    return true;
}

// each door eased to where it is going (a quarter turn in kDoorSwingMs, smoothstepped), drawn while it moves, when one is
// put up or taken away, when the origin re-bases -- and once more the frame after (World::place's motion)
void ForestApp::tickHouseDoors() {
    static double lastMs = simMs_;
    const float dt = float(std::clamp(simMs_ - lastMs, 0.0, 100.0));
    lastMs = simMs_;
    const int n = std::min(int(houses_.size()), kHouseDoorSlots);
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    if (ox != houseDoorOx_ || oz != houseDoorOz_) houseDoorOx_ = ox, houseDoorOz_ = oz, houseDoorsDirty_ = true;
    if (housesDirty_) houseDoorsDirty_ = true;   // (the houses publish this frame: their doors with them)
    bool moving = false;
    for (int i = 0; i < n; ++i) {
        House &h = houses_[size_t(i)];
        const float want = h.doorOpen ? kDoorOpenRad : 0.0f;
        if (h.doorAngle == want) continue;
        const float step = kDoorOpenRad * dt / float(kDoorSwingMs);
        h.doorAngle = want > h.doorAngle ? std::min(want, h.doorAngle + step) : std::max(want, h.doorAngle - step);
        moving = true;
    }
    if (!moving && !houseDoorsDirty_ && houseDoorSettle_ == 0 && n == houseDoorsShown_) return;
    houseDoorSettle_ = moving || houseDoorsDirty_ ? 1 : 0;
    houseDoorsDirty_ = false;
    for (int i = 0; i < kHouseDoorSlots; ++i) {
        const bool has = i < n && houseKind(houses_[size_t(i)]).doorModel >= 0;
        if (has) {
            const House &h = houses_[size_t(i)];
            const HouseKind &k = houseKind(h);
            // (the angle eased: a smoothstep of how far round it is)
            House eased = h;
            const float u = h.doorAngle / kDoorOpenRad;
            eased.doorAngle = kDoorOpenRad * u * u * (3.0f - 2.0f * u);
            Vec3 mid, r, in;
            houseDoorFrame(eased, &mid, &r, &in);
            world_.publishProp(kHouseDoorSlot0 + i, true, k.doorModel, k.doorSx, k.doorSy, k.doorSz, mid, r, Vec3(0, 1, 0), in,
                               false);
        } else if (i < houseDoorsShown_) {
            world_.publishProp(kHouseDoorSlot0 + i, false, houseModel_, houseSx_, houseSy_, houseSz_, pos_, Vec3(1, 0, 0),
                               Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        }
    }
    world_.flushFlyerInstances();
    houseDoorsShown_ = n;
}

void ForestApp::houseSolid(const House &h, Solid *s) const {
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const HouseKind &k = houseKind(h);
    const float hx = 0.5f * float(k.sx) * VOXEL_M, hz = 0.5f * float(k.sz) * VOXEL_M;
    const float tx = float(h.wx - ox), tz = float(h.wz - oz);
    // A BUILDING: you stand on its floors and its walls stop you, voxel by voxel -- the level's own recipe
    // (World::levelSolid)
    *s = Solid{};
    s->interior = true;
    s->standable = true;
    s->cx = tx + hx;
    s->cz = tz + hz;
    s->hx = hx;
    s->hz = hz;
    s->top = h.baseY + float(k.sy) * VOXEL_M;
    const bool shut = k.doorModel >= 0 && !h.doorOpen && !k.closedColTop.empty();   // (its door in the way -- houseVol)
    s->col = h.hurt ? h.hurt->colTop.data() : shut ? k.closedColTop.data() : k.colTop.data();
    s->msx = int16_t(k.sx);
    s->msz = int16_t(k.sz);
    s->vol = houseVol(h);
    s->vsy = int16_t(k.sy);
    s->yaw = 0;
    s->tx = tx;
    s->tz = tz;
    s->baseY = h.baseY;
}

const uint8_t *ForestApp::houseVol(const House &h) const {
    if (h.hurt) return h.hurt->ids.data();
    const HouseKind &k = houseKind(h);
    if (k.doorModel >= 0 && !h.doorOpen && k.closedVol.size() == size_t(k.sx) * size_t(k.sy) * size_t(k.sz))
        return k.closedVol.data();   // (shut: its door is a wall too)
    const std::vector<uint8_t> &v = world_.flyerVoxels(k.model);
    return v.size() == size_t(k.sx) * size_t(k.sy) * size_t(k.sz) ? v.data() : nullptr;
}

void ForestApp::houseSolids(std::vector<Solid> *out, float reachM, const Vec3 *at) {
    if (houseModel_ < 0 || houses_.empty()) return;
    const Vec3 c = at ? *at : player_.pos;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    for (const House &h : houses_) {
        if (!houseVol(h)) continue;
        const float hx = 0.5f * float(houseKind(h).sx) * VOXEL_M, hz = 0.5f * float(houseKind(h).sz) * VOXEL_M;
        const float tx = float(h.wx - ox), tz = float(h.wz - oz);
        // (the footprint's nearest point within reach)
        const float dx = std::max(0.0f, std::fabs(c.x - (tx + hx)) - hx);
        const float dz = std::max(0.0f, std::fabs(c.z - (tz + hz)) - hz);
        if (dx * dx + dz * dz > reachM * reachM) continue;
        Solid s;
        houseSolid(h, &s);
        out->push_back(s);
    }
}

// A PLACED [B] HOUSE UNDER THE FEET (user 2026-10-30: "play wooden footsteps when walking in the cabin and on the stairs"):
// its own voxels a step under the feet, within a voxel round them -- the floor, a stair, the deck.
// OFF THE GROUND, A WIDER LOOK (user 2026-10-30: "sometimes there are dirt sounds when walking on the stairs"): mid-stride on
// a flight the feet ride up to a riser over the tread, or over the gap between two treads, and the tight look found nothing
// and fell through to the dirt -- so with the feet clear of the terrain, any of its voxels 0.8 m under them and two round
// them is the wood; only on the ground is it the ground's
bool ForestApp::houseUnderfoot(const Vec3 &at) const {
    if (houseModel_ < 0 || houses_.empty()) return false;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const bool offGround = !clip_.ok || at.y > clip_.topAt(at.x, at.z) + 0.3f;
    const int down = offGround ? 8 : 1, side = offGround ? 2 : 1;
    for (const House &h : houses_) {
        const uint8_t *hv = houseVol(h);
        if (!hv) continue;
        const int hsx = houseKind(h).sx, hsy = houseKind(h).sy, hsz = houseKind(h).sz;   // (its own)
        const size_t plane = size_t(hsx) * size_t(hsz);
        const int lx = int(std::floor((double(at.x) + ox - h.wx) / double(VOXEL_M)));
        const int lz = int(std::floor((double(at.z) + oz - h.wz) / double(VOXEL_M)));
        const int ly = int(std::lround((at.y - h.baseY) / VOXEL_M)) - 1;   // the voxel under the feet
        if (lx < -side || lz < -side || lx >= hsx + side || lz >= hsz + side || ly < 0 || ly - down >= hsy)
            continue;
        for (int y = ly - down; y <= ly; ++y)
            for (int c = -side; c <= side; ++c)
                for (int r = -side; r <= side; ++r) {
                    const int x = lx + r, z = lz + c;
                    if (x >= 0 && z >= 0 && y >= 0 && x < hsx && z < hsz && y < hsy &&
                        hv[size_t(x) + size_t(z) * size_t(hsx) + size_t(y) * plane] != 0)
                        return true;
                }
    }
    return false;
}

// -- A TOOL AT THE CABIN (user 2026-10-30: "let the player damage the cabin with the axe. the axe should take chunks out
// just like trees") ----------------------------------------------------------------------------------------------------
// THE SWING'S RAY THROUGH ITS VOXELS, after the swing's own (as caveSwing's through a cave's): nearer than what that
// found -- or the house itself, which the walk's solid made a "rock" of -- it is the house, a Swing::Trunk (wood: the
// axe takes it, the hand too, its chips wood), and houseHit_ says which voxel of which
void ForestApp::houseSwing(Swing *s) { houseSwingFrom(s, pos_, forward(), swingReachM(forward())); }

// (the swing's and a round's: the first [B] house voxel on the ray within reach -- houseHit_ set, *s a Trunk hit on it)
void ForestApp::houseSwingFrom(Swing *s, const Vec3 &eye, const Vec3 &dir, float reach) {
    houseHit_ = HouseHit{};
    if (houseModel_ < 0 || houses_.empty()) return;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    for (size_t hi = 0; hi < houses_.size(); ++hi) {
        const House &h = houses_[hi];
        const uint8_t *v = houseVol(h);
        if (!v) continue;
        const int sx = houseKind(h).sx, sy = houseKind(h).sy, sz = houseKind(h).sz;
        // the eye in the house's voxels
        const double ex = (double(eye.x) + ox - h.wx) / double(VOXEL_M);
        const double ey = double(eye.y - h.baseY) / double(VOXEL_M);
        const double ez = (double(eye.z) + oz - h.wz) / double(VOXEL_M);
        const double reachV = double(reach) / double(VOXEL_M);
        if (ex < -reachV || ez < -reachV || ey < -reachV || ex > sx + reachV || ez > sz + reachV || ey > sy + reachV) continue;
        int vx = int(std::floor(ex)), vy = int(std::floor(ey)), vz = int(std::floor(ez));
        const int stx = dir.x > 0.0f ? 1 : -1, sty = dir.y > 0.0f ? 1 : -1, stz = dir.z > 0.0f ? 1 : -1;
        const double kInf = 1e30;
        const double ax = std::fabs(dir.x) < 1e-9f ? kInf : 1.0 / std::fabs(double(dir.x));
        const double ay = std::fabs(dir.y) < 1e-9f ? kInf : 1.0 / std::fabs(double(dir.y));
        const double az = std::fabs(dir.z) < 1e-9f ? kInf : 1.0 / std::fabs(double(dir.z));
        double tx = ax == kInf ? kInf : (dir.x > 0.0f ? double(vx) + 1.0 - ex : ex - double(vx)) * ax;
        double ty = ay == kInf ? kInf : (dir.y > 0.0f ? double(vy) + 1.0 - ey : ey - double(vy)) * ay;
        double tz = az == kInf ? kInf : (dir.z > 0.0f ? double(vz) + 1.0 - ez : ez - double(vz)) * az;
        double t = 0.0;
        for (int guard = 0; guard < 4096 && t <= reachV; ++guard) {
            if (vx >= 0 && vy >= 0 && vz >= 0 && vx < sx && vy < sy && vz < sz &&
                v[size_t(vx) + size_t(vz) * size_t(sx) + size_t(vy) * size_t(sx) * size_t(sz)] != 0) {
                const float dist = float(t) * VOXEL_M;
                // (the walk's solid of this same house can be what the swing met, a hair nearer or farther)
                if (s->hit && dist > s->dist + 0.05f) break;
                *s = Swing{};
                s->hit = true;
                s->kind = Swing::Trunk;
                s->dist = dist;
                s->point = eye + dir * dist;
                houseSolid(h, &s->solid);
                s->eye = eye, s->dir = dir, s->reach = reach;
                houseHit_.on = true, houseHit_.house = int(hi), houseHit_.x = vx, houseHit_.y = vy, houseHit_.z = vz;
                houseHit_.point = s->point;
                break;
            }
            if (tx <= ty && tx <= tz) t = tx, tx += ax, vx += stx;
            else if (ty <= tz) t = ty, ty += ay, vy += sty;
            else t = tz, tz += az, vz += stz;
        }
    }
}

// -- THE CABIN'S BARREL AND BENCH GO WITH ITS FLOOR, AND ITS STUBS BREAK WITH IT (user 2026-12-13) ----------------------
// ("the barrel and crafting bench are left floating. attach them to the floor of the cabin. when the cabin breaks so should
//  the barrel and the bench" -- a picture: both hanging in the sky where the lookout's room had been. Then: "when the cabin
//  breaks into chunks, let the bottom peices that are in the ground that were left behind also break into chunks" -- the
//  legs' and the stairs' stubs standing in the dirt.)
// NOTHING IS PINNED TO ANYTHING. When the floor under a prop comes away, the prop becomes a rigid body of its own voxels
// where it is drawn, standing ON that floor -- the solver carries it down with it, bodies meet bodies -- and it is on the
// same clock as the cabin's own body (spawnSeveredBody: severed, kBreakAfterMs), so it breaks into chunks as the cabin does.
// THE STUBS (houseCollapse): when a collapse takes away more of the house than stands above the ground after it, every
// piece still standing above the ground comes away too, as a body of its own on that clock -- they break with the cabin.
// The buried rows stay: under the terrain they are not seen, and a body born inside the ground is thrown out of it.

// a model's own voxels (x + z*sx + y*sx*sz) turned to the world's axes as the prop is drawn -- its x along `right`, its z
// along `into`, each rounded to the nearest axis -- as a body's grid, its ids through flyerId
static std::vector<uint8_t> propGrid(const World &w, int model, int sx, int sy, int sz, Vec3 right, Vec3 into, int *gx, int *gz) {
    const auto axis = [](const Vec3 &v) {
        return std::fabs(v.x) >= std::fabs(v.z) ? Vec3(v.x >= 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f)
                                                : Vec3(0.0f, 0.0f, v.z >= 0.0f ? 1.0f : -1.0f);
    };
    right = axis(right), into = axis(into);
    const bool along = std::fabs(right.x) > 0.5f;   // (its x along the world's x)
    *gx = along ? sx : sz, *gz = along ? sz : sx;
    const std::vector<uint8_t> &v = w.flyerVoxels(model);
    std::vector<uint8_t> g;
    if (sx <= 0 || sy <= 0 || sz <= 0 || v.size() != size_t(sx) * size_t(sy) * size_t(sz)) return g;
    g.assign(size_t(*gx) * size_t(sy) * size_t(*gz), mat::AIR);
    for (int y = 0; y < sy; ++y)
        for (int z = 0; z < sz; ++z)
            for (int x = 0; x < sx; ++x) {
                const uint8_t e = v[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)];
                if (!e) continue;
                const float u = float(x) + 0.5f - 0.5f * float(sx), t = float(z) + 0.5f - 0.5f * float(sz);
                const float wx = u * right.x + t * into.x, wz = u * right.z + t * into.z;
                const int X = int(std::floor(wx + 0.5f * float(*gx))), Z = int(std::floor(wz + 0.5f * float(*gz)));
                if (X < 0 || Z < 0 || X >= *gx || Z >= *gz) continue;
                g[size_t(X) + size_t(Z) * size_t(*gx) + size_t(y) * size_t(*gx) * size_t(*gz)] = w.flyerId(model, e);
            }
    return g;
}
// ...AS A BODY where it is drawn (mid: its middle, local), on the cabin's clock -> its slot, -1 none (also app_mapedit.cpp's
// bench)
int spawnPropBody(World &w, Physics &ph, int model, int sx, int sy, int sz, const Vec3 &mid, const Vec3 &right, const Vec3 &into,
                  double nowMs) {
    int gx = 0, gz = 0;
    std::vector<uint8_t> g = propGrid(w, model, sx, sy, sz, right, into, &gx, &gz);
    if (g.empty()) return -1;
    const int slot = w.spawnSeveredBody(ph, std::move(g), gx, sy, gz, mid, w.flyerMatBase(model), uint8_t(kDebrisWood), nowMs,
                                        Vec3(0.0f, 0.0f, 0.0f));
    std::printf("  house    a prop on the floor that went (model %d, %d x %d x %d) -> %s%c", model, gx, sy, gz,
                slot >= 0 ? "a body, on the cabin's clock" : "NO body (no slot)", 10);
    std::fflush(stdout);
    return slot;
}
// the struck house's voxels (x + z*sx + y*sx*sz) just under a prop's foot all gone -- 3 x 3 across, the two layers under
// it; fx fy fz: its foot's middle in the house's voxels
bool houseFloorGone(const std::vector<uint8_t> &ids, int sx, int sy, int sz, float fx, float fy, float fz) {
    if (ids.size() != size_t(sx) * size_t(sy) * size_t(sz)) return false;
    const int cx = int(std::floor(fx)), cz = int(std::floor(fz)), y0 = int(std::floor(fy - 0.25f));
    for (int y = y0 - 1; y <= y0; ++y)
        for (int z = cz - 1; z <= cz + 1; ++z)
            for (int x = cx - 1; x <= cx + 1; ++x) {
                if (x < 0 || y < 0 || z < 0 || x >= sx || y >= sy || z >= sz) continue;
                if (ids[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)] != mat::AIR) return false;
            }
    return true;
}
// (houseCollapse -> app_mapedit's cabin bench check: a body came off a house, look at the benches now)
double gCabinFellMs = -1e12;

// (a house's voxels meshed as a tree's carved copy is -- ids already on the model's table, so entry = id)
static VoxMesh meshHouse(const VoxAsset &a) {
    std::vector<uint8_t> identity(256);
    for (int i = 0; i < 256; ++i) identity[size_t(i)] = uint8_t(i);
    identity[0] = mat::AIR;
    return meshAsset(a, identity, VOXEL_M);
}
static std::future<VoxMesh> meshHouseAsync(int sx, int sy, int sz, const std::vector<uint8_t> &ids) {
    VoxAsset a;
    a.sx = sx, a.sy = sy, a.sz = sz;
    a.a = ids;
    return std::async(std::launch::async, [a = std::move(a)]() { return meshHouse(a); });
}

// -- KNOCKED OVER (user 2026-10-30: "implement physics on the tower if the player decides to knock it over. once they make
// it where the tower is cut off from static terrain, it is subject as a rigid body, and then crumbles into chunks like the
// trees do") ------------------------------------------------------------------------------------------------------------
// After every bite: its voxels flooded (face to face) from the ones IN THE GROUND -- each column's under the terrain's top
// there, its buried foundation -- and whatever the flood cannot reach is cut off. That comes away as ONE body where it
// stood (World::spawnSeveredBody: felled and severed, so it falls, and breaks into a tree's chunks on the trees' clock);
// the house keeps what still stands. ~126 k solid voxels in the cabin: a few ms, on the blow's frame. True if any went.
bool ForestApp::houseCollapse(House &h) {
    if (!h.hurt || !physics_.available()) return false;
    HouseHurt &d = *h.hurt;
    const HouseKind &hk = houseKind(h);
    const int sx = hk.sx, sy = hk.sy, sz = hk.sz;
    const size_t plane = size_t(sx) * size_t(sz), n = plane * size_t(sy);
    if (d.ids.size() != n) return false;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    std::vector<uint8_t> seen(n, 0);
    std::vector<uint32_t> q;
    q.reserve(1 << 16);
    for (int z = 0; z < sz; ++z)
        for (int x = 0; x < sx; ++x) {
            // (the rows under the ground there: a voxel whose middle is under the terrain's top)
            int buried = hk.footVox;
            if (clip_.ok) {
                const float top = clip_.topAt(float(h.wx - ox) + (float(x) + 0.5f) * VOXEL_M, float(h.wz - oz) + (float(z) + 0.5f) * VOXEL_M);
                if (top > -1e29f) buried = int(std::floor((top - h.baseY) / VOXEL_M - 0.5f)) + 1;
            }
            buried = std::clamp(buried, 1, sy);
            for (int y = 0; y < buried; ++y) {
                const size_t i = size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane;
                if (d.ids[i] != mat::AIR) seen[i] = 1, q.push_back(uint32_t(i));
            }
        }
    for (size_t k = 0; k < q.size(); ++k) {
        const size_t i = q[k];
        const int y = int(i / plane), r = int(i % plane), z = r / sx, x = r % sx;
        auto go = [&](int X, int Y, int Z) {
            if (X < 0 || Y < 0 || Z < 0 || X >= sx || Y >= sy || Z >= sz) return;
            const size_t j = size_t(X) + size_t(Z) * size_t(sx) + size_t(Y) * plane;
            if (seen[j] || d.ids[j] == mat::AIR) return;
            seen[j] = 1;
            q.push_back(uint32_t(j));
        };
        // ...BY EDGES AND CORNERS TOO (user 2026-10-31: "when hitting the cabin... these small voxel pattern appears"): the
        // cabin's thin diagonal members touch only at a voxel's edge or corner -- faces alone left 104 of them "cut off"
        // the first time it was struck (a 4 x 19.7 x 4 m scatter that fell and broke into lines of chips)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx)
                    if (dx || dy || dz) go(x + dx, y + dy, z + dz);
    }
    int x0 = sx, y0 = sy, z0 = sz, x1 = -1, y1 = -1, z1 = -1;
    size_t loose = 0;
    for (size_t i = 0; i < n; ++i) {
        if (seen[i] || d.ids[i] == mat::AIR) continue;
        const int y = int(i / plane), r = int(i % plane), z = r / sx, x = r % sx;
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y), z0 = std::min(z0, z), z1 = std::max(z1, z);
        ++loose;
    }
    if (loose == 0) return false;
    // ...ITS VOXELS, CROPPED, OUT OF THE HOUSE
    const int cx = x1 - x0 + 1, cy = y1 - y0 + 1, cz = z1 - z0 + 1;
    std::vector<uint8_t> crop(size_t(cx) * size_t(cy) * size_t(cz), mat::AIR);
    for (int y = y0; y <= y1; ++y)
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) {
                const size_t i = size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane;
                if (seen[i] || d.ids[i] == mat::AIR) continue;
                crop[size_t(x - x0) + size_t(z - z0) * size_t(cx) + size_t(y - y0) * size_t(cx) * size_t(cz)] = d.ids[i];
                d.ids[i] = mat::AIR;
            }
    for (int z = 0; z < sz; ++z)
        for (int x = 0; x < sx; ++x) {
            int16_t top = 0;
            for (int y = sy - 1; y >= 0; --y)
                if (d.ids[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane] != mat::AIR) {
                    top = int16_t(y + 1);
                    break;
                }
            d.colTop[size_t(x) + size_t(z) * size_t(sx)] = top;
        }
    // ...AND THE BODY, where they stood (a crumb under a handful of voxels is simply gone)
    int slot = -1;
    if (loose >= 8) {
        const Vec3 mid(float(h.wx - ox) + (float(x0) + 0.5f * float(cx)) * VOXEL_M, h.baseY + (float(y0) + 0.5f * float(cy)) * VOXEL_M,
                       float(h.wz - oz) + (float(z0) + 0.5f * float(cz)) * VOXEL_M);
        // A RIGID BODY, NOT A TREE'S FALL (user 2026-11-08: "when I seperated the roof of the cabin from the rest of the
        // cabin... it just fell right though the cabin and landed on the ground... all objects that are cut off from the
        // static environment needs to turn into a rigid body with proper hitboxes to the rest of the enivornment"): it was
        // sent "over away from you, as a tree goes" -- World::classicFell's scripted tilt, which swings a body down until
        // it meets the TERRAIN (tiltTick's terrainAt) and lets nothing else stop it: the roof went through every floor of
        // the lookout. No `away`: no topple -- the solver drops it onto whatever is under it (buildSolidWindow has the
        // whole building since the same day), and it breaks on the severed clock as before.
        slot = world_.spawnSeveredBody(physics_, std::move(crop), cx, cy, cz, mid, world_.flyerMatBase(hk.model), uint8_t(kDebrisWood),
                                       simMs_, Vec3(0.0f, 0.0f, 0.0f));
    }
    // V2_BODY_TRACE=1 (a TEST, 2026-11-08's roof through its cabin): pumpHouseMeshes prints this body's height over the
    // house's base twice a second, against the top of what is left standing
    houseTraceSlot_ = slot, houseTraceBaseY_ = h.baseY, houseTraceFrame_ = 0;
    {
        int left = 0;
        for (size_t i = 0; i < n; ++i)
            if (d.ids[i] != mat::AIR) left = std::max(left, int(i / plane) + 1);
        houseTraceLeftTop_ = float(left) * VOXEL_M;
    }
    std::printf("  house    %zu voxels cut off from the ground -> %s (%d x %d x %d at voxel %d %d %d)%c", loose,
                slot >= 0 ? "a body, to fall and break" : (loose >= 8 ? "NO body (no slot)" : "crumbs, gone"), cx, cy, cz, x0, y0, z0, 10);
    std::fflush(stdout);
    if (slot < 0) return true;
    // ...THE BARRELS STANDING ON A FLOOR THAT WENT WITH IT (see propGrid; the cabin's bench: tickEditor, told by gCabinFellMs).
    // A barrel kept by the ground (onGround) is not one of these -- it walks down to whatever is under it (tickBarrels)
    gCabinFellMs = simMs_;
    for (size_t i = 0; i < barrels_.size();) {
        const PlacedBarrel &b = barrels_[i];
        const int k = std::clamp(b.kind, 0, 1);
        const float fx = float((b.wx - h.wx) / double(VOXEL_M)), fz = float((b.wz - h.wz) / double(VOXEL_M));
        const float fy = (b.y - VOXEL_M - h.baseY) / VOXEL_M;   // (its foot -- tickBarrels' base)
        const bool goes = !b.onGround && barrelModel_[k] >= 0 && fx >= 0.0f && fz >= 0.0f && fy >= 0.0f && fx < float(sx) &&
                          fz < float(sz) && fy < float(sy) && houseFloorGone(d.ids, sx, sy, sz, fx, fy, fz);
        const Vec3 r(std::sin(b.yaw), 0.0f, std::cos(b.yaw)), in(-r.z, 0.0f, r.x);   // (barrelAxes)
        const float foot = h.baseY + std::ceil(fy - 0.01f) * VOXEL_M;               // (on the floor's top, not into it)
        const Vec3 at(float(b.wx - ox), foot + 0.5f * float(barrelSy_[k]) * VOXEL_M, float(b.wz - oz));
        if (!goes || spawnPropBody(world_, physics_, barrelModel_[k], barrelSx_[k], barrelSy_[k], barrelSz_[k], at, r, in, simMs_) < 0) {
            ++i;
            continue;
        }
        closeBarrel();
        barrels_.erase(barrels_.begin() + std::ptrdiff_t(i));
        barrelDirty_ = true;
    }
    // ...AND THE STUBS: more came away than stands above the ground now -- the cabin is down -- so every piece still above
    // the ground comes away as well, each a body on the same clock (see propGrid). The rows under the ground are as above
    std::vector<int> buriedAt(plane, 1);
    size_t standing = 0;
    for (int z = 0; z < sz; ++z)
        for (int x = 0; x < sx; ++x) {
            int buried = hk.footVox;
            if (clip_.ok) {
                const float top = clip_.topAt(float(h.wx - ox) + (float(x) + 0.5f) * VOXEL_M, float(h.wz - oz) + (float(z) + 0.5f) * VOXEL_M);
                if (top > -1e29f) buried = int(std::floor((top - h.baseY) / VOXEL_M - 0.5f)) + 1;
            }
            buried = std::clamp(buried, 1, sy);
            buriedAt[size_t(x) + size_t(z) * size_t(sx)] = buried;
            for (int y = buried; y < sy; ++y) standing += d.ids[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane] != mat::AIR;
        }
    // (EVERY WINDOW OVER THE HOUSE IS STALE once something has come off it -- see World::staleWindowsIn: the bodies just
    //  made here cut theirs from the house a moment before the next change to it)
    const Vec3 hlo(float(h.wx - ox) - 0.5f, h.baseY - 0.5f, float(h.wz - oz) - 0.5f);
    const Vec3 hhi = hlo + Vec3(float(sx) * VOXEL_M + 1.0f, float(sy) * VOXEL_M + 1.0f, float(sz) * VOXEL_M + 1.0f);
    if (standing == 0 || loose < standing) {
        world_.staleWindowsIn(physics_, hlo, hhi);
        return true;
    }
    const auto above = [&](size_t i) {
        const int r = int(i % plane);
        return d.ids[i] != mat::AIR && int(i / plane) >= buriedAt[size_t(r)];
    };
    std::vector<uint8_t> took(n, 0);
    std::vector<uint32_t> part;
    int stubs = 0, stubVox = 0, crumbs = 0;
    for (size_t s = 0; s < n; ++s) {
        if (took[s] || !above(s)) continue;
        part.clear();
        part.push_back(uint32_t(s));
        took[s] = 1;
        int a0 = sx, b0 = sy, c0 = sz, a1 = -1, b1 = -1, c1 = -1;
        for (size_t k = 0; k < part.size(); ++k) {
            const size_t i = part[k];
            const int y = int(i / plane), r = int(i % plane), z = r / sx, x = r % sx;
            a0 = std::min(a0, x), a1 = std::max(a1, x), b0 = std::min(b0, y), b1 = std::max(b1, y), c0 = std::min(c0, z), c1 = std::max(c1, z);
            for (int dy = -1; dy <= 1; ++dy)
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int X = x + dx, Y = y + dy, Z = z + dz;
                        if (X < 0 || Y < 0 || Z < 0 || X >= sx || Y >= sy || Z >= sz) continue;
                        const size_t j = size_t(X) + size_t(Z) * size_t(sx) + size_t(Y) * plane;
                        if (took[j] || !above(j)) continue;
                        took[j] = 1;
                        part.push_back(uint32_t(j));
                    }
        }
        const int px = a1 - a0 + 1, py = b1 - b0 + 1, pz = c1 - c0 + 1;
        if (part.size() < 8) {   // (a crumb, as above: simply gone)
            for (const uint32_t i : part) d.ids[i] = mat::AIR;
            ++crumbs;
            continue;
        }
        std::vector<uint8_t> pc(size_t(px) * size_t(py) * size_t(pz), mat::AIR);
        for (const uint32_t i : part) {
            const int y = int(i / plane), r = int(i % plane), z = r / sx, x = r % sx;
            pc[size_t(x - a0) + size_t(z - c0) * size_t(px) + size_t(y - b0) * size_t(px) * size_t(pz)] = d.ids[i];
        }
        const Vec3 pm(float(h.wx - ox) + (float(a0) + 0.5f * float(px)) * VOXEL_M, h.baseY + (float(b0) + 0.5f * float(py)) * VOXEL_M,
                      float(h.wz - oz) + (float(c0) + 0.5f * float(pz)) * VOXEL_M);
        if (world_.spawnSeveredBody(physics_, std::move(pc), px, py, pz, pm, world_.flyerMatBase(hk.model), uint8_t(kDebrisWood), simMs_,
                                    Vec3(0.0f, 0.0f, 0.0f)) < 0)
            continue;   // (no slot: it stands, as it was)
        for (const uint32_t i : part) d.ids[i] = mat::AIR;
        ++stubs, stubVox += int(part.size());
    }
    for (int z = 0; z < sz; ++z)
        for (int x = 0; x < sx; ++x) {
            int16_t top = 0;
            for (int y = sy - 1; y >= 0; --y)
                if (d.ids[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane] != mat::AIR) {
                    top = int16_t(y + 1);
                    break;
                }
            d.colTop[size_t(x) + size_t(z) * size_t(sx)] = top;
        }
    world_.staleWindowsIn(physics_, hlo, hhi);
    std::printf("  house    the cabin is down (%zu came away, %zu stood above the ground): %d stub(s) of %d voxels -> bodies, "
                "%d crumb(s) gone%c", loose, standing, stubs, stubVox, crumbs, 10);
    std::fflush(stdout);
    return true;
}

// THE BITE: a ball of radiusVox out of the struck house's own voxels (copied from the shared model the first time, in
// its table's ids), the spoil in those ids (gSpoilBase: the model's table), what it cut loose dropped as a body (World::
// dropModelHangers, as a tree's), the columns' tops again, and its mesh made again off the frame (pumpHouseMeshes)
bool ForestApp::houseCarve(int radiusVox, std::vector<uint8_t> *spoil, int *n, Vec3 *at, float *yaw) {
    if (!houseHit_.on || houseHit_.house < 0 || houseHit_.house >= int(houses_.size()) || radiusVox < 0) return false;
    House &h = houses_[size_t(houseHit_.house)];
    const HouseKind &k = houseKind(h);
    const int sx = k.sx, sy = k.sy, sz = k.sz;
    const size_t plane = size_t(sx) * size_t(sz);
    if (!h.hurt) {
        const std::vector<uint8_t> &v = world_.flyerVoxels(k.model);
        if (v.size() != plane * size_t(sy)) return false;
        auto d = std::make_shared<HouseHurt>();
        d->ids.resize(v.size());
        size_t lostIds = 0;
        for (size_t q = 0; q < v.size(); ++q) {
            d->ids[q] = v[q] ? world_.flyerId(k.model, v[q]) : uint8_t(mat::AIR);
            lostIds += v[q] && d->ids[q] == mat::AIR;
        }
        if (lostIds) std::printf("  house    %zu of its voxels have no id (read as air)%c", lostIds, 10);
        d->colTop = k.colTop;
        h.hurt = std::move(d);
    }
    HouseHurt &d = *h.hurt;
    const int mx = houseHit_.x, my = houseHit_.y, mz = houseHit_.z;
    const int sn = radiusVox * 2 + 1;
    *n = sn;
    spoil->assign(size_t(sn) * size_t(sn) * size_t(sn), mat::AIR);
    const int r2 = radiusVox * radiusVox;
    size_t removed = 0;
    for (int dy = -radiusVox; dy <= radiusVox; ++dy)
        for (int dz = -radiusVox; dz <= radiusVox; ++dz)
            for (int dx = -radiusVox; dx <= radiusVox; ++dx) {
                if (dx * dx + dy * dy + dz * dz > r2) continue;
                const int x = mx + dx, y = my + dy, z = mz + dz;
                if (x < 0 || y < 0 || z < 0 || x >= sx || y >= sy || z >= sz) continue;
                uint8_t &v = d.ids[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane];
                if (v == mat::AIR) continue;
                (*spoil)[size_t(dx + radiusVox) + size_t(dz + radiusVox) * size_t(sn) + size_t(dy + radiusVox) * size_t(sn) * size_t(sn)] = v;
                v = mat::AIR;
                ++removed;
            }
    if (removed == 0) return false;
    world_.dropModelHangers(d.ids, sx, sy, sz, mx, my, mz, spoil, sn, radiusVox);
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    *at = Vec3(float(h.wx - ox) + (float(mx) + 0.5f) * VOXEL_M, h.baseY + (float(my) + 0.5f) * VOXEL_M,
               float(h.wz - oz) + (float(mz) + 0.5f) * VOXEL_M);
    *yaw = 0.0f;
    world_.setHangAt(*at, 0.0f);
    // ...AND EVERY WINDOW OVER THE BITE IS STALE NOW, as a bite in a tree or the ground makes it (world_edits.cpp's thawAt
    // world=true) -- a house never said so: the chunks round its foot stood on the wood the next blow took, and the
    // lookout's own chunks, joining those windows, hung in the air where it had stood (user 2026-12-13)
    world_.staleWindowsIn(physics_, *at - Vec3(1.0f, 1.0f, 1.0f) * (float(radiusVox + 4) * VOXEL_M),
                          *at + Vec3(1.0f, 1.0f, 1.0f) * (float(radiusVox + 4) * VOXEL_M));
    // the columns' tops round it (the hangers' box reaches kHangBoxModelVox out -- 24 is past it)
    constexpr int kTopsR = 24;
    for (int z = std::max(0, mz - kTopsR); z <= std::min(sz - 1, mz + kTopsR); ++z)
        for (int x = std::max(0, mx - kTopsR); x <= std::min(sx - 1, mx + kTopsR); ++x) {
            int16_t top = 0;
            for (int y = sy - 1; y >= 0; --y)
                if (d.ids[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane] != mat::AIR) {
                    top = int16_t(y + 1);
                    break;
                }
            d.colTop[size_t(x) + size_t(z) * size_t(sx)] = top;
        }
    if (houseCollapse(h)) {
        // ...WHAT STILL STANDS MESHED NOW, not off the frame: the fallen part is a body from this frame, and a mesh of the
        // house still holding it would draw it twice as it fell away
        if (d.meshF.valid()) d.meshF.get();   // (one of the house before the fall: dropped)
        d.again = false;
        VoxAsset a;
        a.sx = sx, a.sy = sy, a.sz = sz;
        a.a = d.ids;
        std::promise<VoxMesh> pr;
        pr.set_value(meshHouse(a));
        d.meshF = pr.get_future();
    } else if (d.meshF.valid()) {
        d.again = true;   // (one out at a time: the next after it, with this bite in)
    } else {
        d.meshF = meshHouseAsync(sx, sy, sz, d.ids);
    }
    return true;
}

// THE HAMMER MENDS THE CABIN (user 2026-10-31: "if the player presses f on missing chunks/peices of the cabin... it will
// fix it.... using the wood voxels in the inventory"): the crosshair's ray through the cabin AS BUILT -- the model's own
// voxels, not what is left of them, so a hole is met where its wood was -- and round the first of them it meets, every
// voxel the model has and this house has lost within kMendRadiusVox goes back, nearest first, one voxel of wood out of
// the voxel memory each, as far as the wood goes. -1: no cabin under the crosshair; else how many went back (*lacking:
// how many more it wanted)
int ForestApp::houseMend(int *lacking) {
    *lacking = 0;
    if (houseModel_ < 0 || houses_.empty()) return -1;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const Vec3 eye = pos_, dir = forward();
    const double reachV = double(swingReachM(dir)) / double(VOXEL_M);
    int best = -1, bx = 0, by = 0, bz = 0;
    double bestT = 1e30;
    for (size_t hi = 0; hi < houses_.size(); ++hi) {
        const House &h = houses_[hi];
        const std::vector<uint8_t> &model = world_.flyerVoxels(houseKind(h).model);   // (as built: its own kind)
        const int sx = houseKind(h).sx, sy = houseKind(h).sy, sz = houseKind(h).sz;
        const size_t plane = size_t(sx) * size_t(sz);
        if (model.size() != plane * size_t(sy)) continue;
        const double ex = (double(eye.x) + ox - h.wx) / double(VOXEL_M);
        const double ey = double(eye.y - h.baseY) / double(VOXEL_M);
        const double ez = (double(eye.z) + oz - h.wz) / double(VOXEL_M);
        if (ex < -reachV || ez < -reachV || ey < -reachV || ex > sx + reachV || ez > sz + reachV || ey > sy + reachV) continue;
        int vx = int(std::floor(ex)), vy = int(std::floor(ey)), vz = int(std::floor(ez));
        const int stx = dir.x > 0.0f ? 1 : -1, sty = dir.y > 0.0f ? 1 : -1, stz = dir.z > 0.0f ? 1 : -1;
        const double kInf = 1e30;
        const double ax = std::fabs(dir.x) < 1e-9f ? kInf : 1.0 / std::fabs(double(dir.x));
        const double ay = std::fabs(dir.y) < 1e-9f ? kInf : 1.0 / std::fabs(double(dir.y));
        const double az = std::fabs(dir.z) < 1e-9f ? kInf : 1.0 / std::fabs(double(dir.z));
        double tx = ax == kInf ? kInf : (dir.x > 0.0f ? double(vx) + 1.0 - ex : ex - double(vx)) * ax;
        double ty = ay == kInf ? kInf : (dir.y > 0.0f ? double(vy) + 1.0 - ey : ey - double(vy)) * ay;
        double tz = az == kInf ? kInf : (dir.z > 0.0f ? double(vz) + 1.0 - ez : ez - double(vz)) * az;
        double t = 0.0;
        for (int guard = 0; guard < 4096 && t <= reachV && t < bestT; ++guard) {
            if (vx >= 0 && vy >= 0 && vz >= 0 && vx < sx && vy < sy && vz < sz &&
                model[size_t(vx) + size_t(vz) * size_t(sx) + size_t(vy) * plane] != 0) {
                best = int(hi), bx = vx, by = vy, bz = vz, bestT = t;
                break;
            }
            if (tx <= ty && tx <= tz) t = tx, tx += ax, vx += stx;
            else if (ty <= tz) t = ty, ty += ay, vy += sty;
            else t = tz, tz += az, vz += stz;
        }
    }
    if (best < 0) return -1;
    House &h = houses_[size_t(best)];
    if (!h.hurt) return 0;   // (never struck: nothing missing)
    HouseHurt &d = *h.hurt;
    const HouseKind &hk = houseKind(h);
    const std::vector<uint8_t> &model = world_.flyerVoxels(hk.model);
    const int sx = hk.sx, sy = hk.sy, sz = hk.sz;
    const size_t plane = size_t(sx) * size_t(sz);
    // the lost voxels round it, nearest first
    constexpr int kMendRadiusVox = 6;
    std::vector<std::pair<int, size_t>> lost;
    for (int dy = -kMendRadiusVox; dy <= kMendRadiusVox; ++dy)
        for (int dz = -kMendRadiusVox; dz <= kMendRadiusVox; ++dz)
            for (int dx = -kMendRadiusVox; dx <= kMendRadiusVox; ++dx) {
                const int r2 = dx * dx + dy * dy + dz * dz;
                if (r2 > kMendRadiusVox * kMendRadiusVox) continue;
                const int x = bx + dx, y = by + dy, z = bz + dz;
                if (x < 0 || y < 0 || z < 0 || x >= sx || y >= sy || z >= sz) continue;
                const size_t q = size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane;
                if (model[q] && d.ids[q] == mat::AIR) lost.emplace_back(r2, q);
            }
    if (lost.empty()) return 0;
    std::sort(lost.begin(), lost.end());
    const uint64_t wood = world_.voxMem(kVkWood);
    const size_t n = size_t(std::min<uint64_t>(wood, lost.size()));
    *lacking = int(lost.size() - n);
    if (n == 0) return 0;
    for (size_t i = 0; i < n; ++i) {
        const size_t q = lost[i].second;
        d.ids[q] = world_.flyerId(hk.model, model[q]);
    }
    world_.takeVox(kVkWood, n);
    // the columns' tops round it
    for (int z = std::max(0, bz - kMendRadiusVox); z <= std::min(sz - 1, bz + kMendRadiusVox); ++z)
        for (int x = std::max(0, bx - kMendRadiusVox); x <= std::min(sx - 1, bx + kMendRadiusVox); ++x) {
            int16_t top = 0;
            for (int y = sy - 1; y >= 0; --y)
                if (d.ids[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane] != mat::AIR) {
                    top = int16_t(y + 1);
                    break;
                }
            d.colTop[size_t(x) + size_t(z) * size_t(sx)] = top;
        }
    if (d.meshF.valid()) d.again = true;   // (one out at a time: the next after it, with this mend in)
    else d.meshF = meshHouseAsync(sx, sy, sz, d.ids);
    return int(n);
}

// THE HAMMER'S BLOW (user 2026-10-31: "instead of pressing f to repair, have the user press left click the hammer it
// repair" -- [F] flies again -- then "let the hammer hit the broken area, and then it heals. play the animation first": asked
// at the swing's IMPACT, app_capture): the carried hammer in hand and the cabin under the crosshair -> houseMend, a knock of
// wood. True only when something went back -- off the cabin, nothing broken there, or anything else in hand, the blow is
// the hand's as ever
bool ForestApp::hammerMend() {
    if (!held_.ready() || !held_.carrying() || menuHandTool(held_.selected()) ||
        std::string(held_.tool(held_.selected()).name) != "hammer")
        return false;
    int lacking = 0;
    const int mended = houseMend(&lacking);
    if (mended <= 0) return false;   // (nothing broken there, or no wood: the hammer's own knock)
    if (mended > 0) {
        Swing s;
        s.hit = true, s.kind = Swing::Trunk;
        toolSfx_.blow(Takes::Wood, s);
    }
    std::printf("v2: hammer mends the cabin: %d voxel(s) of wood put back%s%s\n", mended, lacking ? ", short of wood for " : "",
                lacking ? std::to_string(lacking).c_str() : "");
    std::fflush(stdout);
    return true;
}

// /housesaw (a TEST, user 2026-10-30's tower): every voxel of the newest house's rows [y0, y1] taken -- what a run of axe
// blows round its legs would leave -- and then the same collapse a blow asks. Voxels taken.
int ForestApp::houseSaw(int y0, int y1) {
    if (houses_.empty() || houseModel_ < 0) return 0;
    House &h = houses_.back();
    const HouseKind &hk = houseKind(h);
    const int sx = hk.sx, sy = hk.sy, sz = hk.sz;
    const size_t plane = size_t(sx) * size_t(sz);
    if (!h.hurt) {
        const std::vector<uint8_t> &v = world_.flyerVoxels(hk.model);
        if (v.size() != plane * size_t(sy)) return 0;
        auto d = std::make_shared<HouseHurt>();
        d->ids.resize(v.size());
        for (size_t q = 0; q < v.size(); ++q) d->ids[q] = v[q] ? world_.flyerId(hk.model, v[q]) : uint8_t(mat::AIR);
        d->colTop = hk.colTop;
        h.hurt = std::move(d);
    }
    HouseHurt &d = *h.hurt;
    int taken = 0;
    for (int y = std::max(0, y0); y <= std::min(sy - 1, y1); ++y)
        for (size_t k = 0; k < plane; ++k) {
            uint8_t &v = d.ids[k + size_t(y) * plane];
            if (v != mat::AIR) v = mat::AIR, ++taken;
        }
    houseCollapse(h);
    if (d.meshF.valid()) d.meshF.get();
    d.again = false;
    VoxAsset a;
    a.sx = sx, a.sy = sy, a.sz = sz;
    a.a = d.ids;
    std::promise<VoxMesh> pr;
    pr.set_value(meshHouse(a));
    d.meshF = pr.get_future();
    return taken;
}

// ...ITS NEW MESH, ONCE MADE: the house's own model (a clone wearing the shared one's table), and the slots published
// again so it is drawn
bool ForestApp::pumpHouseMeshes() {
    bool swapped = false;
    // V2_REMESH_TEST=N (a TEST, 2026-11-08's VRAM climb while hammering): the newest hurt house re-meshed every N frames,
    // as a hammer blow does -- with V2_BUILD_TEST=place and /housesaw to hurt it, V2_MEM_LOG=1 to watch the memory
    static const bool kBodyTrace = std::getenv("V2_BODY_TRACE") != nullptr;
    if (kBodyTrace && houseTraceSlot_ >= 0 && (houseTraceFrame_++ % 30) == 0) {
        Vec3 bp;
        if (world_.debrisPose(houseTraceSlot_, &bp, nullptr))
            std::printf("body trace: frame %d  the cut-off body's middle %.2f m over the house's base (what stands tops out at %.2f m)\n",
                        houseTraceFrame_ - 1, double(bp.y - houseTraceBaseY_), double(houseTraceLeftTop_));
        else {
            std::printf("body trace: frame %d  the body is gone (broken up)\n", houseTraceFrame_ - 1);
            houseTraceSlot_ = -1;
        }
    }
    static const int kRemeshTest = std::getenv("V2_REMESH_TEST") ? std::atoi(std::getenv("V2_REMESH_TEST")) : 0;
    if (kRemeshTest > 0 && !houses_.empty() && houses_.back().hurt && !houses_.back().hurt->meshF.valid() &&
        shotFrames_ % kRemeshTest == 0) {
        const HouseKind &k = houseKind(houses_.back());
        houses_.back().hurt->meshF = meshHouseAsync(k.sx, k.sy, k.sz, houses_.back().hurt->ids);
    }
    for (House &h : houses_) {
        if (!h.hurt || !h.hurt->meshF.valid()) continue;
        HouseHurt &d = *h.hurt;
        if (d.meshF.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
        const VoxMesh mesh = d.meshF.get();
        if (mesh.triCount() > 0) {
            const HouseKind &k = houseKind(h);
            if (d.model < 0) d.model = world_.cloneFlyerMesh(k.model, mesh, k.sx, k.sy, k.sz);
            else world_.replaceFlyerMesh(d.model, mesh);
            housesDirty_ = true;
            swapped = true;
        }
        if (d.again) {
            d.again = false;
            d.meshF = meshHouseAsync(houseKind(h).sx, houseKind(h).sy, houseKind(h).sz, d.ids);
        }
    }
    return swapped;
}

void ForestApp::updateBuildHolo() {
    // HEADLESS CHECK: V2_BUILD_TEST=holo keeps the hologram up from the
    // first frame; =place also puts the house down at frame 40, so a --shot
    // after that shows the placed one. No keyboard needed.
    static const char *buildTest = std::getenv("V2_BUILD_TEST");
    static bool buildTestPlaced = false, buildTestUndone = false;
    // =undo: placed at 40 as above, then Ctrl+Z's undo at frame 80
    if (buildTest && buildTestPlaced && !buildTestUndone && std::strcmp(buildTest, "undo") == 0 && shotFrames_ >= 80) {
        buildTestUndone = true;
        const bool undone = undoHouse();
        std::printf("build test: undo -> %s, %zu standing\n", undone ? "undone" : "nothing", houses_.size());
    }
    if (buildTest && !buildTestPlaced && houseModel_ >= 0) {
        buildMode_ = true;
        if (const char *bk = std::getenv("V2_BUILD_KIND")) buildKind_ = std::atoi(bk);   // (which building: houseKinds_)
        if ((std::strcmp(buildTest, "place") == 0 || std::strcmp(buildTest, "undo") == 0) && shotFrames_ >= 40) {
            placeHouse();
            buildMode_ = false;
            buildTestPlaced = true;
            std::printf("build test: placed, corner at %.1f %.1f %.1f\n", double(buildCorner_.x), double(buildCorner_.y),
                        double(buildCorner_.z));
        }
    }
    // [B] IS THE BARRELS' since 2026-11-02 (user: "remove the tall cabin from the keybind. only have the barrel on it") --
    // ui/app_room.cpp updateBarrelHolo; the houses' hologram below stays for the V2_BUILD_TEST runs only
    // (...THE LOOKOUT'S AGAIN since 2026-11-19 -- see [B]: the houses' hologram below for every run)
    if (!buildMode_ || houseModel_ < 0) {
        tracer_.setBuildHolo(false, nullptr);
        return;
    }
    buildKind_ = std::clamp(buildKind_, 0, int(houseKinds_.size()) - 1);
    const HouseKind &bk = houseKinds_[size_t(buildKind_)];
    if (!buildModelSent_) {   // (sent again when the wheel steps the building)
        // THE KEPT VOXELS ARE THE FILE'S PALETTE ENTRIES, not the ids the model is drawn with (World::flyerId) -- sent
        // as they were, the hologram wore pinks and reds out of the table instead of the cottage's blue
        std::vector<uint8_t> ids = world_.flyerVoxels(bk.model);
        uint8_t map[256];
        for (int e = 0; e < 256; ++e) map[e] = e ? world_.flyerId(bk.model, e) : uint8_t(0);
        for (uint8_t &m : ids) m = map[m];
        tracer_.setBuildModel(bk.sx, bk.sy, bk.sz, ids, world_.flyerMatBase(bk.model));
        buildModelSent_ = true;
    }
    const Vec3 eye = player_.eyePosition(), dir = forward();
    float hx = eye.x + dir.x * 15.0f, hz = eye.z + dir.z * 15.0f;
    for (float s = 0.5f; s <= 80.0f; s += 0.25f) {
        const float x = eye.x + dir.x * s, y = eye.y + dir.y * s, z = eye.z + dir.z * s;
        const int gv = world_.terrain.heightVox(int(std::floor(x / VOXEL_M)), int(std::floor(z / VOXEL_M)));
        if (y <= float(gv + 1) * VOXEL_M) {
            hx = x;
            hz = z;
            break;
        }
    }
    float fx = dir.x, fz = dir.z;
    const float fl = std::sqrt(fx * fx + fz * fz);
    if (fl > 1e-4f) {
        fx /= fl;
        fz /= fl;
    } else {
        fx = 0.0f;
        fz = 1.0f;
    }
    const float keep = 0.5f * float(std::max(bk.sx, bk.sz)) * VOXEL_M + 2.0f;
    const float ox = hx - eye.x, oz = hz - eye.z;
    if (ox * ox + oz * oz < keep * keep) {
        hx = eye.x + fx * keep;
        hz = eye.z + fz * keep;
    }
    buildCorner_ = houseCornerAt(hx, hz);
    // world -> the model's voxels: no turn, so a scale and the corner (the inverse of tickHouses' prop)
    const float k = 1.0f / VOXEL_M;
    const float rows[12] = {k, 0.0f, 0.0f, -buildCorner_.x * k, 0.0f, k, 0.0f, -buildCorner_.y * k,
                            0.0f, 0.0f, k, -buildCorner_.z * k};
    tracer_.setBuildHolo(true, rows);
}

bool ForestApp::breakWheat() {
    const Vec3 eye = player_.eyePosition(), dir = forward();
    const float reach = lastSwing_.hit ? lastSwing_.dist : swingReachM(dir);
    const BladeHit bh = bladeRay(walkWorld(), eye, dir, reach);
    if (!bh.hit || !isWheat(bh.material)) return false;

    // -- ONLY THE HOE, AND EVERYTHING ELSE KNOCKS ---------------------
    //
    // AND IT STILL SPENDS THE BLOW. Returning false here would let the
    // chain fall through to the bite, so an axe swung at a stand of wheat
    // would knock AND dig a hole in the dirt behind it -- two answers to
    // one swing, and the second one is a crater the player did not ask for.
    // The plant is what the crosshair was on; it is what the swing meets.
    //
    // ASKED AFTER THE RAY, not before it, so a tool that cannot harvest
    // still has to be AIMED at wheat to be told so. A knock on every swing
    // anywhere would be worse than silence.
    if (held_.takes() != Takes::Earth) {
        toolSfx_.knock();
        return true;
    }
    if (wheatTool_ < 0 && seedsTool_ < 0) return false;

    // -- ONE PATCH, ONE PAYOUT (user 2026-09-14: "have one patch of wheat
    //    drop one seed and one wheat. not multiple per patch.") ----------
    //
    // A TUFT IS THE PATCH, and it is the only grouping this world has --
    // see VoxelTerrain::tuftAt. Blades are a per-column hash with no
    // grouping at all, so the first cut of this mowed a fixed 0.5 m bite,
    // which is SMALLER THAN A TUFT: every swing found more of the same
    // plant standing and paid out again.
    //
    // THE FIX IS NOT A TALLY, IT IS CUTTING THE WHOLE PLANT. Take the tuft
    // at its own radius and there is nothing left to swing at -- the
    // "already cut" test in mow() then does the bookkeeping for free, and
    // it stays correct across a save, a chunk unload, or two players.
    float rad = 0.0f, want = 0.0f, sx = bh.point.x, sz = bh.point.z;
    if (!world_.terrain.tuftAt(bh.point.x, bh.point.z, &rad, &want, &sx, &sz))
        rad = kLooseWheatM;   // a stray tall blade outside any tuft
    // -- ...AND IT COMES APART RATHER THAN VANISHING -------------------
    //
    // (user 2026-09-20: "when hitting the wheat with the hoe, have it break
    //  into peices instead of just making it dissapear".)
    //
    // THE STALKS ARE A BODY, the same way a tool's chip is: mow hands back
    // what it cut in spawnDebris' own layout, and this is the same call the
    // swing makes with it. SOFT, because wheat is -- it lands, settles and
    // can be walked up to, and kDebrisSoft is what the engine already means
    // by a fleshy thing rather than a rock.
    //
    // AFTER the drops below? No -- BEFORE, because mow is what decides
    // whether anything was cut at all, and the drops are paid only if it
    // was. The body is spawned here, from the same answer.
    //
    // -- kAbsorbNever, AND THAT IS WHY IT LOOKED LIKE NOTHING HAPPENED --
    //
    // (user 2026-09-20: "the wheat doesnt break into peices. fix." -- the
    // first version of this DID spawn the body and it was invisible.)
    //
    // It was given kArrowAbsorbM, 1.6 m, which is the reach a shaft states
    // so a chip knocked off something across a clearing does not sail back
    // to you. But you are STANDING OVER the wheat you just cut -- the swing
    // is two metres -- so the stalks were inside that radius on the frame
    // they were born and flew straight into the player. Spawned, absorbed,
    // gone, which on screen is exactly the vanishing this was meant to
    // replace.
    //
    // The stalks are SCENERY: the plant already pays a wheat and a seed as
    // drops, so a body that could also be collected would pay twice for one
    // swing. They lie there and rot on their own clock instead.
    std::vector<uint8_t> cut;
    int cutN = 0;
    Vec3 cutAt{0.0f, 0.0f, 0.0f};
    // ONLY THE CROP -- see World::mow's `only`. The lawn inside the
    // tuft's radius is not what a harvest takes, and taking it is what
    // made the sheaf green and made it shake.
    if (!world_.mow(Vec3(sx, bh.point.y, sz), rad, &cut, &cutN, &cutAt, &isWheat))
        return false;
    // THE SHOVEL'S DIRT TAKE, AFTER mow AND NOT BEFORE: a swing at a
    // tuft that is already cut returns above and stays silent.
    toolSfx_.soil();
    if (cutN > 0) {
        const Vec3 kNoVel{0.0f, 0.0f, 0.0f};
        // -- IT COMES APART THE WAY A FELLED TREE DOES -----------------
        //
        // (user 2026-09-20: "the existing wheat strands should break
        //  apart like the fellen tree chunks".)
        //
        // ONE BODY, THEN World::shatterFelled ON IT -- which is the very
        // machinery a tree uses, not an imitation of it. What was here
        // was a hand-rolled split into four quadrant sub-cubes, and the
        // trouble with a second implementation of "break this into
        // chunks" is not that it is longer: it is that it does none of
        // what the first one learned. shatterFelled floods along the
        // voxels so a piece is CONNECTED, leaves the parent standing in
        // until the whole batch is built so nothing pops in a chunk at a
        // time, and hands the pieces the parent's velocity. Quartering a
        // cube by index has none of that.
        //
        // A REFUSAL IS NOT A FAILURE. shatterFelled breaks one body at a
        // time, so a swing taken while a tree is coming apart leaves the
        // sheaf whole -- it still falls, it is simply one piece. That is
        // the same contract the tree itself lives under.
        //
        // kAbsorbNever, AND THAT IS WHY IT ONCE LOOKED LIKE NOTHING
        // HAPPENED. The first version gave this kArrowAbsorbM -- 1.6 m --
        // and you are STANDING OVER the wheat you just cut, so the stalks
        // were inside that radius on the frame they were born and flew
        // straight into the player. The plant already pays a wheat and a
        // seed as drops; a body that could also be collected would pay
        // twice for one swing. These are scenery and rot on their own
        // clock.
        // -- ...AND NOW THEY ARE COLLECTED, ON PURPOSE -----------------
        //
        // (user 2026-09-21: "then make the player absorb it instantly".)
        //
        // THIS REVERSES THE DECISION THE NOTE ABOVE ARGUES FOR, and the
        // note stays because its reasoning is still the reasoning -- it was
        // right that the pieces flew straight in, it was wrong that that is
        // a failure. It is what was wanted.
        //
        // IT DOES NOT PAY TWICE. The absorb path flies the body to the eye
        // and retires it; the wheat and the seed are paid by the MOW, not
        // by collecting the stalk, so a collected chunk credits nothing and
        // the "pay twice for one swing" the note worries about cannot
        // happen. Checked rather than assumed -- see the absorb block in
        // updateDebris, which ends at retireDebris and nowhere else.
        // -- ...AND NOW IT SIMPLY GOES (user 2026-09-21: "just remove the
        //    wheat breaking apart mechanics. keep the code in tact, but
        //    just make the wheat dissapear like it did before and drop
        //    wheat item and a seed item") ---------------------------
        //
        // THE PLANT IS CUT AND PAID FOR AND THAT IS ALL. The mow has
        // already taken the stalks out of the world and thrown the two
        // drops; everything below this point existed to turn the cut
        // voxels into a BODY and then into chunks, and none of it is
        // wanted any more.
        //
        // NOTHING IS DELETED, WHICH IS THE ASK. `kWheatBreakBody` is the
        // one switch: turn it back on and the body is spawned, marked for
        // instant absorb and handed to shatterFelled exactly as before,
        // and every constant those steps read -- kWheatChunkVox,
        // Debris::absorbNow, markAbsorbNow -- is still here and still
        // carries its own notes. --wheat-test still exercises the whole
        // path when it is on.
        //
        // AND THE RULE IT LOOKS LIKE IT BREAKS, IT DOES NOT. "Whenever
        // something breaks apart from the static terrain it becomes a
        // rigid body" is about severed GEOMETRY that would otherwise hang
        // in the air or vanish mid-world. A mown stalk is neither: it is
        // consumed by the swing that paid for it, the way a picked fruit
        // is, and the voxels are gone from the grid before this line.
        static constexpr bool kWheatBreakBody = false;
        const int body = kWheatBreakBody
                             ? world_.spawnDebris(physics_, cut, cutN, cutAt, kNoVel, kNoVel,
                                                  simMs_, 0, nullptr, uint8_t(kDebrisSoft),
                                                  kAbsorbAnywhere)
                             : -1;
        int made = 0;
        if (body >= 0) {
            // SCENERY, AND SAID BEFORE THE SHATTER because the pieces
            // inherit it -- see PendingChunk::scenery. Without this they
            // are born as a felled tree's chunks are, loot with a 2.6 m
            // reach, and you are standing on top of them.
            // NOT markScenery ANY MORE -- scenery is exactly what the
            // absorb gate refuses, so marking it here is what made the
            // stalks lie there. See Debris::absorbNow for the other half:
            // the half-second wait every other body serves is waived, so
            // the piece leaves on the frame it appears.
            world_.markAbsorbNow(body);
            // The word the shatter's own report prints. It is a tree's
            // field and this is not a tree, so it is set rather than left
            // saying whatever felled the last oak.
            world_.setFellWhy("the hoe");
            // EIGHT VOXELS A PIECE, NOT THE TREE'S 175 -- see the
            // chunkVox note on shatterFelled. A stalk is about twenty
            // voxels tall and unconnected to its neighbours, so at the
            // tree's size every strand came away whole: the tuft broke
            // up and the strands did not. Eight puts two or three pieces
            // in each one, which is a cut plant rather than a bundle of
            // sticks.
            made = world_.shatterFelled(physics_, body, simMs_, kWheatChunkVox);
        }

        // WHETHER IT ACTUALLY BECAME ONE, and WHERE. spawnDebris returns
        // -1 when it refuses, and a refusal here is invisible on screen --
        // the stalks simply carry on vanishing, which is the report this
        // answers. The cube's side says why: an empty one is mow not
        // filling it, a full one with -1 is the body pool or PhysX.
        int lit = 0;
        for (uint8_t v : cut) lit += (v != mat::AIR) ? 1 : 0;
        std::printf("v2: wheat cut -- %d stalk voxels in a %d cube, body %d, "
                    "%d piece(s)\n",
                    lit, cutN, body, made);
        std::fflush(stdout);
    }

    // A BEARING OFF THE PLANT, not off the player: two swings at the same
    // tuft from two sides should not throw the drops the same way, and the
    // stalk's own position is the only thing in this that is about the
    // plant rather than about you.
    const float base = std::atan2(bh.point.x, bh.point.z);
    int n = 0;
    for (int k = 0; k < 2; ++k) {
        const int slot = k ? seedsTool_ : wheatTool_;
        if (slot < 0) continue;
        const Tool &t = held_.tool(slot);
        if (t.models.empty()) continue;
        drops_.spill(slot, t.models[0], t.sx, t.sy, t.sz,
                     Vec3(bh.point.x, bh.point.y + 0.15f, bh.point.z),
                     base + (k ? 2.2f : -2.2f));
        ++n;
    }
    if (n) {
        std::printf("v2: wheat broken at (%.1f, %.1f, %.1f) -- %d dropped\n", bh.point.x,
                    bh.point.y, bh.point.z, n);
        std::fflush(stdout);
    }
    return true;
}

bool ForestApp::trunkAt(float x, float z) {
    std::vector<Solid> around;
    world_.collidersNear(Vec3(x, player_.pos.y, z), 8.0f, &around);
    WalkWorld w;
    w.terrain = &world_.terrain;
    w.edits = &world_.editStore();
    w.solids = around.data();
    w.solidCount = int(around.size());
    return player_.blocked(w, x, z);
}

}  // namespace v2
