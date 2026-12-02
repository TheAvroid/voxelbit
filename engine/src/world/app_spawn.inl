// app_spawn.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: choosing a spawn and nudging out of solids
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // HOW MUCH OF A WOOD THE LISTENER IS STANDING IN.  0 in the open, 1 under
    // a closed canopy, and it drives nothing but the ambience volume.
    //
    // IT IS THE PLANTING RULE, NOT A SECOND OPINION.  scene/chunks.h decides
    // whether a cell grows a tree with
    //
    //     saturate((dens - 0.30) / 0.32) * 0.92 + 0.05
    //
    // and the canopy-closure ramp inside it is reused here verbatim. A
    // separate "am I in a forest" field would be a second definition of the
    // wood, and two definitions drift apart the first time either is tuned --
    // the audible symptom being birds in a clearing.
    //
    // The 0.05 floor is deliberately NOT carried over. That floor is the
    // handful of stragglers a real clearing still has standing in it, and a
    // clearing you can still hear the wood from is not a clearing.
    //
    // BOTH BANDS COUNT: pine and birch are both woods, so birchMix does not
    // appear here at all.
    //
    // AND THERE IS NO SLOPE TEST, though the planter has one. kTreeSlope stops
    // a tree standing on scree; it does not stop scree being in the middle of
    // a forest, and cutting the birds because you stepped onto a boulder field
    // would put a hard edge in a signal that is otherwise smooth everywhere.
    //
    // THE WATER FADE IS KEPT, AND RAMPED. topMaterial paints sand up to 3.4 m
    // and the planter refuses that band outright -- a beach and a lake are the
    // one part of this world with no wood in them. Ramped over the four metres
    // above it rather than switched at it, which also lands the full level at
    // the same 7.6 m chooseSpawn calls "well clear of the shore". A step test
    // on the height field is exactly the pop the smoothing in
    // Ambience::update should not be asked to hide.
    // -----------------------------------------------------------------------
    float forestGain() const;

    // -----------------------------------------------------------------------
    // IS THERE WATER HERE, AND HOW FAR.
    //
    // ONE QUESTION, TWO WORLDS. On the measured ground the imagery knows where
    // the lakes are and `CoverField::waterDistance` rings out to find one; on
    // the invented landform there is no imagery at all and a lake is whatever
    // `lakeColumn` says it is. `usingCover()` is the only thing that tells
    // them apart, and a spawn picker that asked the cover alone would silently
    // accept anywhere at all on the `--no-dem` path -- every candidate would
    // come back "no water to fail on".
    //
    // RINGS OUTWARD AND STOPS AT THE FIRST HIT, which is waterDistance's own
    // shape: a shore costs a handful of lookups and open ground costs the
    // sweep. The step is coarse (8 m) because this is a gate, not a
    // measurement -- the exact distance only has to be good enough to rank.
    // -----------------------------------------------------------------------
    float waterWithin(float x, float z, float maxM) const;

    // -----------------------------------------------------------------------
    // STAGE ONE OF A SPAWN: A BIOME AT RANDOM, AND A SHORE INSIDE IT.
    //
    // (user 2026-09-19: "currently the player spawns in the same spot
    // everytime. instead have the player spawn at different locations that
    // have water. pick a biome at random.")
    //
    // WHY THERE ARE TWO STAGES AT ALL. The search below this was never random
    // in the way it looked: it drew 512 points from a 30..400 m ring around
    // opt_.camX/camZ and took the best, and 512 points in a 0.5 km2 disc is
    // dense enough that the best one is the SAME clearing whatever the seed.
    // Measured with tests/spawn_probe.cpp over twenty seeds: mean pairwise
    // distance 212 m, closest pair 1 m, and all twenty in the birch. That is
    // the report, exactly.
    //
    // FIRST HIT, NOT BEST. This stage samples the whole window and takes the
    // first point that qualifies. Taking the best instead would be a search
    // for one global optimum, and two seeds that both find it land in the same
    // clearing -- measured, that first cut put two of twenty launches one
    // metre apart. First-hit has no optimum to converge on: the same twenty
    // seeds came out with the closest pair 645 m away.
    //
    // WATER IS A GATE HERE, not the soft penalty it is in the scoring below.
    // That penalty only ever expressed a preference, so a seed whose disc held
    // no water still spawned -- "spawn near water" producing a spawn nowhere
    // near it is a bug this file already carries one note about.
    //
    // WHAT THE SECOND STAGE IS FOR is unchanged and is the reason this one
    // stops at "somewhere in the right wood, beside water": openness, sunlight
    // and not-on-scree are what make a spawn pleasant rather than merely
    // legal, and none of that was ever the problem.
    // -----------------------------------------------------------------------
    static constexpr float kSpawnWaterM = 60.0f;


    // WHERE THE GAME OPENS. One clearing in the pine, measured in game and
    // pinned here (user 2026-09-21). Written as constants rather than inline
    // so the two halves of a coordinate cannot drift apart in an edit -- the
    // same reason kPinnedSpawns is a table.
    // -- MOVED TO THE PINE'S FIRST PINNED CLEARING (user 2026-09-22: "make
    //    the 2067 152 231 the very first spawn point ... This needs to be the
    //    first pine forest spawn point") ------------------------------------
    //
    //    THE ROTATION WAS ALREADY RIGHT AND THAT WAS THE CONFUSION. --hop-test
    //    drives the real respawnToNextBiome and prints every landing: press 5
    //    is 2056, 224, which is row one of kPinnedSpawns. What a player never
    //    sees is that row, because the game OPENED in the pine wood and [G]
    //    leaves the wood you are in -- so the first pine you are taken to is
    //    five presses away, and the clearing the game opens at was a different
    //    one entirely.
    //
    //    ONE CLEARING NOW. The opening spawn and the pine rotation's first row
    //    are the same place, so "the first pine forest spawn point" means one
    //    thing however you arrive at it.
    //
    //    THIS SUPERSEDES -2131, -2073 AND ITS NORTH-EAST BEARING (user
    //    2026-09-22, earlier the same day). That clearing is not lost -- it is
    //    row two of the pine rotation at -2121, -2073, where it keeps its own
    //    east-facing bearing.
    // -- ...AND THEN TO THE ARCTIC (user 2026-09-26: "make sure that the
    //    player automatically spawns in the arctic now") --------------------
    //
    //    THE FOURTH MOVE OF THIS LINE, and the pine's history above is the
    //    reason it is a pinned row rather than a roll: a fixed opening is what
    //    was asked for every time the wood was the question. The pine
    //    clearing is still row one of the PINE's rotation, so [G] reaches it
    //    on the first press -- the arctic is last in the cycle.
    //
    //    WORLD -320, -860 IS THE ARCTIC ROW IN kPinnedSpawns, scored on the
    //    grafted Antarctic coast; see the note there. Only meaningful with
    //    the default DEM -- a pinned world or a --no-dem one takes the roll.
    //
    //    ...AND THE ISLAND (the same afternoon, "gather new data for the
    //    arctic"): the opening is the ARCTIC ROW of kPinnedSpawns now, whose
    //    place is Whalers Bay on the Deception Island its piece carries --
    //    resolved at load, see resolveArcticOpening. Nothing here to keep in
    //    step with it: this function asks the row.
    // ...AND WHICH WAY YOU ARE POINTED WHEN YOU GET THERE ------------------
    //
    // (user 2026-09-22: "when the player spawns at -2131 234 -2073, have the
    //  person face north east".)
    //
    // 225 IS SOUTH-WEST BECAUSE 0 IS NORTH. yaw is built everywhere in this
    // engine as atan2(d.x, -d.z), so zero looks down -Z and the angle grows
    // toward +X -- and the compass in app_hud.inl labels exactly that: N at 0,
    // NE at 45, E at 90, SW at 225. The heading and the letters drawn over it
    // cannot disagree, because this number is read against the same convention
    // they are.
    //
    // IT IS THE PINNED ROW'S OWN BEARING, not a fresh choice. kPinnedSpawns
    // says 225 for this clearing, and arriving by [G] and arriving by launching
    // the game are the same arrival -- a composed view that faces two different
    // ways depending on how you got there is two views.
    //
    // A CONSTANT BESIDE THE COORDINATE IT BELONGS TO, for the reason the
    // coordinate is two constants rather than an inline pair: the place and the
    // facing are one decision, and a bare number in the branch below is the
    // half of it that goes stale when somebody moves the clearing.

    // THE OLD OPENING, which the wood's diagnostics still start from -- see
    // woodDiagnostic in chooseSpawn. The pine rotation's first row.
    static constexpr float kWoodDiagAtX = 2056.0f;
    static constexpr float kWoodDiagAtZ = 224.0f;
    static constexpr float kWoodDiagYaw = 225.0f;

    // -- A RANDOM TROPICS BEACH (user 2026-10-04: "always spawn the player on a
    //    beach in the tropics" -- "a random beach") ------------------------------
    // Rolled over the tropics until a point is the beach's sand (Rock on ramp
    // 8/9 -- VoxelTerrain::tropicsBeach) with sand 3 m round it on all four sides,
    // so a real stretch of beach and not a speck, and dry. The beach is ~0.7% of
    // the block, hence the long roll; each try is one cover lookup. Faces the
    // nearest water. False with no tropics (or no beach found).

    void chooseSpawn();
    // A RANDOM SPOT EVERY SPAWN (Lake Tahoe, 2026-10-10, user: "can you spawn me in a random
    // location on each spawn"; --random-spawn): beside a lidar tree picked at random from the
    // .vbtrees -- so always in the scanned wood, with everything in it -- 2.5-6 m off its
    // trunk, on dry ground no steeper than ~30 degrees, facing anywhere. Sets opt_.camX/camZ
    // (LOCAL, the streamed ground's origin taken off) and opt_.yaw; false if none was found.
    bool pickRandomSpawn();
    // DEEP IN THE WOOD ROUND THE LAKE (user 2026-10-13: "spawn the player deeper in the forest"; --forest-spawn, the
    // launchers' default): beside a random lidar tree 400 m - 3 km in from the lake, at launch and every respawn
    bool pickForestSpawn();
    bool pickForestSpawnIn(const std::string &treesFile);   // (one file of records: the map's, or a streamed square)
    // THE FIRST SESSION'S SPAWN (user 2026-10-13: "spawn at 541 1030 1203 facing north west ... on the very first
    // session"): world (-7651, 13491), yaw -45 -- when there is no last position for the map; later launches resume
    // ...MOVED TO HOME (user 2026-10-20: "save the coords -237 977 -542. facing southwest. this is where the play should
    // initially spawn" -> "save it to /home"): local -237, -542 under the origin world (-8192, 12288) = world (-8429,
    // 11746), the eye at 977; south-west is yaw -135. `exact` (the very first session) = that spot itself; a respawn
    // rolls a random dry spot round it. /home goes here too (app_console)
    static constexpr double kHomeWorldX = -8429.0, kHomeWorldZ = 11746.0;
    static constexpr float kHomeEyeY = 977.0f, kHomeYaw = -135.0f;
    // /home 2 (user 2026-10-20: "save -401 989 -703 facing south as /home 2"): local under the same origin = world
    // (-8593, 11585), eye 989, south = yaw 180. Not a spawn, only the teleport
    static constexpr double kHome2WorldX = -8593.0, kHome2WorldZ = 11585.0;
    static constexpr float kHome2EyeY = 989.0f, kHome2Yaw = 180.0f;
    // ...BOTH EYES ARE tahoe40's HEIGHTS: world y there is metres above its datum, this many metres above sea level (its
    // .vbtile header). Another block (the 100 km one) re-bases world y on its own lowest ground; /home adds the difference
    static constexpr double kTahoe40DatumAsl = 1397.275146484375;
    bool pickFirstSpawn(bool exact = false);
    // /sethome (user 2026-10-30: "let me type /sethome in the game on run.bat. dont let the player do this on player.bat.
    // then remember that for the spawn point"): where you stand and the way you face, a WORLD point per map, in
    // %LOCALAPPDATA%\voxelbit-home-dev.txt (developer launches only -- never the players' build). Once set it is the
    // spawn: the first session's, every death's and [\]'s (exactly there, no random roll), and /home's
    struct SetHome { bool on = false; double x = 0.0, z = 0.0; float yaw = 0.0f; bool hasY = false; float y = 0.0f; };   // (y: the feet, local -- a home up in a cabin)
    SetHome setHome() const;               // this map's, read from the file (on false: none set)
    std::string saveSetHome();             // /sethome: here, now -- the console's reply
    // MORE THAN ONE HOME (user 2026-11-30): /sethome N (set) and /home N (go) -- %LOCALAPPDATA%\voxelbit-homes-dev.txt
    std::string numberedHome(bool set, const std::string &arg);
    bool hasNumberedHome(const std::string &arg) const;
    // THE SPAWN IS /home (user 2026-10-31: "when the player spawns in, make the exact spawn point the same as when the
    // player types /home" -> "Always /home"): ONE answer to where /home goes -- the newest cabin's spot, else the home
    // you set, else the map's own, else home -- and every developer spawn goes exactly there: each launch (no longer
    // where you left off), every death, [\]. The players' build has no /home and keeps its own (pickFirstSpawn).
    struct HomeSpot { Vec3 feet; bool hasY = false; float yaw = 0.0f; const char *what = ""; };   // (feet: local)
    bool homeSpot(HomeSpot *out) const;    // world/app_spawn.cpp; false: no ground loaded to put it on
    bool pickHomeSpawn();                  // ...a launch's start there, before the cabins are put up (houseResume after)
    // A FRESH GAME EVERY DEVELOPER LAUNCH (user 2026-10-20: "can you reset the game each time I login. just for
    // developer" + "and run.bat"): run.bat / developer.bat (not the players' build) neither load nor write the saves --
    // the last position, the world's digs and worked trees, the kit, the voxel memory -- so every launch starts as a
    // first session, at home, empty-handed, and player.bat's saves are left alone. Settings are still remembered.
    // V2_LOAD_SAVES=1 (a test's knob) loads them as before.
    // ...AND A NEW CUSTOMER'S TEST (V2_LICENSE_FORCE=new: tools/trial-test.bat, tools/launcher-buy-test.lnk -- user 2026-10-25: "make sure
    // that a new player always gets spawned in the correct starting postion"): the players' build, as a first session --
    // none of this PC's saves read or written, the last position included (lastPosFile). world/app_spawn.cpp.
    bool freshEachLaunch() const;
    // [\] = A FIRST BOOT, WITHOUT THE BOOT (user 2026-10-21: "make the \ key reset the game as if the player first booted
    // up the game ... spawn in its starting position, all of the discoveries reset ... starts at the start time" ->
    // "only apply this to run.bat"; later the same day, with the digs and felled trees: "only apply this to developer and
    // run.bat"): run.bat and developer.bat, never the players' build. See player/app_actions.cpp.
    void resetToFirstBoot();
    // ...BUT A LAUNCH PICKS UP WHERE YOU LEFT OFF (user 2026-10-10: "when I start the game
    // make sure the game remembers the last position it was at"): the feet's WORLD position,
    // yaw and pitch, beside the settings (voxelbit-lastpos.txt), every ~10 s and at exit;
    // read back at launch for the same map. A respawn still rolls a new random spot.
    bool resumeLastPos();
    void saveLastPos();
    int lastPosTick_ = 0;
    // -- THE WORLD AND THE KIT KEPT BETWEEN LAUNCHES (user 2026-10-13: "have the world remember the world we left
    //    behind. also have the game remember the voxels in the inventory. remember whats in the inventory like an axe")
    // voxelbit-world-<map>.txt beside the settings: every dug ground column (ClipGround::editsCopy), every worked tree,
    // boulder, bush and web -- gone, or the voxels taken out of it (TreeStream::savedWork) -- and the campfires set
    // down. voxelbit-inventory.txt: each tool carried and how many, by name, and the one in hand (the E menu's pencil
    // left out). The voxel memory was already kept (saveVoxMem). Saved at exit, the world every ~30 s and the kit
    // every ~10 s if they changed; read at launch. Never from a test (--background / --shot) unless V2_LOAD_SAVES=1.
    void saveWorld();
    void loadWorld();
    void saveInventory();
    void loadInventory();
    std::string worldSaved_, invSaved_;   // what the files hold now (a save that would write the same is skipped)
    int worldSaveTick_ = 0;
    bool resumeFly_ = false;   // resumeLastPos: the player was flying, at resumeY_ (feet, world y)
    float resumeY_ = 0.0f;
    bool resumeHasY_ = false;   // ...the file held the height (a walker under a cave's roof is put back there -- caveResume)
    bool resumedHere_ = false;  // resumeLastPos found THIS map's line (false: its first launch -- houseResume puts you in the cabin)
    // ...AND THE TOOL IN HAND (user 2026-10-27: "also make sure to remember the tool in hand"): its name, the line's last
    // field. run.bat/developer.bat's kit starts fresh (freshEachLaunch), so resumeHeldTool hands that one back and holds it
    std::string resumeTool_;
    void resumeHeldTool();

    // A spawn inside a trunk is a spawn you cannot walk out of: a tree is a
    // wall at every height, so the collision resolver has nowhere to push you.
    // The terrain test above cannot see trees -- they are placed per chunk and
    // no chunk existed yet -- so this runs once the ring is resident and steps
    // outward until the body fits.
    // How far a solid may rise above the ground before standing where it is
    // counts as being INSIDE it rather than on it. A voxel is 10 cm and the
    // player steps up rather more than that, so this is a low kerb: anything
    // taller is something you would be buried in.
    static constexpr float kSpawnStepM = 0.45f;

    void nudgeOutOfSolids();

    #include "ui/app_hud.inl"
    #include "ui/app_cinema.inl"
};

}  // namespace v2

