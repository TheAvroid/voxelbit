// app_ground.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: small helpers, loose debris, the ground patch, walkWorld
// -----------------------------------------------------------------------------
    static double secondsSince(std::chrono::steady_clock::time_point t0) {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }

    // The same clock the recorder is driven on, read from the GUI pass, which
    // is not handed the frame's `now`.
    static double nowSeconds() {
        return std::chrono::duration<double>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    template <typename... A>
    static std::string fmt(const char *f, A... a) {
        char b[256];
        std::snprintf(b, sizeof(b), f, a...);
        return std::string(b);
    }

    void invalidate() { tracer_.resetAccumulation(); }

    Vec3 forward() const { return Camera::direction(yaw_, pitch_); }
    // THE CAMERA'S OTHER TWO AXES, built exactly as Camera::gpu builds them --
    // w forward, u = w x up, v = u x w. A pose is expressed against these
    // three, so anything that reads a pose back out (the bow's launch point)
    // has to use the same ones or it lands somewhere else.
    Vec3 camRight() const { return normalize(cross(forward(), Vec3(0.0f, 1.0f, 0.0f))); }
    Vec3 camUp() const { return cross(camRight(), forward()); }

    // The world as the player sees it: the terrain, plus the trees and rocks
    // close enough to walk into.
    //
    // Six metres of reach for a body a quarter of a metre wide, because the
    // gather happens ONCE a tick and the player then moves within it. Anything
    // it misses is something the next tick will pick up long before it is
    // reached at 17 m/s.
    // -----------------------------------------------------------------------
    // THE LOOSE WORLD: the solver, the ground it rests on, and the pieces.
    //
    // THE GROUND FOLLOWS THE PLAYER AND IS REBUILT ONLY WHEN THEY LEAVE IT.
    // PhysX needs something to land on, and v2's terrain is a height field by
    // construction -- one height per column, from a pure function -- which is
    // exactly PxHeightFieldGeometry's own primitive. Handing it the resident
    // wood as a mesh would be 91 million triangles and a BVH to cook; handing
    // it a patch is a memcpy of int16s.
    //
    // The margin is what stops it being rebuilt every step at the boundary, and
    // what guarantees nothing falls off an edge before the next patch exists.
    // -----------------------------------------------------------------------
    void stepLoose(float dt);

    // -----------------------------------------------------------------------
    // THE BOULDERS NEARBY, AS COLLISION.
    //
    // A chip must not pass through the stone it came off, and the only way to
    // mean that is to put the stone in the solver. A model's colTop is already
    // a height field -- the top of every voxel column, and the very surface the
    // player is collided against -- so it goes in as one, shared across every
    // placement of the same model.
    //
    // ONLY WHAT IS NEAR, and diffed rather than rebuilt: a static actor costs
    // nothing to leave alone and something to create, and the set changes only
    // when the player walks. Keyed by chunk and decor slot, which is what makes
    // a DAMAGED boulder -- carrying its own colTop -- replace its own actor
    // rather than keeping the pristine shape.
    // -----------------------------------------------------------------------

    // -----------------------------------------------------------------------
    // THE ONE PLACE THAT DECIDES WHETHER THE SOLVER'S FLOOR NEEDS REBUILDING.
    //
    // It was written out at SIX call sites as
    // `takeGroundDirty() || !groundCovers(...)`, and that || SHORT-CIRCUITS --
    // so on any frame with an edit in it the coverage question was never put.
    // Which is the question that decides whether the patch may stay where it
    // is, and therefore whether the re-sample can be a partial one. Six copies
    // of a decision is also five places for the next change to miss.
    // THE PHYSICS WATCH (V2_PHYS_WATCH=1 -- physics.bat; user 2026-11-26: "setup the watcher for physics.bat and watch the
    // game to observe everything going on"): every loose piece, every frame -- one that hangs in the air at rest
    // (FLOATING, with what holds it up) and one that jitters in place (SPAZZING) said in the log as it happens, and a
    // summary every 5 s. world/app_physwatch.cpp. `ww` is the frame's walk world (updateDebris's)
    void tickPhysWatch(const WalkWorld &ww);

    // -- THE VOXEL GROUND (V2_JOLT only -- physics.bat; user 2026-11-26: "voxel native collision"): the solver's ground
    // as 10 cm height tiles off the world's own columns (World::groundPatch at step 1, so the very column tops the
    // player walks on, holes and all), kJgN samples a side, kJgRing tiles out round the player, nearest first, a few a
    // frame, re-cut where the ground is dug. Over the full square it covers (World::setVoxelGroundRect) a window carries
    // no ground of its own and the floor backstop stands down. V2_JOLT_TILES=0 = the 0.4 m patch, as before
    void joltGroundTiles();
    static constexpr int kJgN = 128;          // samples a side (a power of two: Jolt's field takes it as it is)
    static constexpr int kJgStride = kJgN - 1;   // 12.7 m a tile, neighbours sharing their edge row
    static constexpr int kJgRing = 4;          // 9 x 9 tiles: ~57 m out at the least
    std::vector<int16_t> jgBuf_;
    std::vector<int64_t> jgHave_;
    double jgOX_ = 1e300, jgOZ_ = 1e300;

    void maybeRebuildGroundPatch() {
        if (physics_.onJolt()) joltGroundTiles();   // (first: it reads the dirty box the patch below takes)
        // ...AND WHEN ITS BOULDERS CHANGE (user 2026-10-13: "clean up the physics on the rocks"): a body's ground under a
        // boulder is the boulder's ground line (TreeStream::rockBaseVox), off a snapshot rebuilt as the eye moves, a
        // rock is cut or comes into the stream -- a patch sampled before that held the lidar's lump inside the stone,
        // and a rock's cut-off top was born on it. Only when the set over the patch changed: walking re-samples nothing.
        // (SAID WHEN IT IS A HITCH -- the streaming core, 2026-11-15: "phys: ground patch" worst 60-87 ms in a flight,
        //  none of it in rebuildGroundPatch's own two timers)
        const auto gp0 = std::chrono::steady_clock::now();
        auto gpMs = [](std::chrono::steady_clock::time_point a) {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
        };
        struct GpSay {
            std::chrono::steady_clock::time_point t0;
            double sigMs = 0.0, groundMs = 0.0;
            int path = 0;
            ~GpSay() {
                const double all = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                if (all > 20.0)
                    std::printf("ground patch: %.1f ms -- the rocks' signature %.1f, the ground under you %.1f, path %d (0 none, 1 flying: skipped, 2 walked off, 3 dirty)%c",
                                all, sigMs, groundMs, path, 10);
            }
        } gpSay{gp0};
        if (groundHave_ && trees_.ok && trees_.rockNearGen() != groundRockGen_) {
            groundRockGen_ = trees_.rockNearGen();
            const int span = kGroundPatchCols * kGroundPatchStep;
            const uint64_t sig = trees_.rockSignature(clip_.originX + double(groundI0_) * VOXEL_M, clip_.originZ + double(groundJ0_) * VOXEL_M,
                                                      clip_.originX + double(groundI0_ + span) * VOXEL_M,
                                                      clip_.originZ + double(groundJ0_ + span) * VOXEL_M);
            if (sig != groundRockSig_) {
                groundRockSig_ = sig;
                world_.markGroundDirty(groundI0_, groundJ0_, groundI0_ + span, groundJ0_ + span);
            }
        }
        // ...NOT FOR A FLIGHT OVER IT (user 2026-11-13: "investigate hitching in the game" -- flying at 90 m/s the 64 m patch
        // was left every 0.7 s and each full rebuild was 15-23 ms of the frame): flying 30 m and more over the ground with
        // nothing loose anywhere, nothing can fall on it -- it is sampled again the moment you come down or something drops
        gpSay.sigMs = gpMs(gp0);
        // ...NOR ANY MOVE AT ALL WITH NOTHING LOOSE (user 2026-12-01's live hitch watch: "can you fix that hitch" -- "phys:
        // ground patch" 35-270 ms on every teleport and every fast run): the patch is the solver's floor and nothing else --
        // the player's ground is the voxel columns -- so with no body in the solver (a chip, a felled trunk, a dropped one:
        // liveBodies, resting ones counted) no one stands on it. Left where it was; the first body made is stepped AFTER
        // this runs again (stepLoose: here, then physics_.step), so it is sampled round you before that body's first step.
        // V2_GROUND_PATCH_ALWAYS=1: as before
        static const bool kPatchAlways = std::getenv("V2_GROUND_PATCH_ALWAYS") && std::atoi(std::getenv("V2_GROUND_PATCH_ALWAYS")) != 0;
        // ...AND NO BODY NEAR YOU (hitch watch 2026-12-01: 14-55 ms "phys: ground patch" every frame of a flight, path 2 --
        // re-sampled round you because a resting chip or trunk lay SOMEWHERE in the world). The patch is a floor round you
        // (kGroundPatchCols x kGroundPatchStep, 64 m): a body past kPatchBodyM cannot be on it, so it stays where it was --
        // under the bodies it last held. A body made near you (or one you come up to) brings it round you again
        constexpr float kPatchBodyM = 80.0f;
        if (!kPatchAlways && clip_.ok && !physics_.anyBodyWithin(player_.pos, kPatchBodyM) && !world_.groundDirty()) {
            gpSay.path = 1;
            return;
        }
        const auto gp1 = std::chrono::steady_clock::now();
        const bool flyingHigh = player_.fly && clip_.ok && !physics_.anyBodyWithin(player_.pos, kPatchBodyM) &&
                                player_.pos.y - lifeGroundM(player_.pos.x, player_.pos.z) > 30.0f && !world_.groundDirty();
        gpSay.groundMs = gpMs(gp1);
        if (flyingHigh) {
            gpSay.path = 1;
            return;
        }
        if (!physics_.groundCovers(player_.pos.x, player_.pos.z, VOXEL_M, kGroundMarginM))
            gpSay.path = 2, rebuildGroundPatch(true);        // the player has walked off it
        else if (world_.groundDirty())
            gpSay.path = 3, rebuildGroundPatch(false);       // it moved under him; keep the origin
    }

    // -----------------------------------------------------------------------
    // `recentre` FALSE KEEPS THE PATCH WHERE IT IS AND ONLY RE-SAMPLES.
    //
    // (user 2026-09-17: "keep pursuing the hoe glitch".)
    //
    // THE ORIGIN FOLLOWED THE PLAYER AT VOXEL GRANULARITY, so it moved on every
    // step -- and a partial re-sample is only valid over a patch at the SAME
    // origin, so the first attempt at this measured 35 rebuilds and 35 of them
    // FULL. The dirty box was right and could never be used.
    //
    // It did not need to move. The patch is 64 m across and the caller has just
    // checked groundCovers: if the player is still well inside it, the patch is
    // in a perfectly good place and recentring is work nobody asked for. So a
    // rebuild triggered by an EDIT keeps the origin and re-samples the bite
    // alone, and only one triggered by the player reaching the margin moves it
    // -- which is the rebuild that was always going to be full anyway.
    void rebuildGroundPatch(bool recentre = true);

    // SIXTY-FOUR METRES OF GROUND, for the same 25,600 samples the sixteen
    // metres used to cost -- 160 a side, as before, one every four voxels.
    //
    // The width is set by the longest thing that can fall on it. A felled pine
    // is twenty-six metres, so its crown lands well outside a sixteen-metre
    // patch and there was nothing under it: the tree went through the world.
    // Nothing walks on this height field -- the player's ground is answered on
    // the CPU against the voxel columns -- so trading resolution for reach
    // costs a chip a few centimetres of accuracy on a slope and buys a tree a
    // floor to land on.
    //
    // And it is CHEAPER in practice than what it replaces: four times the width
    // means the player leaves it far less often, and leaving it is the only
    // thing that rebuilds it.
    static constexpr int kGroundPatchCols = 160;
    static constexpr int kGroundPatchStep = 4;
    static constexpr float kGroundMarginM = 4.0f;
    std::vector<int16_t> groundPatch_;
    // Where groundPatch_ was last sampled from, so a partial re-sample can tell
    // whether the array it is amending still means the same thing. See
    // rebuildGroundPatch.
    int groundI0_ = 0, groundJ0_ = 0;
    bool groundHave_ = false;
    uint32_t groundRockGen_ = 0;   // the boulder snapshot the patch last looked at (maybeRebuildGroundPatch)
    uint64_t groundRockSig_ = 0;
    // WHAT THE LAST BLOW TOOK OUT, kept as a member so a swing does not
    // allocate: dig and carveModel fill it with the voxels actually removed,
    // and the piece that flies at you is meshed from exactly those.
    std::vector<uint8_t> spoilVol_;
    int spoilN_ = 0;
    // Turned once per blow so two chips never tumble the same way.
    uint32_t swingSalt_ = 0;
    // Where the last blow actually bit, in world metres.
    Vec3 spoilAt_{0, 0, 0};
    // ...and the quarter turn of whatever it was cut out of.
    float spoilYaw_ = 0.0f;
    // Whether the last blow was the one that put a tree on the ground. Read by
    // the swing log and nothing else.
    bool felled_ = false;
    // Whether the spawn has been checked against a world that actually exists.
    // See the note beside it in the frame loop.
    bool spawnSettled_ = false;
    double simMs_ = 0.0;
    // The falling snow's own clock, in seconds on the WALL -- see the block
    // that advances it, and V6Params::snowTime.
    double snowClock_ = 0.0;
    // How much of the blanket has settled, 0 to 1, and which STEP of it the
    // world was last meshed for -- see the accumulation block in onFrameRender.
    float snowLay_ = 0.0f;
    int snowStep_ = 0;
    // Over how long a full blanket arrives, and in how many re-meshes.
    static constexpr float kSnowBuildSec = 100.0f;
    static constexpr int kSnowSteps = 5;

    // -----------------------------------------------------------------------
    // THE SAME WORLD, WITH THE COLLIDERS GATHERED FURTHER OUT.
    //
    // walkWorld's six metres is right for a body: it is what you can walk into
    // this frame. Anything that TRAVELS needs its own reach, and the list is
    // the only thing that changes -- the terrain, the edits and the level are
    // the same world however far you are looking.
    //
    // ITS OWN VECTOR, so a wide gather cannot leave the walk's list holding
    // half the wood for the rest of the frame.
    WalkWorld wideWalkWorld(float reachM);
    // ...the same gather round any point, into `out` (a stuck arrow's or spear's footing, asked where IT is)
    WalkWorld walkWorldRound(const Vec3 &c, float reachM, std::vector<Solid> *out);

    // -- THE GROUND ONLY, WITH NO COLLIDER QUERY ----------------------
    //
    // walkWorld below re-runs collidersNear on every call -- a spatial query
    // that refills solids_ -- because the body it is built for has to know
    // about trunks and boulders as well as the floor.
    //
    // THE LIFE'S GROUND FUNCTION ASKS ONE QUESTION, "how high is the ground
    // here", and walkGroundM answers it out of terrain and edits alone. Built
    // from walkWorld it would have run a collider gather PER PROBE PER ANIMAL
    // PER FRAME and rewritten solids_ under everything else holding it -- a
    // hitch and an aliasing bug bought for a number that does not use the
    // field. So: the two pointers the probe reads, and nothing else.
    WalkWorld groundWorld() {
        WalkWorld w;
        w.terrain = &world_.terrain;
        w.edits = &world_.editStore();
        return w;
    }

    WalkWorld walkWorld();
    // (walkWorldWithLife -- walkWorld plus a row of pillars down every ground animal's spine, user 2026-10-13: "dont let
    //  the player clip through life" -- was REMOVED 2026-10-17, user: "remove the barrier between the player and the
    //  life. remove the hitbox relationship that was implemented ealier". The player's step is walkWorld again.)
    // ...AND BACK, VOXEL ACCURATE (user 2026-10-19: "also give the life hitboxes too, again make them voxel accurate. we
    // attempted the animals in the past, but the voxels were not accurate. the boxes were too big/ were not huggin the
    // life"): walkWorld plus WalkWorld::lifeIn over the ground animals near you, each tested against its own drawn
    // voxels (World::flyerBoxBody) -- no pillars, no boxes. Only the player's step asks it.
    WalkWorld walkWorldWithLife();
    void pushOutOfLife(const WalkWorld &w);   // after the step: out of any animal that walked into you
    std::vector<int> lifeWalls_;   // the animals near you this step that you are not already inside

    #include "world/app_cave.inl"
    #include "world/app_tunnel.inl"
    #include "world/app_bridge.inl"

    #include "world/app_sun.inl"
    #include "ui/app_locate.inl"
    #include "platform/app_capture.inl"
    #include "platform/app_tests_terrain.inl"
    #include "player/app_actions.inl"
    #include "player/app_bot.inl"
    #include "player/app_zombie.inl"
    #include "player/app_team.inl"
    #include "player/app_car.inl"
    #include "player/app_mapedit.inl"
    #include "player/app_net.inl"
    #include "platform/app_tests_interaction.inl"
    #include "platform/app_offline.inl"
