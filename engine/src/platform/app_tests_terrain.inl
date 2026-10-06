// app_tests_terrain.inl
//
// Lifted out of app.h, which was 17,043 lines with ~16,100 of them inside a
// single class. This file is #included INSIDE the body of ForestApp, at exactly
// the point the code used to sit, so the preprocessor sees the same text in the
// same order -- member declaration order, layout and initialisation order are
// all unchanged. It is not a standalone header and has no include guard.
//
// Contents: dig, shaft, ladybug, duck, kill, soil and float tests
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // WHAT A FELLED TREE ACTUALLY DOES, PRINTED, WITH NO WINDOW.
    //
    // This exists because the felling has now been "fixed" three times by
    // reasoning about it and has been wrong three times. The renderer cannot be
    // opened to look at it -- and should not be -- so the body is asked
    // directly: fell a tree, step the solver, and print where it is and what it
    // is doing, frame by frame.
    //
    // The three failures it is meant to tell apart, which look alike in a
    // sentence and not at all in a table:
    //
    //   IT DOES NOT MOVE          -- the pitch never leaves zero. Something is
    //                                holding it: a collider it cannot topple
    //                                off, or a body that never woke.
    //   IT BOBS                   -- y oscillates while the pitch stays put.
    //                                That is depenetration fighting gravity.
    //   IT FALLS AND KEEPS GOING  -- y runs away downward. Nothing under it.
    //
    // A fall that works looks like neither: the pitch runs from 0 to about 90
    // degrees over a second or two, y drops once and settles, and the speeds go
    // to nothing.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // DIG THE GROUND OUT FROM UNDER SOMETHING AND WATCH WHETHER IT FALLS.
    //
    // float_probe measures the GAP this leaves and proves the hole in the rule;
    // it cannot run the engine, so it cannot show the rule being obeyed. This
    // does: the real terrain, the real placements, the real dig, and
    // World::dropUndermined asked exactly where the swing path asks it.
    //
    // The pass condition is the user\'s rule, unedited -- nothing that has lost
    // the ground under it is still standing there.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // === DIG TEST === -- what each tool takes, and what the ground is made of.
    //
    // WITH NO WINDOW, for the reason --fell-test and --float-test have none:
    // the alternative is putting the game on screen and swinging at a hillside
    // by hand, which proves one spot on one run and cannot be repeated after a
    // change. This asks the real swing ray, the real toolTakes and the real
    // World::dig, at a column picked from the terrain rather than chosen.
    //
    // THREE THINGS ARE BEING PROVED, and they are the three that were asked for:
    //
    //   1. THE PROFILE. A column is turf, then a few voxels of soil, then a
    //      hundred voxels of stone, then bedrock. Printed as the materials
    //      actually found down the column, so the depths are read off the world
    //      rather than off the constants that made it.
    //
    //   2. THE TOOLS DISAGREE, AND ABOUT THE RIGHT THING. The shovel takes the
    //      soil band and refuses the stone under it; the pick does the reverse;
    //      and neither of them takes bedrock. That is one table, and it is the
    //      whole of what makes a shovel a different tool from a pick.
    //
    //   3. A PIT DOES NOT PAY OUT TWICE. Bite the same spot repeatedly and the
    //      swing must follow the hole DOWN -- if it cannot see the hole it
    //      stops on the surface that used to be there and hands back a chunk of
    //      ground that is no longer under it. Every bite is printed with the
    //      row it landed on, so a swing that cannot see the hole shows as a row
    //      that will not fall.
    // -----------------------------------------------------------------------
    void runDigTest();

    // The family a material id belongs to, for the tables above. Named rather
    // than numbered because a ramp is six ids that mean one thing, and "13" in
    // a test report tells nobody the shovel is standing in soil.
    static const char *matFamily(uint8_t m);

    // -----------------------------------------------------------------------
    // DIG STRAIGHT DOWN AND WATCH WHERE THE SPOIL GOES.
    //
    // (user 2026-09-14, twice: "digging up dirt seems to teleport the chunks to
    // the surface" / "still, when diging deep tin the ground, dirt voxels
    // teleport to the surface instantly this is wrong".)
    //
    // WRITTEN BECAUSE TWO FIXES WERE GUESSED AND SHIPPED. Both were reasoned
    // from the code and neither was measured, and the report came back
    // unchanged both times. A chip that is thrown out of a shaft is a NUMBER --
    // its height against the shaft floor it was born in -- and nothing in this
    // engine was asking for that number.
    //
    // IT RUNS THE LIVE FLOOR, NOT THE GENERATOR'S. --float-test hands
    // updateDebris a terrainAt built from heightVox alone, which is the world
    // as it was before anybody dug; under that backstop a chip in a shaft is
    // below the ground BY DEFINITION and is clamped to the surface every
    // frame. That would have shown this "bug" on a perfectly good engine and
    // hidden it on a broken one. The lambda here is the one the frame loop
    // uses -- walkGroundM, which has the holes in it.
    // -----------------------------------------------------------------------
    void runShaftTest();

    // -----------------------------------------------------------------------
    // KILL ONE OF EVERYTHING AND CHECK WHAT IT LEFT BEHIND.
    //
    // (user 2026-09-14, the five-part ask that this whole feature is.)
    //
    // FIVE THINGS HAPPEN WHEN AN ANIMAL DIES and four of them are invisible to
    // any test that only looks at whether it is gone: the flash, the pieces,
    // the sparks, the smoke and the steak. So this walks the /locate table,
    // teleports to each species in turn, aims at it, and swings until it is
    // down -- reporting every one of the five against what v1's rules say that
    // species should do.
    //
    // THE MEAT RULE IS THE POINT OF THE SPECIES LOOP. "there are unique animals
    // that dont drop anything, like the song birds and worms" -- so a test that
    // kills one rabbit proves the half that is easy. The column that matters is
    // the one where a songbird and a worm leave NOTHING and the frog beside
    // them leaves a steak.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // --duck-test: A MOTHER DIES AND HER BROOD CARRIES ON.
    //
    // (user 2026-09-15: "the babies should not dissapeare when the mother dies,
    // but stay on the field, and wander in random directions without their
    // mother ... the babies should cry".)
    //
    // THE FAILURE THIS EXISTS TO CATCH IS SILENT AND WAS ALREADY THERE. The
    // ducklings were not being deleted by anything that mentions ducklings:
    // they were retired by the population's ordinary distance test, which asks
    // how far the MOTHER is -- and a killed mother is a zeroed struct sitting
    // at the world origin, which is far from everywhere. Nothing logs that, and
    // at a glance a brood quietly fading out is indistinguishable from a brood
    // that swam off. So this asks the three questions separately: are they
    // still there, did they move, and did they weep.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // --lbug-test: DOES THE LADYBUG DOUBLE ITS RATE NEAR THE PLAYER?
    //
    // (user 2026-09-15: "if the player is near, the ladybug moves at twice the
    // rate, double in both fps but also movement speed".)
    //
    // NO TELEPORTING, AND NOTHING FORCED. The player stands still and the
    // ladybugs wander in and out of their own near band on their own, so one
    // run yields both populations -- and every sample is the real step, not a
    // rate arithmetic I could get right in the test and wrong in the engine.
    //
    // ONLY CRUISING FRAMES COUNT. A ladybug sitting on a stone has a speed of
    // zero whatever the distance, and averaging those in would drag both
    // buckets toward zero and hide the effect in the noise.
    //
    // THE ANIMATION IS MEASURED THE SAME WAY, off the frame counter, because
    // the user asked for BOTH and a change to one is not evidence about the
    // other -- the two are driven from one scaled dt in stepBugs and this is
    // what says so.
    // -----------------------------------------------------------------------
    void runLbugTest();

    // A SPAWN WITH A LAKE IN IT, OR THERE IS NOTHING TO TEST. Ducks follow
    // water, so this test is only as good as where --spawn drops you -- and
    // when the oak band was inserted the tiling moved, which put the long-used
    // --spawn 4242 somewhere with no lake in reach and made this print "no duck
    // in this wood". That is the spawn, not the ducks: 1, 7, 99 and 2026 all
    // pass. If this says there is no duck, try another seed before believing it.
    void runDuckTest();

    void runKillTest();


    // -----------------------------------------------------------------------
    // WHAT A BITE OF DIRT DOES THAT A BITE OF STONE DOES NOT.
    //
    // (user 2026-09-14: "digging dirt voxels is very glitchy. just match the
    // pick to stone mechanics, but for shovel to dirt.")
    //
    // THE TWO TOOLS ALREADY SHARE EVERY LINE OF THE EDIT. toolTakes lets the
    // pick at stone and the shovel at soil, and both arrive at the same
    // World::dig with the same radius -- so "match the pick's mechanics" cannot
    // be done by copying a path, because it is already the same path. Whatever
    // differs is in what the bite MEETS, and that is a measurement.
    //
    // Twelve bites into each, reported side by side: how much came out, how
    // many chunks had to be re-meshed, and -- the one that is not symmetric --
    // how many loose BODIES the bite cut free of the world.
    // -----------------------------------------------------------------------
    void runSoilTest();

    void runFloatTest();

    // -----------------------------------------------------------------------
    // TICK EVERY POPULATION AT A POINT, the way one frame of the wood does.
    //
    // WHY A WARMUP EXISTS AT ALL is written out at length in the offline
    // report, which does the same thing for the same reason: a population that
    // FILLS ITSELF OVER TIME reports its spawn state if you tick it once, and
    // most of these have a settling time measured in tens of seconds -- the
    // flying flock is born on a ring at 0.78-0.94 of 105 m and needs to cross
    // it before it is distributed the way play sees it.
    //
    // ONE LOOP RATHER THAN SIX, which is the one thing this does differently:
    // the report warms each population separately with its own count because
    // it is making a PICTURE and each system has its own settling time. A test
    // of where the animals ARE wants the state a running frame produces, and
    // that is all six advancing on one clock.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // EVERY POPULATION ONTO THE BAND, IN ONE CALL.
    //
    // The frame loop publishes them where each is ticked, which is six places;
    // a headless test ticks them all in one loop (warmLife) and then has to do
    // the same. It exists because --kill-test asks the BAND what is under the
    // crosshair -- see render/lifehit.h -- and an animal that has not been
    // published is, as far as that question is concerned, not there.
    // -----------------------------------------------------------------------
