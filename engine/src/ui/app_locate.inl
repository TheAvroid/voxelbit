// app_locate.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: biome/life tables, nearest-thing queries, teleport, /locate
// -----------------------------------------------------------------------------
    static const std::vector<BiomeName> &biomeNames() {
        static const std::vector<BiomeName> t = {
            // -- THIS ORDER IS [G]'s ORDER (user 2026-09-21: "pine forest,
            //    then birch forest, then cherry forest, then desert, then oak
            //    forest") -------------------------------------------------
            //
            //    respawnToNextBiome walks this list, so the row order IS the
            //    cycle. It used to be the order the bands were added in --
            //    pine, birch, oak, cherry, desert -- which was a changelog,
            //    not a route. The oak moved to the end; nothing else did.
            //
            //    NOTHING ELSE DEPENDS ON IT. The console builds a completion
            //    pool from this and the tests iterate all of it; neither reads
            //    a position. The BAND layout -- which wood is physically next
            //    to which -- is VoxelTerrain's and is untouched, so /locate
            //    still walks whatever distance the ground actually puts there.
            {"pine", "pine_forest", Biome::Pine},
            {"birch", "birch_forest", Biome::Birch},
            {"cherry", "cherry_forest", Biome::Cherry},
            // The only entry here that is not a forest.
            {"desert", "sand", Biome::Desert},
            // v1's wood, imported 2026-09-16. Its band sits between the pine
            // and the birch -- see VoxelTerrain's band note -- so arriving
            // here last is a cycle order, not a walk.
            {"oak", "oak_forest", Biome::Oak},
            // -- THE ARCTIC, LAST (user 2026-09-26) ------------------------
            //    The game OPENS here now, so the first [G] leaves the ice for
            //    the pine and the lap ends back on it -- the five woods keep
            //    the order they were asked in, and the new band closes it.
            //    Answers to "antarctica" as well, which is where it really is.
            {"arctic", "antarctica", Biome::Arctic},
        };
        return t;
    }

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

    static const std::vector<LifeName> &lifeNames() {
        // THE WOOD COLUMN IS COPIED FROM THE ENGINE, ROW BY ROW -- kMarchSpec's
        // `woods` for the six marchers, the `claim` call for each critter, the
        // birchBase gate in hangHive and the oakBase one in hangFruit. Four of
        // them did not match what was written here before; see the column note.
        //   name         alias          kind             stand  woods         water
        static const std::vector<LifeName> t = {
            // -- kWoodGreen, NOT kWoodAll, SINCE THE BLOSSOM GOT A ROSTER --
            //
            // (user 2026-09-19: "remove all life that isnt pink in the cherry
            //  forest".) These rows said "anywhere" and meant "in any wood",
            //  which is the same drift kWoodAll took over the desert -- see
            //  kWoodGreen. The survey below judges a find against this column,
            //  so a row left saying anywhere would report every one of them
            //  MISSING from the cherry band rather than correctly absent.
            {"bunny",     "rabbit",    Life::Bunny,      5.0f, kWoodGreen, false},
            // (8 m: the grown skunk warns at 5 m and lets go at 7 -- see its row)
            {"skunk",     "",          Life::Skunk,      8.0f, kWoodGreen, false},
            // -- ALL THREE GREEN WOODS, AS kMarchSpec HAS SAID SINCE 09-17 ------
            //
            // (2026-09-23.) "There should be an even amount of land mammals in
            // the biomes" moved the armadillo and porcupine to kWoodGreen and
            // then the mouse into the pine, and none of the three moves reached
            // this column. Found when --locate-test first completed on spawn
            // 4242 -- it had died of a device loss there every time before --
            // and called a mouse in the pine a TABLE WRONG. The table was wrong,
            // not the mouse.
            {"armadillo", "",          Life::Armadillo,  5.0f, kWoodGreen, false},
            {"porcupine", "",          Life::Porcupine,  5.0f, kWoodGreen, false},
            {"mouse",     "",          Life::Mouse,     10.0f,
             uint8_t(kWoodGreen | kWoodDesert),                            false},
            // EVERY FOREST, AND NOT THE SAND. kMarchSpec gives the worm
            // kWoodForest; this row said kWoodAll, so standing in the desert
            // the survey reported "NONE, AND IT SHOULD BE HERE" about an
            // animal that is correctly absent.
            {"worm",      "",          Life::Worm,       4.0f, kWoodForest, false},
            {"snake",     "grass_snake",Life::Snake,     5.0f, kWoodBroadGreen, false},
            {"firefly",   "fireflies", Life::Firefly,    4.0f, kWoodGreen, false, true},
            {"ant",       "ants",      Life::Ant,        4.0f, kWoodGreen, false},
            // ...AND THE HOUSEFLY IS THE PAIR NOTHING ELSE IS: pine and oak,
            // straight off its claim() in critters.h.
            {"fly",       "flies",     Life::Fly,        4.0f,
             uint8_t(kWoodPine | kWoodOak | kWoodSwamp),                   false},
            {"ladybug",   "ladybird",  Life::Ladybug,    4.0f, kWoodGreen, false},
            // THE BLOSSOM'S OWN, and the only row in this table that lives in
            // one band and no other. See kMarchFlamingo.
            {"flamingo",  "",          Life::Flamingo,   6.0f, kWoodCherry, false},
            // ...AND THE SAND'S THREE, which landed without rows -- see the
            // enum. Their masks come straight off kMarchSpec.
            {"gecko",     "",          Life::Gecko,      5.0f, kWoodDesert, false},
            {"cobra",     "",          Life::Cobra,      6.0f, kWoodDesert, false},
            {"scorpion",  "",          Life::Scorpion,   4.0f, kWoodDesert, false},
            // THE ARCTIC'S ONE ANIMAL. See kMarchPenguin.
            {"penguin",   "penguins",  Life::Penguin,    5.0f, kWoodArctic, false},
            {"babypenguin", "penguinchick", Life::PenguinChick, 4.0f, kWoodArctic, false},
            // THE ALLIGATOR IS STOOD OFF AT 12 m, outside its 8 m sphere --
            // arriving at 6 like the rest would land you in the charge.
            {"alligator", "gator",     Life::Alligator,  12.0f, kWoodSwamp, false},
            // the swamp's turtle and pit viper (2026-09-30) -- the cottonmouth
            // stood off outside its 2.5 m strike
            {"turtle",    "slider",    Life::Turtle,     4.0f, kWoodSwamp, false},
            {"cottonmouth", "watermoccasin", Life::Cottonmouth, 5.0f, kWoodSwamp, false},
            {"camel",     "camels",    Life::Camel,      7.0f, kWoodDesert, false},
            // STOOD OFF OUTSIDE THEIR SPHERES -- a deer breaks at 14 m and a
            // bear at 10, and arriving inside one is watching it leave.
            // (the pine's mule deer AND the birch's whitetails, 2026-09-30)
            // TWO SPECIES, DOE AND BUCK (user 2026-10-01: "seperate deer into 2
            // species. buck and doe. so update /tp accordingly"): each finds its
            // own sex only, in either wood; "deer" is kept, and is whichever of
            // the two is nearer.
            {"doe",       "hind",      Life::Doe,       17.0f, uint8_t(kWoodPine | kWoodBirch), false},
            {"buck",      "stag",      Life::Buck,      19.0f, uint8_t(kWoodPine | kWoodBirch), false},
            {"deer",      "",          Life::Deer,      17.0f, uint8_t(kWoodPine | kWoodBirch), false},
            {"bear",      "blackbear", Life::Bear,      13.0f, uint8_t(kWoodPine | kWoodBirch | kWoodOak), false},
            {"cub",       "bearcub",   Life::Cub,       10.0f, uint8_t(kWoodPine | kWoodBirch | kWoodOak), false},
            {"caribou",   "reindeer",  Life::Caribou,   20.0f, kWoodArctic, false},
            {"muskox",    "ox",        Life::MuskOx,    12.0f, kWoodArctic, false},
            // ("fox" is the pine wood's red fox now; the arctic's answers to its own name)
            {"arcticfox", "polarfox",  Life::ArcticFox, 11.0f, kWoodArctic, false},
            {"polarbear", "icebear",   Life::PolarBear, 15.0f, kWoodArctic, false},
            {"walrus",    "walruses",  Life::Walrus,    13.0f, kWoodArctic, false},
            // THE SQUIRREL: 14 m, outside its 9-13 m flight -- walk in and it
            // goes up the nearest tree
            {"squirrel",  "squirrels", Life::Squirrel,  14.0f, kWoodGreen, false},
            // THE RED FOX: 17 m, outside its 12-16 m flight. THE MOOSE: 16 m,
            // outside the 10-14 m where it lifts its head to watch you.
            {"fox",       "redfox",    Life::RedFox,    17.0f, uint8_t(kWoodPine | kWoodBirch), false},
            {"moose",     "bullmoose", Life::Moose,     16.0f, uint8_t(kWoodPine | kWoodBirch), false},
            // THE ELK: 20 m, outside its 18-26 m flight -- pine, birch and oak
            {"elk",       "wapiti",    Life::Elk,       20.0f, uint8_t(kWoodPine | kWoodBirch | kWoodOak), false},
            // THE CHICKENS: 10 m, outside the 6-9 m where a flock scurries off (the tropics)
            {"chicken",   "hen",       Life::Chicken,   10.0f, uint8_t(kWoodTropics), false},
            {"rooster",   "cock",      Life::Rooster,   10.0f, uint8_t(kWoodTropics), false},
            {"chick",     "babychick", Life::Chick,     10.0f, uint8_t(kWoodTropics), false},
            // THE RACCOON: 13 m, outside its 8-12 m flight (pine, birch and oak)
            {"raccoon",   "racoon",    Life::Raccoon,   13.0f, uint8_t(kWoodPine | kWoodBirch | kWoodOak), false},
            {"cow",       "cows",      Life::Cow,       20.0f, kWoodTropics, false},
            // THE BOUNDARY WATERS' (2026-09-30), each stood off outside its flight:
            // the wolf breaks at 25 m, the others far closer. The BEAVER is a
            // waterside row -- it is only ever born within 15 m of the water.
            {"wolf",      "wolves",    Life::Wolf,      30.0f, kWoodBirch, false},
            {"beaver",    "beavers",   Life::Beaver,     9.0f, kWoodBirch, false},
            {"hare",      "snowshoe",  Life::Hare,      10.0f, kWoodBirch, false},
            {"chipmunk",  "chipmunks", Life::Chipmunk,   8.0f, kWoodBirch, false},
            {"grouse",    "ruffedgrouse", Life::Grouse,  7.0f, kWoodBirch, false},
            // THE TROPICS' (2026-10-01): the monkey is stood off 14 m, outside the
            // 10 m that sends it up a tree; the toucan sits in a crown, like the songbird.
            {"monkey",    "monkeys",   Life::Monkey,    14.0f, kWoodTropics, false},
            {"toucan",    "toucans",   Life::Toucan,     8.0f, kWoodTropics, false},
            // THE TROPICS' APES, CATS AND PARROTS (2026-10-02): stood off outside the
            // silverback's 14 m display and the cats' 25 m watch, so you arrive and see it
            {"gorilla",   "gorillas",  Life::Gorilla,   16.0f, kWoodTropics, false},
            {"silverback", "",         Life::Silverback, 18.0f, kWoodTropics, false},
            {"orangutan", "orangutans", Life::Orangutan, 14.0f, kWoodTropics, false},
            {"jaguar",    "jaguars",   Life::Jaguar,    26.0f, kWoodTropics, false},
            {"panther",   "blackpanther", Life::Panther, 26.0f, kWoodTropics, false},
            {"macaw",     "macaws",    Life::Macaw,      8.0f, kWoodTropics, false},
            {"redmacaw",  "scarletmacaw", Life::RedMacaw, 8.0f, kWoodTropics, false},
            {"bluemacaw", "blueandyellowmacaw", Life::BlueMacaw, 8.0f, kWoodTropics, false},
            {"greenmacaw", "greatgreenmacaw", Life::GreenMacaw, 8.0f, kWoodTropics, false},
            {"cockatoo",  "cockatoos", Life::Cockatoo,   8.0f, kWoodTropics, false},
            {"hummingbird", "hummingbirds", Life::Hummingbird, 6.0f, kWoodTropics, false},
            {"babygorilla", "infantgorilla", Life::GorillaBaby, 16.0f, kWoodTropics, false},
            {"crab",      "crabs",     Life::Crab,       5.0f, kWoodTropics, false},
            {"iguana",    "iguanas",   Life::Iguana,     8.0f, kWoodTropics, false},
            {"boar",      "wildboar",  Life::WildBoar,   14.0f, kWoodTropics, false},
            // -- A WATERSIDE ROW, AND THAT IS THE FIX (user 2026-09-14: "I
            //    dont see any frogs even when doing /locate frog") -----------
            //
            // It said `water = false`, so a miss sent you to the BIRCH BAND
            // CENTRE -- dry birch wood, where a frog can never spawn, because
            // fillFrogs places from a bank and nothing else. The command
            // worked perfectly and took you to the one kind of place the
            // animal does not live, every time, for ever.
            //
            // `water = true` with a WOOD is what it actually is: a frog wants a
            // broadleaf SHORE. nearestWater takes the wood set now -- the frog
            // is the only row that needs one, since a lake is the whole
            // condition for everything else that swims.
            //
            // kWoodBroad, NOT BIRCH. fillFrogs tests `& kWoodBroad`, so there
            // are frogs on every oak bank in the world and this column said
            // there were none -- a miss in the oak wood walked the player to
            // the birch band, past the water they were standing next to.
            // kWoodBroadGREEN: fillFrogs asks `birch_(x) & kWoodBroadGreen`, and
            // kWoodBroad would add the blossom, whose roster has no frog in it.
            {"frog",      "",          Life::Frog,       4.0f, uint8_t(kWoodBroadGreen | kWoodTropics), true},   // + the tropics (2026-10-01)
            // -- A HIVE HANGS IN AN OAK TOO, WHICH NOBODY MEANT ---------------
            //
            // hangHive's only wood test is `if (treeIndex < birchBase) return;`
            // and its comment says why: "a pine carries no hive". That was a
            // complete test when the models ran pines then birches. The oaks
            // were appended AFTER the birches -- pines are [0, birchBase),
            // birches [birchBase, oakBase), oaks [oakBase, size) -- so every
            // oak is above the line and inherited the hives silently.
            //
            // THE TABLE DESCRIBES THE ENGINE, so both rows are kWoodBroad. The
            // survey found a hive 300 m into the oak wood and called the row
            // wrong, which it was. Whether the oak SHOULD bear hives is a
            // separate question for whoever owns hangHive; answering it here
            // by writing birch in this column would only make /locate lie
            // about where the hives it can see are.
            {"bee",       "bees",      Life::Bee,        4.0f, kWoodBroad,false},
            {"hive",      "beehive",   Life::Hive,       5.0f, kWoodBroad,false},
            // -- THE FLYERS, AND WHICH SKIES ARE THEIRS ------------------
            //
            // All three said "everywhere" and all three had stopped being
            // everywhere: the butterflies and the flock were shut out of the
            // SAND on 2026-09-19, and the flock out of the BLOSSOM on the
            // same day. A row that outlives its gate does not fail quietly --
            // it fails the whole run, and it accuses the engine of the bug.
            //
            // The butterfly keeps every forest because the cherry band has its
            // own: v1's pink one, dealt at the birth over blossom. The perched
            // songbird likewise -- the pink bird is a cherry bird.
            {"butterfly", "",          Life::Butterfly,  4.0f, kWoodForest, false},
            {"songbird",  "bird",      Life::Songbird,   5.0f, kWoodForest, false},
            // "songbird" is the one PERCHED in a crown (render/birds.h) and
            // "flock" is the one FLYING (render/birdflock.h) -- two
            // populations, two files, and the same animal to look at.
            // ...AND THE FLYING FLOCK IS THE ONE THAT LOSES THE BLOSSOM TOO:
            // v1's rule is that pink belongs to the cherry and nothing else
            // belongs there, so a blue bird crossing it is recycled.
            {"flock",     "flyingbird",Life::Flock,      8.0f, kWoodGreen, false},
            // EVERY LAKE, NOT THE PINE'S. Nothing in render/lake.h asks the
            // terrain which wood it is in -- a fish exists because there is
            // water -- and all three woods have been wet since the lakes
            // landed. These rows said pine, which was harmless while it only
            // ever chose a fallback shore in a two-wood world and is a walk to
            // the wrong band now.
            {"salmon",    "",          Life::Salmon,     2.0f, kWoodAll,  true},
            {"bass",      "",          Life::Bass,       2.0f, kWoodAll,  true},
            {"koi",       "",          Life::Koi,        2.0f, kWoodAll,  true},
            {"minnow",    "",          Life::Minnow,     2.0f, kWoodAll,  true},
            {"catfish",   "",          Life::Catfish,    2.0f, kWoodAll,  true},
            {"bluegill",  "blue_gill", Life::Bluegill,   2.0f, kWoodAll,  true},
            // THE BLOSSOM'S OWN FISH, and the one water row with a wood -- it
            // is the cherry's and nowhere else, so /locate betta in a pine
            // wood should say so rather than walk you to a salmon.
            {"betta",     "",          Life::Betta,      2.0f, kWoodCherry, true},
            {"cod",       "",          Life::Cod,        2.0f, kWoodArctic, true},
            {"goldfish",  "gold_fish", Life::Goldfish,   2.0f, kWoodAll,  true},
            // the Boundary Waters' four -- birch water only
            {"pike",      "northernpike", Life::Pike,     2.0f, kWoodBirch, true},
            {"walleye",   "walleyes",  Life::Walleye,    2.0f, kWoodBirch, true},
            {"laketrout", "trout",     Life::LakeTrout,  2.0f, kWoodBirch, true},
            {"perch",     "yellowperch", Life::Perch,    2.0f, kWoodBirch, true},
            {"loon",      "commonloon", Life::Loon,      6.0f, kWoodBirch, true},
            // the swamp's two -- swamp water only
            {"bowfin",    "dogfish",   Life::Bowfin,     2.0f, kWoodSwamp, true},
            {"gar",       "longnosegar", Life::Gar,      2.0f, kWoodSwamp, true},
            {"yellowtang", "tang",     Life::YellowTang, 2.0f, kWoodTropics, true},
            {"moorishidol", "idol",    Life::MoorishIdol, 2.0f, kWoodTropics, true},
            {"parrotfish", "parrot_fish", Life::Parrotfish, 2.0f, kWoodTropics, true},
            {"humuhumu",  "triggerfish", Life::Humuhumu, 2.0f, kWoodTropics, true},
            {"shark",     "reefshark", Life::ReefShark,  4.0f, kWoodTropics, true},
            {"seaturtle", "greenseaturtle", Life::SeaTurtle, 4.0f, kWoodTropics, true},
            {"dolphin",   "dolphins",  Life::Dolphin,    5.0f, kWoodTropics, true},
            {"stingray",  "ray",       Life::Stingray,   3.0f, kWoodTropics, true},
            {"octopus",   "octopi",    Life::Octopus,    3.0f, kWoodTropics, true},
            // the eagle circles 45-80 m up: /tp puts you under it
            {"eagle",     "baldeagle", Life::Eagle,     20.0f, kWoodBirch, false},
            {"duck",      "",          Life::Duck,       2.0f, kWoodAll,  true},
            {"dragonfly", "",          Life::Dragonfly,  2.0f, kWoodAll,  true},
            {"lilypad",   "lily",      Life::LilyPad,    2.0f, kWoodAll,  true},
            // -- THE CROP, WHICH IS AN OAK ROW --------------------------------
            //
            // hangFruit is the only thing that places kind 6 and it refuses
            // anything that is not an oak above kFruitMinTreeVox, so `wood = 2`
            // is not a preference -- it is where a fruit can exist at all. The
            // pine and the birch have none and never will, which makes a miss
            // out there the ORDINARY answer and the oak band the honest place
            // to be sent.
            //
            // 4 m OFF, AND THE REASON IS THE OPPOSITE OF AN ANIMAL'S. Nothing
            // here bolts -- a fruit is decor, and the whole column exists
            // because a flee sphere does. It is the TREE that sets this one:
            // arriving on the fruit's own column puts the player inside the
            // trunk it hangs off, and findClear then shoves them out to a spot
            // nobody chose. Four metres stands them clear of the bole, well
            // inside kFruitReachM (8 m) for anything on a young oak, and
            // looking up into the crown -- which is where the crop is.
            {"apple",     "apples",    Life::Apple,      4.0f, kWoodOak,  false, false, true},
            {"orange",    "oranges",   Life::Orange,     4.0f, kWoodOak,  false, false, true},
        };
        return t;
    }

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
    static const char *woodWord(uint8_t bit) {
        return (bit & kWoodBirch)    ? "birch"
               : (bit & kWoodOak)    ? "oak"
               : (bit & kWoodCherry) ? "cherry"
               : (bit & kWoodDesert) ? "desert"
               : (bit & kWoodSwamp)  ? "swamp"
               : (bit & kWoodArctic) ? "arctic"
               : (bit & kWoodTropics) ? "tropics"
                                     : "pine";
    }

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
    bool nearestWoodAt(uint8_t woods, float *outX, float *outZ, uint8_t *outBit) const {
        bool any = false;
        float best = 1e30f;
        // -- THE MEASURED WORLD IS BLOCKS, NOT PIECES (user 2026-09-28: "typing
        //    /tp alligator doesnt work" / "/tp camel doesnt work") ------------
        // nearestPieceOf answers for the classic world's pieces. In the joined
        // measured world the woods are the join's BLOCKS, so a creature's home
        // is the middle of the nearest block of its role -- which is what this
        // never asked, so from outside the swamp there was nowhere to go.
        if (measuredHop()) {
            for (const auto &jb : world_.terrain.joinBlocks()) {
                const uint8_t bit = jb.role == "pine"     ? kWoodPine
                                    : jb.role == "birch"  ? kWoodBirch
                                    : jb.role == "oak"    ? kWoodOak
                                    : jb.role == "desert" ? kWoodDesert
                                    : jb.role == "swamp"  ? kWoodSwamp
                                    : jb.role == "cherry" ? kWoodCherry
                                    : jb.role == "arctic" ? kWoodArctic
                                    : jb.role == "tropics" ? kWoodTropics
                                                          : uint8_t(0);
                if (!(woods & bit)) continue;
                const float x = 0.5f * (jb.x0 + jb.x1), z = 0.0f;
                const float d = (x - pos_.x) * (x - pos_.x) + (z - pos_.z) * (z - pos_.z);
                if (any && d >= best) continue;
                best = d;
                *outX = x;
                *outZ = z;
                any = true;
                if (outBit) *outBit = bit;
            }
            if (any) return true;
        }
        // EVERY BIT NOW -- all seven, the swamp's included: the pieces put
        // every biome a walk away in some direction, and a row can name any.
        for (int i = 0; i < 7; ++i) {
            const uint8_t bit = uint8_t(1u << i);
            if (!(woods & bit)) continue;
            float x = 0.0f, z = 0.0f;
            if (!nearestPieceOf(woodBiome(bit), &x, &z)) continue;
            const float d = (x - pos_.x) * (x - pos_.x) + (z - pos_.z) * (z - pos_.z);
            if (any && d >= best) continue;
            best = d;
            *outX = x;
            *outZ = z;
            any = true;
            if (outBit) *outBit = bit;
        }
        return any;
    }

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
    void tickPendingTp() {
        if (!pendingTp_) return;
        if (world_.staged() || pauseOpen_) return;   // not from in here -- see locateLife
        Vec3 at{0.0f, 0.0f, 0.0f};
        if (nearestLife(pendingTp_->life, &at)) {
            const float d = teleportToLife(at, pendingTp_->stand);
            char buf[200];
            std::snprintf(buf, sizeof(buf), "%s -- %.0f, %.0f, %.0f m off", pendingTp_->name, pos_.x, pos_.z, d);
            consoleMsg_ = buf;
            std::printf("v2: /tp %s\n", buf);
            pendingTp_ = nullptr;
        } else if (simMs_ > pendingTpUntil_) {
            consoleMsg_ = std::string("no ") + pendingTp_->name + " turned up -- try again further in";
            pendingTp_ = nullptr;
        }
    }

    bool nearestLife(Life k, Vec3 *at) const {
        float d = 0.0f;
        switch (k) {
            case Life::Bunny:     return bunnies_.nearest(pos_, at, &d);
            // nearestSkunk answers for any of the four marchers -- the name is
            // bunnies.h's own shorthand for the family, as publishSkunks is.
            case Life::Skunk:     return bunnies_.nearestSkunk(kMarchSkunk, pos_, at, &d);
            case Life::Armadillo: return bunnies_.nearestSkunk(kMarchArmadillo, pos_, at, &d);
            case Life::Porcupine: return bunnies_.nearestSkunk(kMarchPorcupine, pos_, at, &d);
            case Life::Mouse:     return bunnies_.nearestSkunk(kMarchMouse, pos_, at, &d);
            case Life::Worm:      return bunnies_.nearestSkunk(kMarchWorm, pos_, at, &d);
            case Life::Snake:     return bunnies_.nearestSkunk(kMarchSnake, pos_, at, &d);
            case Life::Gecko: {   // the desert's banded one or the woods' green one, whichever is nearer
                Vec3 a2{0, 0, 0};
                float d2 = 1e30f;
                const bool g1 = bunnies_.nearestSkunk(kMarchGecko, pos_, at, &d);
                const bool g2 = bunnies_.nearestSkunk(kMarchGreenGecko, pos_, &a2, &d2);
                if (g2 && (!g1 || d2 < d)) *at = a2, d = d2;
                return g1 || g2;
            }
            case Life::Cobra:     return bunnies_.nearestSkunk(kMarchCobra, pos_, at, &d);
            case Life::Scorpion:  return bunnies_.nearestSkunk(kMarchScorpion, pos_, at, &d);
            case Life::Flamingo:  return bunnies_.nearestSkunk(kMarchFlamingo, pos_, at, &d);
            case Life::Penguin:   return bunnies_.nearestSkunk(kMarchPenguin, pos_, at, &d);
            case Life::PenguinChick: return bunnies_.nearestSkunk(kMarchPenguinChick, pos_, at, &d);
            case Life::Alligator: return bunnies_.nearestSkunk(kMarchAlligator, pos_, at, &d);
            case Life::Turtle:    return bunnies_.nearestSkunk(kMarchTurtle, pos_, at, &d);
            case Life::Cottonmouth: return bunnies_.nearestSkunk(kMarchCottonmouth, pos_, at, &d);
            case Life::Camel:     return bunnies_.nearestSkunk(kMarchCamel, pos_, at, &d);
            case Life::Deer: {   // a doe or a buck, whichever is nearer
                Vec3 a, b;
                float da = 1e30f, db = 1e30f;
                const bool ha = bunnies_.nearestSkunk(kMarchDeer, pos_, &a, &da);
                const bool hb = bunnies_.nearestSkunk(kMarchBuck, pos_, &b, &db);
                // ...or the birch's whitetails, whichever deer is nearest
                Vec3 c, e;
                float dc = 0.0f, de = 0.0f;
                const bool hc = bunnies_.nearestSkunk(kMarchWhitetail, pos_, &c, &dc);
                const bool he = bunnies_.nearestSkunk(kMarchWhitetailBuck, pos_, &e, &de);
                if (!ha && !hb && !hc && !he) return false;
                float best = 1e30f;
                if (ha && da < best) best = da, *at = a;
                if (hb && db < best) best = db, *at = b;
                if (hc && dc < best) best = dc, *at = c;
                if (he && de < best) best = de, *at = e;
                return true;
            }
            case Life::Doe: {   // the mule-deer doe (pine) or the whitetail doe (birch)
                Vec3 a, b;
                float da = 0.0f, db = 0.0f;
                const bool ha = bunnies_.nearestSkunk(kMarchDeer, pos_, &a, &da);
                const bool hb = bunnies_.nearestSkunk(kMarchWhitetail, pos_, &b, &db);
                if (!ha && !hb) return false;
                *at = (ha && (!hb || da <= db)) ? a : b;
                return true;
            }
            case Life::Buck: {
                Vec3 a, b;
                float da = 0.0f, db = 0.0f;
                const bool ha = bunnies_.nearestSkunk(kMarchBuck, pos_, &a, &da);
                const bool hb = bunnies_.nearestSkunk(kMarchWhitetailBuck, pos_, &b, &db);
                if (!ha && !hb) return false;
                *at = (ha && (!hb || da <= db)) ? a : b;
                return true;
            }
            case Life::Bear:      return bunnies_.nearestSkunk(kMarchBear, pos_, at, &d);
            case Life::Cub:       return bunnies_.nearestSkunk(kMarchBearCub, pos_, at, &d);
            case Life::Caribou:   return bunnies_.nearestSkunk(kMarchCaribou, pos_, at, &d);
            case Life::MuskOx:    return bunnies_.nearestSkunk(kMarchMuskOx, pos_, at, &d);
            case Life::ArcticFox: return bunnies_.nearestSkunk(kMarchFox, pos_, at, &d);
            case Life::PolarBear: return bunnies_.nearestSkunk(kMarchPolarBear, pos_, at, &d);
            case Life::Walrus:    return bunnies_.nearestSkunk(kMarchWalrus, pos_, at, &d);
            case Life::Squirrel:  return bunnies_.nearestSkunk(kMarchSquirrel, pos_, at, &d);
            case Life::RedFox:    return bunnies_.nearestSkunk(kMarchRedFox, pos_, at, &d);
            case Life::Moose:     return bunnies_.nearestSkunk(kMarchMoose, pos_, at, &d);
            case Life::Wolf:      return bunnies_.nearestSkunk(kMarchWolf, pos_, at, &d);
            case Life::Beaver:    return bunnies_.nearestSkunk(kMarchBeaver, pos_, at, &d);
            case Life::Hare:      return bunnies_.nearestSkunk(kMarchHare, pos_, at, &d);
            case Life::Chipmunk:  return bunnies_.nearestSkunk(kMarchChipmunk, pos_, at, &d);
            case Life::Grouse:    return bunnies_.nearestSkunk(kMarchGrouse, pos_, at, &d);
            case Life::Monkey:    return bunnies_.nearestSkunk(kMarchMonkey, pos_, at, &d);
            case Life::Toucan:    return birds_.nearestOf(kBirdToucan, pos_, at, &d);
            case Life::Gorilla: {
                // the troop: a female or the silverback, whichever is nearer
                Vec3 a2;
                float d2 = 1e30f;
                const bool f = bunnies_.nearestSkunk(kMarchGorilla, pos_, at, &d);
                const bool m = bunnies_.nearestSkunk(kMarchSilverback, pos_, &a2, &d2);
                if (m && (!f || d2 < d)) *at = a2, d = d2;
                return f || m;
            }
            case Life::Silverback: return bunnies_.nearestSkunk(kMarchSilverback, pos_, at, &d);
            case Life::GorillaBaby: return bunnies_.nearestSkunk(kMarchGorillaBaby, pos_, at, &d);
            case Life::Crab:      return bunnies_.nearestSkunk(kMarchCrab, pos_, at, &d);
            case Life::Iguana:    return bunnies_.nearestSkunk(kMarchIguana, pos_, at, &d);
            case Life::WildBoar:  return bunnies_.nearestSkunk(kMarchWildBoar, pos_, at, &d);
            case Life::Elk:       return bunnies_.nearestSkunk(kMarchElk, pos_, at, &d);
            case Life::Chicken:   return bunnies_.nearestSkunk(kMarchChicken, pos_, at, &d);
            case Life::Rooster:   return bunnies_.nearestSkunk(kMarchRooster, pos_, at, &d);
            case Life::Chick:     return bunnies_.nearestSkunk(kMarchChick, pos_, at, &d);
            case Life::Raccoon:   return bunnies_.nearestSkunk(kMarchRaccoon, pos_, at, &d);
            case Life::Cow:       return bunnies_.nearestSkunk(kMarchCow, pos_, at, &d);
            case Life::Orangutan: return bunnies_.nearestSkunk(kMarchOrangutan, pos_, at, &d);
            case Life::Jaguar:    return bunnies_.nearestSkunk(kMarchJaguar, pos_, at, &d);
            case Life::Panther:   return bunnies_.nearestSkunk(kMarchPanther, pos_, at, &d);
            case Life::Macaw:     return birds_.nearestIn(kBirdScarletMacaw, kBirdGreenMacaw, pos_, at, &d);
            case Life::RedMacaw:  return birds_.nearestOf(kBirdScarletMacaw, pos_, at, &d);
            case Life::BlueMacaw: return birds_.nearestOf(kBirdBlueMacaw, pos_, at, &d);
            case Life::GreenMacaw: return birds_.nearestOf(kBirdGreenMacaw, pos_, at, &d);
            case Life::Cockatoo:  return birds_.nearestOf(kBirdCockatoo, pos_, at, &d);
            case Life::Hummingbird: return birds_.nearestOf(kBirdHummingbird, pos_, at, &d);
            case Life::Firefly:   return critters_.nearestFirefly(pos_, at, &d);
            case Life::Ant:       return critters_.nearestAnt(pos_, at, &d);
            case Life::Fly:       return critters_.nearestFly(pos_, at, &d);
            case Life::Ladybug:   return critters_.nearestBug(pos_, at, &d);
            case Life::Frog:      return critters_.nearestFrog(pos_, at, &d);
            case Life::Bee:       return bees_.nearest(pos_, at, &d);
            case Life::Hive:      return nearestHive(at);
            case Life::Butterfly: return flock_.nearest(pos_, at, &d);
            case Life::Songbird:  return birds_.nearest(pos_, at, &d);
            case Life::Flock:     return flock2_.nearest(pos_, at, &d);
            case Life::Salmon:    return lake_.nearestFish(pos_, 0, at, &d);
            case Life::Bass:      return lake_.nearestFish(pos_, 1, at, &d);
            case Life::Koi:       return lake_.nearestFish(pos_, 2, at, &d);
            case Life::Minnow:    return lake_.nearestFish(pos_, 3, at, &d);
            case Life::Catfish:   return lake_.nearestFish(pos_, 4, at, &d);
            case Life::Bluegill:  return lake_.nearestFish(pos_, 5, at, &d);
            case Life::Betta:     return lake_.nearestFish(pos_, 6, at, &d);
            case Life::Cod:       return lake_.nearestFish(pos_, 7, at, &d);
            case Life::Goldfish:  return lake_.nearestFish(pos_, 8, at, &d);
            case Life::Pike:      return lake_.nearestFish(pos_, 9, at, &d);
            case Life::Walleye:   return lake_.nearestFish(pos_, 10, at, &d);
            case Life::LakeTrout: return lake_.nearestFish(pos_, 11, at, &d);
            case Life::Perch:     return lake_.nearestFish(pos_, 12, at, &d);
            case Life::Bowfin:    return lake_.nearestFish(pos_, 13, at, &d);
            case Life::Gar:       return lake_.nearestFish(pos_, 14, at, &d);
            case Life::YellowTang:  return lake_.nearestFish(pos_, 15, at, &d);
            case Life::MoorishIdol: return lake_.nearestFish(pos_, 16, at, &d);
            case Life::Parrotfish:  return lake_.nearestFish(pos_, 17, at, &d);
            case Life::Humuhumu:    return lake_.nearestFish(pos_, 18, at, &d);
            case Life::ReefShark:   return lake_.nearestFish(pos_, 19, at, &d);
            case Life::SeaTurtle:   return lake_.nearestFish(pos_, 20, at, &d);
            case Life::Dolphin:     return lake_.nearestFish(pos_, 21, at, &d);
            case Life::Stingray:    return lake_.nearestFish(pos_, 22, at, &d);
            case Life::Octopus:     return lake_.nearestFish(pos_, 23, at, &d);
            case Life::Loon:      return lake_.nearestLoon(pos_, at, &d);
            case Life::Eagle:     return eagles_.nearest(pos_, at, &d);
            case Life::Duck:      return lake_.nearestDuck(pos_, at, &d);
            case Life::Dragonfly: return lake_.nearestDfly(pos_, at, &d);
            case Life::LilyPad:   return lake_.nearestPad(pos_, at, &d);
            // THE SAME REACH THE HIVE ASKS FOR, and for the same reason: decor
            // exists as far out as the chunk holding it is resident, and a
            // command that could only find a fruit already inside pick range
            // would not be worth typing. The scan is over resident chunks only
            // -- a one-off cost on one keystroke.
            case Life::Apple:     return world_.nearestFruit(0, pos_, 260.0f, at);
            case Life::Orange:    return world_.nearestFruit(1, pos_, 260.0f, at);
        }
        return false;
    }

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
    bool nearestHive(Vec3 *at) const {
        std::vector<Vec3> hives;
        world_.decorNear(5, pos_, 260.0f, &hives);
        float best = 1e30f;
        for (const Vec3 &h : hives) {
            const float dx = h.x - pos_.x, dz = h.z - pos_.z;
            const float d = dx * dx + dz * dz;
            if (d >= best) continue;
            best = d;
            if (at) *at = h;
        }
        return best < 1e29f;
    }

    void setConsoleOpen(bool on) {
        if (on == consoleOpen_) return;
        if (on) {
            consoleCapture_ = looking_;
            if (looking_) setCapture(false);
            holdLook_ = false;
            consoleBuf_[0] = 0;
            consoleFocus_ = true;
            // A FRESH BOX. The reply lives in the fading line now, so carrying
            // the last one back into the window would stack a stale answer
            // above a prompt that has not been typed into yet.
            consoleMsg_.clear();
            consoleMsgUntil_ = 0.0;
        } else if (consoleCapture_) {
            setCapture(true);
            consoleCapture_ = false;
        }
        if (!on) consoleClosedAt_ = std::chrono::steady_clock::now();   // see the [ENTER] record key
        consoleOpen_ = on;
    }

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
    bool nearestWater(float *outX, float *outZ, uint8_t woods = kWoodAll) const {
        const VoxelTerrain &t = world_.terrain;
        TerrainMemo memo;
        // THE TERRAIN'S OWN BIT, not `birchAt` against an index. The frog is
        // birch AND oak and this used to ask "is it birch", so every oak bank in
        // the world -- half the water a frog can live beside -- was refused.
        // See LifeName::woods.
        auto rightWood = [&](float x, float z) { return woods == kWoodAll || (t.woodBit(x, z) & woods); };
        auto lakeAt = [&](float x, float z) {
            const int vi = int(floorf(x / VOXEL_M)), vj = int(floorf(z / VOXEL_M));
            int wy = 0;
            return t.lakeColumn(vi, vj, memo, &wy);
        };
        auto wetAt = [&](float x, float z) { return rightWood(x, z) && lakeAt(x, z); };
        float wx = 0.0f, wz = 0.0f;
        bool found = false;
        for (float r = 0.0f; r <= 6000.0f && !found; r += 6.0f) {
            const int steps = (r < 1.0f) ? 1 : maxi(8, int(2.0f * PI * r / 6.0f));
            for (int k = 0; k < steps; ++k) {
                const float a = float(k) / float(steps) * 2.0f * PI;
                const float x = pos_.x + cosf(a) * r, z = pos_.z + sinf(a) * r;
                if (!wetAt(x, z)) continue;
                wx = x; wz = z; found = true; break;
            }
        }
        if (!found) return false;
        // Back out to dry land -- the nearest column that is not in the lake,
        // AND IN THE SAME WOOD. This asked `!wetAt`, and wetAt is false for any
        // column in the wrong wood, so beside a lake on a band seam "not wet"
        // meant "the pine": /locate frog stood you on a pine bank where no frog
        // is ever born, and --locate-test said so (2026-09-23, spawn 4242).
        for (float r = 2.0f; r <= 200.0f; r += 2.0f) {
            const int steps = maxi(8, int(2.0f * PI * r / 2.0f));
            for (int k = 0; k < steps; ++k) {
                const float a = float(k) / float(steps) * 2.0f * PI;
                const float x = wx + cosf(a) * r, z = wz + sinf(a) * r;
                if (lakeAt(x, z) || !rightWood(x, z)) continue;
                *outX = x; *outZ = z; return true;
            }
        }
        *outX = wx; *outZ = wz;  // a lake with no shore within 200 m: stand in it
        return true;
    }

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
    void hopTo(float x, float z, bool deferred, std::function<void()> arrived) {
        if (!deferred) {
            teleportTo(x, z, /*dryLand=*/true);
            if (arrived) arrived();
            return;
        }
        hop_.on = true;
        hop_.x = x, hop_.z = z;
        hop_.t0 = nowSeconds();
        hop_.readyT = -1.0;
        hop_.arrived = std::move(arrived);
        if (opt_.hitch)
            std::printf("v2: respawn -- %.2f GB in use at the press: %s\n", vramUsedGB(), world_.memReport().c_str());
        // V2_HOP_DETAIL=<chunks> (-1: the whole view ring) -- for measuring.
        static const int detailOverride = [] {
            const char *e = std::getenv("V2_HOP_DETAIL");
            return e ? std::atoi(e) : 0;
        }();
        // -- AS MUCH OF THE DESTINATION IN FULL DETAIL AS THE CARD HOLDS -----
        //
        // (user 2026-09-28: "you are not loading in the terrain completely
        // before teleporting the player to a new biome by pressing g".) It was
        // a fixed kHopDetailChunks -- 154 m -- and everything between that and
        // the ring's edge came in after the jump, in front of the player.
        // Measured at a press: 8.05 GB in use of an 11 GB card, the player's
        // 709-chunk ring holding 4.4 GB of structure -- 6.3 MB a chunk -- so a
        // second WHOLE ring (another 4.5 GB) still does not fit, as the note
        // above found. So the disc is as big as the free memory makes it:
        // (budget - in use - kHopSpareGB) over what a chunk costs here, with
        // kHopChunkSlack for its build buffers and triangles on top, from
        // kHopDetailChunks up to the whole view ring.
        int detail = kHopDetailChunks;
        {
            const double freedGB = double(world_.trimIdleBuildPools()) / (1024.0 * 1024.0 * 1024.0);
            const double budget = vramBudgetGB(), used = vramUsedGB() - freedGB;
            const double perChunkGB = world_.bytesPerNearChunk() / (1024.0 * 1024.0 * 1024.0) * kHopChunkSlack;
            if (budget > 0.0 && used > 0.0 && perChunkGB > 0.0) {
                const double chunks = std::max(0.0, budget - used - kHopSpareGB) / perChunkGB;
                const int r = int(std::floor(std::sqrt(chunks / 3.14159265)));
                detail = std::clamp(r, kHopDetailChunks, world_.viewChunks);
            }
            std::printf("v2: respawn -- %.2f of %.2f GB in use, %.1f MB a chunk: full detail %d chunks out "
                        "(the ring is %d)\n",
                        used, budget, perChunkGB * 1024.0, detail, world_.viewChunks);
        }
        if (detailOverride < 0) detail = world_.viewChunks;
        else if (detailOverride > 0) detail = detailOverride;
        world_.setPrefetch(x, z, detail, /*withFar=*/true);
        std::printf("v2: respawn -- loading the whole ring round %.0f, %.0f first (%d chunks)\n", double(x),
                    double(z), world_.prefetchMissing());
        std::fflush(stdout);
    }
    // 0..1, for the bar.
    float hopProgress() const {
        if (!hop_.on) return 1.0f;
        if (hop_.readyT >= 0.0)
            return (1.0f - kHopSettleShare) +
                   kHopSettleShare * float(std::min(1.0, (nowSeconds() - hop_.readyT) / kHopSettleS));
        const int total = world_.prefetchTotal() + world_.prefetchFarTotal();
        const float load = total > 0
                               ? 1.0f - float(world_.prefetchMissing() + world_.prefetchFarMissing()) / float(total)
                               : 1.0f;
        return (1.0f - kHopSettleShare) * load;
    }
    // Once a frame, after the world has streamed.
    void tickHop() {
        if (!hop_.on) return;
        if (opt_.hitch && (hitch_.size() % 60) == 0)   // the load's memory, once a second or so
            std::printf("v2: respawn -- %.2f GB in use: %s\n", vramUsedGB(), world_.memReport().c_str());
        const int miss = world_.prefetchMissing() + world_.prefetchFarMissing();
        const double waited = nowSeconds() - hop_.t0;
        if (miss > 0 && waited < kHopRingMaxWaitS) return;
        // ...then the settle -- see kHopSettleS
        if (hop_.readyT < 0.0) hop_.readyT = nowSeconds();
        if (nowSeconds() - hop_.readyT < kHopSettleS) return;
        world_.clearPrefetch();
        hop_.on = false;
        if (opt_.hitch)
            std::printf("v2: respawn -- arrived on hitch frame #%zu, %.2f GB of video memory in use\n", hitch_.size(),
                        vramUsedGB());
        std::printf("v2: respawn -- the destination loaded in %.2f s%s\n", waited,
                    miss > 0 ? " (timed out; the rest streams in round you)" : "");
        teleportTo(hop_.x, hop_.z, /*dryLand=*/true);
        if (hop_.arrived) hop_.arrived();
        hop_.arrived = nullptr;
    }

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
    std::vector<BiomeItem> biomeMenuItems() const {
        std::vector<BiomeItem> out;
        if (measuredHop()) {
            const uint8_t here = world_.terrain.woodBit(pos_.x, pos_.z);
            auto add = [&](uint8_t w, const char *n) { out.push_back({n, int(w), (here & w) != 0}); };
            if (world_.terrain.hasSwampMap()) add(kWoodSwamp, "swamp");   // Congaree NP, South Carolina since 2026-09-29 (was Lake Fausse Pointe) (user 2026-09-28: "rename the swamp to just swamp")
            if (world_.terrain.hasDesertMap()) add(kWoodDesert, "desert");   // Organ Pipe, Arizona
            if (world_.terrain.hasOakMap()) add(kWoodOak, "oak forest");   // Hazel Creek, the Smokies
            if (world_.terrain.hasBirchMap()) add(kWoodBirch, "birch forest");
            add(kWoodPine, "pine forest");
            if (world_.terrain.hasTropicsMap()) add(kWoodTropics, "tropics");   // Kualoa, windward Oahu (2026-10-01)
            if (world_.terrain.hasArcticMap()) add(kWoodArctic, "arctic");   // Jiehkkevarri, Lyngen Alps (2026-09-29)
            return out;
        }
        const std::vector<BiomeName> &all = biomeNames();
        const Biome here = woodBiome(world_.terrain.woodBit(pos_.x, pos_.z));
        int k = 0;
        for (size_t i = 0; i < all.size(); ++i)
            if (!world_.terrain.forced || world_.terrain.biome == all[i].biome)
                out.push_back({std::string(all[i].name), k++, all[i].biome == here});
        return out;
    }
    void respawnToBiome(int key) {
        if (hop_.on) return;
        if (measuredHop()) {
            forceWood_ = uint8_t(key);
            respawnToNextBiome(/*deferred=*/true);
            forceWood_ = 0;
            return;
        }
        // the classic cycle advances before it picks, so stand one short
        const int n = int(biomeMenuItems().size());
        if (n <= 0) return;
        respawnBiome_ = (key - 1 + n) % n;
        respawnToNextBiome(/*deferred=*/true);
    }

    void respawnToNextBiome(bool deferred = false) {
        // ONE HOP AT A TIME: a second press while the first is loading would
        // throw away the half-loaded destination for another.
        if (hop_.on) return;
        const std::vector<BiomeName> &all = biomeNames();
        // WHICH OF THEM THIS WORLD ACTUALLY HAS.
        std::vector<int> reachable;
        for (size_t i = 0; i < all.size(); ++i)
            if (!world_.terrain.forced || world_.terrain.biome == all[i].biome)
                reachable.push_back(int(i));
        if (reachable.empty()) return;   // cannot happen: a forced world is in the table

        if (respawnBiome_ < 0) {
            // SEEDED FROM UNDERFOOT, so the first press leaves this wood.
            const Biome here = woodBiome(world_.terrain.woodBit(pos_.x, pos_.z));
            for (size_t k = 0; k < reachable.size(); ++k)
                if (all[size_t(reachable[k])].biome == here) respawnBiome_ = int(k);
            if (respawnBiome_ < 0) respawnBiome_ = 0;
        }
        respawnBiome_ = (respawnBiome_ + 1) % int(reachable.size());
        const BiomeName &bn = all[size_t(reachable[size_t(respawnBiome_)])];

        // ...AND A DIFFERENT CLEARING EACH TIME. Salted on the press count so
        // two players pressing G the same number of times land together, which
        // is the same determinism every other placement in this engine has.
        ++respawnHops_;
        const float stride =
            (hashUnit(0x9E37u + respawnHops_ * 2654435761u, 0u) - 0.5f) * 2.0f * kRespawnRoamM;

        // -- ANYWHERE IN THE BAND, NOT ON ITS NEAREST EDGE ---------------
        //
        // nearestBandX returns the closest repeat of the tiling, which is the
        // SAME x every time you reach a given wood -- so the hop roamed in z
        // and stood still in x, and the five biomes read as five fixed places.
        // The band is 800 m wide; landing anywhere across it, on the press
        // count's own stream, is what makes a second visit a different spot.
        //
        // The salt differs from the z stride's so the two axes cannot move
        // together and turn the roam into a diagonal line.
        // ANYWHERE IN THE PIECE, on the press count's own two streams, so a
        // second visit is a different spot. See kRespawnPieceRoamM.
        float cx = pos_.x, cz = pos_.z;
        nearestPieceOf(bn.biome, &cx, &cz);
        const float across =
            (hashUnit(0x5A17u + respawnHops_ * 2246822519u, 1u) - 0.5f) * 2.0f * kRespawnPieceRoamM;
        float tx = cx + across, tz = cz + stride * (kRespawnPieceRoamM / kRespawnRoamM);

        // -- THE PINE HAS ADDRESSES, AND THEY ARE NOT ROLLED --------------
        //
        // (user 2026-09-21: "save the position -2135 231 -2077 for the pine
        //  spawnpoint. have this be the only spawnpoint when pressing g to
        //  cycle through biomes", then "add in 1942 120 2505 into the pine
        //  forest rotation. so the pine forest should have 2 locations now
        //  that it should cycle through. facing northwest".)
        //
        // Every other band keeps the roam above -- a second visit to the oak
        // is a different piece of oak, which is the whole point of the hash
        // streams. The pine is PLACES instead: two known clearings, taken in
        // turn, so either can be returned to and compared against.
        //
        // ONE ROW PER VISIT TO THIS BAND, not per press -- see pinnedVisit_,
        // which explains why the press count cannot be the cycle index.
        //
        // MEASURED, NOT ASSUMED: woodWeights is pine 1.000 with every other
        // band at zero at both x = -2135 and x = 1942, so neither is near a
        // seam and neither can land you in the neighbouring wood. The y in
        // each ask is not used -- teleportTo puts the body on the ground it
        // finds, which is the only height that can be right after an edit or
        // a different DEM.
        //
        // IT SKIPS THE RE-ROLLS BELOW TOO. Those exist to find somewhere dry
        // and wooded when the destination was chosen at random; a spot chosen
        // by hand has already answered both, and re-rolling it would throw
        // the address away the first time the loop disliked something.
        // -- A MEASURED FOREST: ANYWHERE IN IT, AT RANDOM ---------------------
        //
        // (user 2026-09-26: "when pressing g, spawn me at random points in the
        //  pine forest".)
        //
        // On a measured world (--tahoe and the other DEM presets) the world IS
        // one wood, and the pinned addresses below are Colorado's -- on
        // another map they are two arbitrary spots. So every press picks a
        // fresh random point anywhere in the data window (300 m clear of its
        // edge), re-rolled until it is dry, in the trees the photograph and
        // lidar mapped, and not on a cliff. Seeded from the clock once, so
        // each session is a new sequence of places.
        //
        // -- ...AND NEVER THE SAME BIOME TWICE IN A ROW ----------------------
        //
        // (user 2026-09-27: "when pressing g, make sure to cycle the player
        //  through difference biomes in a row. not the same biome in a row".)
        //
        // The joined forest is two woods -- the aspen west of the seam, the
        // pine east of it -- and a point anywhere in the window lands in
        // whichever one it lands in, so two presses could both be pine. A spot
        // in a DIFFERENT wood from the one underfoot now outranks every spot
        // in the same one, and it has to be that wood all round (kHopDeepM),
        // not a crown on the wandering ecotone that reads as either. A world
        // with one wood never finds such a spot and falls back to the old
        // choice, so a pine-only map still respawns.
        if (world_.terrain.forced && world_.terrain.usingDem() && !opt_.terrainClassic) {
            static uint32_t sessionSalt = uint32_t(nowSeconds() * 1000.0) | 1u;
            const DemField &d = world_.terrain.dem();
            const float hx = maxf(10.0f, 0.5f * d.spanX() - 300.0f), hz = maxf(10.0f, 0.5f * d.spanZ() - 300.0f);
            const CoverField &cv = world_.terrain.cover();
            const uint8_t hereWood = world_.terrain.woodBit(pos_.x, pos_.z);
            constexpr float kHopDeepM = 150.0f;
            // THE NEXT WOOD IN TURN, not "any other" (user 2026-09-27: "its just
            // tping me between the oak and birch forest and is leaving out the
            // pine forest"). With "any other" the first sample that was also
            // gentle and wooded won, and Tahoe is steep granite with 27% forest
            // against the oak's and birch's 70-80% -- so the pine almost never
            // won. Oak -> birch -> pine -> oak, whichever of them the world has.
            std::vector<uint8_t> order;
            if (world_.terrain.hasSwampMap()) order.push_back(uint8_t(kWoodSwamp));   // west to east
            if (world_.terrain.hasDesertMap()) order.push_back(uint8_t(kWoodDesert));
            if (world_.terrain.hasOakMap()) order.push_back(uint8_t(kWoodOak));
            if (world_.terrain.hasBirchMap()) order.push_back(uint8_t(kWoodBirch));
            order.push_back(uint8_t(kWoodPine));
            if (world_.terrain.hasTropicsMap()) order.push_back(uint8_t(kWoodTropics));   // east of the pines
            if (world_.terrain.hasArcticMap()) order.push_back(uint8_t(kWoodArctic));   // east of the pines
            uint8_t target = 0;
            for (size_t k = 0; k < order.size(); ++k)
                if (hereWood & order[k]) target = order[(k + 1) % order.size()];
            if (!target) target = order[0];
            if (forceWood_) target = forceWood_;   // the [G] menu's pick
            // THE SAME WOOD AGAIN IS SOMEWHERE ELSE IN IT (user 2026-09-27: "if
            // the person is in the pine forest and selects pine forest again,
            // then it teleports the person to a different location in the pine
            // forest"): a spot in that wood at least kHopAwayM from here.
            const bool sameWood = (hereWood & target) != 0;
            constexpr float kHopAwayM = 800.0f;
            auto otherWood = [&](float x, float z) {
                const uint8_t w = world_.terrain.woodBit(x, z);
                const float ax = x - pos_.x, az = z - pos_.z;
                const bool away = sameWood ? ax * ax + az * az > kHopAwayM * kHopAwayM : w != hereWood;
                return away && (w & target) && world_.terrain.woodBit(x + kHopDeepM, z) == w &&
                       world_.terrain.woodBit(x - kHopDeepM, z) == w &&
                       world_.terrain.woodBit(x, z + kHopDeepM) == w &&
                       world_.terrain.woodBit(x, z - kHopDeepM) == w;
            };
            float bx = pos_.x, bz = pos_.z;
            int bestScore = -1;
            for (int tryN = 0; tryN < 1200 && bestScore < 7; ++tryN) {
                const uint32_t h = sessionSalt * 2654435761u + respawnHops_ * 40503u + uint32_t(tryN) * 97u;
                const float x = d.originX() + (hashUnit(0x5A17u + h, 1u) * 2.0f - 1.0f) * hx;   // about the fixed origin
                const float z = (hashUnit(0x9E37u + h, 0u) * 2.0f - 1.0f) * hz;
                if (wetColumnAt(x, z)) continue;
                const float s = 2.0f;
                const float gx = (d.heightM(x + s, z) - d.heightM(x - s, z)) / (2.0f * s);
                const float gz = (d.heightM(x, z + s) - d.heightM(x, z - s)) / (2.0f * s);
                const bool gentle = gx * gx + gz * gz < 0.45f * 0.45f;
                const bool wooded = cv.ok() && cv.isForest(x, z);
                const int score = 1 + (gentle ? 1 : 0) + (wooded ? 1 : 0) + (otherWood(x, z) ? 4 : 0);
                if (score > bestScore) { bestScore = score; bx = x; bz = z; }
            }
            // -- THE USER'S OWN PLACES, SOMETIMES (user 2026-09-27: "save -4189
            //    519 -633. theres a cool river here. spawn the player here
            //    sometimes when picking the oak forest") ----------------------
            // A third of the picks of that wood land on the saved spot instead
            // of a random one -- unless the player is already within kHopAwayM
            // of it, when "somewhere else" is the point. The y is not used:
            // teleportTo stands the body on the ground it finds.
            struct SavedSpot { uint8_t wood; float x, z; };
            static constexpr SavedSpot kSavedSpots[] = {
                // x +2500 for the desert and +2500 again for the swamp (2026-09-28)
                {uint8_t(kWoodOak), 811.0f, -633.0f},   // the river in the Smokies block
                {uint8_t(kWoodOak), -799.0f, -608.0f},  // saved by the user 2026-09-30 (-799 451 -608)
                {uint8_t(kWoodTropics), 17884.0f, -2083.0f},   // saved by the user 2026-10-01 (17884 24 -2083)
                {uint8_t(kWoodTropics), 14961.0f, -2777.0f},   // saved by the user 2026-10-04 (14961 23 -2777)
            };
            for (const SavedSpot &sp : kSavedSpots) {
                if (!(target & sp.wood)) continue;
                const float ax = sp.x - pos_.x, az = sp.z - pos_.z;
                if (ax * ax + az * az < kHopAwayM * kHopAwayM) continue;
                if (hashUnit(0x5A7Eu + respawnHops_ * 2654435761u, sessionSalt) < 0.34f) bx = sp.x, bz = sp.z;
            }
            // THE TROPICS ARE ALWAYS A RANDOM BEACH (user 2026-10-04: "always spawn
            // the player on a beach in the tropics" -- "a random beach") -- see
            // randomTropicsBeach; over the roll and the saved spots alike
            if (target == uint8_t(kWoodTropics)) {
                float sx = 0.0f, sz = 0.0f, syaw = 0.0f;
                if (randomTropicsBeach(sessionSalt * 977u + respawnHops_ * 2654435761u, &sx, &sz, &syaw)) bx = sx, bz = sz;
            }
            hopTo(bx, bz, deferred, [this]() {
                // "the desert", not "the desert forest"
                const char *wn = world_.terrain.woodName(pos_.x, pos_.z);
                const std::string place =
                    std::strcmp(wn, "desert") == 0  ? std::string("desert")
                    : std::strcmp(wn, "swamp") == 0 ? std::string("swamp")
                    : std::strcmp(wn, "tropics") == 0 ? std::string("tropics")
                                                    : std::string(wn) + " forest";
                std::printf("v2: respawned at random in the %s at %.0f, %.0f\n", place.c_str(), double(pos_.x),
                            double(pos_.z));
                std::fflush(stdout);
                consoleMsg_ = std::string("respawned -- somewhere new in the ") + place;
                consoleMsgUntil_ = nowSeconds() + kConsoleMsgHold;
            });
            return;
        }
        const PinnedSpawn *pinned = nullptr;
        int nPinned = 0;
        for (const PinnedSpawn &ps : kPinnedSpawns)
            if (ps.biome == bn.biome) ++nPinned;
        if (nPinned > 0) {
            const size_t band = size_t(bn.biome);
            const uint32_t turn = pinnedVisit_[band]++ % uint32_t(nPinned);
            uint32_t seen = 0;
            for (const PinnedSpawn &ps : kPinnedSpawns)
                if (ps.biome == bn.biome && seen++ == turn) { pinned = &ps; break; }
            pinnedAt(*pinned, &tx, &tz);
        }
        // -- ...AND IT IS RE-ROLLED UNTIL IT IS DRY ------------------------
        //
        // (user 2026-09-20: "when pressing g, its still spawning the player in
        //  water. prevent this from happening.")
        //
        // teleportTo ALREADY STEPS CLEAR OF WATER and that is still the
        // backstop, but it is a 40 m ring: on a lake wider than that every ring
        // is wet, the search quietly gives up, and the body is placed where it
        // was going anyway. A shoreline is easy to step off; the middle of open
        // water is not.
        //
        // So the DESTINATION is chosen dry instead, which is the cheap half of
        // the problem -- wetColumnAt is a pure terrain query with no chunk
        // behind it, so a re-roll costs nothing like a teleport does. Each
        // attempt walks the same two hash streams one step further, so the
        // result is still a pure function of how many times [G] has been
        // pressed and two players still land together.
        // -- ...AND NOT ONTO BARE GROUND EITHER -------------------------
        //
        // (user 2026-09-21: "try to avoid placing the player in sparse desert
        //  areas. the desert itself is fine, but not the forest biomes.
        //  theres desert areas in the forest biomes".)
        //
        // Same loop, same budget, one more predicate. Those patches are the
        // land cover being obeyed -- see VoxelTerrain::plantableSpot, which
        // asks the tree scatter's own two gates rather than inventing a
        // threshold, so a spot this accepts is a spot trees are allowed in.
        //
        // THE SAND IS EXEMPT AND THAT IS THE ASK IN ONE LINE: "the desert
        // itself is fine". A desert destination grows no trees anywhere, so
        // asking would reject all twenty rolls and land you wherever the
        // last one fell -- worse than not asking. Only a WOOD is held to it.
        const bool wantWood = bn.biome != Biome::Desert && bn.biome != Biome::Arctic;
        auto poorSpot = [&](float x, float z) {
            if (wetColumnAt(x, z)) return true;
            // ...AND IN THE PIECE THAT WAS ASKED FOR, and off its coast: the
            // roam round a piece's middle can reach its channel or the next
            // piece over, which a band's roam along z never could.
            const VoxelTerrain::RegionHit rh = world_.terrain.regionAt(x, z);
            if (!world_.terrain.forced &&
                (rh.self != bn.biome || rh.border < VoxelTerrain::kChannelHalfM + 60.0f))
                return true;
            return wantWood && !world_.terrain.plantableSpot(x, z);
        };
        for (int tryN = 1; !pinned && tryN <= kRespawnDryTries && poorSpot(tx, tz);
             ++tryN) {
            const uint32_t h = respawnHops_ * 2654435761u + uint32_t(tryN) * 40503u;
            tx = cx + (hashUnit(0x5A17u + h, 1u) - 0.5f) * 2.0f * kRespawnPieceRoamM;
            tz = cz + (hashUnit(0x9E37u + h, 0u) - 0.5f) * 2.0f * kRespawnPieceRoamM;
        }
        bool stand = false;
        if (world_.terrain.forced) stand = nearestStand(&tx, &tz);
        if (world_.terrain.usingDem() && !stand) {
            const float half = maxf(0.0f, 0.5f * world_.terrain.dem().spanX() - 200.0f);
            const float halfZ = maxf(0.0f, 0.5f * world_.terrain.dem().spanZ() - 200.0f);
            const float ox = world_.terrain.dem().originX();
            tx = clampf(tx, ox - half, ox + half);
            tz = clampf(tz, -halfZ, halfZ);
        }
        const bool onlyOne = reachable.size() == 1;
        const std::string bandName = bn.name;
        hopTo(tx, tz, deferred, [this, pinned, onlyOne, bandName]() {
        // WHICH WAY YOU ARE POINTING WHEN YOU GET THERE. teleportTo moves the
        // body and leaves the camera alone, which is right for a roll -- there
        // is nothing at a random destination to be aimed at. A PINNED row is
        // the other case: it is a composed view, and arriving in the right
        // clearing facing the wrong way is not arriving at it. Only rows that
        // asked for a bearing get one; the rest keep the roll's behaviour.
        if (pinned && pinned->yaw != kKeepFacing) yaw_ = pinned->yaw;
        std::printf("v2: respawned in the %s wood at %.0f, %.0f%s\n",
                    world_.terrain.woodName(pos_.x, pos_.z), double(pos_.x), double(pos_.z),
                    onlyOne ? "  (the only wood in this world)" : "");
        std::fflush(stdout);
        // ON SCREEN as well as on the console: the same fading line every
        // /locate reply uses, because this IS a /locate reply -- the player
        // pressed a key instead of typing it.
        consoleMsg_ = std::string("respawned -- the ") + bandName +
                      (onlyOne ? " wood, the only one in this world" : " wood");
        consoleMsgUntil_ = nowSeconds() + kConsoleMsgHold;
        });
    }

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
    bool nearestPieceOf(Biome b, float *outX, float *outZ) const {
        // THE NEAREST PIECE OF THAT BIOME -- 2026-09-26, when the bands became
        // a puzzle. It replaces nearestBandX, and the note above is still the
        // reason for the limit: a destination must lie on the data, with room
        // for the roam round it, or the clamp downstream picks the wood.
        const VoxelTerrain &t = world_.terrain;
        const float lim =
            t.usingDem() ? maxf(0.0f, 0.5f * minf(t.dem().spanX(), t.dem().spanZ()) - 200.0f -
                                          kRespawnPieceRoamM)
                         : 1e9f;
        if (!t.nearestPiece(b, pos_.x, pos_.z, lim, outX, outZ)) return false;
        // AN ARCTIC PIECE'S MIDDLE IS THE CALDERA -- Port Foster, 400 m of open
        // water -- so its address is the island's Whalers Bay instead, the same
        // beach the game opens on. Every arctic piece carries the island
        // centred on its middle, so the offset holds for all of them.
        if (b == Biome::Arctic && t.carved) {
            *outX += kWhalersX - t.arcticIsleX;
            *outZ += kWhalersZ - t.arcticIsleZ;
        }
        return true;
    }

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
    bool nearestStand(float *outX, float *outZ) const {
        if (!outX || !outZ) return false;
        const VoxelTerrain &t = world_.terrain;
        float bestX = 0.0f, bestZ = 0.0f, best = -1.0f;
        const float half = t.usingDem()
                               ? maxf(0.0f, 0.5f * t.dem().spanX() - 200.0f)
                               : 1.0e9f;
        for (uint32_t i = 0; i < 512; ++i) {
            const float r =
                kStandMinM + (kStandMaxM - kStandMinM) * sqrtf(hashUnit(0x51ed270bu, i));
            const float a = hashUnit(0x9e3779b9u, i) * 6.2831853f;
            const float x = clampf(pos_.x + r * cosf(a), (t.usingDem() ? t.dem().originX() : 0.0f) - half,
                                   (t.usingDem() ? t.dem().originX() : 0.0f) + half);
            const float z = clampf(pos_.z + r * sinf(a), -half, half);
            if (std::hypot(x - pos_.x, z - pos_.z) < kStandMinM) continue;
            if (!t.coverAllowsTree(x, z)) continue;
            const float h = t.heightM(x, z);
            const float w = t.waterAt(x, z);
            if (w > -1.0e8f && h < w + 2.0f) continue;
            const float d = t.standDensity(x, z);
            if (d > best) {
                best = d;
                bestX = x;
                bestZ = z;
            }
        }
        if (best < 0.0f) return false;
        *outX = bestX;
        *outZ = bestZ;
        return true;
    }

    // `dryLand` steps the arrival clear of water. OFF by default, and that is
    // the point: most callers are aiming AT something, and half the life in
    // this engine lives in a lake. /locate fish, bass, koi, duck and lily all
    // want the water's edge, and a blanket step put the player 8 m inland with
    // the fish out of reach -- measured, --kill-test: "no aim: it is 5.5 m off
    // (-2.8 m up)" on every water row at once.
    //
    // [G] is the one caller with no target: it asks for a BIOME, so anywhere
    // dry in that band will do. See respawnToNextBiome.
    void teleportTo(float x, float z, bool dryLand = false) {
        // -- THE TREES ARE GATHERED ROUND THE DESTINATION ---------------------
        //
        // NOT round where you are standing, which is what walkWorld() does and
        // is why this is not simply that call. placeOnGround runs findClear,
        // whose whole job is to step a body out of a trunk it would otherwise
        // be planted inside -- and findClear can only see the solids in the
        // WalkWorld it is handed. walkWorld() gathers a six-metre bubble round
        // player_.pos, so after a jump of a hundred metres that list describes
        // the wood you have just LEFT: the check ran, found nothing in the way,
        // and passed every spot in the new one.
        //
        // It cost nothing to miss while /locate went to a BAND CENTRE, which is
        // a coordinate with no particular tree at it. /locate skunk arrives
        // five metres from an animal a few dozen times a session, and a pine
        // wood puts a trunk under about one spot in sixteen.
        //
        // 8 m, because findClear spirals out to 6 and a solid is kept by its
        // centre -- a trunk whose middle is just outside the gather is still
        // one the body can be inside.
        // -- AT THE DESTINATION'S ALTITUDE, NOT THIS ONE ------------------
        //
        // (user 2026-09-19: "when pressing g, the player spawned inside a
        //  rock".)
        //
        // THE RADIUS WAS RIGHT AND THE CENTRE WAS NOT. This asked for solids
        // round (x, THE PLAYER'S CURRENT y, z) -- and [G] is a jump across the
        // world, so that y belongs to the wood being left. Teleporting from a
        // ridge to a valley floor put the query a hundred metres above the
        // ground being landed on, collidersNear returned nothing, and
        // findClear then spiralled through a boulder it could not see.
        //
        // The ground at the destination is one heightVox away and is what the
        // query is actually about.
        //
        // 12 m RATHER THAN 8, because the desert's boulders are the biggest
        // solids in the world and a stone is kept by its CENTRE: at 8 the
        // gather could drop a three-metre rock whose middle sat just outside
        // it while its flank still covered the spot being stood on.
        {
            TerrainMemo tmem;
            const int gi = int(std::floor(x / VOXEL_M)), gj = int(std::floor(z / VOXEL_M));
            const float gy = float(world_.terrain.heightVox(gi, gj, tmem) + 1) * VOXEL_M;
            world_.collidersNear(Vec3(x, gy, z), 12.0f, &solids_);
        }
        // -- THE GROUND ARRIVES BEFORE THE PLAYER DOES --------------------
        //
        // (user 2026-09-20: "when pressing g to respawn in another biome, can
        //  you load the terrain first before teleporting the player".)
        //
        // A hop crosses kilometres, so NONE of the destination's chunks are
        // resident: the old order put the body there and let the streamer
        // catch up, which is a second or two of standing in an empty sky while
        // the wood builds itself underneath. primeBlocking is the same call
        // the first load uses to fill the ring before the first frame -- it is
        // exactly this problem, already solved, just never asked here.
        //
        // BEFORE THE WATER TEST AND THE COLLIDER GATHER, both of which ask the
        // world about the destination: the water test reads the terrain (which
        // is generated, so it would answer anyway) but collidersNear reads
        // ADOPTED CHUNKS, and before this call there are none there -- which
        // is the same blindness that used to drop a spawn inside a boulder.
        // -- REVERTED 2026-09-20: THIS PRIME KILLED THE DEVICE -------------
        //
        // (user: "when pressing g to teleport its crashing my game: can you
        //  revert the 'load the world in before teleportation' from earlier".)
        //
        // The stack is unambiguous and it is not a C++ fault:
        //
        //   DXGI_ERROR_DEVICE_REMOVED
        //     RtAccelerationStructurePostBuildInfoPool::getElement
        //     World::finishCompact          world.h:13685
        //     World::drainCompactions       world.h:13861
        //     World::update                 world.h:11732
        //
        // The GPU died reading back a COMPACTION query. primeBudgeted adopts a
        // whole ring's worth of chunks in one press, each one a BLAS build with
        // a post-build query behind it, and draining that backlog on the next
        // frame is what took the device out.
        //
        // WHAT REVERTING COSTS, said plainly because it is a real cost: the
        // note this replaced is right that collidersNear reads ADOPTED chunks,
        // and a hop crosses kilometres so none of the destination's are
        // resident yet. Without the prime the streamer catches up over a second
        // or two -- you land in open sky and the wood builds underneath -- and
        // the boulder test that gate exists for is blind again. That is a
        // second of ugliness against a crash, and the crash wins.
        //
        // The right fix is to SPREAD the adopt across frames rather than spend
        // it all in the press, which is the same shape as the shatter cost in
        // [[v2-shatter-cost]]. Not attempted here: the ask was to revert.

        // -- AND NOT INTO THE LAKE ----------------------------------------
        //
        // (user 2026-09-20: "still spawning in water when pressing g to
        //  respawn in another biome".)
        //
        // THE LAST FIX WENT INTO THE WRONG FILE. A water gate was added to the
        // spawn nudge in app_spawn.inl, which is the run's FIRST placement and
        // the only one [G] never uses: respawnToNextBiome lands through
        // teleportTo, and nothing on this path had ever asked about water at
        // all. Every /locate hop shares it, so all of them were exposed.
        //
        // A RING, NOT A REFUSAL, because the destination is chosen for what is
        // there -- a biome, a lake, an animal -- and refusing it outright would
        // mean [G] silently doing nothing. Stepping to the nearest dry ground
        // keeps the trip and drops only the puddle.
        //
        // wetColumnAt is the engine's one definition of wet -- the same three
        // calls WaterField::rebuild makes -- so this cannot disagree with the
        // lake about where the lake is.
        if (dryLand && wetColumnAt(x, z)) {
            bool moved = false;
            // WIDER THAN IT WAS. Ten rings of 4 m reached 40 m, which a lake
            // clears easily -- and when every ring is wet this loop simply
            // ends and the body is placed in the water. The destination is
            // now chosen dry (see respawnToNextBiome), so this is the
            // backstop for the cases that do not go through it -- and it says
            // so when it fails instead of failing quietly.
            for (int ring = 1; ring <= 30 && !moved; ++ring) {
                const float rad = 4.0f * float(ring);
                for (int step = 0; step < 16; ++step) {
                    const float a = 6.2831853f * float(step) / 16.0f;
                    const float nx = x + rad * cosf(a), nz = z + rad * sinf(a);
                    if (wetColumnAt(nx, nz)) continue;
                    x = nx;
                    z = nz;
                    moved = true;
                    std::printf("  locate   stepped %.0f m clear of the water\n", double(rad));
                    std::fflush(stdout);
                    break;
                }
            }
            if (!moved) {
                std::printf("  locate   still in the water after 120 m of ring -- "
                            "nowhere dry near here\n");
                std::fflush(stdout);
            }
            // The solids were gathered round the OLD point; a step of up to
            // 40 m needs them re-gathered or findClear is blind again -- which
            // is the bug the note above this one is about.
            if (moved) {
                TerrainMemo tm2;
                const int gi2 = int(std::floor(x / VOXEL_M)), gj2 = int(std::floor(z / VOXEL_M));
                const float gy2 = float(world_.terrain.heightVox(gi2, gj2, tm2) + 1) * VOXEL_M;
                world_.collidersNear(Vec3(x, gy2, z), 12.0f, &solids_);
            }
        }
        WalkWorld w;
        w.terrain = &world_.terrain;
        w.edits = &world_.editStore();
        w.solids = solids_.data();
        w.solidCount = int(solids_.size());
        player_.placeOnGround(w, x, z);
        pos_ = player_.eyePosition();
        // EVERYTHING TEMPORAL HAS TO BE TOLD. The film, the fog's history and
        // the reconstruction all carry state about somewhere else entirely, and
        // blending out of it drags the old wood across the new one for a
        // second. The streamer re-rings itself from the new position on its own.
        moving_ = true;
        tracer_.resetAccumulation();
        volfog_.invalidate();
    }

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
                   float reach = 400.0f) const {
        const VoxelTerrain &t = world_.terrain;
        TerrainMemo memo;
        const float a0 = atan2f(pos_.x - tx, pos_.z - tz);
        for (float r = maxf(1.5f, stand); r <= reach; r += 1.5f) {
            const int steps = maxi(8, int(2.0f * PI * r / 1.5f));
            for (int k = 0; k < steps; ++k) {
                // 0, +1, -1, +2, -2 ... out from the player's bearing.
                const int half = (k + 1) / 2;
                const float turn = float(((k & 1) ? half : -half)) / float(steps) * 2.0f * PI;
                const float a = a0 + turn;
                const float x = tx + sinf(a) * r, z = tz + cosf(a) * r;
                const int vi = int(floorf(x / VOXEL_M)), vj = int(floorf(z / VOXEL_M));
                int wy = 0;
                if (t.lakeColumn(vi, vj, memo, &wy)) continue;
                *outX = x;
                *outZ = z;
                return true;
            }
        }
        return false;
    }

    // Put the player beside `at` and face them at it. Returns how far off the
    // arrival ended up being, which is what the reply quotes -- a fish reached
    // from forty metres of shore and one reached from four are both "the
    // nearest salmon", and the number is the only thing that says which.
    float teleportToLife(const Vec3 &at, float stand) {
        float sx = at.x, sz = at.z;
        // A creature with no dry column within 400 m: stand where it is. The
        // player floats over water rather than falling through it, so this is
        // survivable, and it cannot happen on any lake this world generates.
        if (!standNear(at.x, at.z, stand, &sx, &sz)) { sx = at.x; sz = at.z; }
        teleportTo(sx, sz);
        lookAt(at);
        armCinemaRetarget(at);   // in cinema, follow it there (see app_cinema.inl)
        const float dx = at.x - pos_.x, dz = at.z - pos_.z;
        return sqrtf(dx * dx + dz * dz);
    }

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
    static std::string lifeList(const char *indent, size_t perLine, bool fruit = false) {
        std::string m;
        size_t n = 0;
        for (const LifeName &ln : lifeNames()) {
            if (ln.fruit != fruit) continue;
            if (n % perLine == 0) m += (n ? "\n" : "");
            m += (n % perLine == 0) ? indent : "  ";
            m += ln.name;
            ++n;
        }
        return m;
    }

    // What /locate knows, for the empty line and for a name it does not have.
    // Three lines, because one would be a hundred and forty characters.
    std::string locateMenu(const std::string &lead) const {
        // The places come first: they are the ones that move you kilometres.
        std::string m = lead + "\n  places  water";
        for (size_t i = 0; i < biomeNames().size(); ++i)
            m += "  " + std::string(biomeNames()[i].name);
        m += poi_.menu();
        // ...AND THE MAPS ARE THEIR OWN ROW, not another place. They are not in
        // this world at all -- naming one walks you through [O] into the arcade
        // -- and a list that puts "canyon" beside a summit is a list that says
        // those are the same kind of trip.
        if (!world_.levelMaps().empty()) {
            m += "\n  arcade ";
            for (const World::LevelMap &lm : world_.levelMaps()) m += "  " + lm.name;
        }
        // ...AND THE CROP IS ITS OWN ROW, for the reason the arcade line above
        // is: a list is a claim about what kind of thing each name is, and
        // "apple" sitting between "bee" and "duck" says an apple walks around.
        return m + "\n  life\n" + lifeList("    ", 7) + "\n  fruit\n" +
               lifeList("    ", 7, true);
    }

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
    std::string locateLife(const LifeName &ln) {
        // NOT FROM THE DECK, because it despawns every population on the way
        // in (see stageSubject) and does not run their updates -- there is
        // nothing to find and the answer would always be the fallback, which
        // would then teleport the player off a deck they opened on purpose.
        //
        // AND NOT WITH THE PAUSE BUTTONS UP, for a different reason now that
        // the wood keeps living behind them: the panel is PINNED where it was
        // opened (see setRoomOpen), so a teleport would leave it standing in a
        // wood the player is no longer in.
        if (world_.staged() || pauseOpen_)
            return std::string("not from in here -- back to the wood first");

        Vec3 at{0.0f, 0.0f, 0.0f};
        if (nearestLife(ln.life, &at)) {
            const float d = teleportToLife(at, ln.stand);
            char buf[200];
            std::snprintf(buf, sizeof(buf), "%s -- %.0f, %.0f, %.0f m off", ln.name, pos_.x,
                          pos_.z, d);
            return std::string(buf);
        }

        // ---- none in range: go to where they live ---------------------------
        //
        // WATER FIRST, because it is the stronger condition of the two. A lake
        // is a place inside a wood rather than a wood to choose between, so
        // sending a salmon-hunter to a band centre would leave them standing in
        // dry trees having been told they were on their way to a fish.
        if (ln.water) {
            float wx = 0.0f, wz = 0.0f;
            if (!nearestWater(&wx, &wz, ln.woods))
                return std::string("no ") + ln.name +
                       " and no water it would live beside within 6 km -- lakes sit in "
                       "basins, and this one has to be in the right wood";
            teleportTo(wx, wz);
            char buf[200];
            std::snprintf(buf, sizeof(buf), "no %s in range -- the nearest shore, %.0f, %.0f. "
                                            "give it a moment",
                          ln.name, wx, wz);
            return std::string(buf);
        }

        if (ln.woods != kWoodAll) {
            // -- ASKED AS A SET, NOT AS "IS IT BIRCH" ------------------------
            //
            // This was `birchAt(x, z) == (ln.wood == 1)`, a pair of booleans over
            // a gate the engine has always kept as a SET of three bits. It
            // answered correctly for a pine row and a birch row in a two-wood
            // world and for nothing else: an OAK row would have found agreement
            // standing in the PINE -- neither of them is birch -- and replied
            // "walk on a little", which is the answer for being in the right
            // wood, from two bands away. See the note on LifeName::woods.
            const uint8_t here = world_.terrain.woodBit(pos_.x, pos_.z);
            // ALREADY IN A WOOD IT LIVES IN AND STILL NOTHING. Not a place
            // problem, so do not teleport: either the models failed to load
            // (the loaders say so on stdout) or this stretch of the wood
            // simply drew none -- a hive is on 5% of the birches and a crop on
            // 15% of the oaks big enough to carry one.
            // ...BUT A POPULATION IS BORN AROUND YOU OVER A FEW SECONDS, so the
            // command WAITS for one rather than giving up -- see tickPendingTp.
            if (here & ln.woods) {
                armPendingTp(ln);
                return std::string("no ") + ln.name + " right here yet -- you'll be taken to one when it turns up";
            }
            // WHICH OF ITS WOODS, ASKED ONCE. A row can name more than one and
            // the nearest is the only one worth either travelling to or
            // naming in the refusal below.
            float tx = pos_.x, tz = pos_.z;
            uint8_t want = kWoodPine;
            if (!nearestWoodAt(ln.woods, &tx, &tz, &want))
                return std::string("no ") + ln.name + " anywhere -- its row lists no wood";
            if (world_.terrain.forced && !measuredHop())
                // -- AND IT NAMES A FLAG THAT EXISTS -----------------------
                //
                // The biome branch carries the paragraph about why: "restart
                // without it" is an instruction to remove something that may
                // never have been on the command line, and it also named
                // --birch / --pine only, so an oak row asked in a birch world
                // was told to restart with one of two flags, neither of which
                // would have helped.
                return std::string("no ") + ln.name + " here -- this world is " +
                       world_.terrain.woodName(pos_.x, pos_.z) +
                       " everywhere. restart with --all-woods for the three bands, or --" +
                       woodWord(want) + " for a world of it";
            teleportTo(tx, tz, /*dryLand=*/true);
            // ...AND FINISH THE JOB when one is born around you -- see tickPendingTp.
            armPendingTp(ln);
            char buf[200];
            std::snprintf(buf, sizeof(buf), "no %s here -- off to the %s, %.0f, %.0f. "
                                            "you'll be taken to one when it turns up",
                          ln.name, woodWord(want), tx, tz);
            return std::string(buf);
        }

        // Every wood, so there is nowhere better to be sent: this one did not
        // load. Every loader prints its own reason at startup.
        return std::string("no ") + ln.name + " anywhere -- check the console output for the "
                           "loader's warning";
    }

    #include "ui/app_console.inl"
    #include "ui/app_room.inl"
