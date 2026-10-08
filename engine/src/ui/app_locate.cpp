// ---------------------------------------------------------------------------
// app_locate.cpp -- the BODIES of the ForestApp methods declared in ui/app_locate.inl.
//
// The class is still declared in platform/app.h with ui/app_locate.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"

namespace v2 {

auto ForestApp::biomeNames() -> const std::vector<BiomeName> & {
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

auto ForestApp::lifeNames() -> const std::vector<LifeName> & {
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
        // the user's reef fish (2026-10-05), the sea and the island's ponds
        {"bluetang",  "blue_tang", Life::BlueTang,   2.0f, kWoodTropics, true},
        {"butterflyfish", "butterfly_fish", Life::Butterflyfish, 2.0f, kWoodTropics, true},
        {"clownfish", "clown_fish", Life::Clownfish, 2.0f, kWoodTropics, true},
        {"redsnapper", "snapper",  Life::RedSnapper, 2.0f, kWoodTropics, true},
        {"royalgramma", "gramma",  Life::RoyalGramma, 2.0f, kWoodTropics, true},
        {"angelfish", "angel_fish", Life::Angelfish, 2.0f, kWoodTropics, true},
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

auto ForestApp::woodWord(uint8_t bit) -> const char * {
    return (bit & kWoodBirch)    ? "birch"
           : (bit & kWoodOak)    ? "oak"
           : (bit & kWoodCherry) ? "cherry"
           : (bit & kWoodDesert) ? "desert"
           : (bit & kWoodSwamp)  ? "swamp"
           : (bit & kWoodArctic) ? "arctic"
           : (bit & kWoodTropics) ? "tropics"
                                 : "pine";
}

bool ForestApp::nearestWoodAt(uint8_t woods, float *outX, float *outZ, uint8_t *outBit) const {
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

void ForestApp::tickPendingTp() {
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

bool ForestApp::nearestLife(Life k, Vec3 *at) const {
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
        case Life::BlueTang:      return lake_.nearestFish(pos_, kReefSpecies0 + 0, at, &d);
        case Life::Butterflyfish: return lake_.nearestFish(pos_, kReefSpecies0 + 1, at, &d);
        case Life::Clownfish:     return lake_.nearestFish(pos_, kReefSpecies0 + 2, at, &d);
        case Life::RedSnapper:    return lake_.nearestFish(pos_, kReefSpecies0 + 3, at, &d);
        case Life::RoyalGramma:   return lake_.nearestFish(pos_, kReefSpecies0 + 4, at, &d);
        case Life::Angelfish:     return lake_.nearestFish(pos_, kReefSpecies0 + 5, at, &d);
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

bool ForestApp::nearestHive(Vec3 *at) const {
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

void ForestApp::setConsoleOpen(bool on) {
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

bool ForestApp::nearestWater(float *outX, float *outZ, uint8_t woods) const {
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

void ForestApp::hopTo(float x, float z, bool deferred, std::function<void()> arrived) {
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

float ForestApp::hopProgress() const {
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

void ForestApp::tickHop() {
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

auto ForestApp::biomeMenuItems() const -> std::vector<BiomeItem> {
    std::vector<BiomeItem> out;
    if (measuredHop()) {
        const uint8_t here = world_.terrain.woodBit(pos_.x, pos_.z);
        auto add = [&](uint8_t w, const char *n) { out.push_back({n, int(w), (here & w) != 0}); };
        // THE ORDER IS THE USER'S (2026-10-07: "list the tab buttons in order -- pine
        // forest, oak forest, birch forest, desert, tropics, swamp"); the arctic, when
        // its map is loaded, last. (Pine was put first on 2026-10-05.)
        add(kWoodPine, "pine forest");
        if (world_.terrain.hasOakMap()) add(kWoodOak, "oak forest");   // Hazel Creek, the Smokies
        if (world_.terrain.hasBirchMap()) add(kWoodBirch, "birch forest");
        if (world_.terrain.hasDesertMap()) add(kWoodDesert, "desert");   // Organ Pipe, Arizona
        if (world_.terrain.hasTropicsMap()) add(kWoodTropics, "tropics");   // Kualoa, windward Oahu (2026-10-01)
        if (world_.terrain.hasSwampMap()) add(kWoodSwamp, "swamp");   // Congaree NP, South Carolina since 2026-09-29 (was Lake Fausse Pointe) (user 2026-09-28: "rename the swamp to just swamp")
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

void ForestApp::respawnToBiome(int key) {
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

void ForestApp::respawnToNextBiome(bool deferred) {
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

bool ForestApp::nearestPieceOf(Biome b, float *outX, float *outZ) const {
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

bool ForestApp::nearestStand(float *outX, float *outZ) const {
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

void ForestApp::teleportTo(float x, float z, bool dryLand) {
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

bool ForestApp::standNear(float tx, float tz, float stand, float *outX, float *outZ,
                   float reach) const {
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

float ForestApp::teleportToLife(const Vec3 &at, float stand) {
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

std::string ForestApp::lifeList(const char *indent, size_t perLine, bool fruit) {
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

std::string ForestApp::locateMenu(const std::string &lead) const {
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

std::string ForestApp::locateLife(const LifeName &ln) {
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

}  // namespace v2
