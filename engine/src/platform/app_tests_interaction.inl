// app_tests_interaction.inl
//
// Lifted out of app.h, which was 17,043 lines with ~16,100 of them inside a
// single class. This file is #included INSIDE the body of ForestApp, at exactly
// the point the code used to sit, so the preprocessor sees the same text in the
// same order -- member declaration order, layout and initialisation order are
// all unchanged. It is not a standalone header and has no include guard.
//
// Contents: hoe, palette, float sweep, rip, audit, food, wheat, clip, locate and fell tests
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // === LOCATE TEST === -- what /locate can find, and where it puts you.
    //
    // WHAT THIS IS FOR. /locate <animal> is nineteen rows of a table wired to
    // six populations, and a row wired to the WRONG ONE still compiles, still
    // teleports, and still prints a confident reply. The six fish are the
    // sharpest case: they share one vector and are told apart by an integer,
    // so `catfish` pointing at species 5 would quietly take you to a blue gill
    // for ever. Nothing about that is visible from a screenshot -- the two are
    // fish-shaped and both are in the water.
    //
    // SO THE SURVEY IS THE TEST. Every row is asked, once, from one spawn:
    // what it found, how far off, and -- for the fish -- whether the six
    // answers are six DIFFERENT animals, checked against the lake's own
    // census. A row that finds nothing is not a failure by itself (half the
    // table is gated to one wood) but it must find nothing for the reason the
    // table says, which is the `wood` column printed beside it.
    //
    // AND THEN ONE ARRIVAL OF EACH KIND, because the survey never moves: the
    // land case proves standNear's ordinary answer is the stand-off on dry
    // ground outside a trunk, and the water case proves the same loop walks
    // out of a lake instead of dropping the player on the bed.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // === CLIP TEST === -- is any animal inside a tree or a rock?
    //
    // WHAT THIS IS FOR. "the flys were caught flying inside a big rock." The
    // fix for that is spread over five files and nine populations, and every
    // one of those populations is a loop that runs a few hundred times a
    // second in a world nobody is looking at. A rule of that shape is not
    // verified by a screenshot -- you would have to be standing next to the
    // one boulder that has a swarm in it, on the frame it is there.
    //
    // SO THE CHECK IS THE ENGINE'S OWN QUESTION ASKED BACK. solidsTouch is
    // what the animals are now steered by; this walks every live creature
    // every frame and asks it, which means a population that is exempted by
    // accident fails here rather than in a report months later. The list comes
    // from livePoints, which every population had to grow -- nine structs in
    // seven files with nothing in common but a position.
    //
    // WHAT IS ALLOWED TO BE INSIDE SOMETHING. One thing: a perched songbird,
    // which is sitting on a branch in a crown. It is counted and printed
    // rather than skipped -- see LifeAt::inTree.
    //
    // IT MUST BE RUN IN BOTH WOODS. Half the table is gated to one of them
    // (--pine pins the other), and a bee, a frog, a mouse and a snake do not
    // exist at all in the pine band.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // === HOE TEST === -- does a swing turn the earth, and does it grow back?
    //
    // WHAT THIS IS FOR. v1's hoeTill is five rules in one function and four of
    // them are refusals -- only soil, never sand, one layer only, and put it
    // all back after forty-five seconds. A refusal that does not fire looks
    // exactly like a refusal that does until you are standing on a tilled
    // beach, and the one that puts it back cannot be watched at all without
    // waiting three quarters of a minute in front of the right square metre.
    //
    // THE REVERT IS TESTED BY MOVING THE CLOCK, not by waiting: World::till
    // stamps each column with the time it was turned and tillRevert takes a
    // time, so handing it one three minutes later is the same arithmetic the
    // engine does and needs no frames at all.
    // -----------------------------------------------------------------------
    void runHoeTest();

    // -----------------------------------------------------------------------
    // === WHEAT TEST === -- does a swing break a plant, and does it pay out?
    //
    // WHAT THIS IS FOR. The feature is five pieces in five files -- a second
    // ray, an edit that removes nothing solid, a mesher rule that was already
    // there, two kit slots and the drop pool -- and every one of them fails
    // QUIETLY. A ray that never meets a blade, a mow that takes no cells, a
    // probe that goes on reporting the plant it just cut, a drop spilled into a
    // slot nothing can pick up: all four look identical from outside, which is
    // a swing that does nothing.
    //
    // So this walks the whole chain with no window: find a stand of wheat, aim
    // at it, swing, and check each link by what it left behind.
    //
    // IT AIMS THE REAL CAMERA AND CALLS THE REAL HANDLER. breakWheat reads
    // forward() and eyePosition(), so pointing the player at the plant is the
    // only honest way to exercise the ray -- calling mow() directly would test
    // everything except the part most likely to be wrong.
    // -----------------------------------------------------------------------
    // -- THE PALETTE, AS SOMETHING YOU CAN OPEN IN MAGICAVOXEL -------------
    //
    // WHERE THIS IS CALLED FROM IS THE WHOLE MEASUREMENT. The table is served
    // first-come and it is built by the load order -- the terrain ramps, the
    // pines, the birches, the rocks and the decor, the held kit's reservation,
    // then the flyer band -- so a plate taken halfway through that sequence is
    // a plate of a palette that never renders. This runs at the BOTTOM of
    // onLoad, after every loader and after --stage and --level have had their
    // turn, which is the only point at which the table is the thing the game
    // actually runs on.
    //
    // WHAT IT COSTS: nothing but the boot. No window (pass --background), no
    // frame, no chunk streaming beyond what World::build already did.
    //
    // ADD --stage TO INCLUDE THE ASSET DECK and --level for the building.
    // Those two places register colours of their own and a plain run does not
    // open either, so the plain run is the WOOD's table -- which is the one
    // nearly every asset is authored against.
    void runPaletteVox();

    // -----------------------------------------------------------------------
    // TAKE AN APPLE OUT OF A TREE AND EAT IT, WITH NO WINDOW.
    //
    // (user 2026-09-17: "import the apple/oranges pick up mechanic" and
    //  "import the eating mechanics from v1 onto all of the food".)
    //
    // FOUR THINGS, AND EACH ONE FAILS SILENTLY ON ITS OWN. The models can load
    // and the kit slot still be -1 (the whole feature was dead exactly that way
    // once -- an empty last bite frame). The pick can find nothing in reach. A
    // fruit can be taken and grow straight back on the next re-mesh, which is
    // the trap hiddenScatter_ exists for and which was reported three times
    // against the flowers. And the bite can run without ever consuming.
    //
    // THE RE-MESH IS THE ONE WORTH SPELLING OUT. `adoptMany` rebuilds every
    // decor instance from the scatter with its mask back on, so a test that
    // counts the fruit in the same breath as the pick reads the one frame in
    // which it is right -- see the note over hideScatterOn. So this lets the
    // mesher answer before believing anything.
    // -----------------------------------------------------------------------
    // WHAT IS STANDING ON NOTHING IN THE MAP -- see World::auditLevelFloaters.
    // -----------------------------------------------------------------------
    // EVERY FLOATING THING IN THE WORLD, WITH NOTHING EXCUSED.
    //
    // (user 2026-09-17: "I need you to audit the game for floating objects ...
    //  we have attempted this multiple times and it is not working".)
    //
    // WHY --float-test WAS NOT ENOUGH, which is most of why this kept being
    // reported as unfixed while the test said PASS:
    //
    //   * ITS MODEL ARM EXCUSES ITSELF. "the tree did not come down in 60
    //     blows -- its crown is not counted". That branch was added for a good
    //     reason (a standing tree is not a floating canopy) and it fires on the
    //     exact case that matters: a trunk cut through while fellTree declines
    //     to take it. On the shipped build it fired at two spawns out of three.
    //   * ITS GROUND ARM DIGS INSIDE THE SWEEP IT IS TESTING. Thirty blows in a
    //     +-6 voxel cluster is 1.2 m across; dropTerrainHangers floods a 2.7 m
    //     box. Every voxel it disturbs is inside the box that judges it, so it
    //     cannot fail however broken the sweep is.
    //   * NOTHING ASKS TWICE. Every sweep in this engine runs in the frame of
    //     the blow and never again. A piece a box called "held from outside"
    //     stays called that after the thing holding it is cut, because the
    //     later blow floods a box that no longer contains the earlier piece.
    //
    // So this digs BIGGER THAN THE SWEEP, chops until the tree gives or two
    // hundred blows are spent, and reports COMPONENTS rather than a total --
    // see LooseReport, and the boulder that is 95% loose untouched. It changes
    // nothing. It is the measurement the fix has to be argued from.
    // -----------------------------------------------------------------------
    bool shovelBad_ = false;

    void runFloatSweep();

    // -----------------------------------------------------------------------
    // DOES A ROUND IN A WALL TAKE A STRIP OUT OF IT?
    //
    // (user 2026-09-17, THREE times: "the bullet impact chunks are still
    //  causing a vertical rip".)
    //
    // WHY THIS EXISTS RATHER THAN --fire-frame. That flag fires one round from
    // the camera on a named frame of the REAL LOOP, which means the level has
    // to render -- eight million triangles a frame -- and headlessly it takes
    // upwards of nine minutes to reach the shot. One shot per run, one bearing
    // per run, and the thing being hunted needs dozens of both.
    //
    // The carve and the sweep do not need a renderer. --float-audit already
    // loads the level and walks its grid with no frame loop at all; this does
    // the same and calls carveLevelToBody directly, hundreds of times, at
    // points picked off the map's own geometry.
    //
    // AND IT MEASURES THE SHAPE, NOT THE COUNT. "Breaking things vertically"
    // is a statement about DIMENSIONS: 2 x 2 x 25 is a rip, 5 x 4 x 5 is the
    // chip the shot is supposed to leave. A voxel total cannot tell them apart
    // and every report before this one was a voxel total.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // --level-reset-test -- DOES [G] ACTUALLY PUT THE MAP BACK?
    //
    // (user 2026-09-21: "when pressing g on the nuketown/fps mode. have it
    //  reset the map/level".)
    //
    // BYTE-EQUAL OR IT FAILED. A reset that restores "most" of a map is a
    // reset with a leak in it, and the only honest test of one is the solid
    // count coming back to the number it left -- not a count that is merely
    // bigger than the damaged one. levelSolidCount exists for this.
    //
    // THE CARVE IS THE REAL ONE. carveLevelAt is what a round calls, so this
    // damages the map the way a magazine does rather than by writing to a grid
    // directly -- which would prove nothing about the path that actually runs.
    //
    // AND THE LAMPS ARE COUNTED SEPARATELY, because they are the one kind of
    // damage NOT stored in levelVol_: a shot bulb is an erase from levelBulbs_
    // and a dressLevel stamp that never happens again. A reset that fixed the
    // walls and left the map dark would pass a geometry-only check.
    // -----------------------------------------------------------------------
    void runLevelResetTest();

    // -----------------------------------------------------------------------
    // --glide-test -- DOES A COAST OUT OF FLIGHT KEEP MOVING, AND SMOOTHLY?
    //
    // (user 2026-09-27: "when flying and pushing f to glide back down to the
    //  ground ... its currently very jittery and even stops and just falls
    //  down.")
    //
    // Climbs out of the spawn, sprint-flies forward, presses F and holds W
    // until the feet land -- all through the real Player::update with a fresh
    // walkWorld() per tick, as the frame does. A STALL is a tick that covered
    // under half the ground its own velocity promised. TRUNK COLUMN counts the
    // airborne ticks spent over a trunk's ground-anchored column: every one of
    // them was a tick the old rule walled. Run it over a wood (--tahoe).
    // -----------------------------------------------------------------------
    void runGlideTest();

    // -----------------------------------------------------------------------
    // --chip-hold-test -- DO THE CHIPS ON THE FLOOR STAY PUT WHEN YOU FIRE?
    //
    // (user 2026-09-24: "in the arcade mode, when shooting, the chunks that are
    //  on the floor from the bullet impact, are flickering. they flicker
    //  everytime the player shoots.")
    //
    // A round carves the level, and a carve thaws and re-floors every loose
    // piece whose window meets it (World::applyThaws). This fires a burst into
    // a wall, lets the pile settle and freeze, then fires three more rounds
    // beside it and measures how far each piece that was ALREADY LYING THERE
    // moves. A piece at rest on a floor that did not change should not move at
    // all; the flicker was each of them dropping through its window and
    // popping back.
    // -----------------------------------------------------------------------
    void runChipHoldTest();

    void runRipTest();

    // -----------------------------------------------------------------------
    // --pole-test: BREAK EVERY POST IN THE MAP AND WATCH IT COME DOWN.
    //
    // (user 2026-09-18: "on the nuketown map, the light pole is not being\n    //  subject to gravity when cut from the static terrain".)
    //
    // THE COMPANION TO --rip-test, AND THE TWO ARE A PAIR. That one says a
    // round leaves a chip rather than tearing a strip out of a wall; this one
    // says a post that is genuinely cut through comes away. Tightening either
    // guard until the other fails is exactly the loop this fault has been in,
    // so neither is allowed to be the only test that is run.
    //
    // A SINGLE ROUND DOES NOT SEVER A POST -- a bullet bite is 7 voxels and a
    // light pole is 5 across -- so this cuts with a radius that goes through.
    // Anything less tests whether the pole was hit, not whether it falls.
    // -----------------------------------------------------------------------
    void runPoleTest();

    void runFloatAudit();

    void runFoodTest();

    // -- IT MEASURES WHEAT, SO IT PINS ITS OWN GROUND ---------------------
    //
    // (found 2026-09-22, when the opening clearing moved to 2056, 224 and this
    //  went from PASS to "A CUT PATCH MUST BE EMPTY -- WRONG".)
    //
    // IT WAS NOT A REGRESSION AND THE PROOF IS ONE FLAG: the same build passes
    // at --cam-x -2131 --cam-z -2073 and fails at the new default. What differs
    // is the TUFT it happens to find. A tuft is a site with a size, not a fixed
    // patch (see the note on tall grass), so a wide one has stalks at a radius
    // one swing does not reach -- and "a cut patch must be empty" is an
    // assertion about the SWING that only holds where the tufts are small.
    //
    // A regression test whose verdict moves when the spawn moves is measuring
    // the spawn. This pins the ground it runs on, so the next person to move
    // the opening clearing does not have to rediscover that.
    //
    // --cam-x STILL WINS, which is what keeps it a pin and not a cage: the
    // failure above was found by pointing it somewhere else, and that has to
    // stay possible.
    static constexpr float kWheatTestX = -2131.0f;
    static constexpr float kWheatTestZ = -2073.0f;

    void runWheatTest();

    // How many blade voxels are still standing on this column, as the PROBE
    // sees it -- which is the same answer the mesher draws. See mow().
    // HOW MUCH WHEAT STANDS IN THIS COLUMN -- deliberately not bladeRowsAt.
    // A harvest takes the CROP and leaves the lawn (see World::mow's `only`),
    // so "is the patch cut" has to be asked about wheat; asked about blades
    // it counts the green grass that was never meant to go and reports a
    // correctly cut patch as full of stalks.
    int wheatRowsAt(int i, int j);

    int bladeRowsAt(int i, int j);

    // -----------------------------------------------------------------------
    // DOES THE COBRA COME AT YOU, AND DOES IT COST YOU ANYTHING.
    //
    // (user 2026-09-19: "have the cobra attack the player instead of running
    //  away from the player. same thing for the scorpion too.")
    //
    // WHY IT NEEDS A TEST OF ITS OWN. Nothing else in the suite ever gets near
    // one. Every creature is born at least 30 m out (the shared birth floor,
    // see Bunnies::fillSkunks) and a hunter only charges once you are inside
    // its flee sphere at 7 m -- so a test that stands still, which is every
    // other one, watches a cobra wander at its leash forever. --clip-test runs
    // 9000 cobra-frames at a mean 1.38 m/s, which is its WALK: proof that it
    // never noticed the player at all, and the reason that test could pass
    // either side of this change.
    //
    // So this one walks the player ONTO the animal and then stands there.
    // ----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // POINT STRAIGHT AT EVERY ANIMAL AND SEE WHICH ONES THE SWING FINDS.
    //
    // (user 2026-09-20: "fix the hitboxes of the life. I am clearly hitting the
    //  life, but it is not picking up.")
    //
    // WHY A PROBE AND NOT A READ-THROUGH. --kill-test already kills every
    // species and passes, because it stands the player right next to each one;
    // the report is about aiming at something in the world, which is a
    // different question -- is the BOX where the animal looks like it is, and
    // is the reach long enough to get there. Both are numbers, and neither is
    // visible from the source.
    //
    // For each live slot this points the camera exactly at the box centre --
    // the most generous aim there is -- and asks LifeHits::aim what it finds.
    // A miss with the crosshair dead centre is the bug, and the line says
    // whether it was the reach, the box, or the wrong slot coming back.
    // -----------------------------------------------------------------------
    void runAimTest();

    void runBiteTest();

    void runClipTest();

    // -----------------------------------------------------------------------
    // WHAT [G] ACTUALLY DOES, PRESS BY PRESS.
    //
    // (user 2026-09-22, on the pine rotation: "its not working".)
    //
    // THE REAL FUNCTION, NOT A COPY OF IT. This calls respawnToNextBiome the
    // same way the key does, so anything it prints is what a player gets --
    // including the pinned table, pinnedVisit_, the DEM clamp and teleportTo's
    // own water and clearance nudges, none of which a transcription can carry.
    //
    // IT PRINTS THE WOOD IT LANDED IN, not the one it asked for. Those come
    // apart exactly when something between the two moves you, which is the
    // class of bug this exists to catch.
    // -----------------------------------------------------------------------
    void runHopTest();

    void runLocateTest();

    // -----------------------------------------------------------------------
    // --fell-live: THE SAME FELL, IN THE GAME.
    //
    // (user 2026-09-22: "again, the cherry and oak trees seem to break on a
    //  delay" -- after --fell-test had reported every swap 0 ms late.)
    //
    // --fell-test steps its own loop with no rendering, so every frame it
    // measures is a frame with nothing else in it. The drain is budgeted per
    // FRAME and the break is on a GAME clock, so what decides whether a tree
    // comes apart on time is how long the game's frames really are while it
    // does -- and only the frame loop knows that. This waits for the world to
    // stream in, fells the nearest tree with --fell-test's own blows, and then
    // leaves the game to run: the drain, reveal and loud-frame lines it prints
    // are the game's own, and one line a second says what the frames cost.
    // Run with --background, like every automated launch.
    // -----------------------------------------------------------------------
    static constexpr int kFellLiveWarmFrames = 300;
    static constexpr double kFellLiveRunS = 20.0;
    static constexpr double kFellLiveEveryS = 6.0;
    int fellLiveTrees_ = 1;   // the first is felled when the run starts
    // -- V2_FELL_LIVE_HITS: STRIKE THE TREE WHILE IT FALLS --------------------
    //
    // (user 2026-09-22: "everytime I hit the tree as it is falling, it
    //  flickers".) Stand back with the tree in view, hit the felled trunk
    // through carveDebris every kFellLiveHitEveryS, and -- with
    // V2_FELL_LIVE_SHOTS=<dir> -- write the frames either side of the first
    // hit to disk, because a flicker is something to LOOK at.
    static constexpr double kFellLiveHitEveryS = 0.8;
    int fellLiveHits_ = 0, fellLiveShot_ = -1000;
    int fellLiveEarly_ = 1000;   // frames since the cut, for the per-frame census
    float fellLiveTrunkX_ = 0.0f, fellLiveTrunkZ_ = 0.0f;
    uint32_t fellLiveShotMask_ = 0;
    float fellLiveTx_ = 0.0f, fellLiveTz_ = 0.0f;
    int fellLiveFrame_ = 0, fellLiveSec_ = 0, fellLiveN_ = 0;
    bool fellLiveCut_ = false, fellLiveDone_ = false;
    double fellLiveSum_ = 0.0, fellLiveWorst_ = 0.0, fellLiveSim0_ = 0.0;
    double fellLiveCpu_ = 0.0, fellLivePhys0_ = 0.0, fellLiveDebris_ = 0.0;
    double fellLiveStream_ = 0.0, fellLiveLife_ = 0.0, fellLivePub_ = 0.0;
    World::Profile fellLiveProf_{};
    std::chrono::steady_clock::time_point fellLiveT0_{}, fellLiveLast_{};
    // -----------------------------------------------------------------------
    // V2_EDIT_LIVE=hoe|shovel|seed|heal -- AN EDIT IN THE REAL FRAME LOOP.
    //
    // (user 2026-09-23: "when using the hoe on the terrain, it glitches the
    //  ground. same thing when planting seeds. also using the shovel ... when
    //  the ground heals it also glitches the ground.")
    //
    // --hoe-test and --dig-test run inside onLoad: they drive World::update
    // with no frame, no trace and no DLSS, so they can prove what an edit
    // WRITES and never what it LOOKS like. This one runs in the frame loop:
    // it goes to tillable soil, looks at a patch a few metres off, makes the
    // edits the tools make on a timer, and with V2_EDIT_LIVE_SHOTS=<dir>
    // writes every displayed frame from the first edit on. The frames are the
    // evidence; the stale-compaction count says how often the chunk was about
    // to be handed an older shape of itself (see World::staleChunkBuild).
    // Launch it with --background and nothing else; it shuts the run down.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // V2_FIRE_LIVE -- THE RIFLE IN THE REAL FRAME LOOP, COUNTING WHAT IS DRAWN.
    //
    // (user 2026-09-24: the arcade chips "flicker everytime the player
    //  shoots", and "this is only a problem in the arcade mode".)
    //
    // --chip-hold-test cannot see this: headless, no model is loaded, so the
    // loose band is never reserved and there is nothing to blank. This runs in
    // the frame, fires a round every kFireLiveGap frames from the level spawn,
    // and asks -- at the moment the frame is about to be traced -- how many
    // live chips are masked off in the instance array. Any non-zero is a frame
    // drawn without them. Launch with --background --level --shot <png>
    // --shot-frame 620 (the shot is what ends the run).
    // -----------------------------------------------------------------------
    static constexpr int kFireLiveWarm = 240, kFireLiveGap = 18, kFireLiveRounds = 16;
    int fireLiveFrame_ = 0, fireLiveShots_ = 0, fireLiveBad_ = 0, fireLiveWorst_ = 0;
    int fireLiveSeen_ = 0;
    void tickFireLive();

    static constexpr int kEditLiveWarm = 300, kEditLiveShots = 150;
    int editLiveFrame_ = 0, editLiveEdits_ = 0, editLiveFirst_ = -1;
    bool editLiveReady_ = false, editLiveDone_ = false;
    Vec3 editLiveAt_{0.0f, 0.0f, 0.0f};
    double editLiveNext_ = 0.0;
    void tickEditLive(Falcor::RenderContext *ctx);

    void tickFellLive(Falcor::RenderContext *ctx, double cpuMs, double streamMs);

    // -----------------------------------------------------------------------
    // CUT THE NEAREST TREE THROUGH, from beside its trunk, the way a player
    // does. --fell-test's own chop, lifted out so --fell-live can fell a tree
    // inside the real frame loop with exactly the same blows.
    // -----------------------------------------------------------------------
    bool chopNearestTree(float *trunkX = nullptr, float *trunkZ = nullptr, int *bodySlot = nullptr);

    void runFellTest();


    // -----------------------------------------------------------------------
    // === REC TEST === -- can you start a recording with a gun in your hand?
    //
    // (user 2026-09-21: "the recording function doesnt work in the fps mode.")
    //
    // [R] IS TWO KEYS. With a gun up it reloads (user 2026-09-18: "reload with
    // r"); everywhere else it is the recorder. The chord that was supposed to
    // settle that -- ctrl+R -- had never been pressed by anything except a
    // person, and a person reporting "it does not work" cannot tell you which
    // of the four combinations they tried.
    //
    // IT PRESSES THE REAL onKeyEvent. Re-evaluating the same predicates here
    // would be a test that agrees with the bug, which is how --clip-test came
    // to pass while four species were never placed.
    //
    // WHAT IT WATCHES. recAsks_ counts calls INTO toggleRecording, so the
    // recorder declining for want of a display -- there is no window here --
    // cannot be mistaken for the key never arriving. The reload is watched as
    // an edge for the same reason: a gun that is already reloading returns
    // false from reloadGun and would read as "nothing happened".
    // -----------------------------------------------------------------------
    void runRecTest();
