// app_locate.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: biome/life tables, nearest-thing queries, teleport, /locate
// -----------------------------------------------------------------------------
    static const std::vector<BiomeName> &biomeNames();

    // -----------------------------------------------------------------------
    // THE LIFE /locate CAN TAKE YOU TO.
    //
    // "/locate skunk. this teleports the player to the nearest life."
    // (user 2026-09-14.) The biome table above takes you to a PLACE, which is
    // a coordinate this engine can compute from nothing; this one takes you to
    // an ANIMAL, which exists only where it is standing right now. So every
    // row below is answered by asking that population, never by arithmetic.
    //
    // ADDING AN ANIMAL IS ONE ROW, for the reason the biome table gives: the
    // parser, the list in both error messages and the teleport all read this,
    // so a creature cannot be half-registered. The one thing a row cannot
    // carry is WHICH population to ask -- six classes with six containers --
    // and that is the switch in nearestLife, which the compiler checks is
    // exhaustive.
    //
    // WHAT EACH COLUMN IS FOR:
    //
    //   stand  HOW FAR OFF YOU ARRIVE, and it is not decoration. Every land
    //          mammal has a flee sphere (MarchSpec::fleeInM) and landing
    //          inside it means the animal you asked to be taken to bolts
    //          before you have seen it do anything else. Each one is set
    //          outside its own hysteresis: the mouse's 8.6 m flee-out is why
    //          it is the odd number in the column. Anything that swims gets
    //          the minimum, because standNear walks out to the shore on its
    //          own and starting further out only skips usable ground.
    //
    //   woods  WHERE IT LIVES WHEN IT IS NOT HERE, as a SET of kWoodPine /
    //          kWoodBirch / kWoodOak -- VoxelTerrain's own bits, and the same
    //          value MarchSpec::woods carries. Only ever read on a miss, and
    //          then it is the difference between "there are none" -- which is
    //          wrong, there are plenty, one band over -- and taking the player
    //          to them.
    //
    //          IT WAS AN INDEX AND THE ENGINE HAS ALWAYS USED A SET. -1 / 0 / 1
    //          could not say "birch AND oak", which is exactly what the mouse,
    //          the grass snake and the frog are (kWoodBroad), so those three
    //          were written down as birch-only and the housefly, which is
    //          kWoodPine|kWoodOak, as pine-only. Nothing reported it: the
    //          readers asked `birchAt(x, z)`, so in a PINE wood an oak-dweller and
    //          a pine-dweller answered the same. --locate-test in `--oak`
    //          printed three TABLE WRONG lines the moment the check learned
    //          about the third wood, and all three were the column, not the
    //          engine. One vocabulary now, so they cannot drift again.
    //
    //   water  IT NEEDS A LAKE RATHER THAN A WOOD. Same job as `woods` for the
    //          nine populations in render/lake.h: with none in range the
    //          fallback is the nearest shore, which is where they will be.
    // -----------------------------------------------------------------------
    enum class Life {
        Bunny, Skunk, Armadillo, Porcupine, Mouse, Worm, Snake,
        // The desert's three and the blossom's one. The desert trio landed on
        // 2026-09-19 without rows here, so /locate could not reach three of the
        // engine's nineteen animals; the flamingo would have been the fourth.
        Gecko, Cobra, Scorpion, Flamingo,
        // ...and the arctic's, 2026-09-26.
        Penguin, PenguinChick,
        // ...the swamp's alligator and the desert's camel, 2026-09-28.
        Alligator, Camel,
        // ...and the pine wood's deer and the bear (pines and oaks), 2026-09-28.
        Deer, Buck, Bear, Cub,
        // ...and the doe on her own (2026-10-01 -- "Deer" is either sex now).
        Doe,
        // ...and the measured arctic's, 2026-09-29.
        Caribou, MuskOx, ArcticFox, PolarBear, Walrus,
        // ...and the green woods' squirrel, 2026-09-29.
        Squirrel,
        // ...and the pine wood's red fox and moose, 2026-09-29.
        RedFox, Moose,
        // ...and the Boundary Waters' own, 2026-09-30 (the birch overhaul).
        Wolf, Beaver, Hare, Chipmunk, Grouse,
        // ...and the wolf's pups, 2026-10-12.
        WolfPup,
        // ...and the night's great horned owl, 2026-10-12.
        Owl,
        // ...and the tropics' spider monkey and keel-billed toucan, 2026-10-01.
        Monkey, Toucan,
        // ...its apes, cats and parrots, 2026-10-02.
        Gorilla, Silverback, Orangutan, Jaguar, Panther, Macaw, RedMacaw, BlueMacaw, GreenMacaw, Cockatoo,
        GorillaBaby, Crab,
        // ...its iguana and wild boar, 2026-10-02.
        Iguana, WildBoar, Hummingbird,
        // ...and the woods' elk, 2026-10-02.
        Elk,
        // ...and the tropics' chickens, 2026-10-04.
        Chicken, Rooster, Raccoon, Cow, Chick,
        // ...and its sea, 2026-10-02.
        YellowTang, MoorishIdol, Parrotfish, Humuhumu, ReefShark, SeaTurtle, Dolphin, Stingray, Octopus,
        // ...and the user's reef fish, 2026-10-05 (lake species 24..29)
        BlueTang, Butterflyfish, Clownfish, RedSnapper, RoyalGramma, Angelfish,
        Ant, Fly, Ladybug, Frog, Firefly,
        Bee, Hive, Butterfly, Songbird, Flock,
        Salmon, Bass, Koi, Minnow, Catfish, Bluegill, Betta, Cod, Goldfish, Duck, Dragonfly, LilyPad,
        // ...and the Boundary Waters' fish, 2026-09-30
        Pike, Walleye, LakeTrout, Perch, Loon, Eagle,
        // ...and the swamp's, 2026-09-30
        Turtle, Cottonmouth, Bowfin, Gar,
        // -- AND TWO THINGS THAT ARE NOT ALIVE -------------------------------
        //
        // (user 2026-09-19: "give me a /locate apple command along with the
        // orange too ... teleports me to the nearest apple".)
        //
        // A CROP BELONGS IN THIS TABLE AND A LAKE DOES NOT, and the line
        // between them is the one the header above already draws: a biome is a
        // PLACE, which is a coordinate this engine can compute from nothing,
        // and everything in here is a THING, which exists only where it is
        // right now and can only be found by asking the world. An apple is the
        // second kind -- it hangs in one crown in a wood of them, at 15% of the
        // oaks, and no arithmetic says which. So it gets a row, the whole
        // machinery behind a row (the parser, Tab, both error messages, the
        // arrival and --locate-test) comes with it, and the one thing it needs
        // that no animal did is the `fruit` flag below.
        Apple, Orange,
        // ...and the horse, 2026-10-19 (last, so no row above moves)
        Horse,
        // ...and the roster's four /tp could not reach (user 2026-12-08: "im typing /tp goat, but cant find any"), last too
        MountainGoat, SnowBunny, Turkey, CamelCalf,
    };

    struct LifeName {
        const char *name;
        const char *alias;   // "" for none
        Life life;
        float stand;
        // A SET OF kWood* BITS, never an index -- see the column note above.
        // kWoodAll is "anywhere", and it is what every row that used to say -1
        // means.
        uint8_t woods;
        bool water;
        // ONLY AFTER DARK. The survey below judged a row by its wood and its
        // water and knew nothing about the clock, so the firefly -- which the
        // engine will not spawn until the sun is 3.4 degrees under -- came back
        // "NONE, AND IT SHOULD BE HERE" on every daytime run and failed the
        // whole test. A test that is always red is a test nobody reads, and it
        // would have hidden a real row breaking behind it.
        bool night = false;
        // NOT AN ANIMAL. Two readers need to know: the menu, which would
        // otherwise list an apple under "life", and --kill-test, which walks
        // this table shooting everything in it and has already had to make
        // this exception by hand twice (the hive and the lily pad, named in
        // its own code). A flag on the row is the version of that which a new
        // crop cannot forget to join.
        bool fruit = false;
    };

    static const std::vector<LifeName> &lifeNames();

    // ONE BIT -> ITS BAND, AND ITS NAME. Both take a single kWood* bit, never
    // a set: a set is a question with up to three answers and nearestWoodX is
    // what turns it into one.
    static Biome woodBiome(uint8_t bit) {
        return (bit & kWoodBirch)    ? Biome::Birch
               : (bit & kWoodOak)    ? Biome::Oak
               : (bit & kWoodCherry) ? Biome::Cherry
               : (bit & kWoodDesert) ? Biome::Desert
               : (bit & kWoodArctic) ? Biome::Arctic
                                     : Biome::Pine;
    }
    static const char *woodWord(uint8_t bit);

    // -----------------------------------------------------------------------
    // THE NEAREST OF THE WOODS A ROW LIVES IN.
    //
    // A ROW'S `woods` IS A SET, so "take me to where it lives" has up to three
    // right answers and the useful one is whichever band is closest -- a mouse
    // is birch AND oak, and walking a player past the oak band to reach the
    // birch one is a longer trip to the same animal. Returns which bit won, so
    // the reply can name the wood it actually picked.
    //
    // kWoodAll NEVER REACHES HERE: a row that lives everywhere and found
    // nothing has nowhere better to be sent, and locateLife says so instead.
    // -----------------------------------------------------------------------
    bool nearestWoodAt(uint8_t woods, float *outX, float *outZ, uint8_t *outBit) const;

    // -----------------------------------------------------------------------
    // WHERE THE NEAREST ONE OF A KIND IS, or false if none is live.
    //
    // FALSE IS THE ORDINARY ANSWER, NOT AN ERROR. A population only exists
    // inside the streaming ring -- see the fill in each of these files -- so
    // asking for an armadillo from the birch wood finds nothing because there
    // IS nothing, and the caller's job is then to say where they are instead.
    // -----------------------------------------------------------------------
    // -- A /tp <animal> THAT IS STILL LOOKING (2026-09-28) --------------------
    //
    // A population only exists inside the streaming ring, and it is born over
    // a few seconds after you arrive -- so "/tp alligator" from the pine wood
    // lands you in the swamp with none alive yet. Rather than make you type it
    // again, the command stays armed for kPendingTpMs and finishes the jump the
    // frame one is found. Called every frame from the app's tick.
    static constexpr double kPendingTpMs = 25000.0;
    const LifeName *pendingTp_ = nullptr;
    double pendingTpUntil_ = 0.0;
    void armPendingTp(const LifeName &ln) {
        pendingTp_ = &ln;
        pendingTpUntil_ = simMs_ + kPendingTpMs;
    }
    void tickPendingTp();

    bool nearestLife(Life k, Vec3 *at) const;

    // A HIVE IS NOT A POPULATION. It is decor hanging in a birch crown, so
    // there is no class holding a list of them -- World::decorNear is the
    // register, and it is the same query the bees themselves are handed.
    //
    // ASKED FRESH AND WIDE RATHER THAN READING hivesNear_. That list is
    // gathered to kBeeHiveM (40 m) because that is how far a bee cares; a
    // command that can only find a hive already well within earshot of one is
    // not worth having. The reach here is the loaded ring's own, and the scan
    // is over resident chunks only, which is a one-off cost on one keystroke.
    //
    // THE POSITION IS A CORNER, which decorNear says in its own comment and is
    // worth repeating at the one caller that AIMS at the result: the hive is
    // about a metre across, so the crosshair lands on its edge rather than its
    // middle. Close enough to be looking at it, and the bees orbiting it are
    // what the eye finds anyway.
    bool nearestHive(Vec3 *at) const;

    void setConsoleOpen(bool on);

    // The centre of the nearest band of `b` to the player, in world x. The
    // bands repeat with period 2 * kBandW, so this is the band centre plus
    // whichever whole period lands closest.
    // -----------------------------------------------------------------------
    // THE NEAREST SHORE, for /locate water.
    //
    // TWO SEARCHES, AND THE SECOND ONE IS THE POINT. Finding a wet column is
    // easy; arriving ON it drops you on the LAKE BED, underwater, which is not
    // what "take me to water" means. So the wet column is only an anchor, and
    // the spot returned is the nearest DRY column to it -- a shore, looking at
    // the water rather than standing in it.
    //
    // RINGS RATHER THAN A GRID because the answer wanted is the nearest one,
    // and a ring search returns it in the order it wants. 6 m steps out to
    // 6 km: lakes are basin-gated and sparse (0.97% of the world is wet, and
    // the nearest one to the origin is several hundred metres away), so a
    // coarse ring is what keeps this from being a second of stalling.
    // -----------------------------------------------------------------------
    // `woods` is a SET of kWood* bits, kWoodAll for any -- the frog is the only
    // row that narrows it, and it has to: sending it to the nearest lake full
    // stop lands it on a PINE shore, where fillFrogs gates it out and it will
    // never appear. See its row in lifeNames.
    bool nearestWater(float *outX, float *outZ, uint8_t woods = kWoodAll) const;

    // THE PERIOD IS THE WORLD'S, NOT A COPY OF IT. This read
    // `2.0f * kBandW` -- correct while there were two woods, and silently wrong
    // the moment a third was inserted: /locate pine would have walked you to a
    // multiple of 1600 m when the pine band now repeats every 2400, which lands
    // in whichever wood happens to be there. Nothing would have reported it;
    // you would simply have arrived among the wrong trees.
    //
    // Derived from bandCount() so a fourth wood cannot reintroduce it.
    // -----------------------------------------------------------------------
    // [G] -- RESPAWN INTO THE NEXT BIOME, AND KEEP PRESSING TO CYCLE.
    //
    // (user 2026-09-19: "have it where the keybind g respawns the player to a
    //  new biome. if the player keeps pressing g to respawn, it cycles through
    //  the biomes.")
    //
    // THIS IS /locate <wood> WITH A CURSOR ON IT. That command is the tested
    // path to a band -- nearestBandX picks the nearest repeat of the tiling
    // rather than an absolute coordinate, teleportTo gathers the trees round
    // the DESTINATION before it stands you up, and --locate-test walks all five
    // every run. Writing a second way to arrive in a wood would be a second
    // thing to keep true.
    //
    // THE FIRST PRESS STARTS FROM WHERE YOU ARE. The cursor is -1 until then,
    // and it is seeded from the band under your feet -- so press one takes you
    // OUT of the wood you are standing in, which is what "respawn me somewhere
    // new" means. Seeding it with 0 would make the first press a no-op for
    // anyone who happened to be in the pine.
    //
    // AND THE DROP MOVES EVERY TIME. A pure band hop keeps z, so the fourth
    // lap of a five-band cycle would put you on the exact spot of the first --
    // five places, for ever. Each press walks z on by a hashed stride, so a
    // lap comes back to the same WOOD and not to the same clearing.
    //
    // A PINNED WORLD HAS ONE BIOME AND SAYS SO. Cycling a list of one is a key
    // that looks broken, so there the press is still a respawn -- a new drop in
    // the only wood there is -- and the reply names it.
    // -----------------------------------------------------------------------
    // -- LOAD THERE FIRST, THEN GO ------------------------------------------
    //
    // (user 2026-09-27: "when pressing g to respawn, load in the world first,
    //  then teleport the player. having a loading... text display underneath
    //  the cursor. make sure the text is gold.")
    //
    // The destination is chosen exactly as before; only the arrival waits.
    // World::setPrefetch adds a disc of kHopPrefetchChunks round it to what the
    // streamer loads -- over frames, at the walk's own adopt budget, which is
    // what the 2026-09-20 prime (a whole ring in one press) got wrong -- while
    // the player stays where they are with "loading..." under the crosshair
    // (drawNoticeGui). tickHop makes the jump once every chunk of that disc is
    // resident, or after kHopMaxWaitS whatever is left. The rest of the ring
    // then fills outward from the player as any arrival does.
    //
    // `deferred` is the key's; --hop-test calls straight through and expects
    // the player to have moved when the call returns.
    static constexpr int kHopPrefetchChunks = 7;      // 179 m round the landing
    static constexpr double kHopMaxWaitS = 12.0;
    // -- ...THE WHOLE RING, AND YOU KEEP PLAYING (user 2026-09-27: "make sure
    //    that you load all of the terrain before you load the player in", then
    //    "have the loading text with the bar stay on the screen without taking
    //    the player away from the game") ----------------------------------
    // The prefetch disc is the destination's WHOLE resident ring now, not
    // 179 m of it: the rest used to stream in round the player after the
    // jump, at the walk's budget, and that was the lag. The player's own ring
    // stays up and they play on with "loading..." and a bar on screen; the
    // jump is made once every chunk of the destination's disc is resident, or
    // after kHopRingMaxWaitS. (A cover that pointed the streamer at the
    // destination and held the player was tried first -- asked away.)
    static constexpr double kHopRingMaxWaitS = 30.0;
    // -- WHAT IS LOADED BEFORE THE JUMP (user 2026-09-27: "when pressing g, it
    //    reloads the current terrain the player is in. fix this") ---------
    // Two WHOLE detail rings do not fit (12.3 GB of a 10 GB budget), and
    // holding the player's own ring small to make room (World::setNearRadius,
    // kept) turned their surroundings into the far form in front of them --
    // "it reloads the current terrain". So the player's ring is left alone,
    // and the destination gets its detail round the landing (kHopDetailChunks)
    // plus its WHOLE far ring: on arrival there is ground everywhere out to
    // 768 m, and the rest of the detail fills outward from the player, the way
    // it does on any walk (the far form stands in wherever it is missing).
    static constexpr int kHopDetailChunks = 6;   // 154 m of full detail at the landing -- the FLOOR now
    static constexpr double kHopSpareGB = 0.5;     // left free while the destination loads
    static constexpr double kHopChunkSlack = 1.1;  // over its slab share -- which already carries the far ring's
    static constexpr int kHopFarBudget = 16;   // far forms a frame while it loads -- see the stream call
    // -- ...AND TWO SECONDS MORE ONCE IT HAS (user 2026-09-29: "you're still
    //    loading the player in before all the chunks are finished. can you
    //    just add 2 more seconds to the load time before the player teleports
    //    to a new location") ---------------------------------------------
    // The streamer keeps working the whole time -- the last chunks of the
    // disc finish their builds and the far ring its uploads -- and the jump
    // waits this long after the prefetch first reports nothing missing. The
    // bar spends its last kHopSettleShare on the hold.
    // -- ...AND TAKEN BACK OUT (user 2026-09-30: "restore the biome teleport
    //    loading speed before we extended it ... its not working. when
    //    spawning in a new biome, the fps is still too low as the terrain is
    //    generating"). The hold did not change what the frame rate does after
    //    the jump -- the outer detail band still builds round the player then
    //    -- so it only made the wait longer. Zero: the jump is made the moment
    //    the prefetch reports nothing missing, as before 2026-09-29.
    static constexpr double kHopSettleS = 0.0;
    static constexpr float kHopSettleShare = 0.0f;
    struct PendingHop {
        bool on = false;
        float x = 0.0f, z = 0.0f;
        double t0 = 0.0;
        double readyT = -1.0;   // when the prefetch first had nothing missing
        std::function<void()> arrived;
    } hop_;
    bool hopPending() const { return hop_.on; }
    void hopTo(float x, float z, bool deferred, std::function<void()> arrived);
    // 0..1, for the bar.
    float hopProgress() const;
    // Once a frame, after the world has streamed.
    void tickHop();

    // -- [G] HELD: THE BIOME MENU ------------------------------------------
    //
    // (user 2026-09-27: "let me hold the g keybind, then a menu pops up. it
    // contains all the biome names. while g is being pressed, left the cursor
    // select which biome to teleport to. if the person is in the pine forest
    // and selects pine forest again, then it teleports the person to a
    // different location in the pine forest.")
    //
    // Pressing G opens it and frees the cursor; a left click on a name goes
    // there (the same deferred hop -- load it, then jump); letting go of G
    // closes it. `key` is a wood bit on a measured world and an index into the
    // reachable biome list on the classic one -- see respawnToBiome.
    bool biomeMenu_ = false;
    uint8_t forceWood_ = 0;   // respawnToNextBiome's target, when the menu chose it
    struct BiomeItem {
        std::string name;
        int key = 0;
        bool here = false;
    };
    bool measuredHop() const {
        return world_.terrain.forced && world_.terrain.usingDem() && !opt_.terrainClassic;
    }
    std::vector<BiomeItem> biomeMenuItems() const;
    void respawnToBiome(int key);
    // -- THE PLACES (opt_.places, --places): the compass's list on earth.bat (user 2026-11-13) -- key kPlaceKey0 + i --
    struct PlaceItem {
        std::string name, dem;
    };
    static constexpr int kPlaceKey0 = 1000;
    std::vector<PlaceItem> placeList() const;
    bool switchPlace(int i);           // another map: save, then relaunch on it (onShutdown) -- false if it cannot
    std::string relaunchDem_;          // set by switchPlace: onShutdown starts the game again on this map

    void respawnToNextBiome(bool deferred = false);

    // -----------------------------------------------------------------------
    // THE NEAREST REPEAT OF A BAND -- THAT THIS WORLD ACTUALLY HAS.
    //
    // (user 2026-09-22: "the cherry spawn point, and the desert spawn points
    //  seem to broken, they are not spawning in the right biomes".)
    //
    // MEASURED WITH tests/biome_hop_probe.cpp, which replays a lap of the [G]
    // cycle against the real DEM and prints what woodBit says at each landing:
    //
    //     dem rmnp50  span 8333 x 8333 m  ->  clamped to +-3967
    //       cherry   -3967   birch   WRONG BAND  CLAMPED
    //       desert   -3967   birch   WRONG BAND  CLAMPED
    //
    // THE ARITHMETIC WAS NEVER WRONG. This returned the nearest repeat of the
    // band full stop, and respawnToNextBiome then CLAMPED that to the DEM
    // window -- which exists for a real reason (outside it the height clamps
    // per row and the world is infinite straight ridges) and which nothing
    // told about bands. The clamp moved the destination hundreds of metres
    // along x, and hundreds of metres along x is a DIFFERENT WOOD.
    //
    // WHY CHERRY AND DESERT AND NOT THE OTHER THREE. They are band indices 3
    // and 4, the two furthest from the origin in the tiling, so their nearest
    // repeat is the one most likely to sit outside a window that is about two
    // periods wide. Pine, birch and oak were landing correctly the whole time,
    // which is exactly what was reported.
    //
    // SO THE WINDOW IS ASKED HERE, where the answer is still a band. Every
    // repeat is 4000 m apart and the window is 7934 m across, so a band always
    // has at least one repeat inside it; the nearest of those is the honest
    // answer to "take me to the cherry wood".
    //
    // WITH ROOM FOR THE ROAM. Callers add up to 0.4 * kBandW of jitter across
    // the band, so a centre that only just fits would be clamped again the
    // moment the jitter pushed it out. Holding that much back means the clamp
    // downstream never has anything to do -- it stays as the backstop it was
    // written to be rather than the thing that picks the wood.
    //
    // AND IF NOTHING FITS the band genuinely is not in this world -- a DEM
    // window narrower than one period -- so the unwindowed answer is returned
    // and the clamp does what it did before. That is a world where [G] cannot
    // reach five woods, which is a fact about the data rather than a bug here.
    // -----------------------------------------------------------------------
    bool nearestPieceOf(Biome b, float *outX, float *outZ) const;

    // -----------------------------------------------------------------------
    // WHERE THE TREES ACTUALLY ARE -- for a world that is all one wood.
    //
    // (user 2026-09-18: "/locate birch does not work. make it work.")
    //
    // A BAND CENTRE IS A MEANINGLESS COORDINATE IN A PINNED WORLD, and that is
    // the whole of what was wrong. --acadia pins the island to birch, so
    // nearestBandX answers with a number that is birch, like every other number
    // in that world: the player was teleported ninety metres inside an
    // identical wood, the reply said "birch forest", and nothing they could see
    // had changed. Refusing (what it did before) and hopping (what it did
    // after) are the same experience from the keyboard -- the command does
    // nothing.
    //
    // SO IT GOES TO A STAND. The one thing "take me to the birch forest" can
    // honestly mean where everything is birch is take me to where the birch is
    // THICK -- out of whatever clearing, bare ridge or shore the player is
    // standing in and under a canopy. standDensity is the field that plants the
    // trees (see the gate in chunks.h), so it is the same question the wood
    // itself is answered with, and it costs no chunk.
    //
    // FAR ENOUGH TO BE FELT. kStandMinM is 150 m -- half a view disc, so the
    // trees around you when you arrive are not the ones you left. A closer
    // "best" spot is worse than a slightly thinner one further out, which is
    // why distance gates the candidates rather than scoring them.
    //
    // ON THE DATA, NOT IN THE LAKE, AND WHERE A TREE IS ALLOWED. The same three
    // conditions the spawn picker uses, for the same reasons -- see chooseSpawn
    // -- and with the DEM window clamp the band answer needed anyway.
    // -----------------------------------------------------------------------
    static constexpr float kStandMinM = 150.0f;
    static constexpr float kStandMaxM = 420.0f;
    bool nearestStand(float *outX, float *outZ) const;

    // `dryLand` steps the arrival clear of water. OFF by default, and that is
    // the point: most callers are aiming AT something, and half the life in
    // this engine lives in a lake. /locate fish, bass, koi, duck and lily all
    // want the water's edge, and a blanket step put the player 8 m inland with
    // the fish out of reach -- measured, --kill-test: "no aim: it is 5.5 m off
    // (-2.8 m up)" on every water row at once.
    //
    // [G] is the one caller with no target: it asks for a BIOME, so anywhere
    // dry in that band will do. See respawnToNextBiome.
    void teleportTo(float x, float z, bool dryLand = false);

    // Point the camera at a world position. The asset deck's own two lines --
    // see stageSubject, which now calls this -- pulled out because /locate
    // needs exactly the same thing: being set down beside an animal and left
    // facing the other way is not being taken to it.
    void lookAt(const Vec3 &p) {
        const Vec3 aim = p - pos_;
        const float len = maxf(0.01f, length(aim));
        yaw_ = atan2f(aim.x, -aim.z) * 180.0f / PI;
        pitch_ = asinf(clampf(aim.y / len, -1.0f, 1.0f)) * 180.0f / PI;
    }

    // -----------------------------------------------------------------------
    // WHERE YOU STAND TO LOOK AT SOMETHING -- WHICH IS NOT WHERE IT IS.
    //
    // ARRIVING ON THE ANIMAL IS WRONG TWICE OVER. On land it puts the player
    // inside a body and inside its flee sphere, so the thing you asked for
    // bolts on the frame you appear. On water it puts you on the LAKE BED,
    // underwater, which is the trap /locate water already carries a paragraph
    // about -- and every fish, duck, dragonfly and lily pad in the table is on
    // water.
    //
    // SO IT IS ONE RING SEARCH OUTWARD FROM THE CREATURE, starting at that
    // row's own stand-off and taking the first column that is not wet. ON LAND
    // THAT IS THE STAND-OFF ITSELF, because the ground beside a skunk is dry;
    // OVER WATER THE SAME LOOP WALKS OUT TO THE SHORE on its own. Two cases,
    // no branch -- and the water half is nearestWater's second pass, which is
    // the same answer arrived at by the same means.
    //
    // THE SWEEP STARTS ON THE PLAYER'S OWN SIDE. Every point on a ring is the
    // same distance from the animal, so with no preference the arrival side is
    // wherever k == 0 lands -- and being sent round to the far shore of a lake
    // to look at a fish is a long walk for nothing. Opening the sweep at the
    // bearing back toward the player and widening it alternately each way
    // makes the accepted spot the nearest acceptable one to where you were.
    //
    // 1.5 m STEPS, AND THE REACH IS THE CALLER'S. Finer than nearestWater's 6 m
    // because this one is placing a body rather than finding a lake. The reach
    // defaults to 400 m, which is a lake's half-width as seen from an animal
    // swimming in it -- past that there is no shore to reach and the caller is
    // better off being told.
    //
    // IT IS A PARAMETER BECAUSE /locate <lake> BROKE IT. That one starts from
    // the middle of the whole water body rather than from a fish somewhere in
    // it, and this window holds a five-kilometre reservoir: every bearing was
    // still water at 400 m, the sweep failed, and the fallback stood the player
    // at the centre -- where placeOnGround does exactly what it says and puts
    // them on the BED, underwater, in the dark. A cap that is right for one
    // caller is not a constant.
    // -----------------------------------------------------------------------
    bool standNear(float tx, float tz, float stand, float *outX, float *outZ,
                   float reach = 400.0f) const;

    // Put the player beside `at` and face them at it. Returns how far off the
    // arrival ended up being, which is what the reply quotes -- a fish reached
    // from forty metres of shore and one reached from four are both "the
    // nearest salmon", and the number is the only thing that says which.
    float teleportToLife(const Vec3 &at, float stand);

    // The names in the table, wrapped -- the console's reply window is one
    // TextUnformatted and will not wrap for itself, and nineteen animals on
    // one line runs off the side of the screen.
    //
    // BUILT FROM THE TABLE, so the help can never list a creature /locate does
    // not know or miss one it does.
    //
    // `fruit` PICKS WHICH HALF, because an apple listed under "life" is a lie
    // the size of the word. The wrap counts what it PRINTS rather than where
    // the row sits in the table -- counting the index instead leaves a hole
    // wherever the filter skipped one, and the crop is the tail of the table,
    // so every line of the life list would have been short by two.
    static std::string lifeList(const char *indent, size_t perLine, bool fruit = false);

    // What /locate knows, for the empty line and for a name it does not have.
    // Three lines, because one would be a hundred and forty characters.
    std::string locateMenu(const std::string &lead) const;

    // -----------------------------------------------------------------------
    // /locate <animal> -- TAKE ME TO THE NEAREST ONE.
    //
    // THE ANSWER WHEN THERE IS NONE IS STILL A TELEPORT. A population exists
    // only inside the streaming ring, and half this table is gated to one wood
    // or to water (see MarchSpec::wood, the hive pass in scene/chunks.h, and
    // every fill in render/lake.h) -- so "/locate armadillo" typed in the
    // birch wood finds nothing, and there is nothing wrong. Replying "none
    // found" would be true and useless: there are six of them, one band over.
    // So a miss falls through to the PLACE the creature lives, which is a
    // coordinate this engine can always compute, and the population fills in
    // around the player over the next second -- BirthGate waives its floor for
    // exactly this case, a jump of more than 40 m in one tick. See
    // [[v2-spawn-contract]].
    //
    // WHICH IS WHY THE REPLY SAYS WHICH OF THE TWO HAPPENED. "skunk -- 412,
    // -80, 5.0 m off" is an animal on your screen; "no armadillo here -- the
    // pine wood" is a promise about the next few seconds, and reading one as
    // the other is the report "the command does nothing".
    // -----------------------------------------------------------------------
    std::string locateLife(const LifeName &ln);

    #include "ui/app_console.inl"
    #include "ui/app_room.inl"
