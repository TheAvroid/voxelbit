#pragma once
// ---------------------------------------------------------------------------
// THE BUNNIES, PORTED FROM THE JS ENGINE'S LAND MAMMALS.
//
// That engine keeps four of them -- bunny, armadillo, skunk, porcupine -- and
// the bunny is the one that HOPS rather than walks. What makes it read as a
// rabbit is not the model, it is the gait: a rabbit is still most of the time,
// turns on the spot to look at something, and then crosses ground in a burst of
// discrete hops. A rabbit that slid along at a constant speed would be a white
// armadillo.
//
// SO THE STATE MACHINE IS THE ANIMAL. Three states and nothing else:
//
//   SIT    the default, and where most of a minute goes. It ends by choosing
//          one of the other two.
//   TURN   on the spot, playing the LEFT or RIGHT rotate strip, which is why
//          that strip exists as two separate sets of frames in the art.
//   HOP    one bound: the jump strip played through exactly once while the
//          body travels kBunnyHopM forward and rises through an arc.
//
// v1's own numbers where they carry over: MAM_APART is 110 voxels, which is the
// 11 m the lattice cell below is sized against, and the keep radius is the
// perched songbirds' -- its note is explicit that the land mammals "reach
// EXACTLY as far as the perched songbirds", so ours does too.
//
// EVERYTHING ELSE IS v2'S OWN AND DELIBERATELY SO. The spawn is the lattice
// every other population in this engine uses (see vox siteOf in render/lake.h)
// rather than v1's findBunnyHome, which is bound up with that engine's home
// grids and reservation caches; and the instances go in the flyer band, so a
// bunny is lit by exactly the shader that lights a pine.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <future>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

#include "ai/lifeclock.h"
#include "world/world.h"
#include "voxel/vox.h"
#include "world/voxelworld.h"
#include "ai/reptilegen.h"
#include "ai/camelgen.h"
#include "ai/mammalgen.h"

namespace v2 {

// -- THE STRIPS -------------------------------------------------------------
// jump/00..10 and rotate/{left,right}/00..10. base.vox is SOURCE ART in every
// one of this engine's strips and is skipped by name; loading it would put a
// still pose in the middle of a cycle.
inline constexpr int kBunnyJumpFrames = 11;
inline constexpr int kBunnyTurnFrames = 11;
inline constexpr float kBunnyFps = 24.0f;   // the rate every other strip here plays at


// ---------------------------------------------------------------------------
// ...AND THE SKUNK, WHICH IS THE OTHER KIND OF LAND MAMMAL.
//
// The JS engine keeps four and they come in two gaits. The bunny is the one
// that HOPS -- a state machine, because a rabbit is still most of the time and
// then crosses ground in bursts. The armadillo, the porcupine and the skunk
// MARCH: "a continuous cardinal WALK on the forest floor -- marches ~9 vox/s,
// turns only 90 degrees (never diagonal), follows the terrain, breaks out of
// dead-ends (never spins)". One heading, held until something makes it change.
//
// ...AND IT DOES NOT TURN ON THE GRID, WHICH IS WHERE THIS PARTS FROM v1.
//
// That engine's marcher holds one of FOUR headings and snaps between them, and
// the first version here did the same, on the argument that a body turned 37
// degrees has no face parallel to any face around it. Rejected on sight (user
// 2026-09-14): "currently the skunk is changing direction on the grid. remove
// that mechanics and have the change of direction be off the grid ... turn the
// skunk like you turn the bunny".
//
// THE RABBIT WAS ALREADY THE ANSWER AND I HAD COPIED THE WRONG ENGINE. v2's
// bunny does not march on cardinals: it picks a FREE bearing out of a whisker
// fan and sweeps its heading toward it across the rotate strip. What is square
// to the world there is the ART, not the animal's path -- and a quarter turn
// snapped between two frames is not a turn at all, it is a different animal
// appearing facing the other way.
//
// So the skunk keeps every one of v1's numbers and loses v1's lattice of
// headings: an intent, the same fan the rabbit uses, and a heading that TURNS
// toward it at a rate. The walk cycle is untouched -- "keep the keyframe
// animations though" -- and it plays through the turn, which is what a walking
// animal does.
//
// v1's numbers, at ten centimetres to the voxel, which is what both engines
// use. The skunk is the FASTEST of that engine's marchers and the only one with
// a walk cycle slower than the house rate, which together are most of its
// character: it covers ground at a brisk trot with a slow, deliberate waddle.
// ---------------------------------------------------------------------------
// -- THE FOUR OF THEM, AS A TABLE --------------------------------------------
//
// One marcher, four species, and the ONLY things that differ are in this table.
// Writing the walk four times is how three of them end up with a bug the fourth
// one has already had fixed -- which is the argument fillFish makes next door in
// render/lake.h, where six fish come out of one function and `schools` is the
// whole of what separates them.
//
// EVERY NUMBER IS v1'S, at ten centimetres to the voxel:
//
//   skunk        24 -> 48 vox/s, SKUNK_ANIM_MUL halves its legs to 6 -> 12 fps
//   armadillo    a flat 9 vox/s and 24 fps -- the ONLY one with no second pace,
//                which is v1's `(else) 9` and is most of what an armadillo is
//   porcupine    9 -> 18, 12 -> 24 fps
//   mouse        DES_SPD 32 -> 64 with DES_DASH 2, and the fps doubles with it
//
// THE MOUSE COMES FROM THE DESERT AND v1 ALREADY MOVED IT. DES_OAK puts four
// desert_mice in the oak wood -- "two homes rather than one (user 2026-08-17)"
// -- so a mouse in the birch is that engine's own decision, not a new one.
//
// -- AND TWO OF THEM ARE NOT MAMMALS AT ALL ------------------------------
//
// The WORM and the GRASS SNAKE ride this table (user 2026-09-14), and they
// belong on it for the only reason any of the others do: what a marcher IS,
// here, is an animal that walks a strip of authored frames along the ground on
// a lattice of its own. A worm crawling and a skunk marching differ in speed,
// cadence and where they are allowed to be -- which is four columns of this
// table -- and in nothing else the code has to know about.
//
//   worm    v1's kind-2 crawl, 16 vox/s and no second pace: a worm does not
//           bolt. BOTH woods, which is what BIO_ANY means there.
//   snake   v1's grass_snake, DES_SPD's default 16 with DES_DASH 2 inside
//           DES_DASH_R (70 vox = 7 m) -- so 1.6 m/s rising to 3.2 when you
//           get close. BIRCH only, as asked.
enum MarchKind {
    kMarchSkunk = 0,
    kMarchArmadillo,
    kMarchPorcupine,
    kMarchMouse,
    kMarchWorm,
    kMarchSnake,
    // -- AND THE DESERT'S OWN THREE, 2026-09-19 --------------------------
    //
    // (user: "basically create the desert biome now.")
    //
    // v1's desert band is DES_N species over DES_PER slots, and four of them
    // are the sand's alone: gecko, cobra, scorpion and the desert_mouse -- the
    // fourth of which v2 has had all along, wearing the name "mouse" in the
    // broadleaf wood, because that engine put it in BOTH (DES_OAK, "two homes
    // rather than one"). So only three are actually new, and the mouse gets
    // its own biome back on its existing row.
    kMarchGecko,
    kMarchCobra,
    kMarchScorpion,
    // -- AND THE CHERRY WOOD'S ONE ANIMAL, 2026-09-19 -------------------
    //
    // (user: "only the worm, pink bird, flamingos and pink butterflies should
    //  be in the cherry forest".)
    //
    // v2 HAS NEVER HAD ONE -- ai/lifehit.h says so in as many words, "and its
    // flamingo, which v2 has not got" -- so this is an import rather than a
    // gate. The models were already in the shared asset tree beside every
    // other animal: game/assets/life/flamingo, ten walk frames.
    kMarchFlamingo,
    // -- AND THE ARCTIC'S, 2026-09-26 -----------------------------------
    //
    // (user: "I want a place where penguins naturally live".)
    //
    // game/assets/life/penguin.vox was already in the shared tree and nothing
    // loaded it. It is a little scene -- two adults and two small figures on
    // keyframed parts -- so tools/bake_desert_life.py flattens it into twelve
    // walk frames of ONE adult under life/penguin, the betta's route.
    kMarchPenguin,
    // -- ...AND ITS CHICKS (user 2026-09-26: "import ... baby penguins. make
    //    them huddle together", then "dont make the penguins static") --------
    //
    // The small figure in the same penguin scene, baked by
    // `tools/bake_desert_life.py penguin_baby`. A walking animal like the
    // adult, on the ADULT'S OWN LATTICE -- same cell, same salt -- so its home
    // site is the huddle's, and it is only ever born into a cell a live adult
    // already stands in. See the chick branch in the fill.
    kMarchPenguinChick,
    // -- AND THE CYPRESS SWAMP'S TWO REPTILES, 2026-09-28 -----------------
    //
    // (user: "add the turtle, add the alligator. all of this taking place in
    //  the swamp.") Grown in code -- ai/reptilegen.h -- because the WIP art
    //  is not usable; see that file.
    kMarchAlligator,
    kMarchTurtle,
    // -- AND THE DESERT'S CAMEL, 2026-09-28 -- grown in code, ai/camelgen.h.
    kMarchCamel,
    // THE PINE WOOD'S DEER AND THE BLACK BEAR, 2026-09-28 -- ai/mammalgen.h.
    // Does and bucks are two rows so the herd and the lone buck keep their own
    // lattices; the bear walks the pines AND the oaks.
    kMarchDeer,
    kMarchBuck,
    kMarchBear,
    // ...AND HER CUB, 2026-09-28: the bear at its old size, born beside an
    // adult and following her. See Bunnies::parentOf.
    kMarchBearCub,
    // THE MEASURED ARCTIC'S THREE (Toolik, 2026-09-29: "go ahead and
    // procedurally the arctic life") -- ai/mammalgen.h. The caribou herd and
    // bolt like the deer; the muskox stand like the bear and come for you as a
    // herd if one is struck; the fox is shy and quick.
    kMarchCaribou,
    kMarchMuskOx,
    kMarchFox,
    // ...AND SVALBARD'S (Kongsfjorden, 2026-09-29: "I want penguins and polar
    // bears. walruss") -- ai/mammalgen.h. The polar bear keeps the black bear's
    // rules (notices you, fights when struck); walruses haul out in groups on
    // the shore and lumber off together when disturbed.
    kMarchPolarBear,
    kMarchWalrus,
    // THE GREEN WOODS' SQUIRREL (user 2026-09-29: "procudurally generate a
    // squirrel. ... make sure the squirrel is skittish of the player") --
    // ai/mammalgen.h's kSquirrel. It no longer climbs (user 2026-09-29: "remove
    // the squirrel climbing up the tree mechanic entirely"): startled, it bolts.
    kMarchSquirrel,
    // THE PINE WOOD'S RED FOX AND MOOSE (user 2026-09-29: "procedurally
    // generate a fox in the pine forest ... a moose in the pine forest. the fox
    // should normally spawn alone. 5% chance a fox spawns with another fox and
    // chase each other") -- mammalgen's kRedFox and kMoose.
    kMarchRedFox,
    kMarchMoose,
    // -- THE WOODS' GECKO (user 2026-09-30: "make the gecko green outside of
    //    the desert") -- the desert's generated gecko in a green coat, in the
    //    green woods; the desert keeps the banded one (kMarchGecko).
    kMarchGreenGecko,
    // -- THE BOUNDARY WATERS' OWN (user 2026-09-30: "a birch life overhaul,
    //    remove any life that doesnt naturally go there, and procedurally
    //    generate any life that does") -- mammalgen's species of the same names.
    //    The birch band is the BWCA, Minnesota; the roster is its own.
    kMarchWhitetail,
    kMarchWhitetailBuck,
    kMarchWolf,
    kMarchBeaver,
    kMarchHare,
    kMarchChipmunk,
    kMarchGrouse,
    // ...and the swamp's pit viper (user 2026-09-30: "add procedural
    // cottonmouth snake") -- reptilegen::cottonmouthFrame. LAST, as every new
    // row must be: the table is indexed by this enum.
    kMarchCottonmouth,
    // THE TROPICS' SPIDER MONKEY (user 2026-10-01: "procedurally generate a high
    // quality monkey in the tropics ... eating banana animations, swinging from
    // tree to tree animations. climbing tree animations. have the group together
    // in 1-3") -- mammalgen's kSpiderMonkey; its trees are monkeyStep.
    kMarchMonkey,
    // ...ITS GREAT APES AND ITS CATS (user 2026-10-02: "procedurally generate me
    // a gorilla ... add an orangutan to the tropics ... procedurally generate a
    // jaguar ... a panther") -- mammalgen's kGorilla (the females), kSilverback
    // (the troop's male), kOrangutan (monkeyStep's trees, with its own numbers),
    // kJaguar and kPanther (the black jaguar). LAST, as above.
    kMarchGorilla,
    kMarchSilverback,
    kMarchOrangutan,
    kMarchJaguar,
    kMarchPanther,
    // ...THE GORILLA'S INFANTS and THE BEACH'S GHOST CRABS (2026-10-02)
    kMarchGorillaBaby,
    kMarchCrab,
    // ...THE GREEN IGUANA AND THE WILD BOAR (user 2026-10-02: "add an iguana and the
    // wild boar") -- mammalgen's kIguana (its own lizard rig) and kWildBoar.
    kMarchIguana,
    kMarchWildBoar,
    // ...THE ELK (user 2026-10-02: "add the elk to the game. the birch forest and
    // the pine forest. and the oak forest") -- WildMesh's purchased elk, baked.
    kMarchElk,
    // ...THE TROPICS' CHICKENS (user 2026-10-04: "add the chicken to the tropics.
    // using the wildmesh chicken. spawn 1-4 chickens together. they should move
    // together similar to other animal behavior") -- WildMesh's chicken, baked.
    kMarchChicken,
    // ...AND ONE ROOSTER TO A FLOCK (user 2026-10-04: "add the rooster from
    // wildmesh as well. always put one rooster with the chickens. not more then 1")
    kMarchRooster,
    // ...AND THE GREEN WOODS' RACCOON (user 2026-10-04) -- WildMesh's, baked
    kMarchRaccoon,
    kMarchCow,
    // ...AND THE HEN'S CHICKS (user 2026-10-04: "procedurally generate me a chick
    // that follow the chickens") -- mammalgen's kChick, grown
    kMarchChick,
    kMarchKinds
};
inline constexpr bool mammalMarcher(int k) {
    return k == kMarchDeer || k == kMarchBuck || k == kMarchBear || k == kMarchBearCub || k == kMarchCaribou ||
           k == kMarchMuskOx || k == kMarchFox || k == kMarchPolarBear || k == kMarchWalrus ||
           k == kMarchPenguin || k == kMarchPenguinChick || k == kMarchSkunk || k == kMarchSquirrel ||
           k == kMarchRedFox || k == kMarchMoose || k == kMarchPorcupine || k == kMarchArmadillo ||
           k == kMarchMouse || k == kMarchWhitetail || k == kMarchWhitetailBuck || k == kMarchWolf ||
           k == kMarchBeaver || k == kMarchHare || k == kMarchChipmunk || k == kMarchGrouse ||
           k == kMarchMonkey || k == kMarchGorilla || k == kMarchSilverback || k == kMarchOrangutan || k == kMarchJaguar ||
           k == kMarchPanther || k == kMarchGorillaBaby || k == kMarchCrab || k == kMarchIguana || k == kMarchWildBoar ||
           k == kMarchElk || k == kMarchChicken || k == kMarchRooster || k == kMarchRaccoon ||
           k == kMarchCow || k == kMarchChick;
}

struct MarchSpec {
    const char *dir;      // under the life directory
    const char *name;     // for the loader's warning and the offline report
    int frames;
    int count;            // how many of them at once
    float cellM;          // its OWN lattice -- v1 reserves each species separately
    uint32_t salt;        // ...which is what makes it its own
    float speed, fleeSpeed;
    float fps, fleeFps;
    float fleeInM, fleeOutM;   // the sphere, and the hysteresis under it
    // WHICH WOODS, as a set of kWoodPine/kWoodBirch/kWoodOak -- see
    // VoxelTerrain::woodBit for why this is a mask and not an index, and for
    // the two-wood bug it replaces.
    uint8_t woods;
    // HOW FAR ITS COLOURS MAY TRAVEL TO SHARE AN ENTRY, in sRGB -- see
    // World::addFlyerModel. 0 means the house tolerance, which is what every
    // row that was here before this column says and keeps them byte-identical.
    int matchTol = 0;
    // -- DOES IT COME AT YOU (user 2026-09-19: "have the cobra attack the
    //    player instead of running away from the player. same thing for the
    //    scorpion too.") -----------------------------------------------
    //
    // THE NOTE OVER THE DESERT ROWS SAID THIS COLUMN DID NOT EXIST -- "close
    // range makes them quick rather than dangerous. That is a gameplay
    // mechanic rather than a biome, and this table has no column for it." It
    // does now, and it is one bool because that is all v1 has: DES_HUNT is a
    // name-keyed set and every creature in it charges the same way.
    //
    // IT REUSES THE FLEE SPHERE rather than adding a second radius. `flee` is
    // already "has it noticed you", hysteretic at both ends, and v1's charge
    // radius (90 voxels, 9 m) is within a metre of what fleeOutM already is --
    // so a hunter is an animal that runs the same state the other way.
    //
    // LAST, so every row written before it keeps its meaning: the four mammals
    // and the flamingo are all false by omission.
    bool hunts = false;
    // ...AND WHAT IT TAKES OFF YOU, on Minecraft's 20-point scale, which is
    // the unit every hazard quotes in and Vitals::hurt converts at the door.
    // v1's own numbers: a cobra bites harder than a scorpion.
    int bite = 0;
    // -- DOES IT EVER STOP (user 2026-09-20, the FIFTH "skunks everywhere")
    //
    // The chance, at each think, that it stands and forages instead of taking
    // a new heading. 0 is a marcher that walks every second it is alive,
    // which is what every row on this table was until now.
    //
    // WHY A COLUMN AND NOT A COUNT. Four changes to the skunk's count were
    // tried (5 -> 3 -> 2 -> 5) and the last was reversed by the user: "the
    // skunk needs to spawn just as much as everything else". The count is not
    // what is unequal. Measured from the models themselves, top-down -- what
    // a standing player looks at -- against this world's own ground ramp
    // (#384848..#b8b8a8, luminance 0.27..0.71):
    //
    //     armadillo  0.33 .. 0.54     inside the ground's own range
    //     porcupine  0.36 .. 0.53     inside
    //     mouse      0.34 .. 0.62     inside
    //     bunny      0.62 .. 0.92     above it -- but it RESTS, 0.12 m/s
    //     skunk      0.13 .. 0.98     outside at BOTH ends, and 2.3 m/s
    //
    // So the skunk is the only land mammal that is not the colour of the
    // floor, and the only one that never stands still. Five of each is five
    // you can see and twenty you cannot, which is the report word for word:
    // "all I see are skunks on the land ... where are the other land life?"
    //
    // THE RABBIT IS THE CONTROL that makes this a behaviour column and not an
    // art one. It is BRIGHTER than the skunk top-down and has never once been
    // reported, because it measures 0.12 m/s against the skunk's 2.3. What
    // the eye catches is contrast TIMES motion, and motion is the half this
    // engine gets to change without repainting v1's art.
    //
    // LAST, so every row written before it keeps its meaning.
    float rest = 0.0f;
};

// COUNTS WENT TO SIX ACROSS THE BOARD -- and the MAMMALS are five now; the
// cut is the dated note at the bottom of this block. See the note over
// kBunnyCount for the
// arithmetic, which is the whole argument: at two apiece the median distance to
// the nearest one was 58 m and a wood is thirty metres deep, so they existed
// and were never seen. Four species at six is twenty-four animals, but a wood
// only ever sees the ones that belong in it: eighteen in the pine, twelve in
// the birch.
//
// THE WORM AND THE SNAKE ARE NOT RAISED WITH THEM. The worm is already at six
// on a 7 m lattice -- twice these species' density -- and the snake's three is
// v1's own rarity for it. Neither was part of what read as empty.
// THE WORM IS THE ONE THAT IS NOT TWO. v1 asks for 11-22 worms across a disc
// 104 m across, which is an order more than any mammal on this table, and it is
// the right shape for the animal: worms are what a forest floor has a lot of.
// SIX is that density brought down to v2's own lattice -- its cell is 7 m
// against the mammals' 11, so six worms cover about the ground two skunks do.
// The snake keeps v1's own rarity rather than its count (5 over that disc), at
// THREE, because it is birch-only and the birch band is a slice of the world.

// -- AND THE MAMMALS COME BACK DOWN A QUARTER (user 2026-09-18: "cut the land
//    mammals across biomes by 25%") ----------------------------------------
//
// SIX DOES NOT TAKE A QUARTER, so this is a judgement and the other reading is
// one character away: 6 * 0.75 = 4.5. FIVE is the round-half-up of it and a
// 17% cut; FOUR is the 33% one. Five, because these were raised from two four
// days ago for the specific reason that the wood read as empty, and the
// arithmetic above says the whole of what a mammal costs you here is its
// NEAREST DISTANCE:
//
//     n = 6   median 42.5 m        n = 5   44.5 m        n = 4   47.1 m
//
// Two metres at six-to-five against four and a half at six-to-four, over a
// wood you can see thirty metres into. Four is the change to make if this is
// meant to be felt rather than measured.
//
// ACROSS BIOMES MEANS EVERY ROW THAT IS A MAMMAL, not every row in the table.
// The worm and the grass snake ride this table because they walk a strip of
// frames along the ground (see the note above), and neither is a mammal, so
// neither moves: worm 6 on its 7 m lattice, snake 3 on its 13 m one. The
// RABBIT is a mammal and is not in this table at all -- kBunnyCount takes the
// same cut, and that is the one place this ask reaches outside kMarchSpec.
//
// WHAT A WOOD HOLDS NOW: pine 20 (bunny, skunk, armadillo, porcupine at five
// apiece), birch and oak 15 each (bunny, skunk, mouse) -- down from 24 and 18.
// The load line's wording, from the mask. Every combination the table actually
// uses has a name a reader recognises; anything else prints the bits rather
// than guessing, so a new row cannot be quietly described as something it is
// not.
inline const char *woodsName(uint8_t w) {
    switch (w) {
        case kWoodAll:    return "everywhere";
        case kWoodForest: return "all woods";
        // NOT "every wood but the blossom", which is what this said and which
        // is wrong by one band: kWoodGreen leaves the DESERT out too. A label
        // that overstates a range is how a species gets left where it does not
        // belong for a week -- the banner is the only place most of these
        // masks are ever read.
        case kWoodGreen:  return "the three green woods";
        case kWoodBroadGreen: return "birch and oak";
        case kWoodCherry: return "the blossom only";
        case kWoodDesert: return "desert only";
        case kWoodArctic: return "arctic only";
        case uint8_t(kWoodBroad | kWoodDesert): return "birch, oak and desert";
        case uint8_t(kWoodGreen | kWoodDesert): return "the green woods and the sand";
        case kWoodPine:  return "pine only";
        case kWoodBirch: return "birch only";
        case kWoodOak:   return "oak only";
        case kWoodBroad: return "birch and oak";
        case uint8_t(kWoodPine | kWoodOak):  return "pine and oak";
        case uint8_t(kWoodPine | kWoodBirch): return "pine and birch";
        case uint8_t(kWoodGreen & ~kWoodBirch): return "pine and oak";          // (the swamp's bit is dropped at the site)
        case uint8_t(kWoodPine | kWoodBirch | kWoodOak): return "pine, birch and oak";
        default: return "some woods";
    }
}

inline constexpr MarchSpec kMarchSpec[kMarchKinds] = {
    // THE OAK'S ROSTER, SET 2026-09-17 ("add the grass snake, frog, and mouse
    // to the oak forest. remove the armadillo and porcupine from the oak
    // forest"). Until woodBit existed these rows could not say it: the oak
    // read as pine, so the two pine rows were IN it and the two birch rows
    // could not be. Both halves of the ask are this column.
    //
    // dir            name          fr  n  cell  salt      spd  flee  fps  ffps  in    out   woods
    // -- THE SKUNK IS THREE, AND IT IS THE ONLY ROW CUT ----------------
    //
    // (user 2026-09-20: "I see skunks everywhere, investigate and fix".)
    //
    // MEASURED FIRST, AND THE COUNT WAS NOT THE BUG: --clip-test in the birch
    // wood reported 9,000 skunk frames over 1,800 watched, which is exactly
    // the five this row asks for -- the same five the mouse and the rabbit
    // each had. Nothing was over-spawning.
    //
    // WHAT IS DIFFERENT ABOUT THIS ROW IS THE LAST COLUMN. kWoodGreen is the
    // widest range any marcher has: the armadillo and the porcupine are the
    // pine's alone, the snake is the broadleaf's, the three desert rows are
    // the sand's, and only the skunk is in all three green woods at once. So
    // five skunks is five in EVERY forest, while five armadillos is five in a
    // third of the world -- and in the birch and the oak the skunk is the only
    // marcher big enough to notice, the others being a mouse, a snake and a
    // worm. "Everywhere" is the literal truth of the range column, and a
    // headcount that is right for a species confined to one band is too many
    // for one that is in three.
    //
    // -- ...AND THEN TWO, ON A NUMBER RATHER THAN A FEELING -------------
    //
    // (user 2026-09-20, again: "Im still seeing alot of skunks".)
    //
    // A HEADCOUNT IS NOT A SIGHTING RATE, and that is what both earlier cuts
    // were guessing at. How often you MEET one is its count times how much
    // ground it covers: the population is a fixed set of slots over a moving
    // ring, so a fast animal crosses your view -- and is recycled and reborn
    // somewhere new -- proportionally more often than a slow one at the same
    // count. The `spd` column is the missing half:
    //
    //     armadillo   5 x 0.9 = 4.5
    //     porcupine   5 x 0.9 = 4.5
    //     skunk       5 x 2.4 = 12.0    <- as shipped
    //     skunk       3 x 2.4 =  7.2    <- after the first cut
    //     skunk       2 x 2.4 =  4.8    <- here
    //
    // So the skunk was being met nearly THREE TIMES as often as the two
    // animals it shares a pine wood with, on a table where every one of them
    // was written as "five". Cutting the count to three left it still half
    // again more frequent, which is why one cut was not enough and why the
    // second report is not a matter of taste.
    //
    // TWO puts it level with the armadillo and the porcupine. It is still in
    // all three green woods, which no other marcher is -- the range column is
    // the other reason it is everywhere, and it is a fact about the animal
    // rather than a number to tune.
    //
    // THE MOUSE IS NEXT IF THIS RECURS: 5 x 3.2 = 16.0, the highest on the
    // table by some way. It has not been reported, and a mouse is small and
    // low enough that the arithmetic may simply not be what the eye does.
    //
    // dir            name          fr  n  cell  salt      spd  flee  fps  ffps  in    out   woods
    // -- ...AND BACK TO FIVE, WHICH IS WHAT EVEN MEANS ------------------
    //
    // (user 2026-09-20: "the skunk needs to spawn just as much as everything
    //  else. there should be an even amount of land mammals in the biomes.")
    //
    // THIS UNDOES BOTH CUTS, and the measurement agrees with undoing them:
    // walking the pine with V2_CLIP_WALK at count 2 put the skunk at 0% of
    // frames in sight against the porcupine 7%, the armadillo 3% and the
    // rabbit 13% -- it had gone from the commonest mammal to one you could
    // walk a minute without meeting. The sighting-rate arithmetic below is
    // still right about WHY five skunks read as more than five armadillos;
    // it was the wrong thing to spend on the count.
    //
    // EVEN IS A NUMBER PER BIOME, NOT PER ROW. Five apiece only reads as even
    // if the same animals are THERE, so the two rows below widen to match --
    // see the note on them.
    //
    // dir            name          fr  n  cell  salt      spd  flee  fps  ffps  in    out   woods
    // -- ...AND IT FORAGES NOW, WHICH IS THE COLUMN AND NOT THE COUNT ---
    //
    // (user 2026-09-20, the fifth time: "the skunks are everywhere again".)
    //
    // FIVE, unchanged, in all three green woods, unchanged -- the evenness
    // that was asked for is untouched. What changes is MarchSpec::rest: see
    // the measurement over that column for why this row is the one that gets
    // it and why the count was never the lever. 0.55 at a think every
    // 1.0-1.6 s over a 2.0-4.0 s forage is about 45% of its life standing
    // still, which puts the ground it covers next to the armadillo's and the
    // porcupine's 0.9 m/s -- the three mammals it shares every wood with.
    //
    // dir            name          fr  n  cell  salt      spd  flee  fps  ffps  in    out   woods  tol hunts bite rest
    // -- ...AND THE FORAGE IS OFF AGAIN (user 2026-09-21: "the skunk seems to
    //    be stopping forever ... just have it move constantly like the other
    //    life") -------------------------------------------------------
    //
    // IT REALLY DID STOP FOREVER, and the column is not what was wrong -- the
    // ROLL was. The think re-fires every kMarchWhimMin..Max (1.0-1.6 s) and
    // has no idea a rest is already running, so a 2-4 s forage was re-rolled
    // one to three times before it expired, each time with another 55% chance
    // of starting over. A handful of rolls in a row is a skunk standing in the
    // wood for the rest of the session, and the odds of that over five animals
    // and a few minutes are not small.
    //
    // ZERO rather than a guard on the roll, because the ask is not "rest less"
    // -- it is "move constantly like the other life", and every other row on
    // this table already does. The column stays at 0 for all of them: it is
    // documented, it is free, and the arithmetic over it is still the right
    // argument if a species ever wants it. Whoever turns it on again must
    // ALSO skip the roll while restT > 0.
    //
    // WHAT THIS GIVES BACK. The forage was what put the skunk's ground covered
    // per minute next to the armadillo's and the porcupine's -- see the
    // contrast measurement over MarchSpec::rest. At 2.4 m/s it is once more
    // the fastest marcher in the wood, so "skunks everywhere" may return; the
    // answer to that is NOT the count, which has been cut and restored three
    // times.
    // -- GROWN IN CODE NOW (user 2026-09-29: "procedurally generate the
    //    skunk ... keep all of the original life in code still") ------------
    // mammalgen's kSkunk: no strip lives under skunk_gen/, so the loader grows
    // it (see genDirOf). The hand-made ten frames under life/skunk are still on
    // disk and still load with V2_SKUNK_VOX=1 -- the row they walked was:
    //   {"skunk", "skunk", 10, 8, 11.0f, 0x5C0Fu, 2.4f, 4.8f, 6.0f, 12.0f, 3.0f, 4.6f, kWoodGreen, 0, false, 0, 0.0f}
    // A SKUNK DOES NOT BOLT: inside 5 m it stops, faces you, humps its back,
    // stamps and throws its tail up (the alert -- see behave), THEN it trots
    // off. Its gait is short-legged: 0.55 m/s at 23 fps is what the grown
    // stride slides the feet by, 2.7 at 35 running. It stops now and then to
    // dig (rest 0.2), which the hand-made strip could not show.
    {"skunk_gen/walk", "skunk",     16, 5, 11.0f, 0x5C0Fu, 0.55f, 2.7f, 23.1f, 34.6f, 5.0f, 7.0f, kWoodGreen,
     1, false, 0, 0.20f},
    // -- ...AND THESE TWO ARE IN THE BIRCH NOW --------------------------
    //
    // (user 2026-09-20: "theres STILL skunks everywhere ... why are the other
    //  land mammals not showing?")
    //
    // THEY ARE SHOWING, AND ONLY WHERE THIS COLUMN LETS THEM. --clip-test in
    // the PINE reports armadillo 5 and porcupine 5 against the skunk's 2, at
    // 0.90 m/s against 2.23 -- which is 4.5 sightings apiece against 4.5, the
    // balance the last cut was aiming at. Nothing is failing to spawn.
    //
    // THE BIRCH IS WHERE THEY WERE NOT, and that was never decided. The oak's
    // roster IS a decision -- "remove the armadillo and porcupine from the oak
    // forest", 2026-09-17 -- but the birch simply inherited kWoodPine from the
    // days before woodBit existed, when there were two bands and this column
    // could not say anything finer. So a birch wood held exactly one mammal
    // big enough to notice, and every one you met was a skunk. That is the
    // report, and it is a gap rather than a cut.
    //
    // THE OAK IS LEFT ALONE. It is the one band whose roster was chosen out
    // loud, and reversing that quietly because a NEIGHBOURING wood was thin
    // would be answering a question nobody asked.
    // ...AND THESE TWO REACH THE OAK AS WELL NOW.
    //
    // THIS REVERSES AN EXPLICIT REQUEST and it is the only line in this batch
    // that does: "remove the armadillo and porcupine from the oak forest"
    // (2026-09-17). It is reversed because a later one overrides it -- "there
    // should be an even amount of land mammals in the biomes" -- and the oak
    // is the band that made it uneven: three mammals against the birch's five.
    // Said out loud here rather than done quietly, because the earlier ask was
    // said out loud too.
    // -- BOTH GROWN IN CODE NOW (user 2026-09-29: "go ahead and procedurally
    //    generate the porcupine and armadillo as well ... keep all of the
    //    current assets in code though so they can be brought back easily") --
    // mammalgen's kArmadillo and kPorcupine; no strip lives under *_gen/, so
    // the loader grows them (see genDirOf). The hand-made strips are still on
    // disk and load with V2_ARMADILLO_VOX=1 / V2_PORCUPINE_VOX=1; the rows they
    // walked were:
    //   {"armadillo/walk","armadillo", 8, 8, 11.0f, 0xA2DAu, 0.9f, 0.9f, 24.0f, 24.0f, 3.0f, 4.6f, kWoodGreen}
    //   {"porcupine",     "porcupine", 6, 8, 11.0f, 0x90C0u, 0.9f, 1.8f, 12.0f, 24.0f, 3.0f, 4.6f, kWoodGreen}
    // THE ARMADILLO shuffles 0.53 m/s and runs 2.75 (the grown strides at 19.5
    // and 30 fps); startled it JUMPS straight up (the alert) before it runs.
    // THE PORCUPINE waddles 0.44 and hurries 2.2; startled it turns its back on
    // you with its quills up and its tail lashing, and only then goes.
    // ...AND OUT OF THE BIRCH (user 2026-09-30, the birch overhaul): a
    // nine-banded armadillo is a southern animal -- there is none within a
    // thousand kilometres of the Boundary Waters.
    {"armadillo_gen/walk","armadillo", 16, 5, 11.0f, 0xA2DAu, 0.53f, 2.75f, 19.5f, 30.4f, 3.0f, 4.6f,
     uint8_t(kWoodGreen & ~kWoodBirch), 1, false, 0, 0.30f},
    {"porcupine_gen/walk","porcupine", 16, 5, 11.0f, 0x90C0u, 0.44f, 2.2f, 18.5f, 27.7f, 3.0f, 4.6f,
     kWoodGreen, 1, false, 0, 0.30f},
    // ...AND THE MOUSE IS IN THE SAND TOO, WHICH IS WHERE ITS NAME CAME FROM.
    // v1 runs desert_mouse in both -- its desert slots first and its DES_OAK
    // population in whatever the head-count leaves spare -- and v2 had only
    // ever had the second half of that. One bit, and the row stops being the
    // odd one out in a file where the file name is `desert_mouse`.
    // ...AND THE MOUSE TAKES THE PINE TOO, which is the last row standing
    // between the three green woods and an identical roster: skunk,
    // armadillo, porcupine, mouse and rabbit, five apiece, in every one of
    // them. The sand keeps it as well -- that is where its file name comes
    // from and v1 runs it in both.
    //
    // THE CHERRY IS LEFT OUT ON PURPOSE. Its roster was authored by name
    // ("only the worm, pink bird, flamingos and pink butterflies should be in
    // the cherry forest"), and a blossom wood that is thin on mammals is that
    // request working rather than the unevenness this one is about.
    // -- GROWN NOW (user 2026-09-29: "procedurally generate the mouse") -----
    // mammalgen's kMouse, the hand-made one's size and colours; it scurries at
    // 1.9 and bounds at 6.4 (the grown strides at 40 and 32 fps), sits up to
    // wash its face or nibble a seed, and freezes up on its hind legs when
    // startled. The hand-made strip loads with V2_MOUSE_VOX=1; its row was
    //   {"desert_mouse", "mouse", 9, 8, 11.0f, 0x3005u, 3.2f, 6.4f, 24.0f, 48.0f, 7.0f, 8.6f, uint8_t(kWoodGreen | kWoodDesert)}
    {"mouse_gen/walk", "mouse",     16, 5, 11.0f, 0x3005u, 1.9f, 6.4f, 40.0f, 32.0f, 7.0f, 8.6f,
     uint8_t(kWoodGreen | kWoodDesert), 1, false, 0, 0.35f},
    // THE WORM KEEPS kWoodForest, AND THAT IS THE ONE ROW THAT DID NOT MOVE.
    // "only the worm, pink bird, flamingos and pink butterflies should be in
    // the cherry forest" -- the worm is named IN, so the mask that includes
    // every forest is the right one for it and the wrong one for its
    // neighbours on this table.
    {"worm",          "worm",       12, 6,  7.0f, 0x7E2Bu, 1.6f, 1.6f, 24.0f, 24.0f, 3.0f, 4.6f, kWoodForest},
    {"gen_grasssnake", "snake",    12, 5, 13.0f, 0x4D91u, 1.6f, 3.2f, 24.0f, 48.0f, 7.0f, 8.6f, kWoodBroadGreen},
    // -- THE SAND'S OWN, AND EVERY COLUMN IS v1's ------------------------
    //
    // DES_SPD is 16 vox/s across the band with two exceptions, and DES_DASH
    // doubles it inside DES_DASH_R (70 vox = 7 m of the player) -- which is
    // exactly what this table's speed/fleeSpeed and fleeInM/fleeOutM pair
    // already is, so the port is a row and not a behaviour:
    //
    //   gecko      DES_SPD 32, so 3.2 -> 6.4 like the mouse. 24 fps.
    //   cobra      the shared 16, so 1.6 -> 3.2, 24 fps. Which is the grass
    //              snake's row to the digit, and deliberately: v2's note over
    //              that row says the snake IS this animal's model and cadence
    //              with the hunt taken out, so the two agreeing is the point.
    //   scorpion   the shared 16, and the ONE entry in v1's DES_FPS -- twelve,
    //              because "the scorpion reads slow at the house 24".
    //
    // FIVE APIECE, which is v2's mammal count and not v1's DES_PER of 8. The
    // long note above this table is the argument: these counts were measured
    // against the nearest-animal distance in a wood you can see thirty metres
    // into, and the sand is more open than that, not less.
    //
    // WHAT IS NOT PORTED IS THE HUNT. v1 gives the cobra and the scorpion
    // DES_HUNT, which steers them AT the player and bites; here they take the
    // same flee sphere every other marcher has, so close range makes them
    // quick rather than dangerous. That is a gameplay mechanic rather than a
    // biome, and this table has no column for it.
    //
    // dir            name          fr  n  cell  salt      spd  flee  fps  ffps  in    out   woods
    // THE LAST COLUMN IS WHY THESE THREE FIT. Between them they author 46
    // quantised shades -- 19 greens, 18 tans and 9 reds -- into a table that
    // the cherry wood and the desert's own scatter had already taken to 255 of
    // 255, and the first load of them put seven colours into AIR. At 44 each
    // ramp collapses onto a handful of entries the world already holds, and
    // with avoidFoliage on the share search none of them can land on an id
    // that carries behaviour. See World::addFlyerModel.
    {"gen_gecko",     "gecko",       7, 5, 11.0f, 0x6EC0u, 3.2f, 6.4f, 24.0f, 48.0f, 7.0f, 8.6f, kWoodDesert, 44},
    // THE TWO THAT HUNT. Their `fleeSpeed` is what they now CHARGE at -- the
    // column was always "how fast when it has noticed you", and which way it
    // points is the new bool beside it.
    {"gen_cobra",     "cobra",      12, 5, 13.0f, 0xC0B7u, 1.6f, 3.2f, 24.0f, 48.0f, 7.0f, 8.6f, kWoodDesert, 44, true, 5},
    {"gen_scorpion",  "scorpion",    4, 5, 11.0f, 0x5C09u, 1.6f, 3.2f, 12.0f, 24.0f, 7.0f, 8.6f, kWoodDesert, 44, true, 3},
    // -- THE FLAMINGO, AND THE BLOSSOM IS THE WHOLE OF ITS RANGE --------
    //
    // SLOW AND UNBOTHERED, which is most of what a flamingo is: v1 gives it no
    // DES_DASH and no flee multiplier worth the name, so this walks at 0.8 m/s
    // and only lifts to 1.6 when you are inside seven metres. 12 fps for the
    // same reason the scorpion has 12 -- a wading bird at the house 24 reads
    // like it is hurrying.
    //
    // A WIDE CELL. It is a 1.5 m bird and five of them on the mammals' 11 m
    // lattice would be a flock in a clearing; 16 m spreads the same five over
    // the band the way a few tall birds actually stand.
    //
    // NOT IN PAIRS, and v1's note is the thing not ported: over there "the
    // flamingo's cell takes TWO, and the second one is placed off the first
    // rather than off the cell" (user 2026-08-18, "can you spawn flamingos as
    // a couple"). kMarchSpec has one animal per site by construction -- the
    // pairing lives in v1's slot allocator, not in its species table -- so
    // that is a change to this file's shape rather than a column, and it is
    // worth doing on its own.
    //
    // matchTol 44 like the desert's three: it is twenty-three authored shades
    // of pink and orange arriving into a table with single digits left, and
    // most of the pink folds straight onto mat::CPINK_0..5, which the moss and
    // the petals in the same wood are already paying for.
    //
    // dir            name          fr  n  cell  salt      spd  flee  fps  ffps  in    out   woods
    {"flamingo",      "flamingo",   10, 5, 16.0f, 0xF1A4u, 0.8f, 1.6f, 12.0f, 24.0f, 7.0f, 8.6f, kWoodCherry, 44},
    // -- THE PENGUIN, AND THE ICE IS THE WHOLE OF ITS RANGE ------------------
    //
    // A WADDLE: 0.6 m/s about its business and 1.4 when you crowd it, which
    // is a gentoo's walk and its hurry -- they do not outrun anything on land.
    // Twelve frames at 12 fps is the bake's one stride a second.
    //
    // SIX, IN THREES -- see marchPerCell. A penguin alone reads as lost; a
    // huddle of three on a gravel beach is what a colony looks like from the
    // edge of it, and two huddles in the ring is a colony you can walk into.
    // The 14 m cell spreads the huddles along a shore rather than stacking
    // them.
    //
    // matchTol 44 like the other late arrivals: black, white, and an orange
    // bill into a table with single digits free, and every one of those three
    // already has a near neighbour in it.
    //
    // dir            name          fr  n  cell  salt      spd  flee  fps  ffps  in    out   woods
    // -- ...DOUBLED, AND THEY STOP (user 2026-09-26: "double the count of the
    //    penguins huddled together. also make them stop sometimes randomly")
    //
    // Forty-eight adults and thirty-two chicks: eight huddles of six and four,
    // one per 64 m colony cell -- see kColonySpawnM.
    // `rest` 0.3 is a stand-and-look at about one think in three, for two to
    // four seconds -- the column the skunk had switched off, turned back on for
    // these two with the re-roll guard its note asked for (see the forage).
    // GROWN IN CODE since 2026-09-29 ("procedurally generate the penguins, not
    // use my .vox assets"): no strip lives under penguin_gen/, so the loader
    // falls back to mammalgen's emperor -- see genDirOf.
    {"penguin_gen/walk", "penguin", 16, 48, 64.0f, 0x9E46u, 0.6f, 1.4f, 12.6f, 19.0f, 5.0f, 6.6f, kWoodArctic, 44,
     false, 0, 0.30f},
    // THE CHICK, on the adult's cell and salt -- that is what puts it in the
    // same huddle -- a little slower and quicker-stepping, two to a huddle.
    // dir            name          fr  n  cell  salt      spd  flee  fps  ffps  in    out   woods
    {"penguin_gen/chick", "chick",   16, 32, 64.0f, 0x9E46u, 0.45f, 1.1f, 12.6f, 19.0f, 5.0f, 6.6f, kWoodArctic, 44,
     false, 0, 0.30f},
    // -- THE SWAMP'S REPTILES (2026-09-28) -------------------------------
    // THE ALLIGATOR HUNTS: an animal that basks most of the day (rest 0.6)
    // and comes at you when you are close -- the cobra's charge, at a gator's
    // burst speed, 3.2 m/s, and a harder bite. THE TURTLE crawls and stops.
    // Both SWAMP ONLY. Their frames are generated, see ai/reptilegen.h.
    // THE ALLIGATOR IS THE USER'S OWN ART NOW (2026-09-28: "load in the
    // alligator located C:\voxelbit\game\assets\life make sure it only plays 10
    // total frames. have it stop randomly sometimes. have it attack the player
    // when the player gets within the vinicity. its the 'sphere of
    // influence'"). life/alligator.vox is parts on keyframed transforms, so
    // tools/bake_desert_life.py flattens it into life/alligator/00..09 -- TEN
    // frames, FRAME_CAP -- and this row walks them.
    //   * STOPS: rest 0.6 -- at each think it more often lies still than moves
    //   * THE SPHERE OF INFLUENCE is the flee sphere a hunter runs the other
    //     way (see MarchSpec::hunts): inside 8 m it charges at 3.5 m/s and
    //     bites; it lets go past 11 m, the hysteresis
    // The generated gator (ai/reptilegen.h) is retired; the TURTLE below stays
    // out of the field (count 0).
    // BAKED (user 2026-09-28: "procedurally generate the alligator too instead
    // of the current one. same methods as everything else") -- tools/
    // bake_animals.py from Muhammad's CC-BY "Alligator Animated", painted as
    // an American alligator. The hand-made frames in alligator/NN.vox are the
    // fallback.
    // TWELVE ON AN 18 M LATTICE (user 2026-09-30: "just increase the frequency
    // of the frogs and alligators") -- was six on 30 m.
    // ...MATCHED EXACTLY NOW (matchTol 1, was 44): WildMesh's textured gator
    // (2026-10-04) snapped onto the swamp's table at 44 would lose its coat
    {"alligator/walk", "alligator", 16, 12, 18.0f, 0xA11Au, 0.40f, 3.5f,  8.0f, 18.0f, 8.0f, 11.0f, kWoodSwamp, 1,
     true, 8, 0.60f},
    // BACK IN THE FIELD (user 2026-09-30: "add procedurally generated turtles to
    // the swamp") -- the yellow-bellied slider, eight on a 12 m lattice, born
    // only within 6 m of water (see the site rules) and basking most of the day.
    {"gen_turtle",    "turtle",      6,  8, 12.0f, 0x7E27u, 0.12f, 0.35f, 4.0f,  8.0f, 4.0f, 5.6f, kWoodSwamp, 44,
     false, 0, 0.70f},
    // AFTER THE TURTLE, as the enum has it -- the table is indexed by MarchKind
    // (a camel row put before the turtle made /tp camel search the turtle's slots).
    // THE CAMEL (user 2026-09-28: "procedurally generate me a camel in the
    // desert, make sure its the right height ... animated"). ai/camelgen.h: a
    // dromedary, hump 2.2 m, head carried 2.4 m, 16 frames of a PACE. 1.2 m/s
    // at 12 fps is what the stride was built for (0.4 m of stance a half
    // cycle); startled it trots off at 3.2. It stops to stand and chew often
    // (rest 0.45). Four in the sand, on a wide lattice -- a big animal, spread.
    // TWICE THE SIZE (user 2026-09-28) -- see camelgen::kCamelSize. A body twice
    // as big strides at 1/sqrt(2) the rate and covers sqrt(2) the ground: 12
    // fps -> 8.5, 1.2 m/s -> 1.7, and the run the same way.
    // (the baked camel -- tools/bake_animals.py, eb78's CC-BY "Camel" -- and
    // gen_camel, camelgen.h, only when those files are missing)
    {"camel/walk",    "camel",      24,  8, 40.0f, 0xCA3Eu, 1.70f, 4.5f, 8.5f, 17.0f, 6.0f, 8.0f, kWoodDesert, 44,
     false, 0, 0.45f},
    // MORE OF THE PINE WOOD'S BIG THREE (user 2026-09-29: "The bear and deer
    // seem to be rare when walking through the pine forest"): does 4 -> 6
    // (three pairs), bucks 2 -> 3, bears and their cubs 2 -> 3, and the buck's
    // and the bear's lattices tightened (70 -> 55 m, 80 -> 60 m) so a third
    // one has a cell to be born in -- at 80 m the 96 m disc holds about four
    // cells, and a big animal may use only those 60 m out and out of sight.
    // MULE DEER: walk 1.05 m/s at 16 fps (a 1.0 s stride), stot away at 6.5
    // m/s; wary -- it breaks at 14 m. `rest` is how often a think stops to
    // graze or look about, which a deer does most of the day.
    // matchTol 1, NOT 44: the wood's table is full and a coat within 44 of
    // one of its colours snapped onto it; at 1 the coat goes to the model's
    // own table exactly as grown.
    // ...AND TWICE THE SIZE (user 2026-09-28: "make the deer 2x larger"): the
    // walk at 16/sqrt(2) = 11.3 fps moves a doe 1.3 m/s and a buck 1.45, the
    // stot 8.2 and 9.1 -- what the grown strides slide the planted feet by.
    // (baked from WildMesh 3D's CC-BY deer -- the doe without its antlers --
    // see tools/bake_animals.py; the generated gen_deer is the fallback)
    {"deer_doe/walk", "deer",       16,  10, 45.0f, 0xDEE7u, 1.30f, 8.2f, 11.3f, 17.0f, 14.0f, 20.0f, kWoodPine, 1,
     false, 0, 0.40f},
    {"deer_buck/walk", "buck",      16,  5, 55.0f, 0xB0C4u, 1.45f, 9.1f, 11.3f, 17.0f, 16.0f, 22.0f, kWoodPine, 1,
     false, 0, 0.40f},
    // THE BLACK BEAR: amble 0.9 m/s at 14 fps, gallop 6.5 m/s. It lets you
    // closer than a deer does, and it rears up to look before it goes.
    // ...THE ADULT, TWICE THE SIZE AND NEUTRAL (user 2026-09-28: "make the bear
    // be neutral to the player. only if the player attacks does it attack
    // back"). The sphere is where it NOTICES you -- it rears up to look -- not
    // where it runs; `bite` is what it does once provoked. See Bunnies::provoke.
    // ...AND THE BIRCH (2026-09-30): black bears are the Boundary Waters' own.
    {"bear/walk",     "bear",       24,  4, 60.0f, 0xBEA2u, 1.26f, 9.0f, 9.9f, 21.2f, 8.0f, 12.0f,
     uint8_t(kWoodPine | kWoodBirch | kWoodOak), 1, false, 6, 0.45f},
    // ...AND HER CUB, the old bear: same lattice and salt as its mother, so it
    // is born in her cell.
    // TWELVE: a litter of one to three per mother (see litterSize) at four mothers.
    {"bear_cub/walk", "cub",        24, 12, 60.0f, 0xBEA2u, 0.90f, 6.5f, 14.0f, 30.0f, 8.0f, 12.0f,
     uint8_t(kWoodPine | kWoodBirch | kWoodOak), 1, false, 0, 0.45f},
    // THE ARCTIC'S -- generated only (no baked strip under these dirs). Speeds
    // from the gaits as the deer rows: the caribou is the buck at 1.1, the
    // muskox walks and gallops the bear's stride, the fox's is 0.55 of the
    // deer's on a size-1 body (0.57 m/s walking, 3.5 running).
    {"caribou/walk",  "caribou",    16, 12, 50.0f, 0xCA41u, 1.60f, 10.0f, 11.3f, 17.0f, 18.0f, 25.0f, kWoodArctic, 1,
     false, 0, 0.45f},
    {"muskox/walk",   "muskox",     16,  0, 55.0f, 0x305Cu, 1.26f, 9.0f, 9.9f, 21.2f, 10.0f, 14.0f, kWoodArctic, 1,
     false, 6, 0.55f},
    {"arcticfox/walk", "arctic fox", 16, 5, 40.0f, 0xF0C5u, 0.57f, 3.5f, 16.0f, 30.0f, 9.0f, 13.0f, kWoodArctic, 1,
     false, 0, 0.35f},
    // THE MUSKOX IS OUT (count 0 above): Svalbard's were introduced in 1929
    // and gone by the 1970s. The polar bear walks the bear's stride at 1.12;
    // the walrus the bear's at 0.4, flippered.
    {"polarbear/walk", "polar bear", 16, 4, 90.0f, 0x9B1Au, 1.40f, 10.0f, 9.9f, 21.2f, 10.0f, 14.0f, kWoodArctic, 1,
     false, 8, 0.45f},
    {"walrus/walk",   "walrus",     16,  6, 60.0f, 0x3A1Bu, 0.50f, 1.8f, 9.9f, 14.0f, 8.0f, 12.0f, kWoodArctic, 1,
     false, 4, 0.75f},
    // THE SQUIRREL: six, in all three green woods. SKITTISH -- it breaks at
    // 9 m and bolts away across the ground (it no longer climbs). It hops
    // 0.5 m/s about its business and bounds at 3.9 -- the grown strides at 13
    // and 25 fps -- and sits up to nibble and look round a third of the time.
    {"squirrel_gen/walk", "squirrel", 16, 10, 13.0f, 0x5A1Eu, 0.50f, 3.9f, 13.4f, 24.6f, 9.0f, 13.0f, kWoodGreen, 1,
     false, 0, 0.35f},
    // THE RED FOX: four in the pines, each ALONE on its own wide lattice -- one
    // cell in twenty holds a pair that chases (see chaseKind). The arctic fox's
    // gaits (0.57 m/s at 16 fps); wary, it breaks at 12 m.
    // ...AND IT RUNS AT 2x YOUR WALK (user 2026-09-30: "make the fox run away
    // from the player at 2x speed like everything else"): the deer, the bear
    // and the moose all bolt at 8-10 m/s, twice Player::walk (4.97); the fox
    // ran at 3.5, slower than you walk. 9.9 m/s, the 12-frame run at 48 fps
    // (four strides a second, a fox's gallop) so the paws do not skate.
    // ...AND THE BIRCH (2026-09-30): the red fox is common in the BWCA.
    // BAKED (user 2026-10-02: "redo the redfox. find a high quality fox model
    // on sketchfab like you did the deer", and after a day of swapping the two
    // in cinema, "keep the recently created fox"): AnimalMesh 3D's CC-BY
    // "Animated Red Fox", 1.8 m nose to brush, recoloured to the grown fox's
    // orange with black eyes, by tools/bake_animals.py redfox; its clips.json
    // measures the walk (0.75 m/s) and its sprint is quickened to this row's
    // 9.9. THE GROWN FOX IS KEPT: gen_redfox when these files are missing, and
    // V2_REDFOX_GEN=1 wears it anyway (see grownRedFox).
    {"redfox/walk",     "red fox",  16, 6, 45.0f, 0xF0C7u, 0.57f, 9.9f, 16.0f, 48.0f, 12.0f, 16.0f,
     uint8_t(kWoodPine | kWoodBirch), 1, false, 0, 0.35f},
    // THE MOOSE: three bulls in the pines on a 80 m lattice. 1.85 m/s at 9.8
    // fps walking, 8.7 trotting at 16.3 (the grown strides at size 1.5). It
    // does NOT run from you: at 10 m it lifts its head and watches (the alert);
    // struck, it comes for you -- the bear's rules (neutral, fights).
    // ...AND THE BIRCH (2026-09-30): the western moose is the Boundary Waters'
    // signature animal.
    // ...BAKED (user 2026-10-02: "replace our moose with wildmeshes moose", then
    // "remove the old moose"): WildMesh 3D's "Moose Animated" by
    // tools/bake_animals.py moose -- walk 24 frames, its own run, idle, eating
    // (graze), ground-feeding (drink) and head-up (alert). The grown moose is
    // gone from the game; gen_moose loads only if these files are missing.
    {"moose/walk",      "moose",     24, 5, 80.0f, 0x3A05u, 1.85f, 8.7f, 9.8f, 16.3f, 10.0f, 14.0f,
     uint8_t(kWoodPine | kWoodBirch), 1, false, 7, 0.50f},
    // ...AND THE WOODS' GECKO, the desert row's numbers on its own lattice
    // (not the birch, 2026-09-30: Minnesota has no geckos)
    {"gen_greengecko", "gecko",     7, 5, 11.0f, 0x6EC7u, 3.2f, 6.4f, 24.0f, 48.0f, 7.0f, 8.6f,
     uint8_t((kWoodGreen & ~(kWoodSwamp | kWoodBirch)) | kWoodTropics), 44},   // + the tropics (user 2026-10-02: "add the green gecko from the pine forest")
    // -- THE BOUNDARY WATERS' OWN (2026-09-30) -------------------------------
    // Grown by mammalgen (no strip under these dirs); every speed is what the
    // grown stride slides the planted feet by at that fps (see the deer rows).
    //   WHITE-TAILED DEER  the doe and the buck, named "deer" and "buck" so they
    //                      pair, range and herd exactly as the pine's mule deer
    //                      do -- the same rows at the same scale, 1.30/1.45 m/s
    //                      walking and a 9.0 m/s gallop (the whitetail does not
    //                      stot), flag up.
    //   WOLF               packs of one to four (groupKind), on a wide 90 m
    //                      lattice; WARY -- a wolf that sees you at 25 m is gone.
    //                      Trots 1.1 m/s, runs 9.8.
    //   BEAVER             born within 15 m of water; waddles 0.5, hurries 2.5;
    //                      slaps its tail at 7 m and makes for the water.
    //   SNOWSHOE HARE      the birch's rabbit (the cottontail stays out of it):
    //                      hops 0.55, bolts 8.0; freezes first.
    //   CHIPMUNK           quick and everywhere on the floor; 0.63 / 5.0.
    //   RUFFED GROUSE      walks 0.31 m/s head bobbing (at 0.2 it read as standing); displays when you close in.
    // dir                  name       fr  n  cell  salt      spd    flee  fps   ffps  in     out    woods
    // ...WILDMESH'S NOW (user 2026-10-04: "replace the birch deer with wild mesh
    // deer"): the DOE wears the pine's WildMesh doe strip (deer_doe -- the 100
    // MODELS pack's Doe is that same mesh); the BUCK is the pack's realistic Deer
    // (life/whitetail_buck, tools/bake_animals.py whitetail_buck), a grey-brown
    // buck in the whitetail's winter coat. The grown pair (gen_whitetail,
    // gen_whitetailbuck) load only if those files are missing.
    {"deer_doe/walk",      "deer",     16, 8, 45.0f, 0xD7E1u, 1.30f, 9.0f, 11.3f, 21.2f, 14.0f, 20.0f, kWoodBirch, 1,
     false, 0, 0.40f},
    {"whitetail_buck/walk", "buck",    16, 4, 55.0f, 0xB7C5u, 1.45f, 9.0f, 11.3f, 21.2f, 16.0f, 22.0f, kWoodBirch, 1,
     false, 0, 0.40f},
    // THE WOLF BAKED (user 2026-10-04: "do the wolf"): WildMesh 3D's realistic
    // grey "Wolf_1" (tools/bake_animals.py wolf) at the grown wolf's size; its run
    // quickened to keep this row's 9.8. The only wolf (no model 2 on the backslash).
    {"wolf/walk",          "wolf",     24, 6, 90.0f, 0x3017u, 1.10f, 9.8f, 11.3f, 30.6f, 25.0f, 32.0f, kWoodBirch, 1,
     false, 0, 0.35f},
    {"beaver_gen/walk",    "beaver",   16, 4, 40.0f, 0xBEA7u, 0.50f, 2.5f, 16.0f, 24.0f, 7.0f, 10.0f, kWoodBirch, 1,
     false, 0, 0.45f},
    {"hare_gen/walk",      "hare",     11, 6, 18.0f, 0x4A2Eu, 0.55f, 8.0f, 12.0f, 30.0f, 8.0f, 12.0f, kWoodBirch, 1,
     false, 0, 0.45f},
    {"chipmunk_gen/walk",  "chipmunk", 16, 8, 12.0f, 0xC41Du, 0.63f, 5.0f, 19.1f, 35.9f, 7.0f, 10.0f, kWoodBirch, 1,
     false, 0, 0.40f},
    {"grouse_gen/walk",    "grouse",   16, 5, 25.0f, 0x6A05u, 0.31f, 2.5f, 14.0f, 35.0f, 6.0f, 9.0f, kWoodBirch, 1,
     false, 0, 0.45f},
    // THE COTTONMOUTH: six on a 14 m lattice, born within 12 m of water. It
    // holds its ground -- comes at you only inside 2.5 m (a strike, three
    // hearts) and lets go past 4 m; otherwise it suns and slides along the
    // bank at the grass snake's pace.
    {"gen_cottonmouth", "cottonmouth", 12, 6, 14.0f, 0xC077u, 0.45f, 1.6f, 12.0f, 24.0f, 2.5f, 4.0f, kWoodSwamp, 44,
     true, 3, 0.55f},
    // THE SPIDER MONKEY: nine at once, in troops of one to three (groupSize) on
    // a 70 m lattice -- the tropics only. 0.9 m/s on all fours, a 4 m/s bound
    // when you come within 10 m (to the nearest tree, and up it); most of its
    // day is spent in the crowns -- see monkeyStep.
    {"monkey_gen/walk", "monkey", 16, 9, 70.0f, 0xA7E1u, 0.90f, 4.0f, 28.5f, 60.1f, 10.0f, 16.0f, kWoodTropics, 1,
     false, 0, 0.45f},
    // THE GORILLA TROOP (2026-10-02): a SILVERBACK to a 110 m cell and one to three
    // FEMALES born round him on the same lattice and salt (parentOf, troopSize),
    // keeping to him as a cub keeps to its mother. Speeds from the clips (see
    // mammalgen's gorilla ClipSpec): he knuckle-walks at 1.3 m/s and gallops at 5;
    // she, drawn at 0.85 of him, 1.2 and 4.6. NEUTRAL, as the bear: he notices you
    // at 14 m and STANDS TO BEAT HIS CHEST (behave); struck -- him or one of his
    // females -- he comes for you, `bite` 7.
    {"gorilla_gen/walk", "gorilla", 16, 8, 110.0f, 0x601Au, 1.20f, 4.6f, 25.7f, 53.1f, 14.0f, 20.0f, kWoodTropics, 1,
     false, 0, 0.55f},
    {"silverback_gen/walk", "silverback", 16, 3, 110.0f, 0x601Au, 1.30f, 5.0f, 23.7f, 49.0f, 14.0f, 20.0f, kWoodTropics, 1,
     false, 7, 0.55f},
    // THE ORANGUTAN: alone ("mostly solitary"), four at once on a 120 m lattice;
    // on its fists at 0.8 m/s, a clumsy 3 m/s bound -- and mostly UP IN THE TREES,
    // on the spider monkey's tree layer (monkeyStep) with its own climber numbers.
    {"orangutan_gen/walk", "orangutan", 16, 4, 120.0f, 0x0A47u, 0.80f, 3.0f, 18.3f, 41.3f, 12.0f, 18.0f, kWoodTropics, 1,
     false, 0, 0.45f},
    // THE JAGUAR AND THE BLACK PANTHER: solitary, on wide lattices, the wolf's
    // rig and gait (so the wolf's speeds). THEY HUNT YOU (user 2026-10-02: "make
    // the cheetah and panther hunt the player. when the player is within their
    // vicinity, they attack. 1 heart at a time") -- `hunts`: inside 25 m (let go
    // past 32) the flee sphere runs the other way, a charge at the 9.8 m/s gallop
    // (a sprinting player makes 9.2), and a bite of 2 -- one heart -- at the jaws,
    // once a second (kMarchBiteCool).
    // ...BAKED (user 2026-10-04: "go ahead and implement the leopard", "replace
    // the jaguar and panther"): WildMesh 3D's realistic Leopard (the purchased
    // 100 MODELS pack) by tools/bake_animals.py jaguar / panther, at the grown
    // jaguar's size and in the grown coats (paint_cat: mammalgen's catMark laid on
    // the model). Walk, sprint (slowed to keep this row's 9.8 m/s charge), idle,
    // eating (graze, drink) and the sneak (alert). THE GROWN CATS ARE KEPT:
    // gen_jaguar / gen_panther when these files are missing, and V2_CAT_GEN=1
    // wears them anyway (see grownCats).
    {"jaguar/walk", "jaguar", 24, 2, 140.0f, 0x7A60u, 1.10f, 9.8f, 11.3f, 30.6f, 25.0f, 32.0f, kWoodTropics, 1,
     true, 2, 0.40f},
    {"panther/walk", "panther", 24, 1, 200.0f, 0xB1ACu, 1.10f, 9.8f, 11.3f, 30.6f, 25.0f, 32.0f, kWoodTropics, 1,
     true, 2, 0.40f},
    // THE INFANTS: one or two to a troop (babyCount), each born by and keeping to a
    // female (parentOf) -- the troop's lattice and salt. Half her size: 0.85 m/s at a
    // walk, 3.3 at a scramble to catch her up. If she is killed it sits and cries
    // (orphanCubs, the bear cub's tears).
    {"gorillababy_gen/walk", "baby gorilla", 16, 5, 110.0f, 0x601Au, 0.85f, 3.26f, 36.4f, 75.1f, 14.0f, 20.0f, kWoodTropics, 1,
     false, 0, 0.55f},
    // THE GHOST CRAB: ten on a 24 m lattice, ON THE BEACH AND NOWHERE ELSE (curKind_,
    // blocked); 0.54 m/s scuttling sideways, a 3.2 m/s dash when you come within 6 m.
    {"crab_gen/walk", "crab", 16, 10, 24.0f, 0xC2ABu, 0.54f, 3.24f, 30.6f, 79.4f, 6.0f, 9.0f, kWoodTropics, 1,
     false, 0, 0.45f},
    // THE GREEN IGUANA: eight on a 40 m lattice, alone, by day; it basks more than
    // it walks (rest 0.6). Speeds from its clips (mammalgen's iguana ClipSpec, the
    // trot's 0.09 / 0.24 own metres a cycle drawn at 2.5): 0.31 m/s at a walk, a
    // 3 m/s dash for cover when you come within 8 m.
    {"iguana_gen/walk", "iguana", 16, 8, 40.0f, 0x16A7u, 0.31f, 3.0f, 22.1f, 60.1f, 8.0f, 12.0f, kWoodTropics, 1,
     false, 0, 0.60f},
    // THE WILD BOAR: nine at once in SOUNDERS of two to four (groupKind, groupSize)
    // on a 120 m lattice, at dawn, dusk and through the night. The wolf's rig at two
    // thirds of the stride (boarPose): 0.95 m/s at a walk, a 6 m/s gallop away from
    // you inside 14 m. Struck, it and its sounder COME FOR YOU (fights, as the musk
    // ox's herd) -- the tusks, `bite` 4: two hearts.
    // ...BAKED (user 2026-10-04: "upgrade the wild boar ... make sure to add the
    // \\ keybind to switch"): WildMesh 3D's realistic "Wild Boar" (the purchased
    // 100 MODELS pack) by tools/bake_animals.py wildboar, at the grown boar's size
    // -- its own walk, run, idle, grazing, eat-and-look-round (drink) and alerted
    // bark (alert); the clips' measured paces stand over this row's. MODEL 2 is the
    // grown boar, held beside it (altLookDirOf): backslash on one swaps them.
    {"wildboar/walk", "wild boar", 24, 9, 120.0f, 0xB0A2u, 0.95f, 6.0f, 11.3f, 21.2f, 14.0f, 22.0f, kWoodTropics, 1,
     false, 4, 0.45f},
    // THE ELK (user 2026-10-02: "add the elk to the game. the birch forest and the
    // pine forest. and the oak forest"): WildMesh's purchased "Elk Animated", baked
    // by tools/bake_animals.py elk (2.6 m at the shoulder -- between the buck and
    // the moose, as in life). Eight at once in herds of one to four (groupKind) on
    // a 70 m lattice in all three woods; a deer's wariness, breaking at 18 m and
    // galloping off -- the clip's measured pace stands over these numbers. Dawn
    // and dusk. Its bugle is the moose's elk call.
    {"elk/walk",        "elk",       16, 8, 70.0f, 0xE1C7u, 1.6f, 9.5f, 11.3f, 21.2f, 18.0f, 26.0f,
     uint8_t(kWoodPine | kWoodBirch | kWoodOak), 1, false, 0, 0.45f},
    // THE CHICKENS (user 2026-10-04: "add the chicken to the tropics. using the
    // wildmesh chicken. spawn 1-4 chickens together. they should move together
    // similar to other animal behavior"): WildMesh's realistic chicken (tools/
    // bake_animals.py chicken, 1.0 m beak to tail -- twice life, as the small
    // animals are drawn). Hawaii's feral moa: twelve at once in FLOCKS OF ONE TO
    // FOUR (groupKind, the default groupSize) on a 40 m lattice; a flock keeps
    // together and bolts together (herdOf). By day; pecks the ground (graze) a
    // good half of it; scurries off at 2.2 m/s when you come within 6 m.
    {"chicken/walk",    "chicken",   16, 12, 40.0f, 0xC41Cu, 0.26f, 2.2f, 9.1f, 42.4f, 6.0f, 9.0f, kWoodTropics, 1,
     false, 0, 0.55f},
    // THE ROOSTER (user 2026-10-04: "add the rooster from wildmesh as well. always
    // put one rooster with the chickens. not more then 1"): WildMesh's realistic
    // rooster in his own plumage (tools/bake_animals.py rooster, 1.1 m), ON THE
    // CHICKENS' LATTICE AND SALT, so his cell is a flock's -- born with its first
    // hen (bornLitter), one to a flock (cellCap), kept to it (parentOf) and
    // bolting with it (herdOf).
    // ...AND OUT AGAIN, THE SAME DAY (user: "take the rooster out") -- count 0,
    // so none is born and no flock asks for one; the bake and the code stay, and
    // 8 here brings him back.
    {"rooster/walk",    "rooster",   16, 0, 40.0f, 0xC41Cu, 0.19f, 2.2f, 5.5f, 23.3f, 6.0f, 9.0f, kWoodTropics, 1,
     false, 0, 0.45f},
    // THE RACCOON (user 2026-10-04: "add the raccoon from wildmesh into the pine
    // and birch and oak forest"): WildMesh's realistic raccoon (tools/
    // bake_animals.py raccoon, 1.6 m with the tail -- twice life, as the woods'
    // small animals). SOLITARY, six at once on a 60 m lattice in all three green
    // woods; by night (lifeclock::nocturnal). Its trot, halved, is the amble
    // (0.87 m/s); it breaks at 8 m and sprints off at 4.2.
    {"raccoon/walk",    "raccoon",   16, 6, 60.0f, 0x2ACCu, 0.87f, 4.24f, 7.1f, 17.7f, 8.0f, 12.0f,
     uint8_t(kWoodPine | kWoodBirch | kWoodOak), 1, false, 0, 0.45f},
    // THE COWS (user 2026-10-04: "use wildmesh's cow model and put it in the
    // tropics. put them in groups of 2-4") -- Kualoa is a working cattle ranch.
    // WildMesh's realistic cow (tools/bake_animals.py cow, 2.5 m at the shoulder
    // -- the elk's size, as the buck and doe are drawn at twice life), eight at
    // once in herds of two to four (groupKind/groupSize) on a 90 m lattice; calm
    // -- it only breaks at 10 m. By day.
    // ...AND OUT AGAIN, THE SAME DAY (user: "remove the cows from the game") --
    // count 0, as the rooster: none is born and no herd asks for one; the bake,
    // the code and the 8 slots stay, and 8 here brings them back.
    {"cow/walk",        "cow",       16, 0, 90.0f, 0xC0A5u, 0.89f, 8.48f, 6.0f, 14.5f, 10.0f, 16.0f,
     kWoodTropics, 1, false, 0, 0.45f},
    // THE CHICKS (user 2026-10-04: "procedurally generate me a chick that follow
    // the chickens"): mammalgen's kChick, grown (no strip on disk -- gen_chick).
    // Wikipedia (Chicken): "The chicks imprint on the hen and subsequently follow
    // her continually." ON THE CHICKENS' LATTICE AND SALT, as the rooster, so a
    // chick's cell is a flock's: two to four to a flock (broodSize), born with its
    // first hen (bornLitter), never without one (fill skips a child whose parent
    // is not in its cell), kept at a hen's feet (parentOf, the follow in stepSkunk)
    // and scurrying off with the flock (herdOf). A little quicker than the hen at
    // a walk and at a run, so it keeps up; pecks as much as she does.
    {"chick_gen/walk",  "baby chick", 16, 24, 40.0f, 0xC41Cu, 0.30f, 2.4f, 20.0f, 30.0f, 6.0f, 9.0f, kWoodTropics, 1,
     false, 0, 0.55f},
};

// THE TABLE IS INDEXED BY MarchKind, so a row out of order is another animal's
// data under its name -- which is exactly how /tp camel came to search the
// turtle's slots. Checked where it can be.
static_assert(kMarchSpec[kMarchAlligator].name[0] == 'a' && kMarchSpec[kMarchTurtle].name[0] == 't' &&
                  kMarchSpec[kMarchCamel].name[0] == 'c' && kMarchSpec[kMarchPenguinChick].name[1] == 'h' &&
                  kMarchSpec[kMarchDeer].name[0] == 'd' && kMarchSpec[kMarchBuck].name[1] == 'u' &&
                  kMarchSpec[kMarchBear].name[1] == 'e' && kMarchSpec[kMarchBearCub].name[2] == 'b' &&
                  kMarchSpec[kMarchCaribou].name[2] == 'r' && kMarchSpec[kMarchMuskOx].name[1] == 'u' &&
                  kMarchSpec[kMarchFox].name[0] == 'a' && kMarchSpec[kMarchPolarBear].name[0] == 'p' &&
                  kMarchSpec[kMarchWalrus].name[0] == 'w' && kMarchSpec[kMarchSkunk].name[1] == 'k' &&
                  kMarchSpec[kMarchSquirrel].name[1] == 'q' && kMarchSpec[kMarchRedFox].name[0] == 'r' &&
                  kMarchSpec[kMarchMoose].name[0] == 'm' && kMarchSpec[kMarchPorcupine].name[0] == 'p' &&
                  kMarchSpec[kMarchArmadillo].name[0] == 'a' && kMarchSpec[kMarchWhitetail].salt == 0xD7E1u &&
                  kMarchSpec[kMarchWhitetailBuck].salt == 0xB7C5u && kMarchSpec[kMarchWolf].name[0] == 'w' &&
                  kMarchSpec[kMarchBeaver].name[1] == 'e' && kMarchSpec[kMarchHare].name[0] == 'h' &&
                  kMarchSpec[kMarchChipmunk].name[1] == 'h' && kMarchSpec[kMarchGrouse].name[0] == 'g' &&
                  kMarchSpec[kMarchMonkey].salt == 0xA7E1u && kMarchSpec[kMarchGorilla].name[0] == 'g' &&
                  kMarchSpec[kMarchSilverback].name[0] == 's' && kMarchSpec[kMarchOrangutan].name[0] == 'o' &&
                  kMarchSpec[kMarchJaguar].name[0] == 'j' && kMarchSpec[kMarchPanther].name[1] == 'a' &&
                  kMarchSpec[kMarchGorillaBaby].name[0] == 'b' && kMarchSpec[kMarchCrab].name[0] == 'c' &&
                  kMarchSpec[kMarchIguana].name[0] == 'i' && kMarchSpec[kMarchWildBoar].name[0] == 'w' &&
                  kMarchSpec[kMarchElk].name[0] == 'e' && kMarchSpec[kMarchChicken].name[1] == 'h' &&
                  kMarchSpec[kMarchRooster].name[1] == 'o' && kMarchSpec[kMarchRaccoon].name[1] == 'a' &&
                  kMarchSpec[kMarchCow].salt == 0xC0A5u && kMarchSpec[kMarchChick].name[5] == 'c',
              "kMarchSpec rows must follow the MarchKind enum's order");

// -- THE SWAMP'S ROSTER IS BY NAME (user 2026-09-28: "rmeove all the other
//    life thats currently in the swamp" / "keep the worm") -----------------
//
// The swamp joined the forest masks (kWoodGreen, kWoodForest, ...) because it
// IS a green broadleaf wood, so every row above that names one of them was
// born in it too. The ask was a roster, not a biome rule: the worm, the grass
// snake and the two reptiles, and nothing else from this table. So a row's
// SITE mask loses kWoodSwamp unless the row is one of those four.
// -- WHEN EACH ONE IS AWAKE (user 2026-09-30, point 3: "a daily schedule") --
// See ai/lifeclock.h. Scales how often it stops to rest and for how long:
// deer and moose walk at dawn and dusk, the fox at dusk and through the night,
// the skunk, armadillo, porcupine and mouse at night, the bear, squirrel,
// camel and snake by day, and the alligator basks through the hot hours.
inline float marchActivity(int k, float h) {
    switch (k) {
    case kMarchDeer: case kMarchBuck: case kMarchMoose: case kMarchCaribou: case kMarchElk:
    case kMarchWhitetail: case kMarchWhitetailBuck: return lifeclock::crepuscular(h);
    case kMarchRedFox: case kMarchFox: case kMarchWolf: case kMarchBeaver: case kMarchHare:
        return std::fmax(lifeclock::crepuscular(h), lifeclock::nocturnal(h));
    case kMarchChipmunk: case kMarchGrouse: case kMarchMonkey: return lifeclock::diurnal(h);
    case kMarchGorilla: case kMarchSilverback: case kMarchOrangutan: case kMarchGorillaBaby: return lifeclock::diurnal(h);
    case kMarchJaguar: case kMarchPanther: return std::fmax(lifeclock::crepuscular(h), lifeclock::nocturnal(h));
    case kMarchWildBoar: return std::fmax(lifeclock::crepuscular(h), lifeclock::nocturnal(h));
    case kMarchIguana: case kMarchChicken: case kMarchRooster: case kMarchCow: case kMarchChick: return lifeclock::diurnal(h);
    case kMarchSkunk: case kMarchArmadillo: case kMarchPorcupine: case kMarchMouse: case kMarchRaccoon:
        return lifeclock::nocturnal(h);
    case kMarchAlligator: return 1.25f - 0.8f * lifeclock::bump(h, 13.0f, 6.0f);   // basks at midday
    case kMarchTurtle: return 1.25f - 0.8f * lifeclock::bump(h, 12.0f, 7.0f);      // basks through the day
    case kMarchCottonmouth: return std::fmax(lifeclock::crepuscular(h), lifeclock::nocturnal(h));
    case kMarchBear: case kMarchBearCub: case kMarchSquirrel: case kMarchCamel: case kMarchSnake:
        return lifeclock::diurnal(h);
    default: return 1.0f;
    }
}

inline constexpr bool swampMarcher(int k) {
    return k == kMarchWorm || k == kMarchSnake || k == kMarchAlligator || k == kMarchTurtle || k == kMarchCottonmouth;
}
inline constexpr uint8_t marchSiteWoods(int k) {
    return swampMarcher(k) ? kMarchSpec[k].woods : uint8_t(kMarchSpec[k].woods & ~kWoodSwamp);
}

// SUMMED OVER THE TABLE, not typed out. It was four terms added by hand and a
// fifth species would have been silently left out of the total -- which is the
// static_assert below going quiet on exactly the overrun it exists to catch.
inline constexpr int marchSum() {
    int n = 0;
    for (int k = 0; k < kMarchKinds; ++k) n += kMarchSpec[k].count;
    return n;
}
inline constexpr int kMarchCount = marchSum();

// HOW MANY FRAMES THE PORCUPINE WALKS IN, out of its own row rather than typed
// a second time. Its bake table is a fixed-size array and the two have to
// agree -- see kPorcupineWalkBake, which is the one marcher strip the asset
// editor stands on the deck.
inline constexpr int kPorcupineFrames = kMarchSpec[kMarchPorcupine].frames;

// A SPHERE, and with the player's own height in it -- flying over one does not
// spook it, standing over one does. v1's 30 in / 46 out, and the gap is the
// hysteresis: without it an animal on the rim flickers between two speeds.
// (the sphere itself is per species -- see MarchSpec::fleeInM)
inline constexpr float kMarchLeashM = 6.0f;      // v1's 60 vox from the cell that owns it
inline constexpr float kMarchWhimMin = 1.0f, kMarchWhimMax = 1.6f;   // v1's re-heading window
// HOW LONG A FORAGE LASTS -- see MarchSpec::rest, which is the chance of one.
// Long enough to read as an animal that has stopped to nose at something and
// not as a hitch: under a second looks like the sim stalling, and over five
// looks like the animal is stuck, which is a different bug this file already
// has a timer for (kMarchStuckSec).
inline constexpr float kMarchRestMin = 2.0f, kMarchRestMax = 4.0f;
// ...AND THE SHORTEST GAP BETWEEN TWO OF THEM, WHICH IS v1'S 0.28 s AND IS
// STILL WHAT STOPS A SPIN. The window above is the routine wander; the think
// also runs EARLY the moment the way ahead closes, and without a floor under it
// that early path runs every frame -- re-rolling the random part of the intent
// sixty times a second while the animal is pressed against a trunk, which is a
// heading that dithers instead of a decision that is made.
inline constexpr float kMarchThinkCool = 0.28f;
inline constexpr float kMarchWhimRad = 1.2f;     // ...and how far the intent may wander in it
inline constexpr float kMarchEase = 6.0f;        // v1's dt*6 ramp, on the pace and the fps
// HOW FAST IT COMES ROUND, and it is the RABBIT'S OWN RATE: kBunnyTurnRad over
// kBunnyTurnSec is 1.96 rad/s. Matching it is the whole of "turn the skunk like
// you turn the bunny" -- a quarter circle takes four fifths of a second in both
// animals, whether or not the art is animating the turn.
inline constexpr float kMarchYaw = 2.0f;         // rad/s
// -- THE TURN, SETTLED (user 2026-09-29: "the deer gets stuck rotating when
//    near the player. fix this. the deer animations should be smooth through
//    and through") --------------------------------------------------------
// V2_DEER_WATCH caught it: a deer resting (grazing, standing) re-rolled its
// heading every 1-1.6 s, up to half a radian at a time, swivelling on the spot
// with its legs frozen for the whole of the rest. And a turn could be undone
// before it finished: the think re-asked every 0.28 s whenever the way down
// the heading it was facing MID-TURN was shut, and a boxed or cornered one
// asked for "round the other way" each time -- a target that moved half a
// turn away every time it was asked. Now a resting animal holds its heading,
// the early re-think waits for the turn to land, a fleeing or cornered one
// sweeps the whole circle once instead of flipping, and one with nowhere at
// all to go stands still rather than spinning. V2_MARCH_OLD_TURN=1 restores
// the old behaviour for an A/B.
inline bool marchOldTurn() {
    static const bool v = std::getenv("V2_MARCH_OLD_TURN") != nullptr;
    return v;
}
inline constexpr float kMarchSinkM = 0.12f;       // how far a foot may sit into a riser
inline constexpr float kMarchStepDownM = 0.6f;    // a drop past this is a fall, not a step
inline constexpr float kMarchFollowUp = 22.0f;    // 1/s -- the ease onto rising ground
inline constexpr float kMarchFollowDown = 12.0f;  // 1/s -- ...and onto falling ground
inline constexpr float kMarchPlayMaxV = 4.0f;     // m/s -- a chasing pair at play, at most
inline constexpr float kMarchArriveRad = 0.25f;   // a turn this close to its want has landed
inline constexpr float kMarchFleeYawMul = 1.8f;   // a startled animal whips round
inline constexpr float kMarchClipHoldSec = 0.3f;  // walk/run/idle never swap faster than this
// ...AND IT KEEPS WALKING WHILE IT TURNS, as long as there is room for the
// step. Half a metre is its own body length ahead of it, which at 2.4 m/s is a
// frame and a half: short enough that it does not stop for nothing, long enough
// that it never arrives at a trunk.
inline constexpr float kMarchStepClearM = 0.5f;
// HOW FAR AHEAD A HEADING HAS TO BE CLEAR. v1 asks five voxels of its own
// navmesh; there is no navmesh here, so the whisker IS the sensor and it is
// given a length worth having -- at 2.4 m/s, 1.2 m is half a second of warning,
// which is what a 2.8 rad turn needs to be smooth rather than a swerve.
inline constexpr float kMarchLookM = 1.2f;
// ...AND IF IT CANNOT GO ANYWHERE AT ALL. v1 arms a relaxed-advance window and
// respawns after three failures; this engine's idiom for the same thing is to
// give the slot back and let fill() find ground that works -- see kLilyStuckSec
// in render/lake.h, which is the same rule for a leaf in a puddle.
inline constexpr float kMarchStuckSec = 4.0f;
// A BODY LONGER THAN THIS is asked at its chest -- see Bunnies::clearNose.
inline constexpr float kMarchBigHZ = 0.7f;
// HOW LONG A HIT DEER RUNS FOR, from wherever the shot came -- see provoke().
inline constexpr float kDeerWoundSec = 12.0f;
// ...and when it has been boxed this long it wades out for this long -- see
// the note over `open` in stepSkunk. Under kMarchStuckSec, so it never loses
// its slot for a thicket.
inline constexpr float kMarchGhostAfter = 1.5f, kMarchGhostSec = 2.0f;
// THE CHASE (see the pursuit in stepSkunk): how long a chosen side round an
// obstacle is kept, how long without gaining a metre is stuck, and how soon a
// stuck pursuer wades on through
inline constexpr float kDetourHoldSec = 1.2f, kChaseStallSec = 1.2f, kChaseWadeAfter = 0.6f;
// A deer that bolts takes every deer this close with it.
inline constexpr float kHerdAlarmM = 25.0f;
// How long, give or take 30%, the deer and the bear go between drinks.
// 45, not 90 (user 2026-09-30, point 2: "animals coming to drink at the water")
inline constexpr float kThirstSec = 45.0f;
// THE BEAR, PROVOKED: how long it stays after you, how far it will chase, and
// how long it spends up on its hind legs (the rise and the drop, each 7 frames
// at 8/sqrt(2) fps, with a moment held between).
inline constexpr float kBearAngerSec = 30.0f, kBearChaseM = 45.0f, kBearRearSec = 3.0f;
// ...and since 2026-09-30 provoked is provoked until you escape or die, not for
// kBearAngerSec -- see provoke. A clock no game can reach.
inline constexpr float kAngerUntilCaught = 1.0e30f;
inline constexpr float kBearSeeM = 20.0f;   // how far a bear sees you -- it stands up (user 2026-09-29)

// -- WHICH STRIP ------------------------------------------------------------
// An index rather than four names, because the asset editor cycles through
// them and the bake tables are looked up by it.
//
// THE FOURTH IS THE PORCUPINE'S WALK, and it is here rather than in a table of
// its own because the editor asks exactly two questions of this class --
// frames(si) and pose(si, ...) -- and answering them for a marcher's strip is
// the whole of putting a marcher on the deck. The rabbit's three are still
// listed: the WILD RABBITS are drawn from them, and taking them out of this
// enum would take the animation out of the wood. What changed is which of them
// the deck offers, which is assetedit.h's kEditSubjects and not this.
// ...AND THE FIFTH IS THE FROG'S HOP (user 2026-09-28: "remove the current
// asset thats current in the editor and place the frog there"). The frog is a
// critter, not a marcher -- ai/critters.h loads it -- so its hop frames are
// HANDED to this class after both have loaded (setFrogStrip) rather than
// loaded twice: the same eleven-BLAS rule as the porcupine, the deck and the
// bank drawing one animation.
// ...AND THE SIXTH IS NOT AN ANIMAL: THE BONSAI (user 2026-09-29: "put the
// bonsai tree in the asset editor"). Chiyo-no-matsu, the Omiya Bonsai Art
// Museum's 500-year Japanese white pine, voxelized at 10 cm out of BONSAIENCE's
// Gaussian splat -- one frame, so a strip of one. The scan carries NO licence,
// so it lives in source/bonsai/ (gitignored, never packaged) and a build
// without it simply has no bonsai on the deck -- loadBonsai's missing-strip
// contract, the same as every other strip here.
// ...AND THE SEVENTH IS THE USER'S TOUCAN PERCHED (user 2026-10-04: "put the
// jumping toucan in the voxel editor, Ill edit it from there, make sure to
// remove everything else from the editor"): its eleven perched frames, handed
// over from Birds after load (setToucanStrip) -- the frames every wild toucan
// plays -- and kToucanPerchBake, which Birds reads back (setToucanBake).
inline constexpr int kBunnyStrips = 7;
enum BunnyStrip {
    kStripHop = 0,
    kStripTurnL = 1,
    kStripTurnR = 2,
    kStripPorcupine = 3,
    kStripFrog = 4,
    kStripBonsai = 5,
    kStripToucan = 6,
};
inline const char *bunnyStripName(int s) {
    static const char *kN[kBunnyStrips] = {"jump", "rotate/left", "rotate/right", "porcupine", "frog", "bonsai", "toucan"};
    return kN[(s < 0 || s >= kBunnyStrips) ? 0 : s];
}

// ---------------------------------------------------------------------------
// THE BAKE -- WHAT THE ASSET EDITOR EXPORTS AND THIS FILE CONSUMES.
//
// v1 has exactly this and calls it BUNNY_JUMP_BAKE. Its whole reason for
// existing is that ALIGNING A STRIP IS AUTHORING, and the .vox files are not
// where that authoring can live: the frames come out of MagicaVoxel one file at
// a time, each with its own origin, and nothing in the art says that frame 4 of
// a bound should sit two voxels higher and one further forward than frame 3.
// Somebody has to look at it and say so. The editor is where you say it and
// this table is where the answer is kept, which is why the tool's one export is
// a block of C++ you paste over the rows below rather than a file it writes.
//
// ONE ROW PER SLOT OF THE PLAYED STRIP, and `src` is what makes reordering
// expressible: the slot is WHEN, `src` is WHICH FRAME PLAYS THEN. Swapping two
// rows' `src` reorders the animation without touching a single .vox.
//
// ox / oy / oz ARE VOXELS IN THE ANIMAL'S OWN FRAME -- right, up, and BACK,
// since the nose is at local -z everywhere in this engine. They are v1's
// [ox, oy, oz] unchanged, including the sign: its jump bake travels to -6 over
// the cycle because -z is forward there too.
//
// yaw / pitch ARE QUARTER TURNS OF THE POSE, applied pitch first and then yaw
// -- tilt it, then spin it. v1 records an ordered list of 90 degree steps
// ('y+', 'p-') instead, which can express orders these two counts cannot; two
// integers are kept here because the table is meant to be READ in a diff, and
// no pose any of these strips needs has wanted the order that is lost.
// ---------------------------------------------------------------------------
struct BunnyBake {
    int src;               // which frame of the strip plays in this slot
    int ox, oy, oz;        // voxels: right, up, back
    int yaw, pitch;        // quarter turns of the pose
};

// -- PASTE FROM THE ASSET EDITOR BETWEEN HERE ------------------------------
// [I] on the deck, then [C]. ALL THREE STRIPS CARRY THE SAME LIFT: slots 3..7
// at oy 1,2,2,2,1, so the middle of the cycle is 0.2 m up and both ends are
// planted.
//
// THE TURNS MATCH THE HOP BECAUSE THEY ARE THE SAME ELEVEN FRAMES. Measured
// off the .vox files: jump, rotate/left and rotate/right have identical
// bounding boxes, identical centroids and 54 voxels on every frame. A turn is
// a bound that goes nowhere, so a lift baked into one and not the others is
// the same animal jumping two different ways -- which is what the user saw.
//
// So RE-BAKE ALL THREE when the hop changes. [C] already exports all three
// together for this reason; the trap is pasting only the block you edited.
inline constexpr BunnyBake kBunnyHopBake[kBunnyJumpFrames] = {
    {0, 0, 0, 0, 0, 0},  {1, 0, 0, 0, 0, 0},  {2, 0, 0, 0, 0, 0},  {3, 0, 1, 0, 0, 0},
    {4, 0, 2, 0, 0, 0},  {5, 0, 2, 0, 0, 0},  {6, 0, 2, 0, 0, 0},  {7, 0, 1, 0, 0, 0},
    {8, 0, 0, 0, 0, 0},  {9, 0, 0, 0, 0, 0},  {10, 0, 0, 0, 0, 0},
};
inline constexpr BunnyBake kBunnyTurnLBake[kBunnyTurnFrames] = {
    {0, 0, 0, 0, 0, 0},  {1, 0, 0, 0, 0, 0},  {2, 0, 0, 0, 0, 0},  {3, 0, 1, 0, 0, 0},
    {4, 0, 2, 0, 0, 0},  {5, 0, 2, 0, 0, 0},  {6, 0, 2, 0, 0, 0},  {7, 0, 1, 0, 0, 0},
    {8, 0, 0, 0, 0, 0},  {9, 0, 0, 0, 0, 0},  {10, 0, 0, 0, 0, 0},
};
inline constexpr BunnyBake kBunnyTurnRBake[kBunnyTurnFrames] = {
    {0, 0, 0, 0, 0, 0},  {1, 0, 0, 0, 0, 0},  {2, 0, 0, 0, 0, 0},  {3, 0, 1, 0, 0, 0},
    {4, 0, 2, 0, 0, 0},  {5, 0, 2, 0, 0, 0},  {6, 0, 2, 0, 0, 0},  {7, 0, 1, 0, 0, 0},
    {8, 0, 0, 0, 0, 0},  {9, 0, 0, 0, 0, 0},  {10, 0, 0, 0, 0, 0},
};
// -- THE PORCUPINE'S WALK, which is what the deck edits now ----------------
//
// SIX FRAMES OF LEGS, and it starts at identity because nobody has aligned it
// yet -- that is the job the deck is for. It is the FIRST marcher strip to
// have a bake at all: putSkunk used to hand poseOf a `BunnyBake{}` with the
// note "no bake table, because a march has nothing baked into it". That was
// true of a strip nobody could edit and is exactly what stopped being true.
inline constexpr BunnyBake kPorcupineWalkBake[kPorcupineFrames] = {
    {0, 0, 0, 0, 0, 0},  {1, 0, 0, 0, 0, 0},  {2, 0, 0, 0, 0, 0},  {3, 0, 0, 0, 0, 0},
    {4, 0, 0, 0, 0, 0},  {5, 0, 0, 0, 0, 0},
};
// -- THE FROG'S HOP, which is what the deck edits now (2026-09-28) ----------
//
// THIS IS v1'S FROG_OFF.hop, the table ai/critters.h called kFrogHop, moved
// here and written as a bake: oy is the rise and oz the leap (back is +, so
// the metre forward is -10), exactly the [up, forward] pairs it was. The WILD
// FROGS READ IT -- Critters::stepFrogs takes the rise and the travel from
// these rows and putFrog plays `src` -- so an edit on the deck, pasted back
// here, moves every frog on every bank. That is the rule the deck exists for.
inline constexpr int kFrogHopFrames = 17;
inline constexpr BunnyBake kFrogHopBake[kFrogHopFrames] = {
    {0, 0, 0, 0, 0, 0},    {1, 0, 0, 0, 0, 0},    {2, 0, 0, 0, 0, 0},    {3, 0, 0, -1, 0, 0},
    {4, 0, 2, -3, 0, 0},   {5, 0, 3, -4, 0, 0},   {6, 0, 4, -5, 0, 0},   {7, 0, 5, -6, 0, 0},
    {8, 0, 5, -7, 0, 0},   {9, 0, 3, -8, 0, 0},   {10, 0, 1, -8, 0, 0},  {11, 0, 0, -8, 0, 0},
    {12, 0, 0, -8, 0, 0},  {13, 0, 0, -9, 0, 0},  {14, 0, 0, -10, 0, 0}, {15, 0, 0, -10, 0, 0},
    {16, 0, 0, -10, 0, 0},
};
// -- THE BONSAI (2026-09-29) -- one frame, at identity. Nothing in the wood
// reads it; it is a deck exhibit, and the row is here so [C] has something to
// say about where it stands.
inline constexpr int kBonsaiFrames = 1;
inline constexpr BunnyBake kBonsaiBake[kBonsaiFrames] = {
    {0, 0, 0, 0, 0, 0},
};
// -- THE TOUCAN PERCHED (2026-10-04) -- the user's toucan.vox "jump", all
// fifteen frames 0..14 (ai/birds.h kBirdMaxFrames), the quarter turn in the art
// from frame 6.
// Identity until edited on the deck; EVERY WILD TOUCAN READS IT (Birds::
// setToucanBake): src plays, ox/oy/oz move (right, up, back -- voxels, the
// bird's own frame) and yaw/pitch turn it, as the deck draws it.
inline constexpr int kToucanPerchFrames = 15;
inline constexpr BunnyBake kToucanPerchBake[kToucanPerchFrames] = {
    {0, 0, 0, 0, 0, 0},  {1, 0, 0, 0, 0, 0},  {2, 0, 0, 0, 0, 0},  {3, 0, 0, 0, 0, 0},
    {4, 0, 0, 0, 0, 0},  {5, 0, 0, 0, 0, 0},  {6, 0, 0, 0, 0, 0},  {7, 0, 0, 0, 0, 0},
    {8, 0, 0, 0, 0, 0},  {9, 0, 0, 0, 0, 0},  {10, 0, 0, 0, 0, 0},  {11, 0, 0, 0, 0, 0},
    {12, 0, 0, 0, 0, 0},  {13, 0, 0, 0, 0, 0},  {14, 0, 0, 0, 0, 0},
};
// -- ...AND HERE -----------------------------------------------------------

inline const BunnyBake *bunnyBake(int strip) {
    return strip == kStripTurnL ? kBunnyTurnLBake
         : strip == kStripTurnR ? kBunnyTurnRBake
         : strip == kStripPorcupine ? kPorcupineWalkBake
         : strip == kStripFrog ? kFrogHopBake
         : strip == kStripBonsai ? kBonsaiBake
         : strip == kStripToucan ? kToucanPerchBake
                                : kBunnyHopBake;
}
// How many rows that table actually has. The strips and the tables agree
// today; this is what keeps a folder that grows a twelfth frame from reading
// off the end of one of them.
inline constexpr int bunnyBakeCount(int strip) {
    return strip == kStripHop        ? kBunnyJumpFrames
         : strip == kStripPorcupine  ? kPorcupineFrames
         : strip == kStripFrog       ? kFrogHopFrames
         : strip == kStripBonsai     ? kBonsaiFrames
         : strip == kStripToucan     ? kToucanPerchFrames
                                     : kBunnyTurnFrames;
}

// -----------------------------------------------------------------------
// WHERE ONE BAKED FRAME STANDS -- the model, its 3x3 and its translation.
//
// This is the ONE piece of arithmetic that turns a bake row into an instance,
// and it is a type rather than four out-parameters because the editor draws
// through it too. A tool that previews a bake with its own copy of this sum
// can agree with the render on the deck and still be wrong about the wood,
// which is the one failure a bake table exists to make impossible.
// -----------------------------------------------------------------------
struct BunnyPose {
    int model = -1;
    float m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    // THE WORLD BOX THE POSE ACTUALLY OCCUPIES, which pose() has to work out
    // anyway in order to place the body. Handed back rather than thrown away
    // because the editor hangs its gizmos off the model's faces, and a second
    // derivation of where those faces are is a second answer that can disagree
    // -- v1 hit exactly that ("clicking the frog stopped selecting it") when
    // its pick box was rebuilt from the frame's dims instead of from the
    // extent the stamp had measured.
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
    // WHERE THE ANIMAL IS, as opposed to where its box is. The motion vector is
    // measured here -- see World::place and the note at the bottom of pose().
    float ax = 0.0f, ay = 0.0f, az = 0.0f;
};

// Exact, not trigonometric: a quarter turn's entries are 0 and +-1, and a
// cosf(1.5707964f) that comes back at -4.4e-8 puts that number in an
// "orthonormal" 3x3 the tracer's normal transform trusts.
inline void bunnyQuarter(int q, int axis, float *m) {
    const int k = ((q % 4) + 4) % 4;
    const float c = (k == 0) ? 1.0f : (k == 2) ? -1.0f : 0.0f;
    const float s = (k == 1) ? 1.0f : (k == 3) ? -1.0f : 0.0f;
    if (axis == 1) {  // yaw, about +Y
        const float r[9] = {c, 0, s, 0, 1, 0, -s, 0, c};
        for (int i = 0; i < 9; ++i) m[i] = r[i];
    } else {          // pitch, about +X
        const float r[9] = {1, 0, 0, 0, c, -s, 0, s, c};
        for (int i = 0; i < 9; ++i) m[i] = r[i];
    }
}

inline void bunnyMul3(const float *a, const float *b, float *out) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            out[r * 3 + c] = a[r * 3 + 0] * b[0 * 3 + c] + a[r * 3 + 1] * b[1 * 3 + c] +
                             a[r * 3 + 2] * b[2 * 3 + c];
}

// HOW MANY, AND OVER WHAT. One candidate per cell, so density is a property of
// the grid -- 11 m is v1's MAM_APART (110 voxels) read as a spacing.
//
// -- HALVED (user 2026-09-13: "reduce the frequency of bunnies in half") ----
//
// THE COUNT IS THE LEVER AND THE CELL IS NOT, which is worth writing down
// because the cell is the one that looks like a density. The spawn disc is 96 m
// and the lattice is 11 m, so there are about 240 candidate sites inside it and
// only ever ten slots to put a rabbit in -- the population is capped by the
// SLOTS every time, and widening the lattice would move the rabbits around
// without removing any of them. Ten to five is what halves what you see.
//
// -- AND HALVED AGAIN (user 2026-09-14: "reduce the land mammals in half
//    (skunk and bunnies)") -----------------------------------------------
//
// FIVE DOES NOT HALVE, so this is a judgement: TWO, which is the reduction
// asked for rather than a rounding away from it. Three is the other reading
// and it is one character away if this is now too sparse.
//
// The BAND is untouched at ten. A reservation is not a population -- see
// kBunnySlots, which is ten because the asset editor addresses its three gizmo
// arrows through kBunnySlot0 + 1..3, and because shrinking a band costs a
// structure rebuild to change your mind.
// ---------------------------------------------------------------------------
// SIX, UP FROM TWO -- AND THE HALVING WAS NOT THE MISTAKE, THE ARITHMETIC WAS.
//
// "The forest seems very sparse ... in terms of life" (user 2026-09-14), a few
// hours after "reduce the land mammals in half" took these from four to two.
// Both readings are correct and they are about different things, which is worth
// writing down because the next person to touch this number will otherwise undo
// one of them.
//
// WHAT MAKES AN ANIMAL VISIBLE IS NOT ITS COUNT, IT IS ITS NEAREST DISTANCE,
// and the two are not proportional. Nothing is born inside kBirthMinM (30 m) and
// between there and kBirthFarM only behind you, so each species lives on an
// ANNULUS from 30 m out to kBunnySpawnM. For n of them scattered over it, the
// median distance to the closest is
//
//     ((R^2 - r^2) / (R^2 - 30^2))^n = 0.5
//
// which at n=2, R=96 is 57.8 m. MEASURED at exactly that: armadillo 36 m,
// mouse 46, porcupine 57, bunny 62, skunk 74 -- median 57. You can see perhaps
// thirty metres through a wood, so at two apiece they were never once on
// screen, and "there are no animals" is the correct report of that.
//
// SIX PUTS THE MEDIAN AT 43 m and twelve of them inside the disc rather than
// four. It is still well under the JS engine, which runs FOURTEEN of each over
// a disc of the same size -- nActD 16 * 0.405 * LIFE_DENS_K 2.3391 = 15, forced
// even -- so this is not a reversal of the halving so much as the halving
// applied to a number that was too small to halve.
//
// AND IT IS NOT FREE, WHICH IS WORTH RECORDING BECAUSE IT WAS ASSUMED TO BE.
// A/B at one pinned spawn, three profiled runs of four hundred frames each:
//
//     two of each    5.14 / 4.98 / 5.14 ms mean    ~197 fps
//     six of each    7.22 / 7.34 / 7.01 ms mean    ~139 fps
//
// +2.1 ms for twenty more animals, which is ABOUT A TENTH OF A MILLISECOND
// EACH and far more than a handful of small models should cost to draw. The
// first single-sample comparison looked worse still (4.54 -> 7.2) and was
// partly noise: chunk meshing and BLAS builds moved with it, and neither can
// be touched by adding an animal. BLAS alone measured 1.65, 2.09 and 2.94
// ms/batch across three runs of the SAME binary -- so take three samples here
// or measure nothing.
//
// WHERE IT GOES IS ALMOST CERTAINLY THE SENSING, not the drawing. Every marcher
// runs a seven-whisker fan (see stepSkunk) and every whisker walks the solids
// list, which is hundreds of trunks in a closed wood -- so this is
// O(marchers x whiskers x trunks) on the frame thread, and tripling the first
// term triples it. If v1's own fourteen-per-species is ever wanted, THAT is
// what has to be paid down first; the band, the palette and the traversal all
// have room for it now.
//
// -- FIVE (user 2026-09-18: "cut the land mammals across biomes by 25%") -----
//
// THE RABBIT IS A LAND MAMMAL AND IT IS NOT IN kMarchSpec, which is the only
// hard part of that ask: the table takes four species and this constant is the
// fifth, and a cut applied to the table alone leaves the commonest animal in
// the wood at its old density. The rounding argument is written once, over the
// table -- 6 * 0.75 = 4.5, five is the round-half-up and four is the other
// reading -- and both halves must be moved TOGETHER or they stop agreeing.
//
// The lattice does NOT move with it. kBunnyCellM is the spacing between the
// sites a rabbit may stand on; the count is how many of them are alive inside
// the disc, and it is the count that is the population.
// ---------------------------------------------------------------------------
inline constexpr int kBunnyCount = 8;   // was 5 -- more life at eye level (user 2026-09-30)
inline constexpr float kBunnyCellM = 11.0f;
inline constexpr uint32_t kBunnySalt = 0xB0DDu;

// The songbirds' reach, for the reason v1 gives: the land mammals and the
// perched birds are the same tier and a mismatch dilutes one of them over a
// disc it was not sized for.
inline constexpr float kBunnyKeepM = 105.0f;
inline constexpr float kBunnySpawnM = 96.0f;   // ...with the usual hysteresis under it
// -- THE BIG ANIMALS' OWN REACH (user 2026-09-29: "how rare are the bears? they
//    seem rare") -----------------------------------------------------------
//
// A big animal may only be born 60 m out and unseen (see bigUnseen), and the
// cone left that ANNULUS almost entirely BEHIND you: 60-90 m only outside the
// 140 degrees you face, 90-96 m anywhere. So every bear started behind a walker
// and was culled at 105 m within the next 10-45 m of walking -- the count (2 ->
// 3 that morning) was never the lever. These three together are:
//   * a wider disc, so the 90 m+ ring ahead -- where the cone lets anything be
//     born -- is 18 m deep instead of 6;
//   * births AHEAD first (bigOrder), so you walk into them rather than away;
//   * in the cone inside 90 m, a birth the TERRAIN hides (terrainHides).
// CAPPED BY THE SOLIDS GATHER, kBirdKeepM (115 m, birds.h): blocked() only
// knows the trunks in that list, so a bear kept past it walks through them and
// one born past it can be born inside one. 112 + a 1.7 m half-body stays in.
// ...AND TWICE AS FAR (user 2026-09-29: "the procedurally generated life seems
// to still pop in too close ... make it double the current distance"): born
// 120-216 m out, kept to 224 m -- and every generated animal rides this ring
// now, not only the ones over kMarchBigHZ (see farRing). The solids gather went
// with it (kLifeGatherM), and Bunnies indexes that list on a grid so four times
// the area is not four times the cost of every blocked() probe.
inline constexpr float kBigSpawnM = 216.0f;
inline constexpr float kBigKeepM = 224.0f;
inline constexpr float kBigBirthMinM = 120.0f;   // never nearer, seen or not
inline constexpr float kLifeGatherM = kBigKeepM + 6.0f;   // the solids list the animals sense
// V2_BIG_SPAWN_OLD=1: a TEST knob -- the rule before this one (96 m disc, 105 m
// keep, hash order, behind-you-only inside 90 m), for the A/B under
// V2_MARCH_STATS on one build.
inline bool bigSpawnOld() {
    static const bool kOld = std::getenv("V2_BIG_SPAWN_OLD") != nullptr;
    return kOld;
}
inline constexpr float kBunnyFadeSec = 0.8f, kBunnyFadeMin = 0.08f;

// -- THE GAIT ---------------------------------------------------------------
//
// A HOP IS A FIXED DISTANCE IN A FIXED TIME, not a speed. That is the whole
// difference between a bound and a walk, and it is why the position is driven
// from the strip's own progress rather than from a velocity that happens to be
// paused sometimes.
inline constexpr float kBunnyHopM = 0.85f;     // how far one bound covers
inline constexpr float kBunnyHopSec = 0.46f;   // ...and how long it takes
inline constexpr float kBunnyHopRiseM = 0.20f; // how far off the ground it gets
inline constexpr float kBunnyTurnSec = 0.46f;  // one turn, one rotate cycle
inline constexpr float kBunnyTurnRad = 0.9f;   // ...and how far it gets through
inline constexpr float kBunnySitMin = 0.7f, kBunnySitMax = 3.4f;
// How likely a sit ends in a hop rather than a turn. Rabbits mostly travel;
// turning is what they do when something needs looking at.
inline constexpr float kBunnyHopChance = 0.68f;

// -- AND WHAT MAKES IT RUN --------------------------------------------------
//
// The engine's standing rule for every animal in it: a person this close means
// double speed for this long. See kFlyThreatM, kFishThreatM, kDflyThreatM --
// all of them are the same idea and this is the ground-dwelling version.
inline constexpr float kBunnyThreatM = 6.5f;
// -- WHAT A HUNTER'S CONTACT IS -- see MarchSpec::hunts ---------------------
//
// The BASE of the reach: the player's own half-width plus a little, to which
// the animal's larger half-extent is added at the test. v1's equivalent is
// `5.0 + fit.hd` voxels, and its whole note is that the animal's own size has
// to be in there or the reach fits one species and excludes the other.
inline constexpr float kMarchBiteM = 1.0f;
// HOW FAR ABOVE OR BELOW IT MAY BE AND STILL REACH YOU. A scorpion on the sand
// biting a player on a ledge is the thing this refuses.
//
// -- 2.2, AND 1.5 WAS UNREACHABLE ------------------------------------------
//
// Measured by --bite-test: the player walked to 0.35 m of a cobra and stood
// there for 1152 frames without being bitten once. The horizontal test passed
// every one of those frames; this one failed all of them.
//
// THE `player` THIS FUNCTION IS HANDED IS NOT ALWAYS THE SAME POINT. The game
// passes the player's FEET (app_frame.inl hands over player_.pos) and both
// harnesses pass the EYE (pos_), and those are 1.7 m apart -- so a gate at 1.5
// is true of a standing player in one caller and false in the other, on the
// same animal at the same distance. That inconsistency is older than this
// constant and it silently shifts the flee sphere too, since `d2` includes the
// vertical term; it is worth fixing at the call sites, but not by a number
// here pretending it is not there.
//
// 2.2 covers the eye reading (1.7) and the feet reading (0.0) and still
// refuses a player standing on anything more than waist-high above the sand,
// which is the case the test exists for.
inline constexpr float kMarchBiteRiseM = 2.2f;
// ...AND HOW OFTEN. v1's one second, and its reason: standing in one must not
// drain the whole bar in a single second.
inline constexpr float kMarchBiteCool = 1.0f;

inline constexpr float kBunnyFleeHold = 2.6f;
inline constexpr float kBunnyFleeMul = 2.0f;
// It does not run for ever in one direction: a leash on its own birth site, so
// a startled rabbit describes a wide arc and ends up back near its patch. The
// slot is recycled on that site, exactly as a lily pad's and a butterfly's are.
inline constexpr float kBunnyLeashM = 16.0f;

// A hop that would land more than this far above or below is refused and the
// bunny turns instead. A rabbit does not bound off a cliff or into a wall.
inline constexpr float kBunnyStepM = 0.55f;

// -- ...AND IT CAN SEE THINGS, WHICH IT COULD NOT BEFORE --------------------
//
// Reported as "the bunny seems to go inside of rocks", and the cause was blunt:
// this animal had NO sensor for objects at all. It probed the terrain height
// under itself and nothing else, so a boulder was not something it could bump
// into -- a boulder was not something it could perceive.
//
// THE FAN IS THE FISH'S. That is the most developed sensor in this engine (see
// WaterField::reach and the seven whiskers in stepFish) and it is the right
// shape here too: sweep a few headings, measure how far the body could travel
// down each, and take the freest with a small bias toward carrying straight on
// so a hopping animal does not weave. The butterflies' obstacle probes are the
// same idea at three headings.
//
// WHAT COUNTS AS AN OBSTACLE IS A STEP IT CANNOT TAKE. A Solid carries its own
// top (see scene/collide.h), so a flat stone a rabbit could hop onto is not an
// obstacle and a trunk or a boulder is -- one test, and it is the same
// kBunnyStepM the terrain already used. Nothing here is a special case for
// rocks; it is the general rule applied to whatever the chunk placed.
inline constexpr float kBunnySenseM = 2.2f;    // how far ahead a whisker reaches
inline constexpr float kBunnySenseStep = 0.28f; // ...and how finely it is walked
// -- HOW CLOSE THE SECOND FLAMINGO STANDS TO THE FIRST ----------------------
//
// v1's FLAM_MATE_LO/HI are 5..9 of ITS voxels, a little under one body length
// for that bird. v2's flamingo is 1.50 m long (see its kMarchSpec row and the
// start-up line), so the same fraction in metres is this pair. Under a body
// length is what makes them read as a couple rather than as two birds that
// happen to be near each other.
inline constexpr float kFlamMateLo = 0.80f;
inline constexpr float kFlamMateHi = 1.40f;
inline constexpr int kBunnyWhiskers = 3;       // either side of the intended heading
inline constexpr float kBunnyWhiskerRad = 0.5f; // the spread between them

// ---------------------------------------------------------------------------
// THE POPULATION.
// ---------------------------------------------------------------------------
class Bunnies {
  public:
    // ONE REGISTERED FRAME OF A STRIP. Up here rather than beside the strips
    // themselves because poseOf() takes one by reference, and a member type has
    // to be declared before a signature can name it -- v2::Frame is also the
    // BSDF shading frame in vecmath, so getting this wrong does not fail to
    // compile, it silently binds the wrong type.
    struct Frame {
        int model = -1;
        int sx = 0, sy = 0, sz = 0;
    };

    // -----------------------------------------------------------------------
    // Three strips out of one folder. A missing one is a warning and an empty
    // population, never a crash -- the same contract every other strip loader
    // in this engine keeps.
    // -----------------------------------------------------------------------
    bool load(World &world, const std::string &dir) {
        // -- THE RABBIT IS GROWN NOW (user 2026-09-29: "procedurally generate
        //    ... the bunny. keep all of the current assets in code though") ---
        // mammalgen's kRabbit, an eleven-frame hop. The hand-made strips were
        // the same eleven frames three times over (see kBunnyHopBake), so the
        // grown hop is all three; the bake tables still lift slots 3..7. The
        // hand-made ones are the default again; V2_BUNNY_GEN=1 grows it.
        if (oldBunny()) {
            loadStrip(world, dir + "/jump", kBunnyJumpFrames, &hop_, "bunny jump", &hx_, &hz_);
            loadStrip(world, dir + "/rotate/left", kBunnyTurnFrames, &left_, "bunny turn left", &hx_,
                      &hz_);
            loadStrip(world, dir + "/rotate/right", kBunnyTurnFrames, &right_, "bunny turn right",
                      &hx_, &hz_);
        } else {
            const size_t cut0 = dir.find_last_of("/\\");
            const std::string life0 = (cut0 == std::string::npos) ? dir : dir.substr(0, cut0);
            if (bunny1cm()) {
                // -- THE 1 cm RABBIT TEST (user 2026-09-29: "do a test and make
                //    the bunny made of 1cm voxels. the key rule is that the voxels
                //    can not rotate now. they must stay on the grid when animating
                //    the bunny and rotation. keep the 10cm in code still") ------
                // The hop grown at 1 cm FOUR times: turned 0, 22.5, 45 and 67.5
                // degrees in its voxels, on a square plan. put() only ever turns
                // the instance by EXACT quarters, snaps it to the 1 cm lattice
                // and never scales it -- so every voxel of it is on the grid in
                // every frame. See songgen::gridLock, the songbirds' same rule.
                // Off by default since the test (V2_BUNNY_1CM=1 turns it on).
                for (int q = 0; q < 4; ++q)
                    loadStrip(world, life0 + "/gen_rabbit1cm_y" + char('0' + q), kBunnyJumpFrames, &hopYaw_[q],
                              "bunny (1 cm)", &hx_, &hz_, 1);
                hop_ = hopYaw_[0];
                // measured off a grid of 1 cm cells as if they were 10 cm -- see loadStrip
                hx_ *= 0.1f, hz_ *= 0.1f;
            } else {
                loadStrip(world, life0 + "/gen_rabbit", kBunnyJumpFrames, &hop_, "bunny (grown)", &hx_, &hz_, 1);
                // ...AND WHAT IT DOES SITTING (user 2026-09-29: "give all the
                // life in the list dynamic animations"): looks about, nibbles,
                // grooms -- see put(). Measured into throwaways: the hop owns hx_.
                float ix = 0.0f, iz = 0.0f;
                loadStrip(world, life0 + "/gen_rabbit_idle", 12, &sitIdle_, "bunny (sat up)", &ix, &iz, 1);
                loadStrip(world, life0 + "/gen_rabbit_graze", 12, &sitGraze_, "bunny (nibbling)", &ix, &iz, 1);
                loadStrip(world, life0 + "/gen_rabbit_groom", 12, &sitGroom_, "bunny (grooming)", &ix, &iz, 1);
            }
            left_ = hop_;
            right_ = hop_;
        }
        // ...AND THE SECOND LAND MAMMAL. Its art is a sibling of the rabbit's
        // -- assets/life/skunk/00..09 beside assets/life/bunny -- so it is
        // loaded from the same directory the caller already hands in, one level
        // up. A missing strip disables the skunk and nothing else, exactly as a
        // missing songbird species does.
        {
            const size_t cut = dir.find_last_of("/\\");
            const std::string life = (cut == std::string::npos) ? dir : dir.substr(0, cut);
            for (int k = 0; k < kMarchKinds; ++k) {
                const MarchSpec &sp = kMarchSpec[k];
                if (sp.count == 0) continue;   // not in the field -- see the swamp's reptiles
                // THE HAND-MADE SKUNK, kept (see its row): V2_SKUNK_VOX=1
                if (k == kMarchSkunk && oldSkunk()) {
                    loadStrip(world, life + "/skunk", 10, &march_[k], sp.name, &marchHX_[k], &marchHZ_[k], 0);
                    continue;
                }
                // ...AND THE HAND-MADE PORCUPINE AND ARMADILLO (see their rows)
                if (k == kMarchPorcupine && oldPorcupine()) {
                    loadStrip(world, life + "/porcupine", 6, &march_[k], sp.name, &marchHX_[k], &marchHZ_[k], 0);
                    continue;
                }
                if (k == kMarchArmadillo && oldArmadillo()) {
                    loadStrip(world, life + "/armadillo/walk", 8, &march_[k], sp.name, &marchHX_[k], &marchHZ_[k], 0);
                    continue;
                }
                if (k == kMarchMouse && oldMouse()) {
                    loadStrip(world, life + "/desert_mouse", 9, &march_[k], sp.name, &marchHX_[k], &marchHZ_[k], 0);
                    continue;
                }
                // ...AND THE GROWN RED FOX (see its row): no baked strip, so the
                // fallback below grows gen_redfox
                if (k == kMarchRedFox && grownRedFox()) continue;
                if ((k == kMarchJaguar || k == kMarchPanther) && grownCats()) continue;   // ...and the grown cats
                loadStrip(world, life + "/" + sp.dir, sp.frames, &march_[k], sp.name,
                          &marchHX_[k], &marchHZ_[k], sp.matchTol);
            }
            // -- THE SCANNED ANIMALS, OR THE GENERATED ONES --------------------
            //
            // (user 2026-09-28: "do the recommended pipeline" -- rigged,
            // animated models from Sketchfab, voxelised at 10 cm by
            // tools/bake_animals.py.) Each one's walk strip is its row's dir;
            // its other clips sit beside it, <name>/<clip>/NN.vox, with a
            // clips.json of the timing, the measured ground speed and the body.
            // A missing strip falls back to the generator it replaced -- the
            // game never loses an animal to a missing folder.
            for (int k = 0; k < kMarchKinds; ++k) {
                speed_[k] = kMarchSpec[k].speed, fleeSpeed_[k] = kMarchSpec[k].fleeSpeed;
                fps_[k] = kMarchSpec[k].fps, fleeFps_[k] = kMarchSpec[k].fleeFps;
            }
            for (int k = 0; k < kMarchKinds; ++k) {
                const char *gen = genDirOf(k);
                if (!gen) continue;
                if (k == kMarchSkunk && oldSkunk()) continue;   // the hand-made one walks its strip
                if (k == kMarchPorcupine && oldPorcupine()) continue;
                if (k == kMarchArmadillo && oldArmadillo()) continue;
                if (k == kMarchMouse && oldMouse()) continue;
                const std::string base = life + "/" + baseOf(kMarchSpec[k].dir);
                if (march_[k].empty()) {
                    std::printf("  %-8s no baked strip -- the generated one\n", kMarchSpec[k].name);
                    loadStrip(world, life + "/" + gen, k == kMarchAlligator ? 10 : k == kMarchHare ? 11 : 16,   // the generators' walks are 16 (the hare hops 11)
                              &march_[k], kMarchSpec[k].name,
                              &marchHX_[k], &marchHZ_[k], kMarchSpec[k].matchTol);
                    baked_[k] = false;
                } else {
                    baked_[k] = true;
                }
                if (march_[k].empty()) continue;
                const bool mammal = mammalMarcher(k);
                for (int c = 0; c < kClipCount; ++c)
                    clipSpec_[k][c] = mammal ? mammalgen::clipSpec(speciesOf(k), c) : mammalgen::ClipSpec{};
                if (baked_[k]) readManifest(k, base + "/clips.json");
                for (int c = kClipRun; c < kClipCount; ++c) {
                    if (baked_[k]) loadBakedClip(world, base, c, &clips_[k][c], kMarchSpec[k].name);
                    if (clips_[k][c].empty() && mammal)
                        loadGenClip(world, speciesOf(k), c, &clips_[k][c], kMarchSpec[k].name, kMarchSpec[k].matchTol);
                }
            }
            // -- THE BODY, NOT ITS GRID (user 2026-09-28: "the camel is getting
            //    stuck on foilage") -------------------------------------------
            // loadStrip measures the half-size off the model's box, and a
            // generated animal's box is its whole pose space: the camel's is
            // 1.3 m across for a 0.7 m barrel, the buck's is antler-wide. Every
            // sensor asked with that box found a cactus a metre off its flank
            // and called the way shut. These are the animals' own bodies.
            const auto body = [&](int k, float bx, float bz) {
                if (!march_[k].empty()) marchHX_[k] = bx, marchHZ_[k] = bz;
            };
            // (the camel, the deer and the adult bear at twice the size -- the
            // generated bodies; a baked one's manifest measured its own)
            if (!baked_[kMarchCamel]) body(kMarchCamel, 0.70f, 3.10f);
            if (!baked_[kMarchDeer]) body(kMarchDeer, 0.38f, 1.60f);
            if (!baked_[kMarchBuck]) body(kMarchBuck, 0.42f, 1.76f);
            if (!baked_[kMarchBear]) body(kMarchBear, 0.64f, 1.70f);
            if (!baked_[kMarchBearCub]) body(kMarchBearCub, 0.32f, 0.85f);
            if (!baked_[kMarchCaribou]) body(kMarchCaribou, 0.46f, 1.90f);
            if (!baked_[kMarchMuskOx]) body(kMarchMuskOx, 0.70f, 1.65f);
            if (!baked_[kMarchFox]) body(kMarchFox, 0.15f, 0.62f);
            if (!baked_[kMarchPolarBear]) body(kMarchPolarBear, 0.72f, 1.90f);
            if (!baked_[kMarchWalrus]) body(kMarchWalrus, 0.88f, 2.00f);
            if (!baked_[kMarchPenguin]) body(kMarchPenguin, 0.34f, 0.38f);
            if (!baked_[kMarchPenguinChick]) body(kMarchPenguinChick, 0.24f, 0.26f);
            if (!baked_[kMarchSkunk] && !oldSkunk()) body(kMarchSkunk, 0.19f, 0.47f);
            if (!baked_[kMarchSquirrel]) body(kMarchSquirrel, 0.11f, 0.44f);
            if (!baked_[kMarchRedFox]) body(kMarchRedFox, 0.15f, 0.62f);
            if (!baked_[kMarchMoose]) body(kMarchMoose, 0.57f, 1.85f);
            if (!baked_[kMarchPorcupine] && !oldPorcupine()) body(kMarchPorcupine, 0.22f, 0.47f);
            if (!baked_[kMarchArmadillo] && !oldArmadillo()) body(kMarchArmadillo, 0.19f, 0.47f);
            if (!baked_[kMarchMouse] && !oldMouse()) body(kMarchMouse, 0.16f, 0.45f);
            // the Boundary Waters' (2026-09-30), off their grown bodies
            if (!baked_[kMarchWhitetail]) body(kMarchWhitetail, 0.38f, 1.60f);
            if (!baked_[kMarchWhitetailBuck]) body(kMarchWhitetailBuck, 0.42f, 1.76f);
            if (!baked_[kMarchWolf]) body(kMarchWolf, 0.30f, 1.20f);
            if (!baked_[kMarchBeaver]) body(kMarchBeaver, 0.26f, 0.60f);
            if (!baked_[kMarchHare]) body(kMarchHare, 0.17f, 0.45f);
            if (!baked_[kMarchChipmunk]) body(kMarchChipmunk, 0.10f, 0.38f);
            if (!baked_[kMarchGrouse]) body(kMarchGrouse, 0.21f, 0.38f);
            if (!baked_[kMarchMonkey]) body(kMarchMonkey, 0.30f, 0.80f);
            // the tropics' apes and cats (2026-10-02)
            if (!baked_[kMarchSilverback]) body(kMarchSilverback, 0.48f, 1.05f);
            if (!baked_[kMarchGorilla]) body(kMarchGorilla, 0.40f, 0.90f);
            if (!baked_[kMarchOrangutan]) body(kMarchOrangutan, 0.38f, 0.80f);
            if (!baked_[kMarchJaguar]) body(kMarchJaguar, 0.30f, 1.30f);
            if (!baked_[kMarchPanther]) body(kMarchPanther, 0.30f, 1.30f);
            if (!baked_[kMarchGorillaBaby]) body(kMarchGorillaBaby, 0.22f, 0.48f);
            if (!baked_[kMarchChick]) body(kMarchChick, 0.15f, 0.27f);   // three voxels of down by six (see kChick)
            if (!baked_[kMarchCrab]) body(kMarchCrab, 0.25f, 0.30f);   // the user's crab's size (see crabFrame)
            if (!baked_[kMarchIguana]) body(kMarchIguana, 0.25f, 0.95f);
            if (!baked_[kMarchWildBoar]) body(kMarchWildBoar, 0.34f, 1.20f);
            if (!baked_[kMarchElk]) body(kMarchElk, 0.46f, 1.90f);   // (the caribou's, its fallback)
            for (int k = 0; k < kMarchKinds; ++k)
                if (baked_[k] && manBodyHX_[k] > 0.0f) marchHX_[k] = manBodyHX_[k], marchHZ_[k] = manBodyHZ_[k];
            // -- THE OTHER LOOK, LOADED ONLY WHEN ASKED FOR (see altLookDirOf) --
            // (user 2026-10-04: "Load a model 2 only when you press backslash" --
            // every model 2 was held in VRAM for the whole session.) Here it is
            // only looked for on disk; toggleLook loads it on the first press.
            lifeDir_ = life;
            for (int k = 0; k < kMarchKinds; ++k) {
                const char *alt = altLookDirOf(k);
                if (!alt || march_[k].empty()) continue;
                bool there = std::strncmp(alt, "gen_", 4) == 0;   // a grown one is always there
                if (!there) {
                    if (FILE *fp = std::fopen((life + "/" + alt + "/walk/00.vox").c_str(), "rb")) there = true, std::fclose(fp);
                }
                hasAlt_[k] = there;
                altPending_[k] = there;
                std::printf("  %-8s model 2 (%s): %s\n", kMarchSpec[k].name, alt,
                            there ? "on disk -- loads on the first backslash" : "missing");
            }
        }
        marchers_.assign(size_t(kMarchCount), March{});
        bunHold_.clear();
        marchHold_.clear();
        // ...AND EACH ONE KNOWS WHICH ANIMAL IT IS FROM THE START, so a slot
        // that has never been filled still reports the right species to the
        // band and to the census.
        for (int k = 0; k < kMarchKinds; ++k)
            for (int q = 0; q < kMarchSpec[k].count; ++q)
                marchers_[size_t(marchBase(k) + q)].kind = k;
        buns_.assign(size_t(kBunnyCount), Bunny{});
        ready_ = !hop_.empty();
        if (ready_)
            std::printf("  bunny    %zu hop frames, %zu + %zu turn frames, %d slots\n",
                        hop_.size(), left_.size(), right_.size(), kBunnyCount);
        for (int k = 0; k < kMarchKinds; ++k) {
            if (march_[k].empty()) continue;
            size_t extra = 0;
            for (int c = kClipRun; c < kClipCount; ++c) extra += clips_[k][c].size();
            std::printf("  %-8s %zu walk frames%s, %d slots, %.2f x %.2f m body, %s\n",
                        kMarchSpec[k].name, march_[k].size(),
                        extra ? (" + " + std::to_string(extra) + " in 5 more clips").c_str() : "",
                        kMarchSpec[k].count, double(marchHX_[k] * 2.0f), double(marchHZ_[k] * 2.0f),
                        woodsName(kMarchSpec[k].woods));
        }
        return ready_;
    }

    // -----------------------------------------------------------------------
    // ONE TICK. `ground` is handed in rather than reached for, exactly as
    // BirdFlock takes it: the generator's own height, not the walk's, because a
    // rabbit does not care about a hole somebody dug and asking the edit layer
    // would cost a scan per probe per bunny per frame.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // `wet` ANSWERS A QUESTION THE GROUND CANNOT.
    //
    // "Have the bunny avoid the water." It could not, and a height probe was
    // never going to give it to us: the ground under a lake is its BED, so as
    // far as the terrain function is concerned a pond is a gentle dip with a
    // perfectly good floor. The bunny was not ignoring the water -- it could
    // not perceive water at all, exactly as it could not perceive boulders
    // before it was given the solid list.
    //
    // HELD AS A std::function, NOT THREADED THROUGH AS A TEMPLATE PARAMETER.
    // blocked() is called from the whisker fan, the hop test and the spawn, and
    // making all three templates on a second callable would spread it over the
    // whole class to save an indirect call on a probe that already does an
    // ellipse test against every solid in range.
    // -----------------------------------------------------------------------
    // `birch` answers "which wood is this point in", 0 pine .. 1 birch, and is
    // what keeps the armadillo out of the birches and the mouse out of the
    // pines. Optional: a caller that passes nothing gets every species in every
    // wood, which is what the asset editor's empty deck wants.
    // `sand` is the beach test -- see blocked(). A std::function like `birch`
    // and NOT a third template parameter: GroundF and WetF are deduced from the
    // lambdas passed in, so a defaulted `const WetF &` would want to
    // default-construct a closure type, which no lambda has. Optional, so the
    // asset deck and the offline report tick exactly as they did.
    // Which way the player looks, horizontal -- only the colony ranking asks.
    void setFacing(float fx, float fz) {
        const float l = std::sqrt(fx * fx + fz * fz);
        faceX_ = l > 1e-4f ? fx / l : 0.0f;
        faceZ_ = l > 1e-4f ? fz / l : 0.0f;
    }
    // -- A COLONY IS WHERE YOU CAN SEE IT ---------------------------------
    //
    // Hash order spreads a species over the whole 96 m disc, which is right
    // for a rabbit and wrong for a penguin colony: two huddles is the whole
    // population, and on the Whalers Bay opening both landed 80-90 m off and
    // BEHIND the player, across the bay (user 2026-09-26: "I dont see any
    // penguins in the arctic"). So the colony kinds take the NEAREST good
    // site, counting one ahead of you as half as far -- never closer than
    // kColonyMinM, so nobody spawns at your feet.
    static constexpr float kColonyMinM = 14.0f;
    // -- ...AND IT IS A PLACE, NOT A FOLLOWER -----------------------------
    //
    // On the 14 m lattice every cell is a colony site, so nearest-first put
    // the huddles wherever the player stood -- they followed you round and
    // the rest of the ice was empty (user 2026-09-26: "the penguins are still
    // only where the players spawn is. They need to be evenly spread out
    // across the entire arctic biome"). The colony lattice is kColonyCellM
    // (the spec's cellM), one huddle per cell wherever the ground allows, and
    // the colonies are kept out to kColonySpawnM rather than the rabbits' 96 m
    // so the ice you can SEE is populated, not just the ice at your feet.
    static constexpr float kColonySpawnM = 160.0f;
    static constexpr float kColonyKeepM = 175.0f;
    // WHICH WALK FRAMES HAVE BOTH FEET ON THE GROUND, one bit per frame; 0 =
    // stop anywhere. Read off the baked life/penguin and life/penguin_baby
    // frames: twelve ground voxels (ten for the chick) on 0, 1, 5, 6, 7 and
    // 11, eight on the rest -- one foot is in the air on 2-4 and 8-10.
    static uint32_t plantedFrames(int kind) {
        return (kind == kMarchPenguin || kind == kMarchPenguinChick) ? 0x8E3u : 0u;
    }
    static bool isColony(int kind) { return kind == kMarchPenguin || kind == kMarchPenguinChick; }
    float colonyOrder(float ex, float ez, float d2) const {
        const float d = std::sqrt(d2);
        const float ahead = d > 1e-3f ? (ex * faceX_ + ez * faceZ_) / d : 0.0f;
        return (d / kColonySpawnM) * (ahead > 0.5f ? 0.5f : 1.0f);
    }
    double profSum_[9] = {}, profWorst_[9] = {};   // V2_MARCH_PROF -- see update
    int profN_ = 0;
    template <typename GroundF, typename WetF>
    void update(float dt, const Vec3 &player, const GroundF &ground, const WetF &wet,
                const std::vector<Solid> &solids,
                std::function<uint8_t(float, float)> wood = nullptr,
                std::function<bool(float, float)> sand = nullptr) {
        if (!ready_) return;
        wet_ = wet;
        sand_ = std::move(sand);
        wood_ = std::move(wood);
        // BORROWED, NOT COPIED, and only for this call. It is the same list the
        // perched birds are handed -- gathered once every half second because
        // trees and boulders do not move, and re-gathering it per animal per
        // frame is the wide query this engine already went out of its way to
        // avoid paying twice.
        solids_ = &solids;
        // V2_MARCH_PROF=1: where this update's milliseconds go, per phase,
        // every ~5 s (mean and worst per frame)
        static const bool kProf = std::getenv("V2_MARCH_PROF") != nullptr;
        using PClk = std::chrono::steady_clock;
        PClk::time_point pt = PClk::now();
        auto lap = [&](int k) {
            if (!kProf) return;
            const PClk::time_point t = PClk::now();
            const double ms = std::chrono::duration<double, std::milli>(t - pt).count();
            profSum_[k] += ms;
            profWorst_[k] = std::max(profWorst_[k], ms);
            pt = t;
        };
        indexSolids();
        lap(0);
        clock_ += dt;
        // BEFORE fill, which asks it -- see kBirthMinM.
        birth_.tick(dt, player.x, player.z, faceX_, faceZ_);   // the cone is only asked by mayAt
        recycle(player, dt);
        // ...AND A KILL IS GIVEN BACK ON THE SAME RADIUS -- see KillHold.
        bunHold_.release(player.x, player.z, kBunnyKeepM);
        marchHold_.release(player.x, player.z, kBunnyKeepM);
        lap(1);
        fill(player, ground);
        lap(2);
        for (size_t i = 0; i < buns_.size(); ++i)
            if (buns_[i].live) {
                // A FOX ON ITS HEELS is the threat it runs from, not you -- see huntRabbit
                Vec3 from = player;
                if (const March *fox = hunterOf(buns_[i])) {
                    buns_[i].fleeUntil = clock_ + kBunnyFleeHold;
                    from = Vec3(fox->x, fox->y + 1.0f, fox->z);
                }
                step(&buns_[i], uint32_t(i), dt, from, ground);
            }
        lap(3);
        // ...AND THE OTHER GAIT, on the same sensors, the same lattice rule and
        // the same fade. Everything that differs between the two animals is in
        // stepSkunk; everything they share is shared rather than copied.
        // CLEARED HERE, SET IN stepSkunk, READ BY THE APP AFTER THIS RETURNS
        // -- one frame's worth, so a bite cannot be collected twice.
        bite_ = 0;
        biteBy_ = "something";
        gasEv_.clear();   // this frame's gas -- see gasEvents
        displayEv_.clear();   // ...and the chest beats -- see displayEvents
        recycleSkunks(player, dt);
        cubCryTick();   // an orphaned cub's tears -- see orphanCubs
        lap(4);
        fillSkunks(player, ground);
        lap(5);
        collectBodies();
        lap(6);
        // -- THE ALLIGATOR SWIMS (user 2026-10-01: "can you let alligators swim
        //    in the swamp water") -------------------------------------------
        // Water is no obstacle to a swimmer (wetOk_, held for its step), and
        // over water its FLOOR is the surface, less kSwimSinkM -- so the body
        // rides with its back and head just out, the way a gator lies in a
        // slough, instead of walking the bed. Every height the step takes
        // (the lookahead, the servo, the bite's reach) comes off this one floor.
        const auto swimGround = [&](float x, float z) {
            const float g = ground(x, z);
            if (!wet_ || !waterTop || !wet_(x, z)) return g;
            return maxf(g, waterTop(x, z) - kSwimSinkM);
        };
        for (size_t i = 0; i < marchers_.size(); ++i)
            if (marchers_[i].live) {
                if (swims(marchers_[i].kind))
                    stepSkunk(&marchers_[i], uint32_t(i), dt, player, swimGround);
                else
                    stepSkunk(&marchers_[i], uint32_t(i), dt, player, ground);
                // this body's new place, for the ones stepped after it
                for (Body &b : bodies_)
                    if (b.who == int(i)) { b = marchBody(marchers_[i], int(i)); break; }
            }
        lap(7);
        separateBodies(ground);
        // V2_SWIM_WATCH=1: every two seconds, each alligator and camel -- its
        // group's cell, where it is, whether it is in the water, and how high
        // it rides over the bed there (see swims, groupKind).
        static const bool swimWatch = std::getenv("V2_SWIM_WATCH") != nullptr;
        if (swimWatch && clock_ - swimWatchAt_ > 2.0f) {
            swimWatchAt_ = clock_;
            for (const March &m : marchers_)
                if (m.live && (m.kind == kMarchAlligator || m.kind == kMarchCamel))
                    std::printf("[swim] %-9s cell %4d,%4d  (%8.1f,%8.1f)  y %7.2f  bed %7.2f  %s\n",
                                kMarchSpec[m.kind].name, m.cx, m.cz, m.x, m.z, m.y, ground(m.x, m.z),
                                (wet_ && wet_(m.x, m.z)) ? "IN WATER" : "ashore");
        }
        lap(8);
        if (kProf && ++profN_ >= 300) {
            static const char *kName[9] = {"index solids", "recycle", "fill (buns)", "step buns",
                                           "recycle marchers", "fill marchers", "collect bodies",
                                           "step marchers", "separate"};
            int live = 0;
            for (const March &m : marchers_) live += m.live;
            std::printf("[marchprof] %d frames, %d marchers live, %zu solids:", profN_, live,
                        solids.size());
            for (int k = 0; k < 9; ++k)
                std::printf("  %s %.3f/%.2f", kName[k], profSum_[k] / double(profN_), profWorst_[k]);
            std::printf("\n");
            std::fflush(stdout);
            profN_ = 0;
            for (int k = 0; k < 9; ++k) profSum_[k] = profWorst_[k] = 0.0;
        }
        // V2_CHASE_STATS: the chasing pairs at play, once a second -- a TEST knob.
        {
            static const bool kChaseStats = std::getenv("V2_CHASE_STATS") != nullptr;
            if (kChaseStats && int(clock_) != int(clock_ - dt)) {
                int playSq = 0, playFox = 0, foxes = 0, squirrels = 0;
                for (const March &m : marchers_) {
                    if (!m.live) continue;
                    if (m.kind == kMarchRedFox) ++foxes;
                    if (m.kind == kMarchSquirrel) ++squirrels;
                    if (m.play) (m.kind == kMarchSquirrel ? playSq : playFox) += 1;
                }
                std::printf("[chase] at play: %d of %d squirrels, %d of %d foxes\n", playSq, squirrels, playFox, foxes);
            }
        }
        // V2_PROVOKE_SEC=t: a TEST knob -- at t seconds every bear within 60 m of
        // the player is provoked, as if struck, so a headless run can watch the
        // charge and the bite. See provoke().
        {
            static const float kProvokeAt = std::getenv("V2_PROVOKE_SEC") ? float(std::atof(std::getenv("V2_PROVOKE_SEC"))) : -1.0f;
            if (kProvokeAt > 0.0f && clock_ - dt < kProvokeAt && clock_ >= kProvokeAt)
                for (size_t i = 0; i < marchers_.size(); ++i) {
                    const March &m = marchers_[i];
                    const float dx = m.x - player.x, dz = m.z - player.z;
                    // V2_PROVOKE_KIND=<kMarchSpec name> provokes that kind instead
                    static const char *kProvokeKind = std::getenv("V2_PROVOKE_KIND");
                    const bool kindOk = kProvokeKind ? std::strcmp(kMarchSpec[m.kind].name, kProvokeKind) == 0
                                                     : m.kind == kMarchBear;
                    if (m.live && kindOk && dx * dx + dz * dz < 60.0f * 60.0f) {
                        std::printf("[provoke] the %s at %.0f m\n", kMarchSpec[m.kind].name, std::sqrt(dx * dx + dz * dz));
                        provoke(int(i));
                    }
                }
        }
        static const bool kStats = std::getenv("V2_MARCH_STATS") != nullptr;
        if (kStats) statsTick(dt, player);
        // V2_DEER_WATCH: the nearest deer inside 30 m, ten times a second --
        // heading, want, clip, and what the step thought of the way ahead.
        static const bool kDeerWatch = std::getenv("V2_DEER_WATCH") != nullptr;
        if (kDeerWatch && int(clock_ * 10.0f) != int((clock_ - dt) * 10.0f)) {
            const March *best = nullptr;
            float bd = 30.0f * 30.0f;
            for (const March &m : marchers_) {
                // =<name> watches that species (kMarchSpec name, "fox" = the red fox); anything else the deer
                static const std::string kWatch = std::getenv("V2_DEER_WATCH");
                const bool named = kWatch.size() > 1;
                const bool match = named ? (kWatch == "fox" ? m.kind == kMarchRedFox : kWatch == kMarchSpec[m.kind].name)
                                         : (m.kind == kMarchDeer || m.kind == kMarchBuck);
                if (!m.live || !match) continue;
                const float dx = m.x - player.x, dz = m.z - player.z;
                if (dx * dx + dz * dz < bd) bd = dx * dx + dz * dz, best = &m;
            }
            if (best) {
                const March &m = *best;
                static const char *kClipN[] = {"walk", "run", "idle", "graze", "drink", "alert", "climb", "swing"};
                std::printf("[deer] t %.1f d %.1f th %+.2f want %+.2f dth %+.3f spd %.2f clip %s cf %.1f fr %.1f"
                            " flee %d alert %.2f rest %.1f ahead %.2f open %d boxed %d stuck %.1f y %.3f g %.2f jerk %d\n",
                            double(clock_), double(std::sqrt(bd)), double(angleTo(m.th)), double(angleTo(m.thWant)),
                            double(m.dth), double(m.spd), m.clip >= 0 && m.clip < 8 ? kClipN[m.clip] : "?",
                            double(m.cf), double(m.frame), int(m.flee), double(m.alertT), double(m.restT),
                            double(m.dbgAhead), int(m.dbgOpen), int(m.boxed), double(m.stuck), double(m.y), double(m.g),
                            m.jerkN);
            }
        }
    }

    // -- V2_MARCH_STATS: what every marcher species is DOING, every 5 s --------
    //
    // (2026-09-28, the camel "getting stuck on foilage" and the deer's and the
    // bear's repertoire.) Per species: how many live, the share of time moving,
    // boxed and wading, the time in each clip, the metres covered, and how many
    // slots were given back for being stuck. A stuck animal is a number here,
    // not something to be caught on screen.
    struct MarchStat {
        float t = 0, moving = 0, boxed = 0, ghost = 0, dist = 0;
        // SECONDS in the window with one of its kind in front of you inside
        // 60 m -- in the 140 degree cone the birth rule calls "watched", not
        // occlusion-tested -- and the nearest one's distance summed per tick.
        float seen = 0, wall = 0, nearSum = 0, nearT = 0;
        float clip[kClipCount] = {};
        int live = 0, stuckGone = 0;
    };
    MarchStat stats_[kMarchKinds];
    float statsAt_ = 0.0f;
    float lastX_[kMarchCount > 0 ? kMarchCount : 1] = {}, lastZ_[kMarchCount > 0 ? kMarchCount : 1] = {};
    void statsTick(float dt, const Vec3 &player) {
        {
            float nearest[kMarchKinds];
            bool inView[kMarchKinds] = {};
            for (float &n : nearest) n = 1e9f;
            for (const March &s : marchers_) {
                if (!s.live || s.kind < 0 || s.kind >= kMarchKinds) continue;
                const float ex = s.x - player.x, ez = s.z - player.z;
                const float d = std::sqrt(ex * ex + ez * ez);
                nearest[s.kind] = minf(nearest[s.kind], d);
                if (d < 60.0f && d > 1e-3f && (ex * faceX_ + ez * faceZ_) / d > kBirthConeCos)
                    inView[s.kind] = true;
            }
            for (int k = 0; k < kMarchKinds; ++k) {
                if (march_[k].empty()) continue;
                stats_[k].wall += dt;
                if (inView[k]) stats_[k].seen += dt;
                if (nearest[k] < 1e8f) stats_[k].nearSum += nearest[k] * dt, stats_[k].nearT += dt;
            }
        }
        for (size_t i = 0; i < marchers_.size(); ++i) {
            const March &s = marchers_[i];
            if (!s.live || s.kind < 0 || s.kind >= kMarchKinds) continue;
            MarchStat &st = stats_[s.kind];
            st.t += dt;
            if (s.spd > 0.2f) st.moving += dt;
            if (s.boxed) st.boxed += dt;
            if (s.ghostT > 0.0f) st.ghost += dt;
            st.clip[s.clip >= 0 && s.clip < kClipCount ? s.clip : 0] += dt;
            if (i < size_t(kMarchCount)) {
                const float dx = s.x - lastX_[i], dz = s.z - lastZ_[i];
                const float d = std::sqrt(dx * dx + dz * dz);
                if (d < 2.0f) st.dist += d;   // a respawn is not a walk
                lastX_[i] = s.x, lastZ_[i] = s.z;
            }
        }
        if (clock_ < statsAt_) return;
        statsAt_ = clock_ + 5.0f;
        std::printf("[march] player at %.0f %.0f\n", double(player.x), double(player.z));
        for (int k = 0; k < kMarchKinds; ++k) {
            MarchStat &st = stats_[k];
            int live = 0;
            for (const March &s : marchers_) live += s.live && s.kind == k;
            // the big animals' sighting line, printed even when none is alive --
            // "none all window" is the answer the rarity question wants
            if (marchHZ_[k] > kMarchBigHZ && !isColony(k) && st.wall > 0.0f)
                std::printf("[march] %-9s in view <60 m %3.0f%%  nearest %5.1f m\n", kMarchSpec[k].name,
                            100.0 * st.seen / double(st.wall),
                            st.nearT > 0.0f ? double(st.nearSum / st.nearT) : -1.0);
            if (st.t <= 0.0f && !st.stuckGone) { st = MarchStat{}; continue; }
            const float T = maxf(1e-3f, st.t);
            std::printf("[march] %-9s live %d  moving %3.0f%%  boxed %3.0f%%  wading %3.0f%%  %5.1f m  "
                        "walk %3.0f run %3.0f idle %3.0f graze %3.0f drink %3.0f alert %3.0f%%  stuck-gone %d\n",
                        kMarchSpec[k].name, live, 100.0 * st.moving / T, 100.0 * st.boxed / T,
                        100.0 * st.ghost / T, double(st.dist), 100.0 * st.clip[kClipWalk] / T,
                        100.0 * st.clip[kClipRun] / T, 100.0 * st.clip[kClipIdle] / T,
                        100.0 * st.clip[kClipGraze] / T, 100.0 * st.clip[kClipDrink] / T,
                        100.0 * st.clip[kClipAlert] / T, st.stuckGone);
            st = MarchStat{};
        }
        std::fflush(stdout);
    }

    // WHAT BIT THE PLAYER ON THE LAST update(), on the 20-point scale every
    // hazard quotes in, or 0. See MarchSpec::hunts -- this class reports and
    // the app spends, because the vitals are the player's and not the wood's.
    int biteDamage() const { return bite_; }

    // THE NEAREST LIVE HUNTER TO A POINT -- see MarchSpec::hunts. For the
    // harness, which has to walk the player onto one; nothing in the game asks
    // this, because in the game the player is the one doing the walking.
    bool nearestHunter(const Vec3 &from, Vec3 *at, int *kind) const {
        float best = 1e18f;
        const March *found = nullptr;
        for (const March &m : marchers_) {
            if (!m.live || !kMarchSpec[m.kind].hunts) continue;
            const float dx = m.x - from.x, dz = m.z - from.z;
            const float d2 = dx * dx + dz * dz;
            if (d2 < best) { best = d2; found = &m; }
        }
        if (!found) return false;
        if (at) *at = Vec3(found->x, found->y, found->z);
        if (kind) *kind = found->kind;
        return true;
    }

    // ...and onto the band. Every slot, empty ones included: a slot that has
    // just been vacated has to be told it is empty or it keeps what was in it.
    // The marchers' own run of the band. A SEPARATE CALL rather than a second
    // loop inside publish(), because the two runs are not adjacent: the band is
    // a fixed layout and the rabbits' slots were spent before these animals
    // existed. See kMarchSlot0 in gpu/world.h.
    //
    // THE RESERVATION IS A CONTRACT, and lake.h learned what it costs to get
    // wrong: 44 slots written into a 26-slot band silently overwrote nine
    // songbirds and three room buttons, and the only symptom anyone saw was the
    // buttons going missing. This one is checked at compile time.
    static_assert(kMarchCount <= kMarchSlots,
                  "kMarchSlots in gpu/world.h must reserve at least kMarchCount -- the sum of "
                  "every species' count in kMarchSpec");


    // -----------------------------------------------------------------------
    // EVERY LIVE MEMBER, FOR --clip-test. See LifeAt in scene/collide.h.
    //
    // Appends rather than assigns: the check wants every population in one
    // list, and a population that clears the vector is a population that hides
    // the eight before it.
    // -----------------------------------------------------------------------
    void livePoints(std::vector<LifeAt> *out) const {
        // A GROUND ANIMAL IS PROBED AT KNEE HEIGHT, not at its feet. Its feet
        // are ON the ground, and a point on the surface reads as inside the
        // terrain in any test that is honest about the terrain -- which is the
        // same 0.2 m offset blocked() uses and for the same reason.
        for (const Bunny &b : buns_)
            if (b.live) out->push_back({Vec3(b.x, b.y + 0.2f, b.z), "bunny", hx_, false});
        for (const March &m : marchers_)
            if (m.live)
                out->push_back({Vec3(m.x, m.y + 0.2f, m.z),
                                kMarchSpec[m.kind < kMarchKinds ? m.kind : 0].name,
                                marchHX_[m.kind < kMarchKinds ? m.kind : 0], false});
    }

    void publishSkunks(World &world, int slot0) {
        if (!ready_) return;
        for (size_t i = 0; i < marchers_.size(); ++i) putSkunk(world, slot0 + int(i), marchers_[i]);
        world.flushFlyerInstances();
    }

    void publish(World &world, int slot0) {
        if (!ready_) return;
        for (size_t i = 0; i < buns_.size(); ++i) put(world, slot0 + int(i), buns_[i]);
        // WITHOUT THIS NOTHING IS DRAWN AND NOTHING SAYS SO. Fourth system in
        // this engine to need the reminder -- birds.h, birdflock.h and lake.h
        // all carry the same note.
        world.flushFlyerInstances();
    }

    // -----------------------------------------------------------------------
    // WHERE ONE BAKED FRAME STANDS. Public because THE ASSET EDITOR DRAWS
    // THROUGH IT -- see the note over BunnyPose. `bake` overrides the compiled
    // table, which is exactly what the editor is: a working copy of one of
    // those tables that you can see before you paste it.
    //
    // THE TRANSLATION IS A CORNER, AND THE MODEL TURNS ABOUT IT.
    // setFlyerInstance writes tx/ty/tz straight into the transform, so the
    // model's OWN ORIGIN lands there and the rotation is about that origin --
    // not about the animal. Handing it the bunny's position raw swung the body
    // up to eighty centimetres to one side as it turned, which on any slope
    // walks it into the hillside.
    //
    // So the pose's BOX is rotated and the body placed by it: centred in x and
    // z, and RESTING on `at.y` rather than centred in y, because this animal is
    // standing on something and what has to land on the ground is its feet.
    // Doing it off the rotated box rather than off a stored half-width is what
    // lets the bake's pitch quarters work at all -- a frame tipped on its nose
    // has its feet nowhere near its object-space floor.
    // -----------------------------------------------------------------------
    BunnyPose pose(int si, int slotIdx, float heading, float fade, const Vec3 &at,
                   const BunnyBake *bake) const {
        const std::vector<Frame> &st = stripOf(si);
        if (st.empty()) return BunnyPose{};
        const int n = int(st.size());
        const int slot = maxi(0, mini(n - 1, slotIdx));
        const BunnyBake bk = bake ? bake[slot] : bunnyBake(si)[slot];
        return poseOf(st[size_t(maxi(0, mini(n - 1, bk.src)))], bk, heading, fade, at);
    }

    // -----------------------------------------------------------------------
    // ...AND THE PART OF IT THAT IS NOT ABOUT BUNNIES AT ALL.
    //
    // Everything below this line is "stand THIS model on THIS point facing THIS
    // way": the rotated box, the feet on the ground rather than the middle, the
    // corner the transform actually wants, and the anchor the motion vector is
    // measured at. None of it knows what animal it is holding, and the skunk
    // needs every word of it -- so it is one function rather than a second copy
    // that would drift the first time one of them was fixed.
    // -----------------------------------------------------------------------
    BunnyPose poseOf(const Frame &f, const BunnyBake &bk, float heading, float fade,
                     const Vec3 &at, float tiltP = 0.0f, float tiltR = 0.0f) const {
        BunnyPose p;
        p.model = f.model;

        // The nose is at local -z, the same as every other animal in this
        // engine -- see the note over LakeLife::yawMat for why adding pi is the
        // fix and negating a column is not.
        const float c = cosf(heading + 3.14159265f), sn = sinf(heading + 3.14159265f);
        const float H[9] = {c, 0.0f, sn, 0.0f, 1.0f, 0.0f, -sn, 0.0f, c};
        float qy[9], qp[9], q[9], m[9];
        bunnyQuarter(bk.yaw, 1, qy);
        bunnyQuarter(bk.pitch, 0, qp);
        bunnyMul3(qy, qp, q);   // pitch first, then yaw -- tilt it, then spin it
        if (tiltP != 0.0f || tiltR != 0.0f) {
            // LAID ALONG THE GROUND: a pitch (nose up +, about the model's x)
            // and a roll (its +x side up +, about its z), inside the heading
            const float cp = cosf(tiltP), sp = sinf(tiltP), cr = cosf(tiltR), sr = sinf(tiltR);
            const float Rx[9] = {1, 0, 0, 0, cp, -sp, 0, sp, cp};
            const float Rz[9] = {cr, -sr, 0, sr, cr, 0, 0, 0, 1};
            float t1[9], t2[9];
            bunnyMul3(Rx, Rz, t1);
            bunnyMul3(t1, q, t2);
            for (int i = 0; i < 9; ++i) q[i] = t2[i];
        }
        bunnyMul3(H, q, m);
        for (int i = 0; i < 9; ++i) p.m[i] = m[i] * fade;

        // The rotated box. Eight corners rather than a closed form because the
        // fade puts a scale in the matrix and a pitch quarter permutes the
        // axes, and this is exact under both.
        const float ex[3] = {float(f.sx) * VOXEL_M, float(f.sy) * VOXEL_M,
                             float(f.sz) * VOXEL_M};
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (int k = 0; k < 8; ++k) {
            const float v[3] = {(k & 1) ? ex[0] : 0.0f, (k & 2) ? ex[1] : 0.0f,
                                (k & 4) ? ex[2] : 0.0f};
            for (int r = 0; r < 3; ++r) {
                const float w =
                    p.m[r * 3 + 0] * v[0] + p.m[r * 3 + 1] * v[1] + p.m[r * 3 + 2] * v[2];
                lo[r] = minf(lo[r], w);
                hi[r] = maxf(hi[r], w);
            }
        }
        p.tx = at.x - 0.5f * (lo[0] + hi[0]);
        p.ty = at.y - lo[1];
        p.tz = at.z - 0.5f * (lo[2] + hi[2]);
        if (tiltP != 0.0f || tiltR != 0.0f) {
            // TILTED, THE BOX'S LOWEST CORNER IS NOT THE FEET: stand the
            // model's own bottom-middle on `at` instead
            const float bx = 0.5f * ex[0], bz = 0.5f * ex[2];
            p.tx = at.x - (p.m[0] * bx + p.m[2] * bz);
            p.ty = at.y - (p.m[3] * bx + p.m[5] * bz);
            p.tz = at.z - (p.m[6] * bx + p.m[8] * bz);
        }
        // ...and the same box in world metres, once the translation is known.
        for (int r = 0; r < 3; ++r) {
            const float t = (r == 0) ? p.tx : (r == 1) ? p.ty : p.tz;
            p.lo[r] = t + lo[r];
            p.hi[r] = t + hi[r];
        }

        // -- AND THE BAKE'S OWN NUDGE, IN THE ANIMAL'S FRAME ----------------
        //
        // H, not the pose matrix: "forward" has to mean the way the rabbit is
        // going, whatever pose it happens to be holding. A hop that travelled
        // along the tipped-over axis of frame 7 would be a bake nobody could
        // reason about. The fade is deliberately not applied either -- this is
        // where the animal is, not part of its body.
        const float d[3] = {float(bk.ox) * VOXEL_M, float(bk.oy) * VOXEL_M,
                            float(bk.oz) * VOXEL_M};
        const float sh[3] = {H[0] * d[0] + H[1] * d[1] + H[2] * d[2],
                             H[3] * d[0] + H[4] * d[1] + H[5] * d[2],
                             H[6] * d[0] + H[7] * d[1] + H[8] * d[2]};
        p.tx += sh[0];
        p.ty += sh[1];
        p.tz += sh[2];
        // -- AND THAT IS THE POINT THE MOTION VECTOR IS MEASURED AT ---------
        //
        // The animal's own position plus the bake's nudge, which is where the
        // rabbit IS this frame: the nudge is a translation of the ANIMAL (its
        // own note says so) and belongs in the vector, and everything else that
        // separates `at` from the translation does not. What place() would
        // derive instead is the middle of this frame's BOX, which rises and
        // falls with the frame's own height through strips that are not one
        // size -- and again with the fade -- on an animal that has not moved.
        p.ax = at.x + sh[0];
        p.ay = at.y + sh[1];
        p.az = at.z + sh[2];
        for (int r = 0; r < 3; ++r) {
            p.lo[r] += sh[r];
            p.hi[r] += sh[r];
        }
        return p;
    }

    // What the editor has to know about a strip to lay a bake over it.
    bool ready() const { return ready_; }
    int frames(int si) const { return int(stripOf(si).size()); }
    // THE FROG'S HOP, handed over by the app once Critters has loaded it --
    // see kStripFrog. Any strip type with model/sx/sy/sz will do.
    template <class F>
    void setFrogStrip(const std::vector<F> &src) {
        frog_.clear();
        for (const F &s : src) {
            Frame fr;
            fr.model = s.model, fr.sx = s.sx, fr.sy = s.sy, fr.sz = s.sz;
            frog_.push_back(fr);
        }
    }

    // THE USER'S TOUCAN PERCHED, handed over by the app once Birds has loaded
    // it -- see kStripToucan. The same frames the wild toucans play.
    template <class F>
    void setToucanStrip(const std::vector<F> &src) {
        toucan_.clear();
        for (const F &s : src) {
            Frame fr;
            fr.model = s.model, fr.sx = s.sx, fr.sy = s.sy, fr.sz = s.sz;
            toucan_.push_back(fr);
        }
    }

    // THE BONSAI, for the deck -- see kStripBonsai. `dir` is source/bonsai;
    // a missing 00.vox is the usual one-line warning and an empty strip.
    void loadBonsai(World &world, const std::string &dir) {
        loadStrip(world, dir, kBonsaiFrames, &bonsai_, "bonsai", nullptr, nullptr);
    }

    // EVERY SLOT EMPTY. The editor's deck is not the wood -- see World::setStage
    // -- so the population that was following you around the pines has to be
    // told to let go of its slots rather than left holding ten instances of a
    // rabbit four kilometres away. publish() writes empty slots as empty, so
    // one call after this clears the band.
    void despawnAll() {
        for (Bunny &b : buns_) b = Bunny{};
        // KIND SURVIVES THE RESET -- see killMarcher. This line reset it too,
        // so every [G] and every visit to the deck came back with all fifty
        // marcher slots as skunks.
        for (March &s : marchers_) {
            const int kind = s.kind;
            s = March{};
            s.kind = kind;
        }
        // A new world, or the deck: nothing died in either.
        bunHold_.clear();
        marchHold_.clear();
    }

    // -- HOW CLOSE THE NEAREST TWO OF A KIND STAND -------------------------
    //
    // For the flamingo this is the whole measurement: "5 marching, nearest 32 m"
    // is a distance to the PLAYER and says nothing about whether they are a
    // pair. Under a body length is a couple; a cell width apart is two lone
    // birds, which is the thing v1's FLAM_PAIR note is about.
    //
    // Returns false for a population of fewer than two, which is not the same
    // as zero and should not print as 0.0.
    bool closestTwo(int kind, float *outM) const {
        float best = -1.0f;
        if (std::getenv("V2_FLAM_PROBE"))
            for (const March &D : marchers_)
                if (D.live && D.kind == kind)
                    std::printf("[pair] live %s cell %d,%d at (%.2f,%.2f)\n",
                                kMarchSpec[kind].name, D.cx, D.cz, D.x, D.z);
        for (size_t a = 0; a < marchers_.size(); ++a) {
            const March &A = marchers_[a];
            if (!A.live || A.kind != kind) continue;
            for (size_t b = a + 1; b < marchers_.size(); ++b) {
                const March &B2 = marchers_[b];
                if (!B2.live || B2.kind != kind) continue;
                const float dx = A.x - B2.x, dz = A.z - B2.z;
                const float d = std::sqrt(dx * dx + dz * dz);
                if (best < 0.0f || d < best) best = d;
            }
        }
        if (best < 0.0f) return false;
        if (outM) *outM = best;
        return true;
    }

    int skunksLiving(int kind) const {
        int n = 0;
        for (const March &s : marchers_) n += (s.live && s.kind == kind) ? 1 : 0;
        return n;
    }

    // Where one is, and how far, for the offline report -- the same shape
    // nearest() has for the rabbits, and it is here for the same reason: there
    // is no way to tell "no skunks placed" from "a skunk ninety metres away and
    // four pixels across" out of a picture.
    //
    // ANY OF THE FOUR MARCHERS, not just the skunk -- `kind` is a MarchKind,
    // and the name is the file's own shorthand for the family (publishSkunks,
    // skunksLiving). /locate <animal> reads it too, which is why the species
    // is asked for rather than found: a porcupine two metres nearer is the
    // wrong answer to "take me to the skunk".
    //
    // `at` and `dist` are written unconditionally on a hit, so neither may be
    // null -- unlike nearest() above, which tolerates both.
    bool nearestSkunk(int kind, const Vec3 &p, Vec3 *at, float *dist) const {
        float best = 1e9f;
        for (const March &s : marchers_) {
            if (!s.live || s.kind != kind) continue;
            const float dx = s.x - p.x, dz = s.z - p.z;
            const float d = sqrtf(dx * dx + dz * dz);
            if (d >= best) continue;
            best = d;
            *at = Vec3(s.x, s.y, s.z);
        }
        if (best > 1e8f) return false;
        *dist = best;
        return true;
    }

    int living() const {
        int n = 0;
        for (const Bunny &b : buns_) n += b.live ? 1 : 0;
        return n;
    }

    // The nearest one, for a headless check: "no bunnies placed" and "bunnies
    // placed ninety metres away and two pixels across" are very different bugs
    // and look identical in a frame.
    bool nearest(const Vec3 &p, Vec3 *at, float *dist) const {
        float best = 1e30f;
        for (const Bunny &b : buns_) {
            if (!b.live) continue;
            const float dx = b.x - p.x, dz = b.z - p.z;
            const float d = dx * dx + dz * dz;
            if (d >= best) continue;
            best = d;
            if (at) *at = Vec3{b.x, b.y, b.z};
        }
        if (best > 1e29f) return false;
        if (dist) *dist = sqrtf(best);
        return true;
    }

    // -----------------------------------------------------------------------
    // ONE ANIMAL, FOR A HEADLESS CHECK TO READ.
    //
    // THE ARC IS COMPUTED IN step() AND STORED NOWHERE A CALLER CAN SEE, which
    // is most of why "the one hopping in place does not match the one hopping
    // forward" sat in the wood unreported: it is a difference between two
    // states of the same animal, and a still frame of one of them looks
    // correct. This is the smallest surface that makes the two comparable from
    // outside -- which cycle, how far through it, and how far off its own floor
    // the body has got.
    //
    // `lift` is measured against b.g rather than the terrain, so it is the arc
    // alone and not the arc plus whatever slope the animal is crossing.
    struct Probe {
        int state = 0;     // 0 sit, 1 turn, 2 hop -- stateName() spells it
        float u = 0.0f;    // 0..1 through this state's own cycle
        float lift = 0.0f; // metres above its own floor
    };
    static const char *stateName(int st) {
        return st == kSit ? "sit" : st == kTurn ? "turn" : "hop";
    }
    bool probe(int k, Probe *out) const {
        if (k < 0 || k >= int(buns_.size())) return false;
        const Bunny &b = buns_[size_t(k)];
        if (!b.live) return false;
        const float cyc = (b.state == kTurn) ? kBunnyTurnSec : kBunnyHopSec;
        out->state = b.state;
        out->u = (b.state == kSit) ? 0.0f : saturate(b.t / cyc);
        out->lift = b.y - b.g;
        return true;
    }
    int slots() const { return int(buns_.size()); }


    // -----------------------------------------------------------------------
    // THAT ONE IS DEAD -- this population's half of a kill. See the same method
    // in render/butterflies.h for the whole of the reasoning; `i` is the index
    // within THIS population's run of the instance band and App::killLifeAt
    // does the arithmetic.
    // -----------------------------------------------------------------------
    // HELD WHERE IT DIED -- see KillHold in core/noise.h. Without it the next
    // fill gave the slot straight back, usually to this very cell.
    bool killSlot(int i) {
        if (i < 0 || size_t(i) >= buns_.size() || !buns_[size_t(i)].live) return false;
        bunHold_.hold(i, buns_[size_t(i)].x, buns_[size_t(i)].z);
        buns_[size_t(i)] = Bunny{};
        return true;
    }

    // -- AND THE SLOT STAYS THE SAME ANIMAL ---------------------------------
    //
    // `kind` is set ONCE, at load, from the slot's place in the band -- and
    // March{} has kind 0, which is the SKUNK. So resetting a dead marcher to
    // March{} turned the slot of every armadillo, mouse, snake and flamingo you
    // killed into a skunk slot, and the fill grew a skunk in its place. That is
    // "when I kill a skunk, another one appears" for every row but the skunk's.
    bool killMarcher(int i) {
        if (i < 0 || size_t(i) >= marchers_.size() || !marchers_[size_t(i)].live) return false;
        March &m = marchers_[size_t(i)];
        marchHold_.hold(i, m.x, m.z);
        if (m.kind == kMarchBear || m.kind == kMarchGorilla) orphanCubs(i);   // (+ the gorilla's infants, 2026-10-02)
        const int kind = m.kind;
        m = March{};
        m.kind = kind;
        return true;
    }

    // -----------------------------------------------------------------------
    // HER CUBS CRY (user 2026-09-30: "when the bear cubs mom dies, have them
    // cry. we implemented this in the mallard babies already").
    //
    // The ducklings' mechanic, carried over whole -- see LakeLife::cryTick and
    // kCryWaitSec in ai/lake.h: armed at the moment she is confirmed DEAD (a
    // kill, never a wound, never a despawn out of sight), the tears start once
    // her death poof has cleared, one every kCryGapSec from alternating eyes,
    // for kCubCrySec -- and while it weeps the cub sits where it is. Her cubs
    // are the ones born in her cell (the litter -- see litterSize) and near her.
    // -----------------------------------------------------------------------
    static constexpr float kCubCryWaitSec = 0.90f, kCubCrySec = 4.0f, kCubCryGapSec = 0.26f;
    void orphanCubs(int momIdx) {   // an index: March is declared further down the class
        const auto &mom = marchers_[size_t(momIdx)];
        // (user 2026-10-02: "when the player kills the mom gorilla, the baby gorillas
        // should cry, like the baby ducks do") -- a gorilla's infant, by its own mother:
        // the nearest of the troop's females, so the troop's other infant does not weep
        const bool ape = mom.kind == kMarchGorilla;
        const int child = ape ? int(kMarchGorillaBaby) : int(kMarchBearCub);
        int n = 0;
        for (March &c : marchers_) {
            if (!c.live || c.kind != child || c.cx != mom.cx || c.cz != mom.cz) continue;
            const float dx = c.x - mom.x, dz = c.z - mom.z;
            if (dx * dx + dz * dz > 40.0f * 40.0f) continue;
            if (ape) {
                bool mine = true;
                for (const March &o : marchers_)
                    if (&o != &mom && o.live && o.kind == kMarchGorilla && o.cx == c.cx && o.cz == c.cz &&
                        (o.x - c.x) * (o.x - c.x) + (o.z - c.z) * (o.z - c.z) < dx * dx + dz * dz)
                        mine = false;
                if (!mine) continue;
            }
            c.cryFrom = clock_ + kCubCryWaitSec;
            c.cryTo = c.cryFrom + kCubCrySec;
            c.cryNext = c.cryFrom;
            c.cryEye = n++;   // the litter does not weep in step
            c.restT = kCubCryWaitSec + kCubCrySec;   // it sits and cries
            c.seek = false, c.follow = false, c.hurry = false;
        }
    }
    // THE TEARS THIS TICK, world points -- the app turns each into
    // Particles::tear, as it does the ducklings'. Cleared here, filled here.
    void cubCryTick() {
        cubTears_.clear();
        const std::vector<Frame> &strip = march_[kMarchBearCub];
        // THE EYES, MEASURED ON THE GROWN CUB (mammalgen kCub, walk frame 0): 6.5
        // voxels over its feet, 2.5 behind the front of its model, 1.2 either side
        // of the midline. NOT a fraction of the frame's box -- every cub frame
        // shares one box tall enough for the rearing clip (21 voxels, the body
        // only 9), and 78% of that put the tears 1.6 m up, over its head
        // (user 2026-09-30: "the tears are not coming out of the cubs eyes, but
        // way above it").
        const float len = strip.empty() ? 1.9f : float(strip[0].sz) * VOXEL_M;   // engine z = its length
        // ...AND MEASURED AGAIN ON WILDMESH'S BLACK BEAR CUB (user 2026-10-04:
        // "adjust the tears on the new bear cubs"): its EyeL/EyeR bones in the
        // baked walk's first frame (tools/bake_animals.py prints them) -- 7.2
        // voxels up, 10.4 back from the grid's front, half a voxel either side.
        // The old numbers stay for the old cub, the backslash's model 2.
        const bool oldCub = altWorn_[kMarchBearCub];
        const float eyeUp0 = (oldCub ? 6.5f : 7.2f) * VOXEL_M,
                    eyeFwd0 = 0.5f * len - (oldCub ? 2.5f : 10.4f) * VOXEL_M,
                    eyeSide0 = (oldCub ? 1.2f : 0.5f) * VOXEL_M;
        // THE GORILLA INFANT'S EYES (2026-10-02), sat crying: the apeFrame sit pose's
        // head, 0.98 of its own metres up and 0.17 ahead of the grid's middle, x 0.74
        const float bsz = mammalgen::sizeOf(mammalgen::kGorillaBaby);
        for (March &c : marchers_) {
            if (!c.live || (c.kind != kMarchBearCub && c.kind != kMarchGorillaBaby) || c.cryTo < 0.0f) continue;
            const bool ape = c.kind == kMarchGorillaBaby;
            const float eyeUp = ape ? 0.98f * bsz : eyeUp0, eyeFwd = ape ? 0.17f * bsz : eyeFwd0, eyeSide = ape ? 0.07f * bsz : eyeSide0;
            if (clock_ > c.cryTo) { c.cryTo = -1.0f; continue; }   // wept out
            if (clock_ < c.cryNext) continue;
            c.cryNext = clock_ + kCubCryGapSec;
            // ...AND IT WELLS OUT OF THE SIDE OF AN EYE, cheeks alternating:
            // just behind the snout, near the top of the head, a hand out
            const float fx = sinf(c.th), fz = cosf(c.th);   // forward -- see stepSkunk
            const float side = ((c.cryEye & 1) ? 1.0f : -1.0f) * eyeSide;
            ++c.cryEye;
            cubTears_.push_back(Vec3(c.x + fx * eyeFwd + fz * side, c.y + eyeUp, c.z + fz * eyeFwd - fx * side));
        }
    }
    const std::vector<Vec3> &cubTearsThisTick() const { return cubTears_; }
    // V2_BEAR_REAR (ui/app_cinema.inl, with V2_HITBOX_AUDIT): every adult bear
    // held up on its hind legs, so the audit asks the reared pose (user
    // 2026-09-30: "when im shooting at the bear when its standing up, my
    // bullets are going straight through them"). How many are up.
    int holdBearsUp() {
        int n = 0;
        for (March &m : marchers_)
            if (m.live && m.kind == kMarchBear) m.alertT = maxf(m.alertT, 4.0f), ++n;
        return n;
    }
    // The nearest living mother bear to `from` that has a cub in her cell -- for
    // V2_CUB_CRY_TEST (ui/app_cinema.inl). The marcher index, or -1.
    // (`ape`: a gorilla mother with an infant in her troop instead, 2026-10-02)
    int nearestMotherBear(const Vec3 &from, bool ape = false) const {
        int best = -1;
        float bd = 1e30f;
        const int mk = ape ? int(kMarchGorilla) : int(kMarchBear), ck = ape ? int(kMarchGorillaBaby) : int(kMarchBearCub);
        for (size_t i = 0; i < marchers_.size(); ++i) {
            const March &m = marchers_[i];
            if (!m.live || m.kind != mk) continue;
            bool cub = false;
            for (const March &c : marchers_) {
                if (!(c.live && c.kind == ck && c.cx == m.cx && c.cz == m.cz)) continue;
                // ...an infant whose OWN mother this is -- the nearest female to it (see orphanCubs)
                bool mine = true;
                const float md = (m.x - c.x) * (m.x - c.x) + (m.z - c.z) * (m.z - c.z);
                if (ape)
                    for (const March &o : marchers_)
                        if (&o != &m && o.live && o.kind == mk && o.cx == c.cx && o.cz == c.cz &&
                            (o.x - c.x) * (o.x - c.x) + (o.z - c.z) * (o.z - c.z) < md)
                            mine = false;
                cub = cub || mine;
            }
            if (!cub) continue;
            const float dx = m.x - from.x, dz = m.z - from.z, d = dx * dx + dz * dz;
            if (d < bd) bd = d, best = int(i);
        }
        return best;
    }

    // WHICH OF THE SIX A MARCHER IS. One run holds all of them -- see the note
    // over MarchKind -- so the meat rule cannot be answered from the band's
    // layout alone: a worm and a skunk are neighbours in it and one of them
    // leaves a carcass. Returns kMarchKinds for a slot with nothing in it.
    int marchKindAt(int i) const {
        if (i < 0 || size_t(i) >= marchers_.size() || !marchers_[size_t(i)].live)
            return kMarchKinds;
        return int(marchers_[size_t(i)].kind);
    }

  private:
    enum State { kSit = 0, kTurn = 1, kHop = 2 };

    // ONE FRAME OF ONE STRIP: the model the flyer band knows it by, and the
    // size it meshed to. The DIMS ARE PER FRAME and that is not caution -- the
    // frames of these strips differ in height (8 rows and 10), and a quarter
    // turn out of the bake turns the footprint with it, so the box a pose is
    // centred on is a property of the pose and not of the strip.
    //
    // DECLARED UP HERE, ABOVE EVERY USE, because v2 already has a `Frame` at
    // NAMESPACE scope: a member declaration written `std::vector<Frame> *`
    // further down binds to that one -- member types are visible inside
    // function BODIES wherever they are declared, but not in the signatures.
    // THE PORCUPINE'S WALK IS ONE OF THESE NOW, which is the whole of how a
    // marcher reaches the asset editor: the editor asks this class for
    // frames(si) and pose(si, ...) and nothing else, and both of them come
    // through here. No fourth vector -- march_[kMarchPorcupine] is the strip
    // the wood is already walking on, so the deck and the wood cannot be
    // holding two different animations of the same animal.
    const std::vector<Frame> &stripOf(int si) const {
        return si == kStripTurnL     ? left_
             : si == kStripTurnR     ? right_
             : si == kStripPorcupine ? march_[kMarchPorcupine]
             : si == kStripFrog      ? frog_
             : si == kStripBonsai    ? bonsai_
             : si == kStripToucan    ? toucan_
                                     : hop_;
    }

    struct Bunny {
        bool live = false;
        int cx = 0, cz = 0;          // the lattice cell it belongs to
        float sx = 0.0f, sz = 0.0f;  // ...and that cell's site, which it is leashed to
        float x = 0, y = 0, z = 0;
        float g = 0;                 // the ground under it
        float fallV = 0.0f;          // falling -- see step()'s floor (core/physrules.h)
        float th = 0;                // heading; 0 looks down -Z, as everything here does
        float th0 = 0, th1 = 0;      // a turn's start and end
        // How far it turned this frame -- the motion vector the translation
        // cannot carry. See the spin note in putSkunk; a rabbit's turn strip
        // is a quarter turn in half a second and reads the same way.
        float dth = 0.0f;
        int state = kSit;
        int dirRight = 0;            // which rotate strip a turn is playing
        float t = 0;                 // seconds into the current state
        float hold = 0;              // ...and how long it lasts
        float hopFromX = 0, hopFromZ = 0;
        float fleeUntil = -1.0f;
        float age = 0.0f, dying = -1.0f;
    };

    // -- ...AND THE MARCHER ------------------------------------------------
    struct March {
        bool live = false;
        // WHICH OF THE FOUR. Its slot decides it -- the band is laid out by
        // species in table order -- but carrying it is what lets one step
        // function read one row of kMarchSpec and be four animals.
        int kind = 0;
        int cx = 0, cz = 0;          // the lattice cell it belongs to
        float sx = 0.0f, sz = 0.0f;  // ...and that cell's site, which it is leashed to
        float x = 0, y = 0, z = 0;
        float g = 0;                 // the ground under its own footprint
        // WHERE IT FACES AND WHERE IT WOULD LIKE TO. Both FREE bearings -- the
        // heading turns toward the want at kMarchYaw, so every angle between
        // the two is a frame the animal is really drawn at.
        float th = 0, thWant = 0;
        float whimAt = 0;            // when it next re-picks an intent, at the latest
        float holdAt = 0;            // ...and the soonest -- see kMarchThinkCool
        bool boxed = false;          // the last think found nowhere to go at all
        float spd = 0, fps = 0;      // both eased, never snapped -- v1's ramp
        float frame = 0;             // where it is in the walk cycle
        bool flee = false;           // hysteretic; see kSkunkFleeInM
        float biteAt = 0.0f;         // ...and when it may bite again -- see kMarchBiteCool
        float stuck = 0.0f;          // seconds with nowhere to go -- see kMarchStuckSec
        // SECONDS LEFT STANDING STILL -- see MarchSpec::rest. It counts down
        // rather than holding a deadline so a slot that is recycled onto a new
        // site cannot inherit somebody else's clock.
        float restT = 0.0f;
        // -- HOW FAR IT TURNED THIS FRAME -- see the spin note in putSkunk ---
        //
        // The instance's own motion vector is the travel of its BOX CENTRE,
        // which is all place() can difference. A marcher that turns on the spot
        // moves every voxel of itself and its box centre hardly at all, so the
        // surface is reprojected as if it had held still and Ray Reconstruction
        // blends two headings. `spin` is the channel that says otherwise, and
        // the perched songbirds have used it since they were reported for
        // exactly this ("it's like the SHADING is flickering").
        float dth = 0.0f;
        float age = 0.0f, dying = -1.0f;
        // -- THE REPERTOIRE (the generated mammals only) -- see behave() ---
        bool spooked = false;        // the PLAYER is inside its sphere; `flee` also counts the herd
        bool wasFlee = false;        // ...last frame, for the alert on the edge
        int clip = kClipWalk;        // which clip is drawn -- see advanceClip
        float cf = 0.0f;             // ...and where in it
        int act = kClipIdle;         // what a rest is spent doing
        float alertT = 0.0f;         // seconds left frozen (deer) or reared up (bear)
        float alertCool = 0.0f;      // ...and when it may do that again
        float thirst = 0.0f;         // seconds since it last drank
        bool seek = false;           // walking to water
        float goalX = 0.0f, goalZ = 0.0f, seekUntil = 0.0f;
        float ghostT = 0.0f;         // wading out of a wedge -- see kMarchGhostAfter
        // THE CHASE'S MEMORY -- see the pursuit in stepSkunk: which side of the
        // obstacle it is going round (and until when it keeps to it), and the
        // nearest it has come to you and when, which is what "stuck" means now
        int detourSide = 0;
        bool atBite = false;         // stopped at the jaws' reach -- see the pace below
        float chaseWant = 0.0f;      // this frame's chase heading -- see chaseHeading
        float detourUntil = 0.0f, chaseBest = 1e9f, chaseT = 0.0f;
        float tiltP = 0.0f, tiltR = 0.0f;   // a big body laid along the slope -- see the floor
        float angryUntil = 0.0f;     // provoked: it hunts you until then -- see provoke()
        float woundedUntil = 0.0f;   // hit: a deer runs until then -- see provoke()
        bool wasSpooked = false;     // the neutral bear's "noticed you" edge
        bool sawPlayer = false;      // ...and the bear's "it can see you" edge -- see kBearSeeM
        bool follow = false, hurry = false;   // a cub going to its mother
        float fx = 0.0f, fz = 0.0f;
        // -- A CHASING PAIR AT PLAY -- see chaseKind and behave ---------------
        bool play = false, chaser = false;
        // -- AN ORPHANED CUB WEEPS -- see orphanCubs and cubCryTick -----------
        float cryFrom = -1.0f, cryTo = -1.0f, cryNext = -1.0f;
        int cryEye = 0;
        // -- THE FOX AFTER A RABBIT -- see huntRabbit ---------------------------
        bool hunt = false;
        float huntCool = 0.0f;   // it missed: it will not start another until then
        // -- THE SKUNK'S GAS -- see gasEvents ---------------------------------
        float gasAt = 0.0f;      // its next puff
        bool gasDue = false;     // a warning has begun: the spray is owed
        float clipAt = -1.0e9f;      // when `clip` last changed -- see kMarchClipHoldSec
        // -- V2_DEER_WATCH: the step's own view of the way, kept for the probe --
        float dbgAhead = 0.0f;
        float vy = 0.0f;             // falling -- see the floor in stepSkunk
        float yP1 = 0.0f, yP2 = 0.0f; int jerkN = 0;   // V2_DEER_WATCH: height second-difference spikes
        bool dbgOpen = true;
        // THE MONKEY IN THE TREES -- see monkeyStep. Its tree (trunk centre, foot,
        // crown top, trunk radius), the perch it sits on, and a swing's two ends.
        int arb = 0;
        float arbUntil = 0.0f, arbT = 0.0f, arbDur = 1.0f;
        float tcx = 0.0f, tcz = 0.0f, tBase = 0.0f, tTop = 0.0f, tR = 0.3f;
        float ux = 0.0f, uz = 1.0f;                  // the side of the trunk it climbs, trunk -> monkey
        float px = 0.0f, py = 0.0f, pz = 0.0f;       // the perch
        float ax = 0.0f, ay = 0.0f, az = 0.0f, bx = 0.0f, by = 0.0f, bz = 0.0f;   // a swing, perch to perch
        float ncx = 0.0f, ncz = 0.0f, nBase = 0.0f, nTop = 0.0f, nR = 0.3f;     // ...and the tree it swings to
        int perchAct = 0;                            // what a perch is spent doing (idle / eating)
        // THE ROUTE THROUGH THE CANOPY (kArbSwing): one HOLD an arm's reach apart, each
        // the underside of a real branch or leaf, from the crown it leaves to the one
        // it swings to -- see monkeyRoute. `prog` counts holds passed.
        static constexpr int kMaxHolds = 18;
        uint8_t nHold = 0;
        float holdX[kMaxHolds] = {}, holdY[kMaxHolds] = {}, holdZ[kMaxHolds] = {};
        float prog = 0.0f;
    };

    // -----------------------------------------------------------------------
    // IS THIS SPOT INSIDE SOMETHING?
    //
    // THE SAME TEST THE PLAYER AND THE BUTTERFLIES USE -- see insideWorld in
    // render/player.h. Where a Solid carries its own volume it is asked
    // VOXEL-ACCURATELY (solidAtWorld); only where it does not does it fall back
    // to the ellipse inscribed in its half extents. That is the whole of
    // "hitboxes in relation to everything else": a bunny and a person agree
    // about where a boulder is because they are asking the same question of the
    // same data, not because two approximations happen to be close.
    //
    // Grown by the animal's own half-width, which turns "is this point inside"
    // into "does the body overlap" without needing a second shape. The volume
    // path cannot be grown that way, so it is probed at the body's rim instead.
    //
    // A LOW STONE IS NOT AN OBSTACLE. Its top is within one hop's step of the
    // ground the bunny is standing on, so it can simply get up onto it -- which
    // is what a rabbit does with a rock. The test is the height, not the kind.
    // -----------------------------------------------------------------------
    bool blocked(float x, float z, float feetY) const { return blocked(x, z, feetY, hx_, hz_); }

    // ...AND THE SAME QUESTION FOR A BODY OF ANOTHER SIZE. The skunk is a
    // different animal on the same ground, and a sensor it does not share with
    // the rabbit is a sensor that can disagree with the rabbit -- which is the
    // whole argument in the note above, one species further on.
    bool blocked(float x, float z, float feetY, float hx, float hz) const {
        // WATER IS AN OBSTACLE LIKE ANY OTHER, and saying it here rather than in
        // each caller is what makes it apply to all of them at once: the
        // whisker fan will not point at a lake, a hop will not be taken into
        // one, and a site on one is never claimed.
        if (wet_ && !wetOk_ && wet_(x, z)) return true;   // (not to a swimmer -- see swims)
        // -- ...AND SO IS THE BEACH (user 2026-09-14: "avoid putting
        //    landmammals on the sand banks") -----------------------------
        //
        // IN HERE RATHER THAN IN THE SPAWN, for the reason the water is: the
        // ask is about where they are PUT, and a gate on the spawn alone would
        // let one wander onto the sand a few seconds later and stand there,
        // which is the same picture arrived at the slow way. One line covers
        // the site claim, the whisker fan and every step.
        //
        // AND IT CANNOT TRAP ONE THAT IS ALREADY THERE. This is asked of a
        // DESTINATION, never of where the animal is, so a marcher that somehow
        // finds itself on a bank has every inland heading open to it -- and
        // stepSkunk's `boxed` counter is the backstop if it does not.
        // ...THE CRAB IS THE ONE THAT KEEPS TO IT (user 2026-10-02: "put them on the
        // beach"): for it the rule is the other way round -- anything not beach is shut
        if (curKind_ == kMarchCrab) {
            if (!sand_ || !sand_(x, z)) return true;
        } else if (sand_ && !sandOk_ && sand_(x, z)) {
            return true;
        }
        // ...AND THE COWS AND CHICKENS KEEP TO OPEN PASTURE (2026-10-04) the same way:
        // the forest is shut to them -- at the site, in the whisker fan, every step
        if (grazer(curKind_) && pasture && !pasture(x, z)) return true;
        const float probeY = feetY + 0.2f;   // knee height: what a body would meet
        const float qr = maxf(hx, hz) + 0.5f;
        const std::vector<Solid> &all = solidList();
        const std::vector<uint32_t> &nearIdx = solidsNear(x, z, qr);   // (not `near`: a Windows macro)
        for (const uint32_t si : nearIdx) {
            const Solid &s = all[si];
            if (s.top <= feetY + kBunnyStepM) continue;   // low enough to hop onto
            if (s.hx <= 0.0f || s.hz <= 0.0f) continue;
            if (s.vol) {
                // -- THE WHOLE FOOTPRINT, NOT FIVE POINTS OF IT --------------
                //
                // This was the centre and the four rim extremes, on the
                // argument that a single centre probe lets an overhang sit
                // inside the animal. True, and not enough: five points leave
                // the space BETWEEN them unasked, and a birch trunk is 40 cm
                // across while a mouse is 50 by 140. A trunk fitted neatly
                // into the gap beside the nose -- the animal walked with the
                // tree through its flank, its centre a third of a metre clear,
                // and every probe honestly reported air.
                //
                // solidBoxOverlap is the exact answer and was already in the
                // file, written for the player's own body. It costs a range
                // scan over the one or two models a body is actually near and
                // nothing at all for the rest, which is what its early
                // rejections are for.
                if (solidBoxOverlap(s, x, probeY, z, probeY + 0.1f, hx, hz, VOXEL_M)) return true;
                continue;
            }
            const float ex = s.hx + hx, ez = s.hz + hz;
            const float dx = (x - s.cx) / ex, dz = (z - s.cz) / ez;
            if (dx * dx + dz * dz < 1.0f) return true;
        }
        return false;
    }

    // HOW FAR THE BODY COULD TRAVEL DOWN A HEADING before something stops it.
    // The fish's reach(), walked in steps rather than in cells because there is
    // no grid here -- the solids are an unsorted list of ellipses.
    template <typename GroundF>
    float clearAhead(const Bunny &b, float th, const GroundF &ground) const {
        return clearAhead(b.x, b.z, b.g, th, hx_, hz_, kBunnySenseM, ground);
    }

    // The same walk, for a body of any size and a reach of any length -- see
    // the note over blocked().
    template <typename GroundF>
    float clearAhead(float px, float pz, float g, float th, float hx, float hz, float reach,
                     const GroundF &ground) const {
        const float sn = sinf(th), c = cosf(th);
        for (float d = kBunnySenseStep; d <= reach; d += kBunnySenseStep) {
            const float x = px + sn * d, z = pz + c * d;
            if (blocked(x, z, g, hx, hz)) return d - kBunnySenseStep;
            // A wall of terrain stops it just as a boulder does, and for the
            // animal there is no difference worth drawing between the two.
            if (fabsf(ground(x, z) - g) > kBunnyStepM) return d - kBunnySenseStep;
        }
        return reach;
    }

    // -----------------------------------------------------------------------
    // THE GROUND UNDER A BUNNY, WHICH IS NOT THE GROUND UNDER ITS CENTRE.
    //
    // A bunny is 50 cm across and 80 long. Sampling one column and standing the
    // whole body on it buries the uphill half of it in any ground that is not
    // level -- which is most ground in a wood. The HIGHEST of five samples over
    // its own footprint is what keeps every part of it out of the dirt; the
    // cost is that it stands a little proud on a slope, which is invisible, and
    // the alternative is a rabbit with its shoulder in a hillside.
    //
    // This is the trees' own rule (see groundDrop in scene/collide.h, which
    // sinks a trunk until nothing of it is standing clear) read the other way
    // up -- and for the same reason: a footprint is not a point.
    // -----------------------------------------------------------------------
    template <typename GroundF>
    float groundUnder(const Bunny &b, const GroundF &ground) const {
        return groundUnder(b.x, b.z, b.th, hx_, hz_, ground);
    }

    // ...for a body of any size. See the note over blocked().
    template <typename GroundF>
    float groundUnder(float px, float pz, float th, float hx, float hz,
                      const GroundF &ground) const {
        const float c = cosf(th), sn = sinf(th);
        // Half the body, in its own frame: across, and along the nose.
        const float ax = hx, az = hz;
        float g = standOn(px, pz, ground(px, pz));
        const float ox[4] = {ax, -ax, ax, -ax};
        const float oz[4] = {az, az, -az, -az};
        for (int i = 0; i < 4; ++i) {
            const float wx = px + ox[i] * c + oz[i] * sn;
            const float wz = pz - ox[i] * sn + oz[i] * c;
            g = maxf(g, standOn(wx, wz, ground(wx, wz)));
        }
        return g;
    }

    // -----------------------------------------------------------------------
    // THE TERRAIN HERE, RAISED TO THE TOP OF ANYTHING STANDABLE ON IT.
    //
    // blocked() has always let a body walk onto a stone whose top is within one
    // step -- "a low stone is not an obstacle... which is what a rabbit does
    // with a rock" -- and nothing ever raised the body when it did. So the
    // rabbit walked onto the rock at the height of the DIRT the rock is
    // standing in, which is the stone passing through the animal, and the
    // taller the stone the worse it looked right up to the step limit.
    //
    // It survived because it is invisible from anywhere but beside it: the two
    // halves of the rule live four hundred lines apart and each is right on its
    // own. --clip-test found it at 83 mouse-frames a minute in the birch wood.
    // -----------------------------------------------------------------------
    float standOn(float x, float z, float g) const {
        const std::vector<Solid> &all = solidList();
        if (all.empty()) return g;
        std::vector<Solid> &sl = standScratch_;
        sl.clear();
        for (const uint32_t si : solidsNear(x, z, 1.0f)) sl.push_back(all[si]);
        if (sl.empty()) return g;
        // CAPPED AT THE STEP THE ANIMAL CAN TAKE, which is the same number
        // blocked() refuses a solid by -- so the two rules agree by
        // construction: anything this raises the body onto is something
        // blocked() was already letting it walk onto, and nothing else.
        return solidsFloor(sl.data(), int(sl.size()), x, z, VOXEL_M, g, kBunnyStepM);
    }


    // =======================================================================
    // THE SKUNK: ONE HEADING, HELD UNTIL SOMETHING MAKES IT CHANGE.
    // =======================================================================

    // WHERE A SPECIES' RUN OF THE ARRAY BEGINS. The band is one fixed layout
    // and every population in it owns a contiguous run -- see kFlyerInstances
    // in gpu/world.h, which makes the same point for the same reason.
    static int marchBase(int kind) {
        int at = 0;
        for (int k = 0; k < kind && k < kMarchKinds; ++k) at += kMarchSpec[k].count;
        return at;
    }

    // Its slot is given up when its SITE leaves range, exactly as the rabbit's
    // is, and it shrinks out rather than vanishing.
    void recycleSkunks(const Vec3 &player, float dt) {
        for (March &s : marchers_) {
            if (!s.live) continue;
            const float dx = s.sx - player.x, dz = s.sz - player.z;
            const float keepM = isColony(s.kind)                 ? kColonyKeepM
                                : farRing(s.kind) && !bigSpawnOld() ? kBigKeepM
                                                                 : kBunnyKeepM;
            const bool gone = s.stuck > kMarchStuckSec || dx * dx + dz * dz > keepM * keepM;
            if (s.stuck > kMarchStuckSec && s.dying < 0.0f && s.kind >= 0 && s.kind < kMarchKinds)
                ++stats_[s.kind].stuckGone;
            s.age += dt;
            if (gone && s.dying < 0.0f) s.dying = 0.0f;
            if (!gone && s.dying >= 0.0f) s.dying = -1.0f;
            if (s.dying >= 0.0f) {
                s.dying += dt;
                if (s.dying >= kBunnyFadeSec) s.live = false;
            }
        }
    }

    // ...AND ONLY AGAINST ITS OWN KIND. v1 is explicit that each land mammal
    // reserves "ONLY against other skunks" on a grid of its own -- four species
    // on four salted lattices do not push each other around, and two of them
    // standing in the same clearing is a wood, not a collision.
    // -- FLAMINGOS COME IN PAIRS, AND EVERYTHING ELSE DOES NOT --------------
    //
    // (user 2026-09-20: "spawn 2 flamingos next to each other like in v1".)
    //
    // v1's own note, at FLAM_PAIR: "every other creature reserves its home cell
    // outright, one animal per cell, which is exactly what made a lone
    // flamingo. So the flamingo's cell takes TWO, and the second one is placed
    // off the FIRST rather than off the cell: a pair that shares a cell but not
    // a spot would stand 40 voxels apart and read as two lone birds, not a
    // couple."
    //
    // BY NAME AND NOT A NEW COLUMN. kMarchSpec is positional and carries two
    // notes about what inserting a field into it did to the rock loaders; one
    // species wanting one number does not justify touching twenty rows.
    // -- HOW FAR FROM HOME BEFORE IT TURNS BACK ---------------------------
    //
    // kMarchLeashM for everything but the penguins, whose whole character is
    // the huddle: 2.5 m keeps three adults and two chicks milling inside a few
    // metres of one another instead of each wandering its own six. By name,
    // for the reason marchPerCell gives.
    static float marchLeash(const MarchSpec &sp) {
        // THE BIG ANIMALS RANGE. Six metres is v1's leash for a skunk; a
        // camel three metres long on it spent its life turning for home, and
        // a deer on it would pace a room.
        if (std::strcmp(sp.name, "camel") == 0) return 20.0f;
        if (std::strcmp(sp.name, "deer") == 0) return 18.0f;
        if (std::strcmp(sp.name, "buck") == 0) return 22.0f;
        if (std::strcmp(sp.name, "bear") == 0) return 30.0f;
        if (std::strcmp(sp.name, "alligator") == 0) return 15.0f;   // bank and water both -- see swims
        if (std::strcmp(sp.name, "cub") == 0) return 1e6f;   // it follows its mother, not a site
        if (std::strcmp(sp.name, "gorilla") == 0) return 1e6f;   // ...and a female her silverback
        if (std::strcmp(sp.name, "baby gorilla") == 0) return 1e6f;   // ...and an infant its mother
        // ...and a chick its hen, wherever she goes. NOT "chick": that name is the
        // penguin chick's, and the huddle's 3.5 m below would hold it at home.
        if (std::strcmp(sp.name, "baby chick") == 0) return 1e6f;
        if (std::strcmp(sp.name, "crab") == 0) return 14.0f;
        if (std::strcmp(sp.name, "iguana") == 0) return 14.0f;
        if (std::strcmp(sp.name, "wild boar") == 0) return 30.0f;
        if (std::strcmp(sp.name, "silverback") == 0) return 30.0f;
        if (std::strcmp(sp.name, "jaguar") == 0 || std::strcmp(sp.name, "panther") == 0) return 40.0f;
        if (std::strcmp(sp.name, "orangutan") == 0) return 30.0f;
        return (std::strcmp(sp.name, "penguin") == 0 || std::strcmp(sp.name, "chick") == 0)
                   ? 3.5f   // 2.5 for five birds; ten need the room
                   : kMarchLeashM;
    }
    static int marchPerCell(const MarchSpec &sp) {
        // ...AND THE PENGUIN TAKES THREE: a huddle, not a pair -- and two
        // chicks go in with them.
        if (std::strcmp(sp.name, "penguin") == 0) return 6;
        if (std::strcmp(sp.name, "chick") == 0) return 4;
        if (std::strcmp(sp.name, "deer") == 0) return 2;   // does go in pairs
        return (std::strcmp(sp.name, "flamingo") == 0) ? 2 : 1;
    }
    // ...SO THE CLAIM IS A COUNT NOW. One bird no longer closes a flamingo's
    // cell -- a PAIR does. v1 makes the same change at the same place.
    int skunkCount(int kind, int cx, int cz) const {
        int n = 0;
        for (const March &s : marchers_)
            if (s.live && s.kind == kind && s.cx == cx && s.cz == cz) ++n;
        return n;
    }
    // -- THE ARCTIC'S ANIMALS GO IN GROUPS (user 2026-09-29: "spawn the animals
    //    in the arctic together in groups. for example a group of deer from 2-4.
    //    occasionally have the deer by itself. apply this to all animals in the
    //    arctic") ---------------------------------------------------------------
    // Each cell of a caribou, muskox or fox lattice holds a GROUP whose size is
    // hashed on the cell -- one 15% of the time, two 30%, three 30%, four 25% --
    // so a herd is the same herd whenever you come back to it. Every member
    // after the first is born a body or two off one already there (the mate
    // placement below), and keeps to the group's eldest as it walks (behave).
    // -- WHO SWIMS (user 2026-10-01: "can you let alligators swim in the
    //    swamp water") -- water is open ground to it (wetOk_), its floor over
    //    water is the surface less kSwimSinkM (the step loop's swimGround), the
    //    bank is a step it takes (kSwimBankM), it is born within kSwimHomeM of
    //    water, and ashore it makes for water within kSwimSeekM.
    static bool swims(int kind) { return kind == kMarchAlligator; }
    static constexpr float kSwimSinkM = 0.45f;   // of a 0.6 m-deep body: the back and eyes out
    static constexpr float kSwimBankM = 1.4f;
    static constexpr float kSwimHomeM = 8.0f;
    static constexpr float kSwimSeekM = 15.0f;
    // The bearing to the nearest water within r, in the heading convention
    // (atan2(dx, dz)) -- rings of sixteen, nearest first.
    bool waterBearing(float x, float z, float r, float *th) const {
        if (!wet_) return false;
        for (float d = 1.5f; d <= r; d += 1.5f)
            for (int k = 0; k < 16; ++k) {
                const float a = float(k) * (6.2831853f / 16.0f);
                const float dx = sinf(a) * d, dz = cosf(a) * d;
                if (wet_(x + dx, z + dz)) {
                    *th = atan2f(dx, dz);
                    return true;
                }
            }
        return false;
    }
    static bool groupKind(int kind) {
        return kind == kMarchCaribou || kind == kMarchMuskOx || kind == kMarchFox || kind == kMarchWalrus ||
               kind == kMarchWolf ||        // (a wolf pack of one to four, 2026-09-30)
               kind == kMarchAlligator ||   // (one to three -- see groupSize, 2026-10-01)
               kind == kMarchMonkey ||      // (a troop of one to three, 2026-10-01)
               kind == kMarchWildBoar ||    // (a sounder of two to four, 2026-10-02)
               kind == kMarchElk ||         // (a herd of one to four, 2026-10-02)
               kind == kMarchChicken ||     // (a flock of one to four, 2026-10-04)
               kind == kMarchCow ||         // (a herd of two to four, 2026-10-04)
               kind == kMarchCamel;         // (one to three, likewise)
    }
    static int groupSize(int kind, int cx, int cz) {
        // a pure hash of the cell -- rnd() mixes in the clock, and a size that
        // changed between two asks would let a claim and a count disagree
        const float u = hashUnit(0x6A0Bu + uint32_t(kind) * 97u, hashU32(uint32_t(cx) * 733u + 41u, uint32_t(cz) * 739u + 43u));
        // THE ALLIGATORS LIE TOGETHER (user 2026-10-01: "group alligator
        // together, in groups anywhere between 1-3 alligators"): one 35% of
        // the time, two 40%, three 25%.
        // ...AND THE CAMELS LIKEWISE (user 2026-10-01: "group camels together.
        // anywhere from 1-3 camels"), on the same odds.
        if (kind == kMarchAlligator || kind == kMarchCamel || kind == kMarchMonkey) return u < 0.35f ? 1 : u < 0.75f ? 2 : 3;
        if (kind == kMarchWildBoar) return u < 0.35f ? 2 : u < 0.75f ? 3 : 4;   // a sow and her young
        if (kind == kMarchCow) return u < 0.35f ? 2 : u < 0.75f ? 3 : 4;   // (user: "groups of 2-4")
        return u < 0.15f ? 1 : u < 0.45f ? 2 : u < 0.75f ? 3 : 4;
    }
    // -- ...AND THE FOX AND THE SQUIRREL, ALONE, OR ONE TIME IN TWENTY A PAIR
    //    THAT CHASES (user 2026-09-29: "the fox should normally spawn alone.
    //    5% chance a fox spawns with another fox and chase each other ... also
    //    do a squrrel chase another squirrel mechanic. 5% of squirrels") --------
    // Hashed on the cell like a group, so the pair is the same pair every time
    // the wood is walked back into; the mate is born beside the first (the
    // mate placement below). What they DO is in behave (play) and stepSkunk.
    // V2_CHASE_ALL=1 makes every cell a pair -- a TEST knob.
    static bool chaseKind(int kind) { return kind == kMarchRedFox || kind == kMarchSquirrel; }
    static int chaseSize(int kind, int cx, int cz) {
        static const bool all = std::getenv("V2_CHASE_ALL") != nullptr;
        const float u = hashUnit(0x7C4Au + uint32_t(kind) * 131u, hashU32(uint32_t(cx) * 757u + 3u, uint32_t(cz) * 761u + 5u));
        return (all || u < 0.05f) ? 2 : 1;
    }
    // -- A BEAR HAS ONE TO THREE CUBS (user 2026-09-30: "let the bear have
    //    anywhere between 1-3 cubs") -- hashed on the cell like a group, so a
    //    family is the same family whenever the wood is walked back into. Black
    //    bears most often have two: one 30%, two 45%, three 25%. Each is born a
    //    body off her flank at its own bearing (the parentOf placement).
    static int litterSize(int cx, int cz) {
        const float u = hashUnit(0xC0B5u, hashU32(uint32_t(cx) * 769u + 17u, uint32_t(cz) * 773u + 19u));
        return u < 0.30f ? 1 : u < 0.75f ? 2 : 3;
    }
    // -- A SILVERBACK'S TROOP: one to three females (Wikipedia: "groups that vary
    //    in size from two to twenty"; small here, the game's scale) -- hashed on
    //    the cell like a litter.
    static int troopSize(int cx, int cz) {
        const float u = hashUnit(0x601Bu, hashU32(uint32_t(cx) * 787u + 23u, uint32_t(cz) * 797u + 29u));
        return u < 0.30f ? 1 : u < 0.70f ? 2 : 3;
    }
    // A FLOCK'S BROOD: two to four chicks (see the chick's row)
    static int broodSize(int cx, int cz) {
        const float u = hashUnit(0xC41Du, hashU32(uint32_t(cx) * 821u + 41u, uint32_t(cz) * 823u + 43u));
        return u < 0.30f ? 2 : u < 0.70f ? 3 : 4;
    }
    // ...AND ITS INFANTS: one, or two when there are two mothers or more
    static int babyCount(int cx, int cz) {
        const float u = hashUnit(0x601Cu, hashU32(uint32_t(cx) * 809u + 31u, uint32_t(cz) * 811u + 37u));
        return troopSize(cx, cz) >= 2 && u < 0.5f ? 2 : 1;
    }
    int cellCap(int kind, int cx, int cz) const {
        if (kind == kMarchBearCub) return litterSize(cx, cz);
        if (kind == kMarchRooster) return 1;   // one rooster to a flock, never more
        if (kind == kMarchGorilla) return troopSize(cx, cz);
        if (kind == kMarchGorillaBaby) return babyCount(cx, cz);
        if (kind == kMarchChick) return broodSize(cx, cz);
        if (chaseKind(kind)) return chaseSize(kind, cx, cz);
        return groupKind(kind) ? groupSize(kind, cx, cz) : marchPerCell(kMarchSpec[kind]);
    }
  public:
    // -- THE SKUNKS' GAS, THIS FRAME -- see the spray and the puff in stepSkunk,
    //    drawn by render/gas.h. `b` is the way it is thrown (any length).
    struct GasEvent {
        Vec3 at;
        float bx, bz;
        int n;
        float power;
    };
    const std::vector<GasEvent> &gasEvents() const { return gasEv_; }
    // -- A DISPLAY, THIS FRAME: a silverback rising to beat his chest -- the
    //    app plays its drumming from there (LifeVoices::display)
    struct DisplayEvent {
        Vec3 at;
        int kind;
    };
    const std::vector<DisplayEvent> &displayEvents() const { return displayEv_; }

  private:
    std::vector<GasEvent> gasEv_;
    std::vector<DisplayEvent> displayEv_;
    // The other of a chasing pair, or null.
    const March *mateOf(const March &s) const {
        for (const March &o : marchers_)
            if (o.live && &o != &s && o.kind == s.kind && o.cx == s.cx && o.cz == s.cz && o.dying < 0.0f) return &o;
        return nullptr;
    }
    bool skunkClaimed(int kind, int cx, int cz) const {
        return skunkCount(kind, cx, cz) >= cellCap(kind, cx, cz);
    }
    // THE BIRD ALREADY STANDING IN THIS CELL, or null. The mate is placed off
    // ITS position, which is the whole of what makes them a couple.
    const March *skunkIn(int kind, int cx, int cz) const {
        for (const March &s : marchers_)
            if (s.live && s.kind == kind && s.cx == cx && s.cz == cz) return &s;
        return nullptr;
    }

    // A BIG ANIMAL IS BORN FAR OFF AND OUT OF SIGHT, WAIVER OR NOT: it is drawn
    // whole from its first frame (see putSkunk), so where it stands must be
    // 60 m off and outside the view cone -- see fillSkunks.
    // ...OR IN THE CONE, BEHIND A RISE (2026-09-29, see kBigSpawnM): a bear
    // over the brow of the hill you are walking up is out of sight however
    // squarely you face it, and it is the one you then walk into.
    template <typename GroundF>
    bool bigUnseen(int kind, float x, float z, const Vec3 &player, const GroundF &ground) const {
        const float ex = x - player.x, ez = z - player.z;
        if (ex * ex + ez * ez < kBigBirthMinM * kBigBirthMinM) return false;
        if (birth_.mayAtUnwaived(ex, ez)) return true;
        return !bigSpawnOld() && terrainHides(kind, x, z, player, ground);
    }

    // IS THE WHOLE BODY BELOW THE GROUND'S SKYLINE FROM THE EYE? Rays to the top
    // of the animal's grid -- the tallest it ever gets, rearing and antlers
    // included -- at its centre, its near end and either flank. Any point
    // straight below a blocked top is blocked too (its ray runs under the top's
    // the whole way), so five tops stand for the body. The GROUND only: a trunk
    // hides a bear as well, but a trunk is 0.6 m and a bear is 3.4, and a
    // birth half-hidden behind one is a birth somebody sees.
    template <typename GroundF>
    bool terrainHides(int kind, float x, float z, const Vec3 &player, const GroundF &ground) const {
        const float eyeY = player.y + 1.7f;
        const float topM = march_[kind].empty() ? 2.0f : maxf(1.0f, float(march_[kind][0].sy) * VOXEL_M);
        const float ex = x - player.x, ez = z - player.z;
        const float d = std::sqrt(ex * ex + ez * ez);
        if (d < 1e-3f) return false;
        const float ux = ex / d, uz = ez / d;                          // toward it
        const float h = marchHZ_[kind];                                // half its length
        const float offs[5][2] = {{0, 0}, {-ux * h, -uz * h}, {-uz * h, ux * h}, {uz * h, -ux * h},
                                  {ux * h, uz * h}};
        constexpr int kSteps = 24;
        for (const auto &o : offs) {
            const float tx = x + o[0], tz = z + o[1];
            const float topY = ground(tx, tz) + topM;
            bool blocked = false;
            // not the last sample: that is the ground under the animal itself
            for (int k = 1; k < kSteps && !blocked; ++k) {
                const float t = float(k) / float(kSteps);
                const float px = player.x + (tx - player.x) * t, pz = player.z + (tz - player.z) * t;
                // half a metre of margin: grass and a bob of the head do not
                // make a hidden bear a seen one, and a ridge that only just
                // grazes the line is not cover
                blocked = ground(px, pz) > eyeY + (topY - eyeY) * t + 0.5f;
            }
            if (!blocked) return false;
        }
        return true;
    }

    // WHICH SITE A BIG ANIMAL TAKES FIRST: hash order, as every species, with
    // the ones AHEAD of you counted as half -- so of the sites that pass, the
    // ones you are walking toward win. Asked of the cell's hashed point, before
    // the tries move it, so the early-out in fillSkunks can use it.
    float bigOrder(uint32_t salt, int cx, int cz, float sx, float sz, const Vec3 &player) const {
        const float ex = sx - player.x, ez = sz - player.z;
        const float ahead = ex * faceX_ + ez * faceZ_;
        return siteOrder(salt, cx, cz) * (ahead > 0.0f && !bigSpawnOld() ? 0.5f : 1.0f);
    }

    // THE RABBIT'S FILL, ON THE SKUNK'S OWN LATTICE. v1 is explicit that each
    // land mammal reserves "ONLY against other skunks" on a grid of its own, so
    // the two species do not push each other around -- which is what the salt
    // buys. Everything else here is the same rule and the same order: nearest
    // free site, flat enough to stand on, not inside anything, not where you
    // can watch it arrive.
    template <typename GroundF>
    void fillSkunks(const Vec3 &player, const GroundF &ground) {
        // -- A SPECIES THAT FOUND NOTHING IS NOT ASKED AGAIN AT ONCE ----------
        //
        // (2026-09-23, the optimisation pass: "bunnies + marchers" was 1.15 ms
        //  of the 1.64 ms life segment and owned its 15.4 ms worst frame.)
        //
        // Every empty slot scanned the whole lattice disc -- ~441 cells, a
        // woodBit and up to five ground probes each -- EVERY FRAME, and a slot
        // that found nothing did not stop the next empty slot of the same kind
        // from repeating the identical scan. In a pine wood the desert's three
        // and the blossom's flamingo can never find a site, so twenty slots
        // failed that scan sixty times a second, for ever.
        //
        // TWO RULES. Inside one pass, a kind that failed is skipped for the rest
        // of it -- its other slots would search the same cells and fail the
        // same way, so the result is identical. Across passes, a kind that
        // failed waits kMarchRetrySec before it looks again: a birth that lands
        // a quarter of a second later than it could have is invisible, because
        // births already happen out of sight (see kBirthMinM).
        bool failed[kMarchKinds] = {};
        // -- ...AND NO MORE THAN A FEW BIRTHS A FRAME ----------------------------
        //
        // Each birth is a lattice scan with ground probes, and after a jump or
        // a band crossing dozens of slots are empty at once -- that is the 7-8 ms
        // frame left after the rules above. kMarchBirthsPerFrame of them now,
        // the rest on the frames after: a population that fills over a few
        // frames instead of one is the same population, born where nobody is
        // looking (see kBirthMinM), and BirthGate's waiver after a jump lasts a
        // second -- sixty frames, far longer than this ever needs.
        int born = 0;
        for (size_t i = 0; i < marchers_.size(); ++i) {
            if (born >= kMarchBirthsPerFrame) break;
            March &s = marchers_[i];
            if (s.live || marchHold_.held(int(i))) continue;   // see KillHold
            if (failed[s.kind] || clock_ < marchRetryAt_[s.kind]) continue;
            curKind_ = s.kind;   // what blocked() asks for (the crab's beach)
            if (noPenguins_ && (s.kind == kMarchPenguin || s.kind == kMarchPenguinChick)) continue;   // see noPenguins_
            const MarchSpec &sp = kMarchSpec[s.kind];
            if (march_[s.kind].empty()) continue;
            // ...and the quiet is this SPECIES' -- an armadillo shot here is no
            // reason for the skunk to stay away. The band is laid out by kind.
            const int hlo = marchBase(s.kind), hhi = hlo + sp.count;

            const bool colony = isColony(s.kind);
            const bool big = !colony && farRing(s.kind);
            const float spawnM = colony ? kColonySpawnM : big && !bigSpawnOld() ? kBigSpawnM : kBunnySpawnM;
            const int r = int(spawnM / sp.cellM) + 1;
            const int c0x = int(floorf(player.x / sp.cellM));
            const int c0z = int(floorf(player.z / sp.cellM));
            // IN HASH ORDER, for the reason the rabbits' fill gives: two of an
            // animal taken nearest-first are two of it at your feet, and none
            // of it anywhere else.
            int bcx = 0, bcz = 0;
            float bx = 0, bz = 0, best = 2.0f;
            bool found = false;
            for (int dz = -r; dz <= r; ++dz)
                for (int dx = -r; dx <= r; ++dx) {
                    const int cx = c0x + dx, cz = c0z + dz;
                    if (skunkClaimed(s.kind, cx, cz)) continue;
                    // A CHICK IS ONLY BORN BESIDE A PARENT. Same lattice as the
                    // adults, so this cell is an adult huddle's cell or nothing.
                    if (parentOf(s.kind) >= 0 && !skunkIn(parentOf(s.kind), cx, cz)) continue;
                    float sx = 0, sz = 0;
                    siteOf(sp.cellM, sp.salt, cx, cz, &sx, &sz);
                    // A COLONY CELL TRIES A FEW PLACES before it gives up: its
                    // cell is 64 m, and on an island of cliffs and sea the one
                    // hashed point is often in the water or on a slope, which
                    // left whole stretches of the ice with no huddle at all.
                    // The first good one, in a fixed order, so a huddle is in
                    // the same place every time you come back.
                    // -- ...AND SO DOES A BIG ANIMAL'S (user 2026-09-29: "The bear
                    //    and deer seem to be rare when walking through the pine
                    //    forest") -- one hashed point per 45-80 m cell, tested
                    //    with a 3 m body's footprint on Sierra slopes among the
                    //    trunks, wrote whole cells off; with only a handful of
                    //    cells in reach, that was most of the population. Nine
                    //    places, a quarter-cell apart, in a fixed order.
                    const bool bigKind = marchHZ_[s.kind] > kMarchBigHZ;
                    // the cell's order is fixed before the tries move the site
                    const float bigOrd = big ? bigOrder(sp.salt, cx, cz, sx, sz, player) : 0.0f;
                    if (big) {
                        // the cheap questions first: out of reach, or already
                        // beaten on the cell's hash, and no try can change it
                        const float reachM = spawnM + 0.36f * sp.cellM;
                        const float ex0 = sx - player.x, ez0 = sz - player.z;
                        if (ex0 * ex0 + ez0 * ez0 > reachM * reachM) continue;
                        if (bigOrd >= best) continue;
                    }
                    if (colony || bigKind || s.kind == kMarchCrab || grazer(s.kind)) {   // (a beach is a narrow strip: the crab tries nine; a pasture is patchy)
                        static const float kTry[5][2] = {{0, 0}, {14, 0}, {-14, 0}, {0, 14}, {0, -14}};
                        const float q = 0.25f * sp.cellM;
                        const float kBigTry[9][2] = {{0, 0},  {q, 0},  {-q, 0}, {0, q},  {0, -q},
                                                     {q, q},  {-q, q}, {q, -q}, {-q, -q}};
                        bool ok = false;
                        for (int ti = 0; ti < (colony ? 5 : 9); ++ti) {
                            const float *t = colony ? kTry[ti] : kBigTry[ti];
                            const float qx = sx + t[0], qz = sz + t[1];
                            if (wood_ && !(wood_(qx, qz) & marchSiteWoods(s.kind))) continue;
                            const float q0 = ground(qx, qz);
                            const float qs = maxf(maxf(fabsf(ground(qx + 1.0f, qz) - q0),
                                                       fabsf(ground(qx - 1.0f, qz) - q0)),
                                                  maxf(fabsf(ground(qx, qz + 1.0f) - q0),
                                                       fabsf(ground(qx, qz - 1.0f) - q0)));
                            if (qs > kBunnyStepM) continue;
                            if (blocked(qx, qz, q0, marchHX_[s.kind], marchHZ_[s.kind])) continue;
                            sx = qx;
                            sz = qz;
                            ok = true;
                            break;
                        }
                        if (!ok) continue;
                    }
                    const float ex = sx - player.x, ez = sz - player.z;
                    const float d2 = ex * ex + ez * ez;
                    if (d2 > spawnM * spawnM) continue;
                    if (colony && d2 < kColonyMinM * kColonyMinM) continue;
                    const float ord = colony ? colonyOrder(ex, ez, d2)
                                      : big  ? bigOrd
                                             : siteOrder(sp.salt, cx, cz);
                    if (ord >= best) continue;
                    // A COLONY IS NOT BORN IN FRONT OF YOU: nearest-first puts
                    // it at the 30 m floor, in plain view, so outside a jump's
                    // waiver it asks the cone as well (see BirthGate::mayAt).
                    if (colony ? !birth_.mayAt(ex, ez) : !birth_.may(d2)) continue;
                    // -- A BIG ANIMAL IS BORN FAR OFF AND OUT OF SIGHT (user
                    //    2026-09-28: "the new life seems to grow from nothing. it
                    //    expands into size") -- it is drawn whole from its first
                    //    frame (see putSkunk), so it must arrive where nobody is
                    //    looking, and a long way off.
                    if (farRing(s.kind) && !bigUnseen(s.kind, sx, sz, player, ground)) continue;
                    if (marchHold_.within(sx, sz, kKillQuietM, hlo, hhi)) continue;
                    // -- AND IN THE RIGHT WOOD --------------------------------
                    //
                    // The armadillo and the porcupine are the pine's, the mouse
                    // is the birch's, and the skunk is in both. Asked of the
                    // SITE rather than of the animal: a marcher may wander
                    // across the seam afterwards and that is fine -- what would
                    // not be fine is a population that thins out every time one
                    // of them crosses it.
                    if (marchSiteWoods(s.kind) != kWoodAll && wood_ && !(wood_(sx, sz) & marchSiteWoods(s.kind))) continue;
                    // A WALRUS HAULS OUT: only within ~30 m of the water.
                    if (s.kind == kMarchWalrus && !nearWater(sx, sz, 30.0f)) continue;
                    // ...AND THE SWAMP'S TURTLE BASKS AT IT, the cottonmouth
                    // hunts along it (2026-09-30)
                    if (s.kind == kMarchTurtle && !nearWater(sx, sz, 6.0f)) continue;
                    if (s.kind == kMarchCottonmouth && !nearWater(sx, sz, 12.0f)) continue;
                    if (s.kind == kMarchAlligator && !nearWater(sx, sz, kSwimHomeM)) continue;   // see swims
                    // ...AND A BEAVER NEVER LEAVES IT: within 15 m of a lake or a stream.
                    if (s.kind == kMarchBeaver && !nearWater(sx, sz, 15.0f)) continue;
                    const float g0 = ground(sx, sz);
                    const float sl = maxf(maxf(fabsf(ground(sx + 1.0f, sz) - g0),
                                               fabsf(ground(sx - 1.0f, sz) - g0)),
                                          maxf(fabsf(ground(sx, sz + 1.0f) - g0),
                                               fabsf(ground(sx, sz - 1.0f) - g0)));
                    if (sl > kBunnyStepM) continue;
                    if (blocked(sx, sz, g0, marchHX_[s.kind], marchHZ_[s.kind]))
                        continue;   // water included
                    best = ord;
                    bcx = cx;
                    bcz = cz;
                    bx = sx;
                    bz = sz;
                    found = true;
                }
            if (!found) {
                failed[s.kind] = true;
                marchRetryAt_[s.kind] = clock_ + kMarchRetrySec;
                continue;
            }

            const int kind = s.kind;
            // -- BEFORE THE SLOT GOES LIVE ---------------------------------
            //
            // skunkIn scans the LIVE marchers, and this slot is one of them the
            // moment s.live is set -- so with the lookup below the reset it
            // found ITSELF, at the (0,0) March{} had just handed it, and every
            // first-in-cell bird (and every worm) measured its mate from the
            // world origin. It declined only because (0,0) is far away and
            // blocked: a marcher spawning near the origin would have been moved
            // ONTO it. Asked while the slot is still dead, the only thing it
            // can find is a bird that is really there.
            //
            // AND ONLY FOR A SPECIES THAT TAKES TWO. Nothing else can have a
            // cellmate -- skunkClaimed already refused the cell -- so for the
            // other twenty rows this is a scan that can only find the wrong
            // answer.
            if (marchPerCell(kMarchSpec[kind]) > 1 || groupKind(kind) || chaseKind(kind)) {
                // -- ...AND A SECOND FLAMINGO STANDS BESIDE THE FIRST ------------
                //
                // Placed off the PARTNER, not off the cell: siteOf puts one bird
                // anywhere in a cellM box, so two that merely shared a cell could
                // be the width of it apart and would read as two lone birds. See
                // marchPerCell.
                //
                // HASHED ON THE CELL, NOT RANDOM -- v1's own reason, in its own
                // words: "a couple whose spacing re-rolled on every respawn would
                // not be the same couple". The pair stands in the same arrangement
                // every time the wood is walked back into.
                //
                // The offset is under one body length (a flamingo is 1.5 m), which
                // is what "next to each other" has to mean for a bird that size.
                if (const March *mate = skunkIn(kind, bcx, bcz)) {
                    // THE THIRD OF A HUDDLE GOES ROUND THE OTHER SIDE. The
                    // angle is hashed on the cell, so a penguin cell's second
                    // and third birds would otherwise take the SAME offset off
                    // the same first bird and stand inside each other. Turning
                    // it by how many are already here keeps the flamingo's
                    // pair exactly where it always stood (one already here: no
                    // turn) and puts the third 120 degrees on.
                    const int already = skunkCount(kind, bcx, bcz);
                    // A SPIRAL FOR A BIG HUDDLE: the golden angle between each
                    // new bird and the last, and a little further out each time,
                    // so six never stand in one another. The flamingo's second
                    // bird has `already` 1 and gets exactly the offset it always had.
                    const float a = rnd(uint32_t(bcx * 311 + 13), uint32_t(bcz * 313 + 17)) *
                                        6.2831853f +
                                    float(maxi(0, already - 1)) * 2.3999632f;
                    const float rr = kFlamMateLo +
                                     rnd(uint32_t(bcx * 317 + 19), uint32_t(bcz * 331 + 23)) *
                                         (kFlamMateHi - kFlamMateLo) +
                                     0.35f * float(maxi(0, already - 1)) +
                                     // a doe is 1.6 m long: her mate stands a body off
                                     (marchHZ_[kind] > 0.6f ? 1.8f * marchHZ_[kind] : 0.0f);
                    // OFF WHERE THE PARTNER IS, not off where it was born. v1
                    // offsets from the home (lone.hx) because that is what its
                    // census carries; a marcher walks, so at any moment after
                    // the first the home is not the bird. "Next to each other"
                    // is about the birds, so this asks the bird.
                    const float mx = mate->x + cosf(a) * rr, mz = mate->z + sinf(a) * rr;
                    // ...IF THERE IS ROOM FOR IT THERE. A mate shoved into a trunk
                    // or a lake is worse than a lone bird, so the offset is tested
                    // with the same two predicates the site itself passed and
                    // simply declined if it fails.
                    const float mg = ground(mx, mz);
                    if (!blocked(mx, mz, mg, marchHX_[kind], marchHZ_[kind]) &&
                        fabsf(mg - ground(bx, bz)) <= kBunnyStepM) {
                        bx = mx;
                        bz = mz;
                    }
                    if (std::getenv("V2_FLAM_PROBE"))
                        std::printf("[pair] %s cell %d,%d mate(%.2f,%.2f) rr %.2f -> %s\n",
                                    sp.name, bcx, bcz, mate->x, mate->z, rr,
                                    (bx == mx && bz == mz) ? "TOOK" : "DECLINED");
                } else if (std::getenv("V2_FLAM_PROBE")) {
                    std::printf("[pair] %s FIRST in cell %d,%d at (%.2f,%.2f)\n",
                                sp.name, bcx, bcz, bx, bz);
                }
            }
            // -- THE CHICK STANDS AT A PARENT'S FEET, AND SHARES ITS HOME ----
            //
            // Half a metre to a metre off a live adult of this cell, on a
            // bearing hashed from the cell and how many chicks it has -- so
            // the pair do not stand in each other -- and LEASHED TO THE
            // ADULT'S HOME rather than to where it was put down, which is
            // what keeps it in the huddle once everybody starts to mill.
            float homeX = bx, homeZ = bz;
            if (parentOf(kind) >= 0) {
                const int nth = skunkCount(kind, bcx, bcz);
                // AT A DIFFERENT PARENT EACH, so four chicks are spread through
                // the huddle rather than all at the first adult's feet.
                const March *pa = nullptr;
                {
                    int seen = 0;
                    for (const March &m : marchers_)
                        if (m.live && m.kind == parentOf(kind) && m.cx == bcx && m.cz == bcz) {
                            if (!pa || seen == nth) pa = &m;
                            if (seen++ == nth) break;
                        }
                }
                if (pa) {
                    const float a = rnd(uint32_t(bcx * 419 + 7), uint32_t(bcz * 421 + 11)) *
                                        6.2831853f +
                                    float(nth) * 2.4f;
                    // a chick at her feet; a cub a body off its mother's flank
                    const float rr = 0.5f + 0.5f * rnd(uint32_t(bcx * 431 + 3), uint32_t(bcz + nth)) +
                                     (kind == kMarchBearCub ? 2.2f : kind == kMarchGorilla ? 3.0f : kind == kMarchGorillaBaby ? 1.2f : 0.0f);
                    const float cxw = pa->x + cosf(a) * rr, czw = pa->z + sinf(a) * rr;
                    const float cg = ground(cxw, czw);
                    if (!blocked(cxw, czw, cg, marchHX_[kind], marchHZ_[kind])) {
                        bx = cxw;
                        bz = czw;
                    }
                    homeX = pa->sx;
                    homeZ = pa->sz;
                }
            }
            // -- ...ASKED AGAIN OF WHERE IT WILL ACTUALLY STAND (user
            //    2026-09-29: "I saw a deer just appear in front of the player
            //    instantly. this is wrong. it should spawn in naturally") ----
            //
            // The test above passed the cell's SITE, but a doe's partner and a
            // cub are put beside an animal that is alive and has WALKED -- after
            // a kill the survivor is often the deer right in front of you, and
            // the refill stood a whole deer beside it. So a big animal's final
            // spot is tested with the same rule; if it fails, the birth waits.
            if (farRing(kind) && !bigUnseen(kind, bx, bz, player, ground)) {
                failed[kind] = true;
                marchRetryAt_[kind] = clock_ + kMarchRetrySec;
                continue;
            }
            s = March{};
            s.kind = kind;
            s.live = true;
            s.cx = bcx;
            s.cz = bcz;
            s.sx = homeX;
            s.sz = homeZ;
            s.x = bx;
            s.z = bz;
            // ANY BEARING, and it is already where it wants to be facing --
            // a skunk that spent its first second turning out of the direction
            // it was born in would look like it had been put down wrong.
            s.th = rnd(uint32_t(i), 0x5A1u) * 6.2831853f;
            s.thWant = s.th;
            s.g = groundUnder(s.x, s.z, s.th, marchHX_[kind], marchHZ_[kind], ground);
            s.y = s.g;
            s.spd = speed_[kind];
            s.fps = fps_[kind];
            s.frame = rnd(uint32_t(i), 0x5A2u) * float(sp.frames);
            s.whimAt = clock_ + kMarchWhimMin;
            ++born;
            // HER LITTER IS BORN WITH HER (user 2026-10-04: "make sure all bears
            // spawn with atleast 1-3 cubs. never 0") -- see bornLitter
            if (kind == kMarchBear) bornLitter(int(i), ground);
            // ...AND A FLOCK'S ONE ROOSTER IS BORN WITH ITS FIRST HEN (user
            // 2026-10-04: "always put one rooster with the chickens. not more
            // then 1") -- cellCap keeps it to one a flock
            if (kind == kMarchChicken && kMarchSpec[kMarchRooster].count > 0)   // (out: count 0, 2026-10-04)
                bornLitter(int(i), ground, kMarchRooster, 1, 1.4f);
            // ...AND ITS BROOD, at her feet (user 2026-10-04: "a chick that follow
            // the chickens") -- broodSize to a flock, however many hens it has
            if (kind == kMarchChicken && kMarchSpec[kMarchChick].count > 0)
                bornLitter(int(i), ground, kMarchChick, broodSize(s.cx, s.cz), 0.6f);
        }
    }

    // -- A MOTHER BEAR'S 1-3 CUBS, BORN IN THE SAME BREATH AS HER -------------
    // The cubs used to fill on their own passes, each asking bigUnseen of the
    // spot beside her -- and with her in view that failed every time, so a bear
    // you were watching stayed alone, and a cub whose spot was blocked fell back
    // to the cell's far site. Her spot has just passed the unseen test, so hers
    // are put down beside her now: litterSize of them (1-3, never 0), a body off
    // her flank, eight bearings tried before the last stands at her heel.
    template <typename GroundF>
    void bornLitter(int momIdx, const GroundF &ground, int k = kMarchBearCub, int want = -1, float nearM = 2.7f) {
        const March mom = marchers_[size_t(momIdx)];
        if (want < 0) want = litterSize(mom.cx, mom.cz);
        if (march_[k].empty()) return;
        const int lo = marchBase(k), hi = lo + kMarchSpec[k].count;
        const int prevKind = curKind_;
        curKind_ = k;
        for (int j = lo; j < hi; ++j) {
            const int nth = skunkCount(k, mom.cx, mom.cz);
            if (nth >= want) break;
            March &c = marchers_[size_t(j)];
            if (c.live || marchHold_.held(j)) continue;
            float bx = mom.x - sinf(mom.th) * 1.6f, bz = mom.z - cosf(mom.th) * 1.6f;   // at her heel, if nothing else fits
            for (int t = 0; t < 8; ++t) {
                const float a = rnd(uint32_t(mom.cx * 419 + 7), uint32_t(mom.cz * 421 + 11)) * 6.2831853f +
                                float(nth) * 2.4f + float(t) * 0.785398f;
                const float rr = nearM + 0.5f * rnd(uint32_t(mom.cx * 431 + 3), uint32_t(mom.cz + nth));
                const float x = mom.x + cosf(a) * rr, z = mom.z + sinf(a) * rr;
                if (!blocked(x, z, ground(x, z), marchHX_[k], marchHZ_[k])) {
                    bx = x, bz = z;
                    break;
                }
            }
            c = March{};
            c.kind = k;
            c.live = true;
            c.cx = mom.cx;
            c.cz = mom.cz;
            c.sx = mom.sx;
            c.sz = mom.sz;
            c.x = bx;
            c.z = bz;
            c.th = mom.th;
            c.thWant = c.th;
            c.g = groundUnder(c.x, c.z, c.th, marchHX_[k], marchHZ_[k], ground);
            c.y = c.g;
            c.spd = speed_[k];
            c.fps = fps_[k];
            c.frame = rnd(uint32_t(j), 0x5A2u) * float(kMarchSpec[k].frames);
            c.whimAt = clock_ + kMarchWhimMin;
        }
        curKind_ = prevKind;
    }

    // -----------------------------------------------------------------------
    // ONE MARCH.
    //
    // v1's branch, in its own order: the ground first (one number, shared by
    // the lookahead, the step and the servo, so all three agree about where the
    // floor is), then the flee test, then EITHER a blocked turn OR a clear-path
    // decision, then the advance, then the floor.
    // -----------------------------------------------------------------------
    // =======================================================================
    // THE SPIDER MONKEY IN THE TREES (user 2026-10-01: "swinging from tree to
    // tree animations. climbing tree animations. have the group together in 1-3")
    //
    // A spider monkey lives in the crowns. On the ground it is an ordinary
    // marcher (stepSkunk: walks, bounds, sits, eats a banana, drinks); this is
    // the rest of its day, and while it runs stepSkunk is skipped:
    //   kArbToTree  to the foot of a tree -- of its own accord every 15-45 s,
    //               at the bound when you come within its flight
    //   kArbUp      hand over hand up the trunk, face to the bark (kClipClimb),
    //               on the side it came from
    //   kArbPerch   on a branch out in the crown (solidColumnTopBelow finds the
    //               wood or leaf under it): sat looking about or EATING A BANANA,
    //               up on its legs screaming at you when you come close
    //   kArbSwing   BRACHIATING to the next crown 4-13 m off (kClipSwing), away
    //               from you if you are the reason
    //   kArbDown    back down the trunk, the climb played backwards
    // A TROOP KEEPS TOGETHER: the eldest of the cell leads (groupKind's rule);
    // the others go up its tree, swing after it to the tree it swung to, and
    // come down when it does. Trees are the solids the wood already gives the
    // marchers -- any upright trunk with a crown 6 m up (a leaning palm's
    // collider is not over its trunk, so it fails the upright test and is left).
    // =======================================================================
    enum MonkeyArb : int { kArbGround = 0, kArbToTree, kArbUp, kArbPerch, kArbSwing, kArbDown };

    // A climbable tree within r of (x, z), preferring the one nearest `want`
    // (and at least minD from (nx, nz) when that is a swing's start). Out: its
    // trunk centre, foot, top and trunk radius.
    bool monkeyTree(float x, float z, float r, float wantX, float wantZ, float nx, float nz, float minD,
                    float *tcx, float *tcz, float *tb, float *tt, float *tr, const float *skipX = nullptr,
                    const float *skipZ = nullptr, int nSkip = 0) const {
        const std::vector<Solid> &all = solidList();
        float best = 1e30f;
        bool got = false;
        for (uint32_t si : solidsNear(x, z, r)) {
            const Solid &sd = all[si];
            if (sd.standable || sd.toolOnly || !sd.vol || sd.top - sd.baseY < 6.0f) continue;
            const float dx = sd.cx - x, dz = sd.cz - z;
            if (dx * dx + dz * dz > r * r) continue;
            if (sand_ && sand_(sd.cx, sd.cz)) continue;   // a beach palm: no life on the beach (2026-10-02)
            if (minD > 0.0f) {
                const float ex = sd.cx - nx, ez = sd.cz - nz;
                if (ex * ex + ez * ez < minD * minD) continue;
            }
            bool skip = false;
            for (int k = 0; k < nSkip; ++k) skip = skip || (fabsf(sd.cx - skipX[k]) < 0.05f && fabsf(sd.cz - skipZ[k]) < 0.05f);
            if (skip) continue;
            // UPRIGHT: the trunk's own wood over its footprint at a third and at
            // two thirds of the crown's height (a leaning palm leaves its foot)
            const float hgt = sd.top - sd.baseY;
            bool up = true;
            for (float f : {0.33f, 0.6f})
                up = up && (solidAtWorld(sd, sd.cx, sd.baseY + f * hgt, sd.cz, VOXEL_M) ||
                            solidAtWorld(sd, sd.cx + 0.1f, sd.baseY + f * hgt, sd.cz, VOXEL_M) ||
                            solidAtWorld(sd, sd.cx, sd.baseY + f * hgt, sd.cz + 0.1f, VOXEL_M));
            if (!up) continue;
            const float wx = sd.cx - wantX, wz = sd.cz - wantZ;
            const float score = wx * wx + wz * wz;
            if (score < best) {
                best = score, got = true;
                *tcx = sd.cx, *tcz = sd.cz, *tb = sd.baseY, *tt = sd.top;
                *tr = clampf(maxf(sd.hx, sd.hz), 0.12f, 0.9f);
            }
        }
        return got;
    }
    // A branch out in that tree's crown: a few bearings tried, starting at `a`,
    // 1-3.5 m from the trunk; the wood or leaf under the point, in the crown's
    // upper part. Falls back to the trunk's side at 65% of its height.
    void monkeyPerch(March *s, float a) const {
        const std::vector<Solid> &all = solidList();
        const Solid *tree = nullptr;
        for (uint32_t si : solidsNear(s->tcx, s->tcz, 1.0f))
            if (fabsf(all[si].cx - s->tcx) < 0.05f && fabsf(all[si].cz - s->tcz) < 0.05f && all[si].vol) tree = &all[si];
        const float hgt = s->tTop - s->tBase;
        s->px = s->tcx + sinf(a) * (s->tR + 0.3f), s->pz = s->tcz + cosf(a) * (s->tR + 0.3f);
        s->py = s->tBase + 0.65f * hgt;
        if (!tree) return;
        for (int k = 0; k < 8; ++k) {
            const float b = a + float(k) * 0.785f * ((k & 1) ? 1.0f : -1.0f) * float((k + 1) / 2);
            for (float rr : {2.2f, 1.4f, 3.2f}) {
                const float x = s->tcx + sinf(b) * rr, z = s->tcz + cosf(b) * rr;
                float y = 0.0f;
                if (!solidColumnTopBelow(*tree, x, z, s->tTop - 0.8f, VOXEL_M, &y)) continue;
                if (y < s->tBase + 0.45f * hgt) continue;
                s->px = x, s->py = y, s->pz = z;
                return;
            }
        }
    }
    // -- THE HOLDS (user 2026-10-01: "the monkeys climb air when climbing from
    //    tree to tree. improve how the monkey gets from tree to tree") ---------
    // A hold is the UNDERSIDE of wood or leaf -- a solid voxel with air under it --
    // in any tree's own voxels over (x, z), within [lo, hi]; of those, the one
    // nearest `want` (a hand's height over the line). Its face is where a hand goes.
    bool canopyHold(float x, float z, float lo, float hi, float want, float *hy) const {
        const std::vector<Solid> &all = solidList();
        float best = 1e30f, bestD = 1e30f;
        for (uint32_t si : solidsNear(x, z, 0.5f)) {
            const Solid &sd = all[si];
            if (sd.standable || sd.toolOnly || !sd.vol) continue;
            float px = 0.0f, pz = 0.0f;
            solidModelSpace(sd, x, z, &px, &pz);
            const int mx = int(floorf(px / VOXEL_M)), mz = int(floorf(pz / VOXEL_M));
            if (mx < 0 || mz < 0 || mx >= int(sd.msx) || mz >= int(sd.msz)) continue;
            const int y0 = maxi(1, int(floorf((lo - sd.baseY) / VOXEL_M))), y1 = mini(int(sd.vsy) - 1, int(floorf((hi - sd.baseY) / VOXEL_M)));
            for (int my = y0; my <= y1; ++my)
                if (solidVoxel(sd, mx, my, mz) && !solidVoxel(sd, mx, my - 1, mz)) {
                    const float y = sd.baseY + float(my) * VOXEL_M;
                    if (fabsf(y - want) < bestD) bestD = fabsf(y - want), best = y;
                }
        }
        if (best > 1e29f) return false;
        *hy = best;
        return true;
    }
    // THE ROUTE: from (ax, az) to (bx, bz), a hold every arm's reach, each found in
    // the canopy a metre or more over the line between the two seats -- the
    // straight line first, then a little to either side. A gap of one or two holds
    // is a short reach across (their heights interpolated); a wider one is open
    // air and the route is refused. The last hold is the one it pulls itself up
    // onto: (bx, by, bz) becomes the top of that branch.
    bool monkeyRoute(March *s, float ax, float ay, float az, float bx, float by, float bz) const {
        // ANY CLIMBER (2026-10-02: the orangutan too) -- its own reach, and the
        // heights below grown with it from the monkey's (k = 1 for the monkey)
        const mammalgen::Species msp = speciesOf(s->kind);
        const mammalgen::Climber cl = mammalgen::climberOf(msp);
        const float size = mammalgen::sizeOf(msp);
        const float k = cl.gripZ * size / (mammalgen::kMonkeyGripZ * mammalgen::sizeOf(mammalgen::kSpiderMonkey));
        const float step = cl.reach * size;   // the monkey's 1 m: one hand to the next
        const float dx = bx - ax, dz = bz - az, L = sqrtf(dx * dx + dz * dz);
        const int n = mini(March::kMaxHolds, maxi(3, int(L / step + 0.5f) + 1));
        if (L / float(n - 1) > step * 1.35f) return false;   // too far for the holds we can keep
        const float sx = -dz / maxf(L, 1e-3f), sz = dx / maxf(L, 1e-3f);   // across the line
        bool found[March::kMaxHolds] = {};
        int miss = 0, run = 0;
        // THE HOLDS FOLLOW ONE ANOTHER, NOT THE STRAIGHT LINE. Each is looked for
        // round the last one's height -- a reach up of at most 1.7 m, a drop of up
        // to 3.5 -- drawn toward the line between the seats, so the hand-line
        // climbs or falls through the crowns as they come instead of being
        // refused for a branch that sits 2-4 m above the line (2026-10-01: every
        // refusal was a rise).
        float lvl = ay + 1.3f * k;
        for (int q = 0; q < n; ++q) {
            const float t = float(q) / float(n - 1);
            const float x = ax + dx * t, z = az + dz * t, yb = ay + (by - ay) * t;
            const float want = lvl + clampf(yb + 1.3f * k - lvl, -1.0f * k, 0.8f * k);
            float hy = 0.0f;
            for (float off : {0.0f, 0.5f, -0.5f, 1.0f, -1.0f})
                // in the crown round the seats' line: a spider monkey travels THROUGH the canopy
                if (canopyHold(x + sx * off, z + sz * off, lvl - 3.5f * k, lvl + 1.7f * k, want, &hy)) {
                    s->holdX[q] = x + sx * off, s->holdZ[q] = z + sz * off, s->holdY[q] = hy;
                    found[q] = true;
                    lvl = hy;
                    break;
                }
            if (found[q]) run = 0;
            else if (++run > 2 || q == 0 || q == n - 1) {   // open air, or no hold at either end
                static const bool watch = std::getenv("V2_MONKEY_WATCH") != nullptr;
                if (watch) std::printf("MONKEY route refused: no hold at %d of %d (%.1f m)\n", q, n, double(L));
                return false;
            }
            miss += !found[q];
        }
        // the gaps: a reach across, at the height between their neighbours
        for (int q = 1; q < n - 1; ++q) {
            if (found[q]) continue;
            int a = q - 1, b = q + 1;
            while (!found[b]) ++b;
            const float t = float(q - a) / float(b - a);
            const float x = ax + dx * float(q) / float(n - 1), z = az + dz * float(q) / float(n - 1);
            s->holdX[q] = x, s->holdZ[q] = z, s->holdY[q] = s->holdY[a] + (s->holdY[b] - s->holdY[a]) * t;
        }
        // no hold far higher than the last: a hand reaches about 1.8 m; a drop of up to 4 m is a spider monkey's ordinary leap down
        for (int j = 1; j < n; ++j)
            if (s->holdY[j] - s->holdY[j - 1] > 1.8f * k || s->holdY[j - 1] - s->holdY[j] > 4.0f * k) {
                static const bool watchRef = std::getenv("V2_MONKEY_WATCH") != nullptr;
                if (watchRef) std::printf("MONKEY route refused: hold %d is %+.1f m from the last" "%c", j, double(s->holdY[j] - s->holdY[j - 1]), 10);
                return false;
            }
        s->nHold = uint8_t(n);
        s->prog = 0.0f;
        (void)miss;
        return true;
    }

    // The model's box centre for a point of the monkey's own (its grid y, own
    // metres) to stand at (x, z) facing heading th -- see poseOf: the box is
    // centred at s->x/z, the nose at grid y = 0 forward.
    static void monkeyPlace(March *s, float x, float z, float th, float gridY) {
        const mammalgen::Species msp = speciesOf(s->kind);
        const float size = mammalgen::sizeOf(msp);
        const float back = (0.5f * mammalgen::climberOf(msp).gy - gridY) * size;
        s->th = s->thWant = th;
        s->x = x - sinf(th) * back;
        s->z = z - cosf(th) * back;
    }
    void monkeyClip(March *s, int c, float dt, float rate) {
        if (s->clip != c) s->clip = c, s->cf = 0.0f, s->clipAt = clock_;
        const int n = int(clips_[s->kind][c].size());
        if (n <= 0) return;
        const mammalgen::ClipSpec cs = clipSpec_[s->kind][c];
        float f = s->cf + dt * cs.fps * rate;
        if (c == kClipAlert && cs.loopFrom > 0 && f >= float(n)) f = float(cs.loopFrom) + fmodf(f - float(cs.loopFrom), float(n - cs.loopFrom));
        s->cf = fmodf(fmodf(f, float(n)) + float(n), float(n));
    }

    template <typename GroundF>
    bool monkeyStep(March *s, uint32_t i, float dt, const Vec3 &player, const GroundF &ground) {
        // ANY CLIMBER: the spider monkey, and (2026-10-02) the orangutan with its own numbers
        const mammalgen::Species msp = speciesOf(s->kind);
        const mammalgen::Climber cl = mammalgen::climberOf(msp);
        const int mk = s->kind;
        const float size = mammalgen::sizeOf(msp);
        const MarchSpec &sp = kMarchSpec[mk];
        const float dpx = player.x - s->x, dpz = player.z - s->z;
        const float dp = sqrtf(dpx * dpx + dpz * dpz + (player.y - s->y) * (player.y - s->y));
        const bool nearYou = !gLifeIgnoresPlayer && dp < sp.fleeInM;
        auto mrnd = [&](uint32_t salt) { return hashUnit(0xA7E1u + salt, hashU32(i * 7919u + 13u, uint32_t(clock_ * 7.0f))); };
        // THE TROOP'S LEADER: the eldest of the cell (null: it is the leader)
        const March *lead = nullptr;
        for (const March &o : marchers_)
            if (o.live && o.kind == mk && o.cx == s->cx && o.cz == s->cz && o.dying < 0.0f && (!lead || o.age > lead->age))
                lead = &o;
        if (lead == s) lead = nullptr;
        // V2_MONKEY_WATCH=1: each monkey's state, once a second (the only way to see
        // the trees headless)
        static const bool watch = std::getenv("V2_MONKEY_WATCH") != nullptr;
        if (watch && int(clock_) != int(clock_ - dt)) {
            static const char *kArbN[] = {"ground", "to-tree", "up", "perch", "swing", "down"};
            std::printf("MONKEY %u arb %-7s clip %d y %.1f above-foot %.1f tree %.0f,%.0f lead %s\n", i, kArbN[s->arb % 6], s->clip,
                        double(s->y), double(s->y - s->tBase), double(s->tcx), double(s->tcz), lead ? "follow" : "LEAD");
        }
        const float climbV = cl.climbPerCycle * size * clipSpec_[mk][kClipClimb].fps / 16.0f;
        // a troop's members take branches round the crown from each other, not one seat
        const float spread = float(i % 5u) * 1.26f;
        // THE ORANGUTAN LIVES UP THERE ("the largest truly arboreal ape ... rarely
        // comes down"): short spells on the ground, long sits in the crowns
        const bool ape = mk == kMarchOrangutan;
        auto startPerch = [&](float a) {
            monkeyPerch(s, a + spread);
            s->arb = kArbPerch;
            s->arbUntil = clock_ + (ape ? 25.0f + 40.0f * mrnd(1) : 8.0f + 18.0f * mrnd(1));
            s->perchAct = mrnd(2) < 0.55f ? kClipGraze : kClipIdle;   // most perches are a meal
            s->alertT = 0.0f;
        };
        auto down = [&]() { s->arb = kArbDown; };
        switch (s->arb) {
            case kArbGround: {
                // up a tree when you come close, after its leader, or of its own accord
                const bool follow = lead && lead->arb >= kArbToTree && lead->arb != kArbDown;
                if (s->arbUntil <= 0.0f) s->arbUntil = clock_ + (ape ? 1.5f + 4.0f * mrnd(3) : 4.0f + 10.0f * mrnd(3));
                if (!nearYou && !follow && clock_ < s->arbUntil) return false;
                float wantX = s->x, wantZ = s->z;
                if (follow) wantX = lead->tcx, wantZ = lead->tcz;
                else if (nearYou) wantX = s->x - dpx * 0.3f, wantZ = s->z - dpz * 0.3f;   // away from you
                if (!monkeyTree(s->x, s->z, follow ? 40.0f : 28.0f, wantX, wantZ, 0.0f, 0.0f, 0.0f, &s->tcx, &s->tcz, &s->tBase, &s->tTop,
                                &s->tR)) {
                    s->arbUntil = clock_ + 8.0f;   // nowhere to climb: an ordinary walk for a while
                    return false;
                }
                s->arb = kArbToTree;
                [[fallthrough]];
            }
            case kArbToTree: {
                const float dx = s->tcx - s->x, dz = s->tcz - s->z, d = sqrtf(dx * dx + dz * dz);
                const float reach = s->tR + 0.35f;
                if (d <= reach + 0.9f) {
                    s->ux = d > 1e-3f ? -dx / d : 0.0f, s->uz = d > 1e-3f ? -dz / d : 1.0f;
                    s->y = maxf(s->y, s->tBase);
                    s->arb = kArbUp;
                    return true;
                }
                const bool run = nearYou || (lead && lead->arb >= kArbUp);
                const float v = run ? fleeSpeed_[mk] : speed_[mk] * 1.3f;
                const float step = minf(d - reach, v * dt);
                s->th = s->thWant = atan2f(dx, dz);
                s->x += dx / d * step, s->z += dz / d * step;
                s->y = ground(s->x, s->z);
                s->spd = v;
                if (run) monkeyClip(s, kClipRun, dt, 1.0f);
                else {
                    s->clip = kClipWalk;
                    const int n = int(march_[mk].size());
                    if (n > 0) s->frame = fmodf(s->frame + dt * fps_[mk] * 1.3f, float(n));
                }
                return true;
            }
            case kArbUp:
            case kArbDown: {
                const bool up = s->arb == kArbUp;
                if (up && s->py <= s->tBase) startPerch(atan2f(s->ux, s->uz)), s->arb = kArbUp;   // the perch it is climbing to
                s->y += (up ? climbV : -climbV) * dt;
                // face to the bark, on its own side of the trunk
                const float cx = s->tcx + s->ux * (s->tR + 0.04f), cz = s->tcz + s->uz * (s->tR + 0.04f);
                monkeyPlace(s, cx, cz, atan2f(-s->ux, -s->uz), cl.contactY);
                monkeyClip(s, kClipClimb, dt, up ? 1.0f : -1.0f);
                if (up && s->y >= s->py - 0.4f) {
                    s->arb = kArbPerch;
                    s->y = s->py;
                } else if (!up) {
                    const float g = ground(cx, cz);
                    if (s->y <= g) {
                        s->y = g;
                        s->arb = kArbGround;
                        s->arbUntil = clock_ + (ape ? 6.0f + 10.0f * mrnd(4) : 15.0f + 30.0f * mrnd(4));
                        s->clip = kClipWalk;
                        s->restT = 2.0f + 4.0f * mrnd(5);   // a sit on the ground first
                        s->act = mrnd(6) < 0.5f ? kClipGraze : kClipIdle;
                        s->py = s->tBase;                   // no perch picked yet for the next climb
                        s->alertT = 0.0f;
                    }
                }
                return true;
            }
            case kArbPerch: {
                s->y = s->py;
                // facing out of the crown, or at you
                const float ox = s->px - s->tcx, oz = s->pz - s->tcz;
                float pth = (ox * ox + oz * oz > 1e-4f) ? atan2f(ox, oz) : s->th;
                if (nearYou) pth = atan2f(dpx, dpz);
                monkeyPlace(s, s->px, s->pz, pth, cl.sitY);
                if (nearYou && dp < sp.fleeInM * 0.7f && s->alertT <= 0.0f && clock_ > s->alertCool) {
                    s->alertT = 3.0f, s->alertCool = clock_ + 9.0f;   // up on its legs, screaming at you
                }
                if (s->alertT > 0.0f) {
                    s->alertT -= dt;
                    monkeyClip(s, kClipAlert, dt, 1.0f);
                    if (s->alertT <= 0.0f) s->arbUntil = clock_;      // ...then off through the trees
                    return true;
                }
                monkeyClip(s, s->perchAct, dt, 1.0f);
                // the troop: where the leader went
                bool goDown = false, toLead = false;
                if (lead) {
                    if (lead->arb == kArbGround || lead->arb == kArbDown) goDown = true;
                    else if (lead->arb == kArbPerch || lead->arb == kArbSwing) {
                        const float lx = lead->arb == kArbSwing ? lead->ncx : lead->tcx, lz = lead->arb == kArbSwing ? lead->ncz : lead->tcz;
                        toLead = fabsf(lx - s->tcx) > 0.05f || fabsf(lz - s->tcz) > 0.05f;
                    }
                }
                if (!goDown && !toLead && clock_ < s->arbUntil) return true;
                if (goDown) {
                    down();
                    return true;
                }
                // ON: to the next crown -- the leader's, away from you, or one of its own choosing
                float nwX = s->tcx + sinf(mrnd(7) * 6.283f) * 8.0f, nwZ = s->tcz + cosf(mrnd(7) * 6.283f) * 8.0f;
                if (toLead) nwX = lead->arb == kArbSwing ? lead->ncx : lead->tcx, nwZ = lead->arb == kArbSwing ? lead->ncz : lead->tcz;
                else if (nearYou) nwX = s->tcx - dpx * 2.0f, nwZ = s->tcz - dpz * 2.0f;
                // ...but not off its own ground: back toward the site past 45 m
                const float hx = s->tcx - s->sx, hz = s->tcz - s->sz;
                if (!toLead && hx * hx + hz * hz > 45.0f * 45.0f) nwX = s->sx, nwZ = s->sz;
                const bool roam = toLead || nearYou || mrnd(8) < 0.7f;
                // ...BY A ROUTE OF REAL HOLDS (monkeyRoute): up to three candidate crowns,
                // the first one the canopy actually reaches -- never across open air
                bool routed = false;
                float skX[5], skZ[5];
                for (int tries = 0; roam && !routed && tries < 5; ++tries) {
                    if (!monkeyTree(s->tcx, s->tcz, toLead ? 16.0f : 13.0f, nwX, nwZ, s->tcx, s->tcz, 3.5f, &s->ncx, &s->ncz,
                                    &s->nBase, &s->nTop, &s->nR, skX, skZ, tries))
                        break;
                    skX[tries] = s->ncx, skZ[tries] = s->ncz;
                    // the far tree's seat, on the near side of its crown
                    const float px0 = s->px, py0 = s->py, pz0 = s->pz;
                    const float tcx0 = s->tcx, tcz0 = s->tcz, tb0 = s->tBase, tt0 = s->tTop, tr0 = s->tR;
                    s->tcx = s->ncx, s->tcz = s->ncz, s->tBase = s->nBase, s->tTop = s->nTop, s->tR = s->nR;
                    monkeyPerch(s, atan2f(px0 - s->ncx, pz0 - s->ncz) + 0.6f * spread);
                    const float bx = s->px, by = s->py, bz = s->pz;
                    s->tcx = tcx0, s->tcz = tcz0, s->tBase = tb0, s->tTop = tt0, s->tR = tr0;
                    s->px = px0, s->py = py0, s->pz = pz0;
                    if (!monkeyRoute(s, s->px, s->py, s->pz, bx, by, bz)) continue;
                    s->ax = s->px, s->ay = s->py, s->az = s->pz;
                    s->bx = bx, s->by = by, s->bz = bz;
                    routed = true;
                }
                {
                    static const bool watchLeave = std::getenv("V2_MONKEY_WATCH") != nullptr;
                    if (watchLeave && roam) std::printf("MONKEY %u leaves its tree: %s" "%c", i, routed ? "a route" : "no route -- down", 10);
                }
                if (routed) {
                    s->arbT = 0.0f;
                    s->arb = kArbSwing;
                } else if (roam || mrnd(9) < 0.5f) {
                    down();
                } else {
                    s->arbUntil = clock_ + 6.0f + 10.0f * mrnd(10);
                    s->perchAct = s->perchAct == kClipGraze ? kClipIdle : kClipGraze;
                }
                return true;
            }
            case kArbSwing: {
                // HAND OVER HAND, HOLD TO HOLD: each half cycle of the clip is one
                // hold -- the gripping hand pinned to that branch's underside while
                // the body swings forward under it and the free hand reaches the next.
                // The model is placed so the clip's own hold point (monkeySwingHoldY)
                // sits on the hold; its height eases to the next hold's over the half.
                const float holdsPerSec = 2.0f * clipSpec_[mk][kClipSwing].fps / 16.0f;
                s->prog += dt * holdsPerSec;
                const int n = int(s->nHold);
                const int k = mini(n - 2, int(floorf(s->prog)));
                const float t = clampf(s->prog - float(k), 0.0f, 1.0f);
                const float hdx = s->holdX[k + 1] - s->holdX[k], hdz = s->holdZ[k + 1] - s->holdZ[k];
                const float sth = (hdx * hdx + hdz * hdz > 1e-4f) ? atan2f(hdx, hdz) : s->th;
                monkeyPlace(s, s->holdX[k], s->holdZ[k], sth, cl.holdY(t));
                const float e = t * t * (3.0f - 2.0f * t);
                s->y = s->holdY[k] + (s->holdY[k + 1] - s->holdY[k]) * e - cl.gripZ * size;
                // the clip in step with the holds: frame 0..7 the left hand's hold, 8..15 the right's
                if (s->clip != kClipSwing) s->clip = kClipSwing, s->clipAt = clock_;
                s->cf = float((k & 1) * 8) + t * 7.999f;
                const float u = s->prog >= float(n - 1) ? 1.0f : 0.0f;
                if (u >= 1.0f) {
                    // UP ONTO THE LAST HOLD'S BRANCH: the seat is the top of the wood it hung from
                    float top = 0.0f;
                    const float lx = s->holdX[n - 1], lz = s->holdZ[n - 1];
                    for (uint32_t si : solidsNear(lx, lz, 0.5f)) {
                        const Solid &sd = solidList()[si];
                        if (sd.standable || sd.toolOnly || !sd.vol) continue;
                        float yy = 0.0f;
                        if (solidColumnTopBelow(sd, lx, lz, s->holdY[n - 1] + 1.2f, VOXEL_M, &yy)) top = maxf(top, yy);
                    }
                    if (top > s->holdY[n - 1]) s->bx = lx, s->by = top, s->bz = lz;
                    s->tcx = s->ncx, s->tcz = s->ncz, s->tBase = s->nBase, s->tTop = s->nTop, s->tR = s->nR;
                    s->px = s->bx, s->py = s->by, s->pz = s->bz;
                    s->ux = s->px - s->tcx, s->uz = s->pz - s->tcz;
                    const float l = sqrtf(s->ux * s->ux + s->uz * s->uz);
                    s->ux = l > 1e-3f ? s->ux / l : 0.0f, s->uz = l > 1e-3f ? s->uz / l : 1.0f;
                    s->arb = kArbPerch;
                    s->arbUntil = clock_ + (nearYou ? 1.5f : ape ? 15.0f + 30.0f * mrnd(11) : 6.0f + 14.0f * mrnd(11));
                    s->perchAct = mrnd(12) < 0.55f ? kClipGraze : kClipIdle;
                }
                return true;
            }
            default: s->arb = kArbGround; return false;
        }
    }

    template <typename GroundF>
    void stepSkunk(March *s, uint32_t i, float dt, const Vec3 &player, const GroundF &ground) {
        if ((s->kind == kMarchMonkey || s->kind == kMarchOrangutan) && monkeyStep(s, i, dt, player, ground)) return;
        const MarchSpec &sp = kMarchSpec[s->kind];
        // A PROVOKED ANIMAL FOLLOWS YOU ONTO THE SAND -- see sandOk_. Held for
        // this step only, and put back however the step leaves.
        sandOk_ = s->angryUntil > clock_;
        curKind_ = s->kind;
        struct SandBack {
            bool &b;
            ~SandBack() { b = false; }
        } sandBack{sandOk_};
        // ...AND A SWIMMER INTO THE WATER -- see swims(). Same hold, same reset.
        wetOk_ = swims(s->kind);
        SandBack wetBack{wetOk_};
        const float hx = marchHX_[s->kind], hz = marchHZ_[s->kind];
        // -- AND IF IT IS A HUNTER, HAS IT REACHED YOU -------------------
        //
        // (user 2026-09-19: "have the cobra attack the player".)
        //
        // THE REACH IS THE ANIMAL'S OWN SIZE PLUS THE PLAYER'S, and v1's note
        // is the reason it is not a constant: it tried 2.2 and then 6.5, and
        // both simply excluded the cobra -- a 19-segment snake's bulk holds its
        // CENTRE further out than a scorpion's, so a single pair of numbers
        // covers one animal and locks the other out. Measured there: the
        // scorpion sits 4.7 voxels off at contact and the cobra 12.2.
        //
        // AND IT KEEPS BITING ON THE COOLDOWN while you stand in it, which is
        // the point of testing every frame rather than on an approach edge: a
        // creature CIRCLING at contact range goes on being in contact.
        const bool angry = s->angryUntil > clock_;
        // -- THE BITE IS AT THE MOUTH (user 2026-09-29: "make the attacking
        //    mechanism on the predator life more accurate to hit the player") --
        // The reach used to be a circle round the body's CENTRE, as wide as the
        // animal was long: an alligator bit with its tail and a charging bear
        // could pass you at a metre and a half without the circle ever lining
        // up with where it was heading. Now it is the JAWS -- the front of the
        // body, where it is facing -- or you pressed against its flank.
        const bool hunting = (sp.hunts || angry) && sp.bite > 0 && !gLifeIgnoresPlayer;
        const float mouthX = s->x + sinf(s->th) * hz * 0.9f, mouthZ = s->z + cosf(s->th) * hz * 0.9f;
        const float mdx = mouthX - player.x, mdz = mouthZ - player.z;
        const float mouthD2 = mdx * mdx + mdz * mdz;
        const float jaw = kMarchBiteM + 0.25f * hx;   // a wide head reaches a little wider
        if (hunting && clock_ > s->biteAt) {
            const float bx = s->x - player.x, bz = s->z - player.z;
            const float flank = hx + kMarchBiteM * 0.6f;
            if ((mouthD2 < jaw * jaw || bx * bx + bz * bz < flank * flank) &&
                fabsf(player.y - s->y) < kMarchBiteRiseM) {
                s->biteAt = clock_ + kMarchBiteCool;
                // THE WORST ONE THIS FRAME, not the sum: standing in a nest
                // must cost a bite, not four of them at once. maxi rather than
                // an assignment so a scorpion cannot overwrite a cobra.
                if (sp.bite > bite_) biteBy_ = sp.name;
                bite_ = maxi(bite_, sp.bite);
            }
        }
        s->g = groundUnder(s->x, s->z, s->th, hx, hz, ground);

        // -- IT BREAKS WHEN YOU GET CLOSE, AND THE TWO RADII ARE WHY IT DOES
        //    NOT FLICKER AT THE RIM. A sphere, with your own height in it.
        const float px = s->x - player.x, py = player.y - s->y, pz = s->z - player.z;
        const float d2 = px * px + py * py + pz * pz;
        // V2_MARCH_FLEE_MUL widens every sphere -- a TEST knob, so a headless
        // run can watch the alert and the flight without walking up to anything.
        static const float kFleeMul = std::getenv("V2_MARCH_FLEE_MUL") ? float(std::atof(std::getenv("V2_MARCH_FLEE_MUL"))) : 1.0f;
        const float rr = (s->spooked ? sp.fleeOutM : sp.fleeInM) * kFleeMul;
        s->spooked = !gLifeIgnoresPlayer && d2 < rr * rr;   // (cinema: unseen -- see gLifeIgnoresPlayer)
        // ...OR IT HAS JUST BEEN HIT, from however far off (user 2026-09-28:
        // "if a deer is shot by an arrow, have it run away"). Spooked, not only
        // fleeing, so the herd's alarm goes with it.
        if (clock_ < s->woundedUntil) s->spooked = true;
        s->flee = s->spooked;
        // -- THE NEUTRAL BEAR: it notices you and does not run; provoked, it
        //    comes for you (user 2026-09-28) -- see provoke() ------------------
        if (angry) {
            s->spooked = s->flee = !gLifeIgnoresPlayer && d2 < kBearChaseM * kBearChaseM;
            if (!s->flee) s->angryUntil = 0.0f;   // you got away
        } else if (neutral(s->kind)) {
            s->flee = false;
        }
        // THE DEER AND THE BEAR: the herd's alarm, the alert, thirst.
        const bool rich = hasClips(s->kind);
        if (rich) behave(s, i, dt, px, pz);
        // -- THE PORCUPINE'S QUILLS (user 2026-09-29: "when the porcupine puffs
        //    up, damage the player if the player is touching the porcupine") --
        // While its quills are up (the alert) a player touching it -- inside
        // its own body plus a player's width, on its level -- is hurt, on the
        // bite cooldown, through the same channel a bite takes.
        if (s->kind == kMarchPorcupine && s->alertT > 0.0f && !gLifeIgnoresPlayer && clock_ > s->biteAt &&
            s->dying < 0.0f) {
            const float touch = maxf(hx, hz) * 0.9f + 0.40f;
            if (px * px + pz * pz < touch * touch && fabsf(py) < 1.2f) {
                constexpr int kQuill = 3;   // a heart and a half
                if (kQuill > bite_) biteBy_ = "porcupine";
                bite_ = maxi(bite_, kQuill);
                s->biteAt = clock_ + kMarchBiteCool;
            }
        }
        // -- THE CRAB PINCHES (user 2026-10-02: "if the player touches the crab, it
        //    causes 1 damage") -- the porcupine's touch, always on: half a heart, on
        //    the bite cooldown, through the same channel a bite takes.
        if (s->kind == kMarchCrab && !gLifeIgnoresPlayer && clock_ > s->biteAt && s->dying < 0.0f) {
            const float touch = maxf(hx, hz) * 0.9f + 0.40f;
            if (px * px + pz * pz < touch * touch && fabsf(py) < 1.0f) {
                constexpr int kPinch = 1;
                if (kPinch > bite_) biteBy_ = "crab";
                bite_ = maxi(bite_, kPinch);
                s->biteAt = clock_ + kMarchBiteCool;
            }
        }
        // -- THE ARMADILLO SHUTS UP SHOP (user 2026-09-29: "animate the
        //    armadillo closing up its shell when the player gets near to
        //    protect itself") ----------------------------------------------
        // Near you it does not run: it curls (the alert's closing frames) and
        // STAYS shut -- the alert held on its hold frame -- for as long as you
        // are there; once you go, the clock runs down through the opening
        // frames and it walks off.
        if (s->kind == kMarchArmadillo && s->spooked && s->dying < 0.0f) {
            const mammalgen::ClipSpec cs = clipSpec_[s->kind][kClipAlert];
            const float openSec = (cs.fps > 0.0f && cs.down > 0) ? float(cs.frames - cs.down) / cs.fps : 0.6f;
            s->alertT = maxf(s->alertT, openSec + 0.3f);
            s->flee = false;
            s->restT = 0.0f;
        }

        // -- AND A FORAGE ENDS THE MOMENT YOU DO -- see MarchSpec::rest ------
        //
        // BEFORE THE COUNTDOWN AND BEFORE THE THINK, so a startled animal is
        // moving on the same frame it notices you. An animal that finishes
        // nosing at the ground before it runs is not a shy animal, it is a
        // broken one -- and the flee state is already hysteretic, so this can
        // neither chatter nor hold it still on the rim.
        if (s->flee) s->restT = 0.0f;
        s->restT = maxf(0.0f, s->restT - dt);
        // -- THE SKUNK'S GAS (user 2026-09-29: "make skunks 'fart' or gas") ---
        // THE SPRAY at the end of its warning, from the rump -- which a skunk
        // brings round in a U so the spray goes AT you, as a real one does --
        // and now and then, walking about, THE PUFF. Handed to the app as
        // events (gasEvents), which render/gas.h draws.
        // V2_SKUNK_GAS_SEC=t puffs every t seconds -- a TEST knob.
        if (s->kind == kMarchSkunk && s->dying < 0.0f) {
            const float hzs = marchHZ_[s->kind];
            const Vec3 rump(s->x - sinf(s->th) * hzs * 0.9f, s->y + 0.28f, s->z - cosf(s->th) * hzs * 0.9f);
            if (s->gasDue && s->alertT > 0.0f && s->alertT < 1.0f) {
                gasEv_.push_back({rump, player.x - rump.x, player.z - rump.z, 28, 1.0f});
                s->gasDue = false;
            }
            static const float kGasSec = std::getenv("V2_SKUNK_GAS_SEC") ? float(std::atof(std::getenv("V2_SKUNK_GAS_SEC"))) : 0.0f;
            const float next = kGasSec > 0.0f ? kGasSec : 25.0f + 45.0f * rnd(i, 0x6A5u);
            if (s->gasAt == 0.0f) s->gasAt = clock_ + (kGasSec > 0.0f ? kGasSec : 10.0f + 40.0f * rnd(i, 0x6A6u));
            if (clock_ > s->gasAt && s->alertT <= 0.0f) {
                gasEv_.push_back({rump, -sinf(s->th), -cosf(s->th), 4 + int(3.0f * rnd(i, 0x6A7u)), 0.25f});
                s->gasAt = clock_ + next;
            }
        }
        // How far it could walk down a bearing before something stopped it --
        // the RABBIT'S OWN WHISKER, so the two animals cannot disagree about
        // what a boulder or a lake is.
        // A LONG BODY IS ASKED AT ITS CHEST -- see clearNose.
        const bool big = hz > kMarchBigHZ;
        // ...AND ANOTHER ANIMAL IS IN THE WAY LIKE A TRUNK IS (user 2026-09-29:
        // "dont let life clip into each other. they should have hitboxes for
        // each other") -- see bodyAhead.
        gatherBodies(int(i), s->x, s->z);
        auto reach = [&](float t) {
            const float r = big ? clearNose(*s, t, hx, hz, kMarchLookM, ground, true)
                                : clearAhead(s->x, s->z, s->g, t, hx, hz, kMarchLookM, ground);
            return minf(r, bodyAhead(s->x, s->z, t, hx, hz, kMarchLookM));
        };
        const float ahead = reach(s->th);

        // -- WHAT IT WOULD LIKE TO DO, RE-ASKED ON A CLOCK ------------------
        //
        // v1's whim window, and the clock is what makes this an animal with an
        // intention rather than a servo: a marcher picks a direction and then
        // walks in it for a second or two, whatever the ground in front of it
        // is doing. It re-asks EARLY when the way ahead closes, because an
        // intention that walks you into a trunk is not one worth keeping.
        // (NOT WHILE ALERT: a frozen deer or a reared bear is facing you, and
        // that is its whole intention until the clock runs out -- see behave.)
        const bool landed = marchOldTurn() || fabsf(angleTo(s->thWant - s->th)) < kMarchArriveRad;
        if (s->alertT <= 0.0f && clock_ > s->holdAt &&
            (clock_ > s->whimAt || (ahead < kMarchStepClearM && landed))) {
            s->holdAt = clock_ + kMarchThinkCool;
            s->whimAt =
                clock_ + kMarchWhimMin + rnd(i, 0x5A3u) * (kMarchWhimMax - kMarchWhimMin);

            // -- OR IT STOPS AND HAS A LOOK ROUND -- see MarchSpec::rest ----
            //
            // ROLLED HERE rather than on its own clock, because this is
            // already the one place this animal makes a decision, and a
            // second timer would let a forage begin in the middle of a turn.
            // It keeps the heading it has: a rest is the absence of a new
            // intention, not an intention to stand a particular way.
            //
            // NOT WHEN IT IS BOXED IN OR HEADING HOME. A marcher that stopped
            // because the way ahead closed would stand against the trunk that
            // closed it until kMarchStuckSec gave its slot away, and one that
            // stopped over its leash would drift out of its own cell one
            // forage at a time. Both of those are a think that HAS to turn.
            //
            // AND IT FALLS THROUGH RATHER THAN RETURNING. Everything below
            // this block still has to run for a standing animal: the floor is
            // last and unconditional for the reason its own note gives, and a
            // marcher that skipped it for the two seconds it stood still would
            // sink into rising ground and then pop out of it.
            const float lx0 = s->x - s->sx, lz0 = s->z - s->sz;
            const bool mustTurn = s->flee || ahead < kMarchStepClearM ||
                                  lx0 * lx0 + lz0 * lz0 > marchLeash(sp) * marchLeash(sp);
            // NOT WHILE ALREADY RESTING -- the guard the note on
            // MarchSpec::rest asked for. Without it the think re-rolls every
            // 1-1.6 s during a 2-4 s rest and chains them, which is how the
            // skunk once stood still for the rest of a session.
            // THIRST FIRST: at the water it drinks, short of it it walks there.
            const bool drink = rich && !s->flee && s->restT <= 0.0f && thirstThink(s, i, hz);
            // ...SCALED BY THE HOUR (see marchActivity): awake, it stops less and
            // moves on sooner; drowsy, it stops more and stands longer.
            const float act = marchActivity(s->kind, gDayHour);
            const float restP = sp.rest * clampf(1.6f - act, 0.4f, 1.6f);
            const bool forage = !drink && !mustTurn && sp.rest > 0.0f && s->restT <= 0.0f &&
                                rnd(i, 0x5A7u) < restP;
            if (forage) {
                s->restT = kMarchRestMin + rnd(i, 0x5A8u) * (kMarchRestMax - kMarchRestMin);
                if (rich) chooseAct(s, i);   // graze, or stand and look about
                s->restT *= clampf(1.7f - act, 0.6f, 1.8f);
            }

            float want = s->th;
            if (drink) {
                // thirstThink turned it to the water; nothing else to decide
                s->boxed = false;
            } else if (!marchOldTurn() && s->restT > 0.0f && !s->flee && !s->play && !s->follow) {
                // ALREADY RESTING: it stays as it stands. This is the swivel
                // V2_DEER_WATCH caught -- the wander below re-rolled the
                // heading of a grazing deer every whim.
                s->thWant = s->th;
                s->boxed = false;
            } else if (forage) {
                // IT KEEPS THE HEADING IT HAS. A rest is the absence of a new
                // intention, not an intention to stand a particular way -- and
                // pointing thWant at th is what stops the turn below running
                // while the body is stopped, which would read as an animal
                // spinning on the spot.
                s->thWant = s->th;
                // ...AND IT IS NOT WEDGED. `boxed` feeds the stuck clock that
                // gives a slot away after kMarchStuckSec, and mustTurn already
                // proved the ground ahead is open, so leaving a stale true
                // here would hand the slot back mid-forage.
                s->boxed = false;
            } else {
            const float lx = s->x - s->sx, lz = s->z - s->sz;
            if (s->flee) {
                // Directly away, with a little scatter -- the rabbit's own
                // line, so two startled together do not leave along one.
                //
                // ...OR DIRECTLY AT YOU, WHICH IS THE SAME LINE NEGATED. See
                // MarchSpec::hunts: px/pz point from the player to the animal,
                // so away is atan2(px, pz) and toward is its opposite. The
                // scatter stays -- two cobras converging along one exact
                // bearing look like one animal drawn twice.
                want = ((sp.hunts || angry) ? atan2f(-px, -pz) : atan2f(px, pz)) +
                       (rnd(i, 0x5A4u) - 0.5f) * 0.8f;
            } else if (lx * lx + lz * lz > marchLeash(sp) * marchLeash(sp)) {
                // HOME BEATS THE WANDER. The slot is recycled on the SITE, and
                // v1's own note says what the leash is really for: without it
                // the marchers drift together into a bunch.
                want = atan2f(-lx, -lz) + (rnd(i, 0x5A5u) - 0.5f) * 0.7f;
            } else {
                want = s->th + (rnd(i, 0x5A6u) - 0.5f) * kMarchWhimRad;
                // A SWIMMER ASHORE MAKES FOR THE WATER on half its whims, so
                // a gator goes between the bank it basks on and the slough
                // it lies in, instead of finding the water only by chance.
                float wth = 0.0f;
                if (swims(s->kind) && wet_ && !wet_(s->x, s->z) && rnd(i, 0x5ABu) < 0.5f &&
                    waterBearing(s->x, s->z, kSwimSeekM, &wth))
                    want = wth;
            }
            // A CUB GOES TO ITS MOTHER -- see behave().
            if (!s->flee && s->follow) want = atan2f(s->fx - s->x, s->fz - s->z);
            // WALKING TO WATER beats both the wander and the leash.
            if (!s->flee && s->seek)
                want = atan2f(s->goalX - s->x, s->goalZ - s->z) + (rnd(i, 0x5A9u) - 0.5f) * 0.3f;
            // -- AND BOXED IN, IT TURNS ROUND (user 2026-09-28: "the camel is
            //    getting stuck on foilage") ----------------------------------
            // The fan below sweeps +-1.5 rad about the want, and the want was
            // always somewhere AHEAD -- so an animal that walked into a pocket
            // of cacti asked seven shut bearings again and again until its
            // slot was taken back. The way out of a pocket is behind you.
            if (s->boxed && marchOldTurn()) want = s->th + 3.14159265f + (rnd(i, 0x5AAu) - 0.5f) * 0.8f;

            // -- THE FAN, SWEPT ABOUT WHAT IT WANTED --------------------
            //
            // The intent above is what it would LIKE; this is what the world
            // will let it have. The freest of seven, biased toward the intent
            // so a skunk with open ground all round still goes where it meant
            // to. Character for character the rabbit's, which is the point.
            if (marchOldTurn()) {
            float best = -1e9f;
            float bestTh = want;
            for (int k = -kBunnyWhiskers; k <= kBunnyWhiskers; ++k) {
                const float off = float(k) * kBunnyWhiskerRad;
                const float sc = reach(want + off) - fabsf(off) * 0.35f;
                if (sc > best) { best = sc; bestTh = want + off; }
            }
            s->thWant = bestTh;
            // NOWHERE AT ALL TO GO is the one case a turn cannot answer.
            s->boxed = best <= 0.0f;
            } else {
            // -- THE WHOLE CIRCLE WHEN IT HAS TO (fleeing, boxed, or the way
            //    ahead shut), the seven whiskers otherwise. Only an OPEN bearing
            //    can win while there is one -- the old score let a shut bearing
            //    near the want outscore an open one behind -- and the bias
            //    toward the want still picks the nearest way out. Boxed is now
            //    what it says: no open bearing anywhere, and then it keeps the
            //    heading it has (the wade, for a big one, gets it out) instead
            //    of asking for the other way round every think.
            const bool wide = s->flee || s->boxed || ahead < kMarchStepClearM;
            const int n = wide ? 6 : kBunnyWhiskers;
            const float stepR = wide ? 3.14159265f / 6.0f : kBunnyWhiskerRad;
            float best = -1e9f, bestTh = want, bestReach = 0.0f;
            for (int k = -n; k <= n; ++k) {
                const float off = float(k) * stepR;
                const float r = reach(want + off);
                const float sc = (r >= kMarchStepClearM ? r : r - 10.0f) - fabsf(off) * 0.35f;
                bestReach = maxf(bestReach, r);
                if (sc > best) { best = sc; bestTh = want + off; }
            }
            s->boxed = bestReach < kMarchStepClearM;
            if (!s->boxed) s->thWant = bestTh;
            }
            }
        }
        // -- A PAIR AT PLAY IS STEERED EVERY FRAME, not every think: the chaser
        //    at its mate, the chased away from it and jinking -- through the
        //    same fan of whiskers, so neither runs into a trunk
        if (s->play) {
            const float dx = s->fx - s->x, dz = s->fz - s->z;
            const float want = s->chaser ? atan2f(dx, dz) : atan2f(-dx, -dz) + 0.9f * sinf(clock_ * 2.3f + float(i));
            float best = -1e9f, bestTh = want;
            for (int k = -3; k <= 3; ++k) {
                const float o = float(k) * 0.5f;
                const float sc = reach(want + o) - fabsf(o) * 0.35f;
                if (sc > best) best = sc, bestTh = want + o;
            }
            s->thWant = bestTh;
            s->boxed = false;
        }
        // -- A HUNTER AFTER YOU AIMS AT YOU EVERY FRAME, not every think, and
        //    with no scatter: the think's +-0.4 rad and its cooldown are a
        //    wander's, and at contact range they had it orbiting you instead of
        //    closing. Through the same fan, so it still goes round a trunk.
        const bool pursuing = hunting && s->flee;
        // -- THE CHASE: STRAIGHT AT YOU, OR ROUND ONE SIDE, NEVER BOTH -------
        //
        // (user 2026-09-30: "when I attacked the bear, it started to stutter in
        //  one spot while trying to chase me ... improve the ai pathfinding
        //  when a predator is trying to attack the player".) It scored seven
        //  bearings round the line to you EVERY FRAME and took the best, so
        //  with a trunk in the way the best flipped left, right, left as it
        //  turned -- and `boxed` was forced false, so it was never stuck, never
        //  waded, and stood there turning for ever. Now:
        //    * a clear line to you (as far as it can see) is taken straight;
        //    * blocked, both sides are searched out to ~95 degrees and the
        //      NEARER clear side is COMMITTED to for kDetourHoldSec -- it only
        //      swaps if that side closes;
        //    * STUCK IS PROGRESS, not sensors: no metre gained on you in
        //      kChaseStallSec is boxed, and a pursuer wades through (ghostT)
        //      straight at you after kChaseWadeAfter of that.
        if (pursuing) {
            // AT YOU, or along the way round the water or the slope between
            // -- see chaseHeading
            const float want = chaseHeading(*s, i, player, ground, hx, hz);
            s->chaseWant = want;
            const float distP = std::sqrt(px * px + pz * pz);
            // UP CLOSE IS AT THE JAWS, not "inside two body lengths": a moose
            // is 3.7 m long, so that was 5.7 m -- and the moose stood there
            // for good with a trunk at its nose, never going round and never
            // called stuck (V2_PROVOKE_KIND=moose, 2026-09-30)
            const bool close = mouthD2 < 2.25f * jaw * jaw;   // face it exactly
            const float need = minf(maxf(distP - hz, 0.6f), kMarchLookM) - 0.3f;
            bool blocked = false;
            float th = want;
            // (wading -- see below -- it goes straight at you through the trunks)
            if (!close && s->ghostT <= 0.0f && reach(want) < need) {
                // A WAY ROUND IS ONE CLEAR FOR THE WHOLE LOOK, within ~50 degrees
                // of you. Accepting 0.75 m of clear at up to 95 degrees had the
                // moose run a stride, find the next trunk, brake to a walk,
                // swing half round and run again -- the stutter, once a second
                // through the pines. Past that it is blocked: stuck, then a
                // wade straight at you (kChaseWadeAfter).
                auto firstClear = [&](int side) {
                    for (int k = 1; k <= 5; ++k) {
                        const float o = float(k) * 0.18f;
                        if (reach(want + float(side) * o) >= kMarchLookM * 0.9f) return o;
                    }
                    return -1.0f;
                };
                const float oL = firstClear(-1), oR = firstClear(1);
                if (s->detourSide == 0 || clock_ > s->detourUntil ||
                    (s->detourSide < 0 ? oL : oR) < 0.0f) {
                    if (oL < 0.0f && oR < 0.0f) s->detourSide = 0;
                    else if (oL < 0.0f) s->detourSide = 1;
                    else if (oR < 0.0f) s->detourSide = -1;
                    else if (std::fabs(oL - oR) > 0.2f) s->detourSide = oL < oR ? -1 : 1;
                    else s->detourSide = angleTo(s->th - want) < 0.0f ? -1 : 1;   // the way it already leans
                    s->detourUntil = clock_ + kDetourHoldSec;
                }
                if (s->detourSide != 0) th = want + float(s->detourSide) * (s->detourSide < 0 ? oL : oR);
                else blocked = true;
            } else {
                s->detourSide = 0;
            }
            s->thWant = th;
            // NOT UP CLOSE, AND NOT WHILE WADING (user 2026-09-30: "the moose
            // was stuttering after the player hit it"): a blow is struck from
            // arm's length, where an animal already at your chest cannot gain
            // the metre this asks for -- so it was called stuck, waded,
            // turned, stopped, and was called stuck again, round and round
            // in one spot. In close, and through a wade, the clock restarts.
            // (and not while it rears: standing up at you is not being stuck)
            if (close || s->ghostT > 0.0f || s->alertT > 0.0f || distP < s->chaseBest - 1.0f)
                s->chaseBest = distP, s->chaseT = clock_;
            else if (clock_ - s->chaseT > kChaseStallSec) blocked = true;
            s->boxed = blocked;
        } else {
            s->detourSide = 0;
            s->chaseBest = 1e9f;
            s->chaseT = clock_;
        }
        // ...and a marcher that stays wedged gives its slot back rather than
        // treading the same voxel for the rest of the session. COUNTED IN
        // SECONDS, not in thinks: the think runs on a cooldown, so counting
        // those would make the timeout depend on how often it happened to ask.
        s->stuck = s->boxed ? s->stuck + dt : 0.0f;

        // -- AND THE HEADING COMES ROUND TO IT, AT A RATE -------------------
        //
        // The whole of what was asked for. angleTo keeps the difference in
        // (-pi, pi], so it always turns the short way round, and the step is
        // capped by kMarchYaw rather than assigned -- which is the difference
        // between an animal turning and an animal being replaced by one facing
        // the other way.
        float turnErr = 0.0f;
        {
            const float err = angleTo(s->thWant - s->th);
            turnErr = err;
            const float step = kMarchYaw * dt * ((s->play || pursuing) ? 2.2f
                                                 : (s->flee && !marchOldTurn()) ? kMarchFleeYawMul : 1.0f);   // (a chase turns quick)
            const float was = s->th;
            s->th += clampf(err, -step, step);
            // ...AND THAT IS THE FRAME'S TURN, kept for the motion vector. Not
            // differenced at publish time: the publish is const and runs once
            // per slot per frame, and this is the one place the heading moves.
            s->dth = angleTo(s->th - was);
        }

        // -- THE PACE AND THE LEGS, ON ONE FLAG AND ONE RAMP ----------------
        //
        // Both eased at v1's dt*6 rather than switched, so being startled reads
        // as an animal accelerating instead of an animal teleported to a new
        // speed -- and because they share the flag and the ramp, the legs can
        // never be running at a rate the body is not travelling at.
        // ...AND A FORAGING ANIMAL IS ZERO ON BOTH -- see MarchSpec::rest. It
        // goes through the SAME ramp as every other pace change, so a skunk
        // slows to a stop and walks up again instead of being switched off:
        // the one rule this block exists to keep is that the legs may never
        // run at a rate the body is not travelling at, and a rest that set the
        // speed without the fps would break it in the most visible direction
        // there is -- an animal pedalling on the spot.
        const float k = minf(1.0f, dt * kMarchEase);
        // -- THE WAY AHEAD, asked once for the legs and the step both --------
        //
        // (user 2026-09-28: "the camel is getting stuck on foilage".) A marcher
        // whose way was shut stood still and WALKED -- the legs ran at full
        // rate against a bush, which is the picture of an animal stuck. Now a
        // shut way stops the legs on the same ramp a rest does, while the turn
        // above brings it round to open ground.
        //
        // AND A BIG ANIMAL WEDGED FOR kMarchGhostAfter WADES OUT: for
        // kMarchGhostSec the solids stop counting (water and cliffs still do),
        // so a camel caught in a thicket pushes through it instead of standing
        // there until its slot is given away.
        if ((big || pursuing) && s->stuck > (pursuing ? kChaseWadeAfter : kMarchGhostAfter) && s->ghostT <= 0.0f) {
            s->ghostT = kMarchGhostSec;
            s->stuck = 0.0f;
            // ...AND IT WADES THE WAY THE WADE CAN GO: the most open bearing
            // with the solids ignored, round the whole circle, nearest the
            // heading it has. Kept through the wade -- a boxed think leaves
            // thWant alone -- so it turns there once and walks out.
            if (!marchOldTurn()) {
                float best = -1e9f, bestTh = s->th;
                for (int w = -6; w <= 6; ++w) {
                    const float off = float(w) * (3.14159265f / 6.0f);
                    const float r = clearNose(*s, s->th + off, hx, hz, kMarchLookM, ground, false);
                    const float sc = (r >= kMarchStepClearM ? r : r - 10.0f) - fabsf(off) * 0.2f;
                    if (sc > best) best = sc, bestTh = s->th + off;
                }
                s->thWant = bestTh;
            }
            if (pursuing) s->thWant = s->chaseWant;   // a chaser wades AT you (or its way round), not anywhere open
        }
        if (s->ghostT > 0.0f) s->ghostT -= dt;
        const bool open = s->ghostT > 0.0f
                              ? clearNose(*s, s->th, hx, hz, kMarchLookM, ground, false) >= kMarchStepClearM
                              : reach(s->th) >= kMarchStepClearM;
        // ...AND AT THE JAWS' REACH IT STOPS, facing you, instead of running on
        // past and coming round again -- so the next bite is there when the
        // cooldown is, and the one after that.
        // TWO RADII, the flee sphere's trick: it stops inside 0.6 of the
        // reach and sets off again only once you are past the whole of it --
        // one line had it stopping and starting on every shuffle you made
        s->atBite = pursuing && mouthD2 < (s->atBite ? 1.0f : 0.6f) * jaw * jaw;
        const bool atBite = s->atBite;
        bool resting = s->restT > 0.0f || s->alertT > 0.0f || !open || atBite;
        // -- ...UNLESS IT STOPS ON BOTH FEET --------------------------------
        //
        // Eased to a halt, the legs froze wherever the ramp ran out -- a
        // penguin standing still on one foot (user 2026-09-26: "only have the
        // penguin stop when both feet are touching the ground"). For a kind
        // with plantedFrames, a rest that begins mid-stride keeps walking
        // until the cycle reaches a frame with both feet down, then holds
        // exactly that frame, body and legs stopped together.
        const uint32_t planted = plantedFrames(s->kind);
        if (resting && planted) {
            const int fi = int(s->frame);
            if (((planted >> fi) & 1u) == 0u) {
                resting = false;   // finish the stride first
            } else {
                s->frame = float(fi);
                s->fps = 0.0f;
                s->spd = 0.0f;
            }
        }
        // -- TURNING ON THE SPOT, ITS FEET MOVE --------------------------------
        // Stopped only because the way is shut, and coming round: the walk
        // clip at a stepping rate, rather than a statue on a turntable.
        const bool turnStep = !marchOldTurn() && !planted && resting && !atBite && s->restT <= 0.0f &&
                              s->alertT <= 0.0f && fabsf(turnErr) > 0.2f;
        // -- ...AND IT PIVOTS BEFORE IT BOLTS -----------------------------------
        // The pace follows how nearly it faces where it is going: full speed
        // lined up, a stepping walk while it is still facing the wrong way. A
        // deer coming out of its alert used to reach 8 m/s mid-turn and sweep
        // an arc TOWARD the player on the way round.
        const float align = marchOldTurn() ? 1.0f : clampf((cosf(turnErr) + 0.3f) / 1.3f, 0.15f, 1.0f);
        if (!(resting && planted)) {
            // A PAIR AT PLAY keeps to kMarchPlayMaxV -- the fox's flight is
            // 9.9 m/s now, and two of them circling at that read as a fault.
            const float playK = (s->play && !s->spooked && fleeSpeed_[s->kind] > kMarchPlayMaxV)
                                    ? kMarchPlayMaxV / fleeSpeed_[s->kind] : 1.0f;
            s->spd += ((resting ? 0.0f : ((s->flee || s->hurry) ? fleeSpeed_[s->kind] * playK : speed_[s->kind]) * align) - s->spd) * k;
            s->fps += ((resting ? (turnStep ? 0.6f * fps_[s->kind] : 0.0f)
                                : maxf((s->flee ? fleeFps_[s->kind] * playK : fps_[s->kind]) * align,
                                       fabsf(turnErr) > 0.2f ? 0.6f * fps_[s->kind] : 0.0f)) - s->fps) * k;
            s->frame = fmodf(s->frame + dt * s->fps, float(maxi(1, int(march_[s->kind].size()))));
        }

        // ADVANCE ONLY WHEN THE WAY IS CLEAR, which is what makes "never walks
        // into a rock" true rather than nearly true -- and asked of the heading
        // it is FACING NOW, part way through a turn, not of the one it is
        // turning toward.
        s->dbgAhead = ahead, s->dbgOpen = open;
        if (open && !atBite) {
            s->x += sinf(s->th) * s->spd * dt;
            s->z += cosf(s->th) * s->spd * dt;
        }
        if (rich) advanceClip(s, dt, open, turnStep);

        // -- AND THE FLOOR, LAST AND UNCONDITIONALLY -----------------------
        //
        // Up at once, down gently, for the reason the rabbit's is: a thing
        // standing ON the ground may never be BELOW it, and a symmetric ease
        // lags behind rising ground. Last, so no heading change is left for it
        // to be stale against -- the footprint it samples is rotated into the
        // frame the animal is facing NOW.
        const float gh = groundUnder(s->x, s->z, s->th, hx, hz, ground);
        s->g = gh;   // the sensors' ground: the highest under the footprint
        // -- THE HEIGHT IT STANDS AT, SMOOTHED (user 2026-09-30: "when the
        //    procedurally generated life walks, it glitched up and down" /
        //    "the walking needs to be smoothed out when traversing the
        //    terrain ... and running") ----------------------------------------
        // Two things made it jump. The ground under ONE point steps 10 cm at
        // every voxel edge, so an animal crossing a slope rode a staircase --
        // snapped up on each riser at once. And the gravity fall added the
        // same morning turned every step DOWN into a tiny drop: hover, fall,
        // stop -- and for a big animal each of those flipped it between its
        // slope stance and the highest cell under it, tens of cm apart.
        //
        // So the ground is read ALONG THE BODY -- five points nose to tail,
        // which turns the staircase into the ramp it stands for -- never more
        // than kMarchSinkM under the highest cell (a foot may sit in a riser,
        // never deeper), and the body EASES onto it: quickly up, gently down.
        // Only a real ledge, more than kMarchStepDownM under it, is a fall --
        // kGravity, its own speed gaining all the way (core/physrules.h).
        // ...AND EACH READING IS OF A CONTINUOUS GROUND: the four column tops
        // round the point, blended by where in the cell it stands -- so a
        // reading slides over a voxel edge instead of jumping 10 cm at it.
        // (Five STEPPED readings still moved in 2 cm jolts, and a deer running
        // at 9 m/s crosses several edges a frame: its height shook every frame.)
        const auto smoothGround = [&](float wx, float wz) {
            const float fx = wx / VOXEL_M - 0.5f, fz = wz / VOXEL_M - 0.5f;
            const float x0 = floorf(fx), z0 = floorf(fz), tx = fx - x0, tz = fz - z0;
            const auto at = [&](float i, float j) { return ground((i + 0.5f) * VOXEL_M, (j + 0.5f) * VOXEL_M); };
            const float a = at(x0, z0), b = at(x0 + 1.0f, z0), c = at(x0, z0 + 1.0f), d = at(x0 + 1.0f, z0 + 1.0f);
            return (a * (1.0f - tx) + b * tx) * (1.0f - tz) + (c * (1.0f - tx) + d * tx) * tz;
        };
        float target;
        {
            const float sn = sinf(s->th), c = cosf(s->th);
            float sum = 0.0f;
            for (int q = -2; q <= 2; ++q) {
                const float t = float(q) * 0.5f * hz * 0.8f;
                sum += smoothGround(s->x + sn * t, s->z + c * t);
            }
            // never more than kMarchSinkM under the ground at its MIDDLE -- the
            // continuous one. (The HIGHEST cell under the footprint was the
            // floor first, and on a slope a long body's highest cell is its
            // uphill end: that clamp, not the average, set the height, in
            // 10 cm steps as it walked or turned.)
            target = maxf(sum * 0.2f, smoothGround(s->x, s->z) - kMarchSinkM);
        }
        const bool wasFalling = s->vy < 0.0f;
        if (fabsf(target - s->y) > 5.0f) {
            s->y = target, s->vy = 0.0f;   // just placed (born, recycled): a placement, not a step
        } else if (wasFalling || target < s->y - kMarchStepDownM) {
            s->vy -= kGravity * dt;
            s->y += s->vy * dt;
            if (s->y <= target) s->y = target, s->vy = 0.0f;   // landed
        } else {
            const float rate = target > s->y ? kMarchFollowUp : kMarchFollowDown;
            s->y += (target - s->y) * (1.0f - expf(-rate * dt));
            s->y = maxf(s->y, smoothGround(s->x, s->z) - 2.0f * kMarchSinkM);   // the ease may never bury it
        }
        const bool airborne = s->vy < 0.0f;
        {   // V2_DEER_WATCH's jerk count: a frame whose height bends by more than 8 mm
            const float bend = s->y - 2.0f * s->yP1 + s->yP2;
            if (s->yP2 != 0.0f && fabsf(bend) > 0.008f) ++s->jerkN;
            s->yP2 = s->yP1, s->yP1 = s->y;
        }
        // -- A BIG BODY LIES ALONG THE SLOPE (user 2026-09-28: "the camel is
        //    floating off the terrain ... make the bigger life adjust their
        //    positions based on the terrain") ------------------------------
        //
        // `g` is the HIGHEST ground under the footprint, which keeps a rabbit
        // out of the dirt and stood a 6 m camel on the uphill end of a slope
        // with its downhill legs in the air. A big animal is PITCHED to the
        // ground under its front and back instead, and stood at the mean of
        // the two -- so every foot is on the slope -- but never lower than
        // just under the ground at its middle, so a crest does not push up
        // through its belly.
        //
        // PITCH ONLY, NEVER ROLL (user 2026-09-29: "you also tilted it left
        // and right, this is wrong ... when it tilts downwards and upwards
        // this is right"). An animal on a side slope stands upright; tiltR is
        // held at zero so poseOf and marcherFrame keep an upright body.
        if (big && !airborne) {
            const float sn = sinf(s->th), c = cosf(s->th);
            const float rf = hz * 0.8f;
            const float gF = ground(s->x + sn * rf, s->z + c * rf), gB = ground(s->x - sn * rf, s->z - c * rf);
            const float wantP = clampf(atan2f(gF - gB, 2.0f * rf), -0.45f, 0.45f);
            const float e = 1.0f - expf(-8.0f * dt);
            s->tiltP += (wantP - s->tiltP) * e;
            s->tiltR = 0.0f;
            // (the height is the smoothed one above -- the stance only pitches it)
        } else if (!big) {
            s->tiltP = s->tiltR = 0.0f;
        }
    }

    // =======================================================================
    // THE REPERTOIRE: what the deer and the bear do besides walk.
    // =======================================================================
    static mammalgen::Species speciesOf(int kind) {
        return kind == kMarchBear      ? mammalgen::kBear
               : kind == kMarchBearCub ? mammalgen::kCub
               : kind == kMarchBuck    ? mammalgen::kBuck
               : kind == kMarchCaribou ? mammalgen::kCaribou
               : kind == kMarchMuskOx  ? mammalgen::kMuskOx
               : kind == kMarchFox     ? mammalgen::kFox
               : kind == kMarchPolarBear ? mammalgen::kPolarBear
               : kind == kMarchWalrus  ? mammalgen::kWalrus
               : kind == kMarchPenguin ? mammalgen::kPenguin
               : kind == kMarchPenguinChick ? mammalgen::kPenguinChick
               : kind == kMarchSkunk ? mammalgen::kSkunk
               : kind == kMarchSquirrel ? mammalgen::kSquirrel
               : kind == kMarchRedFox ? mammalgen::kRedFox
               : kind == kMarchMoose ? mammalgen::kMoose
               : kind == kMarchPorcupine ? mammalgen::kPorcupine
               : kind == kMarchArmadillo ? mammalgen::kArmadillo
               : kind == kMarchMouse ? mammalgen::kMouse
               : kind == kMarchWhitetail ? mammalgen::kWhitetail
               : kind == kMarchWhitetailBuck ? mammalgen::kWhitetailBuck
               : kind == kMarchWolf ? mammalgen::kWolf
               : kind == kMarchBeaver ? mammalgen::kBeaver
               : kind == kMarchHare ? mammalgen::kHare
               : kind == kMarchChipmunk ? mammalgen::kChipmunk
               : kind == kMarchGrouse ? mammalgen::kGrouse
               : kind == kMarchMonkey ? mammalgen::kSpiderMonkey
               : kind == kMarchGorilla ? mammalgen::kGorilla
               : kind == kMarchSilverback ? mammalgen::kSilverback
               : kind == kMarchOrangutan ? mammalgen::kOrangutan
               : kind == kMarchJaguar ? mammalgen::kJaguar
               : kind == kMarchPanther ? mammalgen::kPanther
               : kind == kMarchGorillaBaby ? mammalgen::kGorillaBaby
               : kind == kMarchChick ? mammalgen::kChick
               : kind == kMarchCrab ? mammalgen::kCrab
               : kind == kMarchIguana ? mammalgen::kIguana
               : kind == kMarchWildBoar ? mammalgen::kWildBoar
               : kind == kMarchElk ? mammalgen::kCaribou   // (no grown elk: the caribou, if the bake is missing)
               : kind == kMarchChicken ? mammalgen::kGrouse   // (no grown chicken: the grouse, likewise)
               : kind == kMarchRooster ? mammalgen::kGrouse
               : kind == kMarchRaccoon ? mammalgen::kSkunk   // (no grown raccoon: the skunk, if the bake is missing)
               : kind == kMarchCow ? mammalgen::kCaribou     // (no grown cow: the caribou, likewise)
                                       : mammalgen::kDoe;
    }
    // Kinds that NOTICE you and do not run -- see the note over the bear row.
    static bool neutral(int kind) {
        return kind == kMarchBear || kind == kMarchBearCub || kind == kMarchMuskOx || kind == kMarchPolarBear ||
               kind == kMarchMoose || kind == kMarchGorilla || kind == kMarchSilverback ||
               kind == kMarchGorillaBaby;   // (not the cats: they hunt you -- see their rows)
    }
    // THE FAR RING: born far off and unseen, kept far, drawn whole (never grown
    // in) -- every big animal, and every GENERATED one whatever its size.
    bool farRing(int kind) const {
        if (isColony(kind)) return false;
        // THE SMALL GENERATED ONES ARE BORN LIKE SMALL ANIMALS, near and faded
        // in, on their own tight lattices -- the far ring is for bodies a player
        // would see appear.
        if (kind == kMarchSkunk || kind == kMarchSquirrel || kind == kMarchPorcupine || kind == kMarchArmadillo ||
            kind == kMarchMouse || kind == kMarchBeaver || kind == kMarchHare || kind == kMarchChipmunk ||
            kind == kMarchGrouse || kind == kMarchCrab || kind == kMarchIguana)
            return false;
        return (kind >= 0 && kind < kMarchKinds && marchHZ_[kind] > kMarchBigHZ) || mammalMarcher(kind) ||
               kind == kMarchCamel || kind == kMarchAlligator;   // (the turtle is small: born near, like the rest)
    }
    // Kinds that come for you when struck: the bear, and the muskox's herd.
    static bool fights(int kind) {
        return kind == kMarchBear || kind == kMarchMuskOx || kind == kMarchPolarBear || kind == kMarchMoose ||
               kind == kMarchSilverback || kind == kMarchJaguar || kind == kMarchPanther || kind == kMarchWildBoar;
    }
    // Kinds whose bolt takes the rest of their herd with them.
    static int herdOf(int kind) {
        return (kind == kMarchDeer || kind == kMarchBuck || kind == kMarchWhitetail || kind == kMarchWhitetailBuck) ? 1
               : kind == kMarchCaribou ? 2 : kind == kMarchFox ? 3 : kind == kMarchWalrus ? 4 : kind == kMarchWolf ? 5
               : kind == kMarchElk ? 6 : (kind == kMarchChicken || kind == kMarchRooster || kind == kMarchChick) ? 7
               : kind == kMarchCow ? 8 : 0;
    }
    // A kind born beside another and kept to it: the chick, and the cub.
    static int parentOf(int kind) {
        return kind == kMarchPenguinChick ? int(kMarchPenguin) : kind == kMarchBearCub ? int(kMarchBear)
               : kind == kMarchRooster ? int(kMarchChicken)   // (his flock's, 2026-10-04)
               : kind == kMarchChick ? int(kMarchChicken)     // (a hen's, 2026-10-04)
               : kind == kMarchGorilla ? int(kMarchSilverback) : kind == kMarchGorillaBaby ? int(kMarchGorilla) : -1;
    }

  public:
    // -- A BLOW LANDED ON MARCHER i (the app calls this for every hit) --------
    //
    // (user 2026-09-28: "only if the player attacks does it attack back".) A
    // bear struck -- or a bear whose CUB was struck -- is provoked for
    // kBearAngerSec: it rears and roars, then hunts you, biting on contact,
    // until the clock runs out or you are kBearChaseM away. Anything else is
    // untouched: a deer already runs, and that is its answer.
    // -- A SHOT IS HEARD (user 2026-09-29: "have it where if you shoot the deer
    //    and you miss, the deer runs away") --------------------------------
    // Every deer (and the rest of the herds, and the fox) within `radiusM` of
    // the muzzle bolts exactly as one that was hit does -- provoke()'s own
    // wounded clock, running from the player -- so a miss sends it off and a
    // hit has killed it anyway. The bears are not startled: provoking one is
    // being struck by it, and a shot that missed has not.
    int hearShot(const Vec3 &at, float radiusM) {
        int n = 0;
        for (March &d : marchers_) {
            if (!d.live || d.dying >= 0.0f) continue;
            if (!herdOf(d.kind) && d.kind != kMarchFox && d.kind != kMarchRedFox) continue;
            const float dx = d.x - at.x, dz = d.z - at.z;
            if (dx * dx + dz * dz > radiusM * radiusM) continue;
            d.woundedUntil = clock_ + kDeerWoundSec;
            d.alertT = 0.0f;
            d.alertCool = clock_ + 15.0f;
            d.restT = 0.0f;
            d.seek = false;
            ++n;
        }
        return n;
    }

    // True if it ROUSED something -- a calm bear (or moose, musk ox) turned on
    // you by this blow: the app's cue for the roar (LifeVoices::roar).
    bool provoke(int i) {
        if (i < 0 || i >= int(marchers_.size()) || !marchers_[size_t(i)].live) return false;
        bool roused = false;
        // A HIT DEER BOLTS -- at once, no freeze and stare first: it has
        // already found out what is there.
        {
            March &d = marchers_[size_t(i)];
            if (herdOf(d.kind) || d.kind == kMarchFox) {
                d.woundedUntil = clock_ + kDeerWoundSec;
                d.alertT = 0.0f;
                d.alertCool = clock_ + 15.0f;
                d.restT = 0.0f;
                d.seek = false;
            }
        }
        const March &hit = marchers_[size_t(i)];
        for (March &m : marchers_) {
            if (!m.live || !fights(m.kind)) continue;
            const bool self = &m == &hit;
            const bool mother = (m.kind == kMarchBear && hit.kind == kMarchBearCub && m.cx == hit.cx && m.cz == hit.cz) ||
                                // ...AND THE SILVERBACK HIS FEMALES (2026-10-02)
                                (m.kind == kMarchSilverback && (hit.kind == kMarchGorilla || hit.kind == kMarchGorillaBaby) &&
                                 m.cx == hit.cx && m.cz == hit.cz);
            // THE MUSKOX HERD DEFENDS ITS OWN: every one within the alarm's
            // reach of the struck one comes too.
            const float hx = m.x - hit.x, hz = m.z - hit.z;
            // ...AND THE BOAR'S SOUNDER (2026-10-02)
            const bool herd = m.kind == hit.kind && (m.kind == kMarchMuskOx || m.kind == kMarchWildBoar) &&
                              hx * hx + hz * hz < kHerdAlarmM * kHerdAlarmM;
            if (!self && !mother && !herd) continue;
            if (m.angryUntil <= clock_) {
                m.alertT = kBearRearSec;   // up on its hind legs first -- then it comes
                m.restT = 0.0f;
                m.seek = false;
                roused = true;
            }
            // -- ...AND IT DOES NOT GIVE UP ON A CLOCK (user 2026-09-30: "when I
            //    shot the bear, it started to chase me, then it stopped ... it
            //    should continously chase the player until the player is either
            //    dead or out of range") -- the 30 s anger ran out mid-chase and
            //    the bear simply stood down with you in front of it. Now it
            //    lasts until you are kBearChaseM away (stepSkunk: "you got
            //    away") or dead (calmAll, from the app's death).
            m.angryUntil = kAngerUntilCaught;
        }
        return roused;
    }
    // THE PLAYER DIED: every provoked animal stands down -- see provoke
    void calmAll() {
        for (March &m : marchers_) m.angryUntil = 0.0f;
    }
    // -----------------------------------------------------------------------
    // THE FRAME AN ARROW STANDING IN MARCHER i RIDES IN -- its place, its
    // heading and its lie on the slope, the same H * Rx * Rz poseOf draws it
    // with, but WITHOUT the clip's frame. A clip's frames share one grid and
    // the next clip's grid is another shape, so a shaft held in the drawn
    // instance's frame was thrown across the animal the moment it changed clip
    // -- and a hit changes it: the bear rears, the deer runs (user 2026-09-28:
    // "the arrows still seem to just bounce off the bear").
    // -----------------------------------------------------------------------
    bool marcherFrame(int i, float m[9], float t[3]) const {
        if (i < 0 || i >= int(marchers_.size()) || !marchers_[size_t(i)].live) return false;
        const March &s = marchers_[size_t(i)];
        const float c = cosf(s.th + 3.14159265f), sn = sinf(s.th + 3.14159265f);
        const float H[9] = {c, 0.0f, sn, 0.0f, 1.0f, 0.0f, -sn, 0.0f, c};
        const float cp = cosf(s.tiltP), sp = sinf(s.tiltP), cr = cosf(s.tiltR), sr = sinf(s.tiltR);
        const float Rx[9] = {1, 0, 0, 0, cp, -sp, 0, sp, cp};
        const float Rz[9] = {cr, -sr, 0, sr, cr, 0, 0, 0, 1};
        float t1[9];
        bunnyMul3(Rx, Rz, t1);
        bunnyMul3(H, t1, m);
        t[0] = s.x, t[1] = s.y, t[2] = s.z;
        return true;
    }

    // WHO BIT, on the last update -- for the message. See biteDamage.
    const char *biteBy() const { return biteBy_; }

  private:
    bool hasClips(int kind) const { return !clips_[kind][kClipIdle].empty(); }

    // -- A SPECIES' SECOND MODEL, HELD IN MEMORY (user 2026-10-02: "hitting
    //    slash only changes the life for the parrots even though Im in cinema
    //    on the new buck. I want to be able to switch to the old buck") ------
    // A baked strip under life/<dir> held beside the worn one; toggleLook swaps
    // every per-kind array at once, so the whole species changes, each animal
    // keeping its place in its walk and its clip. Model 1 the worn, 2 this.
    static const char *altLookDirOf(int k) {
        switch (k) {
            // (the buck had its Sketchfab one here -- discarded, user 2026-10-02:
            //  "keep model 1, discard model 2 buck")
            case kMarchDeer: return "deer_doe_old";    // the Sketchfab doe (user: "keep the old doe and let me switch")
            // a gen_ dir is a GROWN second model (mammalgen), not a baked strip
            case kMarchWildBoar: return "gen_wildboar";   // the grown boar (2026-10-04)
            // THE OLD BEAR, CUB AND ALLIGATOR (user 2026-10-04: "swap out the
            // alligator model for the new one, make sure to use \ to swap" / "do
            // the same for the bear"): WildMesh's Black Bear and American Alligator
            // are worn; the frames they replaced were kept under *_old.
            case kMarchAlligator: return "alligator_old";   // Muhammad's, painted
            case kMarchBear: return "bear_old";             // the brown-bear mesh painted black
            case kMarchBearCub: return "bear_cub_old";
            // THE OLD RED FOX (user 2026-10-04: "can you use wildmesh's realisitic
            // fox"): WildMesh's Fox_1 is worn, the Sketchfab fox kept here
            case kMarchRedFox: return "redfox_old";
            // (the wolf's grown model 2 was here -- removed, user 2026-10-04: "also
            //  remove the wolfs model 2 from the keybind"; gen_wolf stays the
            //  missing-files fallback)
            default: return nullptr;
        }
    }
    struct Look {
        std::vector<Frame> march;
        std::vector<Frame> clips[kClipCount];
        mammalgen::ClipSpec clipSpec[kClipCount] = {};
        float speed = 0.0f, fleeSpeed = 0.0f, fps = 0.0f, fleeFps = 0.0f;
        bool baked = false;
        float manHX = 0.0f, manHZ = 0.0f, hx = 0.2f, hz = 0.45f;
    };
    Look alt_[kMarchKinds];
    bool hasAlt_[kMarchKinds] = {};
    bool altWorn_[kMarchKinds] = {};
    void swapLook(int k) { swapLook(k, alt_[k]); }
    void swapLook(int k, Look &a) {
        std::swap(march_[k], a.march);
        for (int c = 0; c < kClipCount; ++c) {
            std::swap(clips_[k][c], a.clips[c]);
            std::swap(clipSpec_[k][c], a.clipSpec[c]);
        }
        std::swap(speed_[k], a.speed), std::swap(fleeSpeed_[k], a.fleeSpeed);
        std::swap(fps_[k], a.fps), std::swap(fleeFps_[k], a.fleeFps);
        std::swap(baked_[k], a.baked);
        std::swap(manBodyHX_[k], a.manHX), std::swap(manBodyHZ_[k], a.manHZ);
        std::swap(marchHX_[k], a.hx), std::swap(marchHZ_[k], a.hz);
    }

  public:
    bool hasAltLook(int k) const { return k >= 0 && k < kMarchKinds && hasAlt_[k]; }
    int lookNumber(int k) const { return (k >= 0 && k < kMarchKinds && altWorn_[k]) ? 2 : 1; }
    // Swap a species' model; true if it took. Each animal's place in its walk
    // and clip carries over as a FRACTION of the cycle (the strips differ).
    // -- MODEL 2, LOADED ON THE FIRST BACKSLASH (2026-10-04) -- see init. Loaded
    // INTO the live arrays with the worn look swapped out of the way, by the very
    // calls a baked (or grown) row makes at load, then swapped back.
    void loadAltLook(World &world, int k) {
        const char *alt = altLookDirOf(k);
        if (!alt) return;
        const std::string life = lifeDir_;
        swapLook(k);
        speed_[k] = kMarchSpec[k].speed, fleeSpeed_[k] = kMarchSpec[k].fleeSpeed;
        fps_[k] = kMarchSpec[k].fps, fleeFps_[k] = kMarchSpec[k].fleeFps;
        manBodyHX_[k] = manBodyHZ_[k] = 0.0f;
        const std::string base = life + "/" + alt;
        // A GROWN SECOND MODEL (a gen_ dir -- the boar's, 2026-10-04): the
        // generator's walk and clips, as a row with no baked strip loads them
        if (std::strncmp(alt, "gen_", 4) == 0 && mammalMarcher(k)) {
            loadStrip(world, base, 16, &march_[k], kMarchSpec[k].name, &marchHX_[k], &marchHZ_[k],
                      kMarchSpec[k].matchTol);
            baked_[k] = false;
            for (int c = 0; c < kClipCount; ++c) clipSpec_[k][c] = mammalgen::clipSpec(speciesOf(k), c);
            for (int c = kClipRun; c < kClipCount; ++c)
                loadGenClip(world, speciesOf(k), c, &clips_[k][c], kMarchSpec[k].name, kMarchSpec[k].matchTol);
            if (k == kMarchWildBoar && !march_[k].empty()) marchHX_[k] = 0.34f, marchHZ_[k] = 1.20f;   // its grown body
        } else
            loadStrip(world, base + "/walk", kMarchSpec[k].frames, &march_[k], kMarchSpec[k].name, &marchHX_[k],
                      &marchHZ_[k], kMarchSpec[k].matchTol);
        if (!march_[k].empty() && std::strncmp(alt, "gen_", 4) != 0) {
            baked_[k] = true;
            for (int c = 0; c < kClipCount; ++c)
                clipSpec_[k][c] = mammalMarcher(k) ? mammalgen::clipSpec(speciesOf(k), c) : mammalgen::ClipSpec{};
            readManifest(k, base + "/clips.json");
            for (int c = kClipRun; c < kClipCount; ++c) loadBakedClip(world, base, c, &clips_[k][c], kMarchSpec[k].name);
            if (manBodyHX_[k] > 0.0f) marchHX_[k] = manBodyHX_[k], marchHZ_[k] = manBodyHZ_[k];
        }
        swapLook(k);
        hasAlt_[k] = !alt_[k].march.empty();
        std::printf("  %-8s model 2 (%s): %s%c", kMarchSpec[k].name, alt, hasAlt_[k] ? "loaded" : "FAILED", 10);
        std::fflush(stdout);
    }
    // -- A SPECIES' FRAMES, RE-READ IN A RUNNING GAME (user 2026-10-04: "make it
    //    live", after the black eyes came out of 2,271 frames on disk and the
    //    game showed none of it until a restart). The live build watches
    //    game/assets/life (platform/livereload.h) and hands over the folder that
    //    changed, "bear" for bear/walk/07.vox. Every baked row worn from that
    //    folder is loaded again by init's own calls, and a model 2 already
    //    loaded from it the same way (loadAltLook). A strip that will not load
    //    keeps the old one. The old frames' models stay in the World -- nothing
    //    frees a flyer model -- which only the live build ever pays.
    // Returns how many looks were reloaded.
    int reloadLifeDir(World &world, const std::string &dir) {
        int done = 0;
        for (int k = 0; k < kMarchKinds; ++k) {
            const char *alt = altLookDirOf(k);
            const bool two = alt && dir == alt && hasAlt_[k] && !altPending_[k];
            if (baseOf(kMarchSpec[k].dir) != dir && !two) continue;
            const bool swapped = altWorn_[k];
            if (swapped) swapLook(k);   // model 1 back in the live arrays while both are touched
            const bool worn = baked_[k] && !march_[k].empty() && baseOf(kMarchSpec[k].dir) == dir;
            if (worn && reloadWornLook(world, k)) ++done;
            if (two) {
                Look keep;
                std::swap(keep, alt_[k]);
                loadAltLook(world, k);
                if (alt_[k].march.empty()) std::swap(keep, alt_[k]), hasAlt_[k] = true;
                else ++done;
            }
            if (swapped) swapLook(k);
        }
        return done;
    }
    bool reloadWornLook(World &world, int k) {
        const MarchSpec &sp = kMarchSpec[k];
        const std::string base = lifeDir_ + "/" + baseOf(sp.dir);
        Look old;
        swapLook(k, old);
        speed_[k] = sp.speed, fleeSpeed_[k] = sp.fleeSpeed;
        fps_[k] = sp.fps, fleeFps_[k] = sp.fleeFps;
        manBodyHX_[k] = manBodyHZ_[k] = 0.0f;
        loadStrip(world, lifeDir_ + "/" + sp.dir, sp.frames, &march_[k], sp.name, &marchHX_[k], &marchHZ_[k],
                  sp.matchTol);
        if (march_[k].empty()) {   // a half-written or broken strip: keep what was worn
            swapLook(k, old);
            std::printf("live: %s -- %s will not load, the old frames kept%c", sp.name, base.c_str(), 10);
            return false;
        }
        baked_[k] = true;
        const bool mammal = mammalMarcher(k);
        for (int c = 0; c < kClipCount; ++c)
            clipSpec_[k][c] = mammal ? mammalgen::clipSpec(speciesOf(k), c) : mammalgen::ClipSpec{};
        readManifest(k, base + "/clips.json");
        for (int c = kClipRun; c < kClipCount; ++c) {
            loadBakedClip(world, base, c, &clips_[k][c], sp.name);
            if (clips_[k][c].empty()) std::swap(clips_[k][c], old.clips[c]);   // a clip not on disk keeps its old frames
        }
        if (manBodyHX_[k] > 0.0f) marchHX_[k] = manBodyHX_[k], marchHZ_[k] = manBodyHZ_[k];
        else marchHX_[k] = old.hx, marchHZ_[k] = old.hz;
        std::printf("live: %s -- %zu walk frames reloaded from %s%c", sp.name, march_[k].size(), base.c_str(), 10);
        return true;
    }
    std::string lifeDir_;                 // see loadAltLook
    bool altPending_[kMarchKinds] = {};   // model 2 on disk, not loaded yet
    bool toggleLook(World &world, int k) {
        if (hasAltLook(k) && altPending_[k]) {   // the first press: load it now
            altPending_[k] = false;
            loadAltLook(world, k);
        }
        if (!hasAltLook(k)) return false;
        const float w0 = float(maxi(1, int(march_[k].size())));
        float c0[kClipCount];
        for (int c = 0; c < kClipCount; ++c) c0[c] = float(maxi(1, int(clips_[k][c].size())));
        swapLook(k);
        altWorn_[k] = !altWorn_[k];
        const float w1 = float(maxi(1, int(march_[k].size())));
        for (March &m : marchers_) {
            if (m.kind != k) continue;
            m.frame = fmodf(m.frame / w0 * w1, w1);
            if (m.clip >= 0 && m.clip < kClipCount) {
                const float n1 = float(maxi(1, int(clips_[k][m.clip].size())));
                m.cf = minf(n1 - 0.001f, m.cf / c0[m.clip] * n1);
            }
        }
        return true;
    }

  private:
    // -- THE BAKED ANIMALS' BOOKKEEPING --------------------------------------
    // Which generator a baked animal falls back to, and the folder its clips
    // sit in ("deer_doe/walk" -> "deer_doe").
    static const char *genDirOf(int k) {
        switch (k) {
            case kMarchDeer: return "gen_deer";
            case kMarchBuck: return "gen_buck";
            case kMarchBear: return "gen_bear";
            case kMarchBearCub: return "gen_bearcub";
            case kMarchCaribou: return "gen_caribou";
            case kMarchMuskOx: return "gen_muskox";
            case kMarchFox: return "gen_arcticfox";
            case kMarchPolarBear: return "gen_polarbear";
            case kMarchWalrus: return "gen_walrus";
            case kMarchPenguin: return "gen_penguin";
            case kMarchPenguinChick: return "gen_penguinchick";
            case kMarchCamel: return "gen_camel";
            case kMarchSkunk: return "gen_skunk";
            case kMarchSquirrel: return "gen_squirrel";
            case kMarchRedFox: return "gen_redfox";
            case kMarchMoose: return "gen_moose";
            case kMarchPorcupine: return "gen_porcupine";
            case kMarchArmadillo: return "gen_armadillo";
            case kMarchMouse: return "gen_mouse";
            case kMarchWhitetail: return "gen_whitetail";
            case kMarchWhitetailBuck: return "gen_whitetailbuck";
            case kMarchWolf: return "gen_wolf";
            case kMarchBeaver: return "gen_beaver";
            case kMarchHare: return "gen_hare";
            case kMarchChipmunk: return "gen_chipmunk";
            case kMarchGrouse: return "gen_grouse";
            case kMarchMonkey: return "gen_monkey";
            case kMarchGorilla: return "gen_gorilla";
            case kMarchSilverback: return "gen_silverback";
            case kMarchOrangutan: return "gen_orangutan";
            case kMarchJaguar: return "gen_jaguar";
            case kMarchPanther: return "gen_panther";
            case kMarchGorillaBaby: return "gen_gorillababy";
            case kMarchChick: return "gen_chick";
            case kMarchCrab: return "gen_crab";
            case kMarchIguana: return "gen_iguana";
            case kMarchWildBoar: return "gen_wildboar";
            case kMarchElk: return "gen_caribou";   // (the fallback only -- the elk is baked)
            case kMarchChicken: return "gen_grouse";   // (the fallback only -- the chicken is baked)
            case kMarchCow: return "gen_caribou";      // (the fallback only -- the cow is baked)
            case kMarchRooster: return "gen_grouse";
            case kMarchRaccoon: return "gen_skunk";   // (the fallback only -- the raccoon is baked)
            case kMarchAlligator: return "alligator";   // the hand-made strip
            default: return nullptr;
        }
    }
    // V2_SKUNK_VOX=1: the hand-made skunk strip instead of the grown one.
    static bool oldSkunk() {
        static const bool v = std::getenv("V2_SKUNK_VOX") != nullptr;
        return v;
    }
    // V2_REDFOX_GEN=1: the grown red fox instead of the baked one
    static bool grownRedFox() {
        static const bool v = std::getenv("V2_REDFOX_GEN") != nullptr;
        return v;
    }
    // V2_CAT_GEN=1: the grown jaguar and panther instead of the baked leopard
    static bool grownCats() {
        static const bool v = std::getenv("V2_CAT_GEN") != nullptr;
        return v;
    }
    // ...and the others the generator replaced, the same way
    static bool oldPorcupine() {
        static const bool v = std::getenv("V2_PORCUPINE_VOX") != nullptr;
        return v;
    }
    static bool oldArmadillo() {
        static const bool v = std::getenv("V2_ARMADILLO_VOX") != nullptr;
        return v;
    }
    static bool oldMouse() {
        static const bool v = std::getenv("V2_MOUSE_VOX") != nullptr;
        return v;
    }
    // THE HAND-MADE RABBIT IS BACK (user 2026-09-29: "bring back the rabbit")
    // -- the user's exception to the one-generation rule. V2_BUNNY_GEN=1 grows it.
    static bool oldBunny() {
        static const bool v = std::getenv("V2_BUNNY_GEN") == nullptr;
        return v;
    }
    // THE 1 cm RABBIT TEST, OFF AGAIN (user 2026-09-29: "restore the bunny to
    // the 10cm version") -- V2_BUNNY_1CM=1 brings the grid-locked 1 cm back
    static bool bunny1cm() {
        static const bool v = std::getenv("V2_BUNNY_1CM") != nullptr;
        return v;
    }
    bool gridBunny() const {
        for (const std::vector<Frame> &st : hopYaw_)
            if (st.size() != size_t(kBunnyJumpFrames)) return false;
        return !oldBunny() && bunny1cm();
    }
    static std::string baseOf(const char *dir) {
        std::string d(dir);
        const size_t cut = d.find_last_of('/');
        return cut == std::string::npos ? d : d.substr(0, cut);
    }
    static const char *clipName(int c) {
        static const char *kN[kClipCount] = {"walk", "run", "idle", "graze", "drink", "alert", "climb", "swing"};
        return kN[c];
    }
    // <base>/<clip>/NN.vox, every one there is
    void loadBakedClip(World &world, const std::string &base, int clip, std::vector<Frame> *out, const char *what) {
        // READ ON EVERY CORE, REGISTERED IN ORDER (the boot-time pass,
        // 2026-09-29): the camel's, deer's and bears' ~750 baked frames were
        // read one file at a time. The registration below is untouched -- it
        // stops at the first frame that is not there, as the loop always did.
        std::vector<std::future<std::pair<bool, VoxModel>>> reads;
        for (int f = 0; f < 64; ++f) {
            char path[600];
            std::snprintf(path, sizeof path, "%s/%s/%02d.vox", base.c_str(), clipName(clip), f);
            reads.push_back(std::async(std::launch::async, [p = std::string(path)] {
                std::pair<bool, VoxModel> r;
                std::string err;
                r.first = voxLoad(p, &r.second, &err);
                return r;
            }));
        }
        std::vector<std::pair<bool, VoxModel>> got;
        got.reserve(reads.size());
        for (auto &rd : reads) got.push_back(rd.get());
        for (int f = 0; f < 64; ++f) {
            if (!got[size_t(f)].first) break;
            const VoxModel &mo = got[size_t(f)].second;
            int sx = 0, sy = 0, sz = 0;
            // EXACT colours (tolerance 1): the coat as the artist painted it
            const int m = world.addFlyerModel(mo, what, &sx, &sy, &sz, true, 1, true);
            if (m < 0) { out->clear(); return; }
            Frame fr;
            fr.model = m, fr.sx = sx, fr.sy = sy, fr.sz = sz;
            out->push_back(fr);
        }
    }
    // clips.json: {"walk": {"frames":16,"fps":..,"loopFrom":0,"speed":..}, ...,
    //              "body": {"hx":..,"hz":..}} -- written by tools/bake_animals.py
    void readManifest(int k, const std::string &path) {
        FILE *f = std::fopen(path.c_str(), "rb");
        if (!f) return;
        std::string t;
        char buf[4096];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) t.append(buf, n);
        std::fclose(f);
        auto num = [&](const char *sect, const char *key, float def) {
            const size_t c = t.find(std::string("\"") + sect + "\"");
            if (c == std::string::npos) return def;
            const size_t e = t.find('}', c);
            const size_t kk = t.find(std::string("\"") + key + "\"", c);
            if (kk == std::string::npos || kk > e) return def;
            const size_t colon = t.find(':', kk);
            return colon == std::string::npos ? def : float(std::atof(t.c_str() + colon + 1));
        };
        for (int c = 0; c < kClipCount; ++c) {
            mammalgen::ClipSpec &cs = clipSpec_[k][c];
            cs.fps = num(clipName(c), "fps", cs.fps);
            cs.loopFrom = int(num(clipName(c), "loopFrom", float(cs.loopFrom)));
            cs.frames = int(num(clipName(c), "frames", float(cs.frames)));
            cs.hold = int(num(clipName(c), "hold", float(cs.hold)));
            cs.down = int(num(clipName(c), "down", float(cs.down)));
        }
        // THE SPEEDS THE CLIPS WERE ANIMATED AT, so the planted feet hold
        const float ws = num("walk", "speed", 0.0f), rs = num("run", "speed", 0.0f);
        if (ws > 0.05f) speed_[k] = ws, fps_[k] = clipSpec_[k][kClipWalk].fps;
        if (rs > 0.05f) fleeSpeed_[k] = rs, fleeFps_[k] = clipSpec_[k][kClipRun].fps;
        else if (clipSpec_[k][kClipRun].frames > 0 && t.find("\"run\"") != std::string::npos)
            fleeFps_[k] = clipSpec_[k][kClipRun].fps;   // a run clip with no measured speed: the row's speed
        else if (ws > 0.05f) fleeFps_[k] = fps_[k] * fleeSpeed_[k] / speed_[k];   // no run clip: the walk, quicker
        manBodyHX_[k] = num("body", "hx", 0.0f), manBodyHZ_[k] = num("body", "hz", 0.0f);
        std::printf("  %-8s baked: walk %.2f m/s @ %.1f fps, run %.2f m/s @ %.1f fps, body %.2f x %.2f m\n",
                    kMarchSpec[k].name, double(speed_[k]), double(fps_[k]), double(fleeSpeed_[k]),
                    double(fleeFps_[k]), double(manBodyHX_[k] * 2), double(manBodyHZ_[k] * 2));
    }

    void loadGenClip(World &world, mammalgen::Species sp, int clip, std::vector<Frame> *out, const char *what,
                     int matchTol) {
        const mammalgen::ClipSpec cs = mammalgen::clipSpec(sp, clip);
        // grown on every core, registered in order -- see loadStrip
        std::vector<std::future<VoxModel>> grow;
        for (int f = 0; f < cs.frames; ++f)
            grow.push_back(std::async(std::launch::async, [sp, clip, f] { return mammalgen::frame(sp, clip, f); }));
        for (int f = 0; f < cs.frames; ++f) {
            const VoxModel mo = grow[size_t(f)].get();
            int sx = 0, sy = 0, sz = 0;
            const int m = world.addFlyerModel(mo, what, &sx, &sy, &sz, true,
                                              matchTol > 0 ? matchTol : Palette::kModelMatch,
                                              /*avoidFoliage=*/true);
            if (m < 0) { out->clear(); return; }
            Frame fr;
            fr.model = m;
            fr.sx = sx;
            fr.sy = sy;
            fr.sz = sz;
            out->push_back(fr);
        }
    }

    // HOW FAR A LONG BODY COULD WALK DOWN A HEADING, asked at its CHEST: a
    // square as wide as the animal, swept forward from where its front end is.
    //
    // (user 2026-09-28: "the camel is getting stuck on foilage".) clearAhead
    // sweeps the body's box, and that box is AXIS-ALIGNED -- hx across the
    // world's x, hz along its z -- whichever way the animal faces. For a mouse
    // it hardly matters. For a camel 3.1 m long walking EAST it swept a box
    // 3.1 m WIDE, so every cactus and palo verde within a metre and a half of
    // its path shut the way, and in the desert that is most of them. A square
    // is the same either way round, so this one is right at every heading;
    // the length is carried by where the square starts. `solids` false asks
    // only the water, the sand and the ground -- see kMarchGhostAfter.
    // -- THE WAY ROUND THE WATER AND THE SLOPE ------------------------------
    //
    // (user 2026-09-30: "the moose was stuttering after the player hit it".)
    // The chase steered at YOU and went round what it met within a stride --
    // fine for a trunk, useless for a cove or a bank too steep to climb: the
    // straight line stayed shut, the wade (which ignores trees, not water or
    // cliffs) could not help, and the moose stood at the edge for good.
    //
    // So when the straight line to you is shut by the GROUND (clearNose
    // without solids), a breadth-first search is run out FROM you over a
    // kChaseN x kChaseN grid of 1 m cells: a cell is open unless it is water,
    // and a step is allowed where the ground changes by no more than a
    // marcher may climb (kBunnyStepM). The animal then heads for the cell
    // kChaseAheadCells down that search from where it stands. Trunks are left
    // to the steering and the wade, as before. Rebuilt at most once a second,
    // or when you have moved kChaseRebuildM, and only while the line is shut.
    struct ChaseField {
        float ox = 0.0f, oz = 0.0f, px = 1e9f, pz = 1e9f, at = -1e9f;
        std::vector<uint16_t> d;
    };
    std::unordered_map<uint32_t, ChaseField> chaseFields_;
    static constexpr int kChaseN = 61;              // +-30 m round you
    static constexpr int kChaseAheadCells = 5;
    static constexpr float kChaseRebuildM = 3.0f;
    // A METRE'S CLIMB, kept under what clearNose allows over its 1.2 m look
    // (kBunnyStepM 0.55) -- a path the step then refuses is no path
    static constexpr float kChaseRiseM = 0.4f;

    template <typename GroundF>
    float chaseHeading(const March &s, uint32_t i, const Vec3 &player, const GroundF &ground, float hx, float hz) {
        const float dx = player.x - s.x, dz = player.z - s.z;
        const float direct = atan2f(dx, dz);
        const float distP = sqrtf(dx * dx + dz * dz);
        const float look = minf(distP - hz, 8.0f);
        if (look <= 0.6f || clearNose(s, direct, hx, hz, look, ground, false) >= look - 0.3f) return direct;
        ChaseField &f = chaseFields_[i];
        constexpr int N = kChaseN;
        if (clock_ - f.at > 1.0f || fabsf(player.x - f.px) + fabsf(player.z - f.pz) > kChaseRebuildM) {
            const auto tb = std::chrono::steady_clock::now();
            f.at = clock_;
            f.px = player.x, f.pz = player.z;
            f.ox = player.x - float(N / 2), f.oz = player.z - float(N / 2);
            std::vector<float> h(size_t(N) * N);
            std::vector<char> open(size_t(N) * N);
            for (int z = 0; z < N; ++z)
                for (int x = 0; x < N; ++x) {
                    const float wx = f.ox + float(x) + 0.5f, wz = f.oz + float(z) + 0.5f;
                    h[size_t(z) * N + x] = ground(wx, wz);
                    open[size_t(z) * N + x] = !(wet_ && !wetOk_ && wet_(wx, wz));
                }
            f.d.assign(size_t(N) * N, uint16_t(0xFFFF));
            std::vector<int> q;
            q.reserve(size_t(N) * N);
            const int c0 = (N / 2) * N + N / 2;
            f.d[size_t(c0)] = 0;
            q.push_back(c0);
            for (size_t qi = 0; qi < q.size(); ++qi) {
                const int c = q[qi], cx = c % N, cz = c / N;
                for (int oz = -1; oz <= 1; ++oz)
                    for (int ox = -1; ox <= 1; ++ox) {
                        if (!ox && !oz) continue;
                        const int nx = cx + ox, nz = cz + oz;
                        if (nx < 0 || nz < 0 || nx >= N || nz >= N) continue;
                        const int n = nz * N + nx;
                        if (f.d[size_t(n)] != 0xFFFF || !open[size_t(n)]) continue;
                        // (a swimmer's bank -- see clearNose -- is a step it takes)
                        const float rise = wetOk_ ? kSwimBankM : (ox && oz) ? kChaseRiseM * 1.41f : kChaseRiseM;
                        if (fabsf(h[size_t(n)] - h[size_t(c)]) > rise) continue;
                        f.d[size_t(n)] = uint16_t(f.d[size_t(c)] + 1);
                        q.push_back(n);
                    }
            }
            static const bool why = std::getenv("V2_CHASE_WHY") != nullptr;
            if (why)
                std::printf("[chase] %s: the straight line is shut -- searched %zu cells in %.2f ms\n",
                            kMarchSpec[s.kind].name, q.size(),
                            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb).count());
        }
        // where it stands, then down the search
        int cx = int(floorf(s.x - f.ox)), cz = int(floorf(s.z - f.oz));
        {
            static const bool why = std::getenv("V2_CHASE_WHY") != nullptr;
            static float lastWhy = -1e9f;
            if (why && clock_ - lastWhy > 1.0f) {
                lastWhy = clock_;
                // the first thing that shuts the straight line, and what
                const float sn = sinf(direct), c = cosf(direct), lead = maxf(0.0f, hz - hx);
                const char *what = "nothing";
                float at = -1.0f, gh = 0.0f;
                for (float d = kBunnySenseStep; d <= look; d += kBunnySenseStep) {
                    const float x = s.x + sn * (lead + d), z = s.z + c * (lead + d);
                    if (wet_ && wet_(x, z)) { what = "water"; at = d; break; }
                    if (sand_ && !sandOk_ && sand_(x, z)) { what = "sand"; at = d; break; }
                    if (fabsf(ground(x, z) - ground(s.x + sn * lead, s.z + c * lead)) > kBunnyStepM) { what = "step"; at = d; gh = ground(x, z); break; }
                }
                const bool inGrid = cx >= 0 && cz >= 0 && cx < N && cz < N;
                std::printf("[chase] shut by %s at %.2f m (ground %.2f vs g %.2f, y %.2f); its cell %s%s, d %d\n", what, at,
                            gh, s.g, s.y, inGrid ? "in the grid" : "OUTSIDE",
                            inGrid && wet_ && wet_(f.ox + cx + 0.5f, f.oz + cz + 0.5f) ? " WET" : "",
                            inGrid ? int(f.d[size_t(cz) * N + cx]) : -1);
            }
        }
        if (cx < 0 || cz < 0 || cx >= N || cz >= N || f.d.empty() || f.d[size_t(cz) * N + cx] == 0xFFFF)
            return direct;   // outside the grid, or nowhere it can reach you from: as before
        for (int k = 0; k < kChaseAheadCells; ++k) {
            int bx = cx, bz = cz;
            uint16_t best = f.d[size_t(cz) * N + cx];
            for (int oz = -1; oz <= 1; ++oz)
                for (int ox = -1; ox <= 1; ++ox) {
                    const int nx = cx + ox, nz = cz + oz;
                    if (nx < 0 || nz < 0 || nx >= N || nz >= N) continue;
                    const uint16_t v = f.d[size_t(nz) * N + nx];
                    if (v < best) best = v, bx = nx, bz = nz;
                }
            if (bx == cx && bz == cz) break;
            cx = bx, cz = bz;
        }
        const float wx = f.ox + float(cx) + 0.5f - s.x, wz = f.oz + float(cz) + 0.5f - s.z;
        return (wx * wx + wz * wz > 1e-4f) ? atan2f(wx, wz) : direct;
    }

    template <typename GroundF>
    float clearNose(const March &s, float th, float hx, float hz, float reachM, const GroundF &ground,
                    bool solids) const {
        const float sn = sinf(th), c = cosf(th);
        const float lead = maxf(0.0f, hz - hx);
        // THE STEP IS MEASURED FROM THE GROUND AT THE NOSE, where it is taken
        // -- not from s.g, the highest ground under the whole body. A moose is
        // 3.7 m long: across a hillside its g is the uphill end, so every way
        // downhill read as a cliff (1.5 m below g at 0.28 m out, V2_CHASE_WHY)
        // and it stood frozen with nowhere it could go (user 2026-09-30: "the
        // moose was stuttering after the player hit it").
        const float g0 = ground(s.x + sn * lead, s.z + c * lead);
        for (float d = kBunnySenseStep; d <= reachM; d += kBunnySenseStep) {
            const float x = s.x + sn * (lead + d), z = s.z + c * (lead + d);
            const bool shut = solids ? blocked(x, z, s.g, hx, hx)
                                     : ((wet_ && !wetOk_ && wet_(x, z)) || (sand_ && !sandOk_ && sand_(x, z)));
            if (shut) return d - kBunnySenseStep;
            // A SWIMMER SLIDES OFF THE BANK AND HAULS OUT ONTO IT: the drop
            // between the bank and the floating floor is not a cliff to it
            // (it is ~0.5-0.9 m, past a step) -- a real cliff on land still is.
            if (wetOk_ && wet_ && (wet_(x, z) || wet_(s.x + sn * lead, s.z + c * lead)) &&
                fabsf(ground(x, z) - g0) <= kSwimBankM)
                continue;
            if (fabsf(ground(x, z) - g0) > kBunnyStepM) return d - kBunnySenseStep;
        }
        return reachM;
    }

    // -- EVERY ANIMAL IS A BODY TO EVERY OTHER ---------------------------------
    //
    // (user 2026-09-29: "dont let life clip into each other. they should have
    //  hitboxes for each other".) A body is a CAPSULE along its heading: the
    //  half-width is the radius and the half-length less that the half-segment
    //  (a camel is 0.35 x 1.55, a mouse 0.25 x 0.7). Two rules, one shape:
    //   * STEERING -- bodyAhead: a heading is clear only as far as the capsule
    //     can slide down it without sinking deeper into another animal (one
    //     it already touches may be walked away from, never further into),
    //     so the whisker fan turns a marcher round a herd-mate as it does round
    //     a boulder;
    //   * SEPARATION -- separateBodies, after every step: any pair still
    //     overlapping (born beside each other, pushed by the floor, a rabbit's
    //     hop) is pushed apart along the line between them, the lighter one
    //     further, and never into a solid.
    // Rabbits are bodies too; the rabbit steers by its own whisker and is
    // only pushed.
    struct Body { float x, z, ax, az, a, r, w; int who; };   // who: marcher i, or -1 - rabbit i
    std::vector<Body> bodies_, near_;
    static void closestSeg(const Body &p, const Body &q, float *dx, float *dz) {
        // closest points of two segments in the plane (Ericson 5.1.9)
        const float d1x = p.ax * 2.0f * p.a, d1z = p.az * 2.0f * p.a, d2x = q.ax * 2.0f * q.a, d2z = q.az * 2.0f * q.a;
        const float p1x = p.x - p.ax * p.a, p1z = p.z - p.az * p.a, p2x = q.x - q.ax * q.a, p2z = q.z - q.az * q.a;
        const float rx = p1x - p2x, rz = p1z - p2z;
        const float aa = d1x * d1x + d1z * d1z, ee = d2x * d2x + d2z * d2z, ff = d2x * rx + d2z * rz;
        float u = 0.0f, v = 0.0f;
        if (aa <= 1e-6f && ee <= 1e-6f) {
        } else if (aa <= 1e-6f) {
            v = clampf(ff / ee, 0.0f, 1.0f);
        } else {
            const float cc = d1x * rx + d1z * rz;
            if (ee <= 1e-6f) {
                u = clampf(-cc / aa, 0.0f, 1.0f);
            } else {
                const float bb = d1x * d2x + d1z * d2z, den = aa * ee - bb * bb;
                u = den > 1e-6f ? clampf((bb * ff - cc * ee) / den, 0.0f, 1.0f) : 0.0f;
                v = (bb * u + ff) / ee;
                if (v < 0.0f) v = 0.0f, u = clampf(-cc / aa, 0.0f, 1.0f);
                else if (v > 1.0f) v = 1.0f, u = clampf((bb - cc) / aa, 0.0f, 1.0f);
            }
        }
        *dx = (p1x + d1x * u) - (p2x + d2x * v);
        *dz = (p1z + d1z * u) - (p2z + d2z * v);
    }
    static float penetration(const Body &p, const Body &q) {
        float dx, dz;
        closestSeg(p, q, &dx, &dz);
        return p.r + q.r - sqrtf(dx * dx + dz * dz);
    }
    Body marchBody(const March &m, int i) const {
        const float hx = marchHX_[m.kind], hz = marchHZ_[m.kind];
        return {m.x, m.z, sinf(m.th), cosf(m.th), maxf(0.0f, hz - hx), hx, hx * hz, i};
    }
    void collectBodies() {
        bodies_.clear();
        for (size_t i = 0; i < marchers_.size(); ++i)
            if (marchers_[i].live && marchers_[i].dying < 0.0f && marchers_[i].arb < kArbUp)
                bodies_.push_back(marchBody(marchers_[i], int(i)));
        for (size_t i = 0; i < buns_.size(); ++i) {
            const Bunny &b = buns_[i];
            if (!b.live) continue;
            bodies_.push_back({b.x, b.z, sinf(b.th), cosf(b.th), maxf(0.0f, hz_ - hx_), hx_, hx_ * hz_, -1 - int(i)});
        }
    }
    // The bodies within reach of (x, z), less the asker -- once per step.
    void gatherBodies(int self, float x, float z) {
        near_.clear();
        for (const Body &b : bodies_) {
            if (b.who == self) continue;
            const float dx = b.x - x, dz = b.z - z, R = kMarchLookM + 4.0f + b.a + b.r;
            if (dx * dx + dz * dz < R * R) near_.push_back(b);
        }
    }
    // How far a capsule of this size may slide down heading t before it sinks
    // deeper into any body in near_.
    float bodyAhead(float px, float pz, float t, float hx, float hz, float reach) const {
        if (near_.empty()) return reach;
        const float sx = sinf(t), cz = cosf(t);
        Body me{px, pz, sx, cz, maxf(0.0f, hz - hx), hx, 0.0f, 0};
        float pen0[64];
        const size_t n = near_.size() < 64 ? near_.size() : 64;
        for (size_t k = 0; k < n; ++k) pen0[k] = penetration(me, near_[k]);
        for (float d = kBunnySenseStep; d <= reach; d += kBunnySenseStep) {
            me.x = px + sx * d, me.z = pz + cz * d;
            for (size_t k = 0; k < n; ++k) {
                const float p = penetration(me, near_[k]);
                if (p > 0.0f && p > pen0[k] + 0.01f) return d - kBunnySenseStep;
            }
        }
        return reach;
    }
    // After every step: pairs still overlapping are pushed apart, the lighter
    // further, and neither into a solid.
    template <typename GroundF>
    void separateBodies(const GroundF &ground) {
        collectBodies();
        const size_t n = bodies_.size();
        for (size_t p = 0; p < n; ++p)
            for (size_t q = p + 1; q < n; ++q) {
                Body &A = bodies_[p], &Bq = bodies_[q];
                const float ddx = A.x - Bq.x, ddz = A.z - Bq.z, R = A.a + A.r + Bq.a + Bq.r;
                if (ddx * ddx + ddz * ddz >= R * R) continue;
                float dx, dz;
                closestSeg(A, Bq, &dx, &dz);
                float d = sqrtf(dx * dx + dz * dz);
                const float pen = A.r + Bq.r - d;
                if (pen <= 0.0f) continue;
                if (d < 1e-4f) dx = ddx + 1e-3f, dz = ddz, d = sqrtf(dx * dx + dz * dz) + 1e-6f;
                const float nx = dx / d, nz = dz / d, wa = Bq.w / (A.w + Bq.w + 1e-6f);
                auto push = [&](Body &b, float k) {
                    const float mx = b.x + nx * pen * k, mz = b.z + nz * pen * k;
                    float *X, *Z, *G, hx, hz;
                    if (b.who >= 0) {
                        March &m = marchers_[size_t(b.who)];
                        X = &m.x, Z = &m.z, G = &m.g, hx = marchHX_[m.kind], hz = marchHZ_[m.kind];
                    } else {
                        Bunny &r = buns_[size_t(-1 - b.who)];
                        X = &r.x, Z = &r.z, G = &r.g, hx = hx_, hz = hz_;
                    }
                    // A SWIMMER IS PUSHED THROUGH WATER LIKE GROUND -- see swims()
                    const bool sw = b.who >= 0 && swims(marchers_[size_t(b.who)].kind);
                    wetOk_ = sw;
                    const bool shut = blocked(mx, mz, *G, hx, hz);
                    wetOk_ = false;
                    if (shut || (!(sw && wet_ && wet_(mx, mz)) && fabsf(ground(mx, mz) - *G) > kBunnyStepM))
                        return false;
                    *X = mx, *Z = mz;
                    b.x = mx, b.z = mz;
                    return true;
                };
                if (!push(A, wa)) push(Bq, -1.0f);
                else if (!push(Bq, -(1.0f - wa))) push(A, 1.0f - wa);
            }
    }

    bool nearWater(float x, float z, float r) const {
        if (!wet_) return false;
        for (float d = 6.0f; d <= r; d += 8.0f)
            for (int k = 0; k < 8; ++k) {
                const float a = float(k) * 0.785398f;
                if (wet_(x + cosf(a) * d, z + sinf(a) * d)) return true;
            }
        return false;
    }

    // THE HERD, THE ALERT, THIRST -- once a frame, before the think.
    // -----------------------------------------------------------------------
    // THE FOX HUNTS THE RABBIT (user 2026-09-30, point 4: "chain reactions --
    // a predator chases prey").
    //
    // A red fox that is not at play with its mate and not running from you,
    // and is awake (marchActivity), goes for the nearest rabbit inside
    // kFoxSeeRabbitM: it is steered at it exactly as a chaser at play is at its
    // mate (the `play` steering in stepSkunk, the same whisker fan, the same
    // capped pace), and the rabbit, told by hunterOf, bolts away from the fox
    // rather than from you. The rabbit is quick and jinks; when the fox gets
    // within kFoxPounceM it has had its pounce and missed, and it sits the
    // next kFoxHuntCoolS out. It gives up past kFoxLoseRabbitM.
    // -----------------------------------------------------------------------
    // 60, not 22: the rabbits live round you and the foxes are spread wide -- at
    // 22 m a fox never met one (V2_HUNT_WHY: nearest 42-230 m). It scents them.
    static constexpr float kFoxSeeRabbitM = 60.0f, kFoxLoseRabbitM = 75.0f;
    static constexpr float kFoxPounceM = 1.0f, kFoxHuntCoolS = 25.0f, kRabbitHearsFoxM = 14.0f;
    void huntRabbit(March *s, uint32_t i) {
        const bool was = s->hunt;
        s->hunt = false;
        static const bool kWhy = std::getenv("V2_HUNT_WHY") != nullptr;   // a TEST knob: each fox, once a second
        if (kWhy && s->kind == kMarchRedFox && int(clock_ * 60.0f) % 60 == 0) {
            float nb = 1e9f;
            for (const Bunny &b : buns_)
                if (b.live) nb = fminf(nb, sqrtf((b.x - s->x) * (b.x - s->x) + (b.z - s->z) * (b.z - s->z)));
            std::printf("[hunt] fox %u act %.2f hunting %d play %d spooked %d cool %.0f bunny %.1f m hour %.1f\n", i,
                        double(marchActivity(s->kind, gDayHour)), int(was), int(s->play), int(s->spooked),
                        double(s->huntCool - clock_), double(nb), double(gDayHour));
        }
        if (s->kind != kMarchRedFox || s->play || s->spooked || clock_ < s->huntCool) return;
        if (!was && (marchActivity(s->kind, gDayHour) < 0.5f || rnd(i, uint32_t(clock_ * 2.0f)) > 0.02f)) return;
        const float r = was ? kFoxLoseRabbitM : kFoxSeeRabbitM;
        const Bunny *prey = nullptr;
        float best = r * r;
        for (const Bunny &b : buns_) {
            if (!b.live || b.dying >= 0.0f || fabsf(b.y - s->y) > 3.0f) continue;
            const float dx = b.x - s->x, dz = b.z - s->z, d2 = dx * dx + dz * dz;
            if (d2 < best) best = d2, prey = &b;
        }
        if (!prey) return;
        if (best < kFoxPounceM * kFoxPounceM) {   // the pounce -- and the miss
            s->huntCool = clock_ + kFoxHuntCoolS;
            return;
        }
        s->hunt = s->play = s->chaser = true;
        s->fx = prey->x, s->fz = prey->z;
        s->restT = 0.0f;
        s->seek = false;
        s->flee = true;
    }
    // the fox after this rabbit, if one is close enough for it to hear
    const March *hunterOf(const Bunny &b) const {
        for (const March &m : marchers_)
            if (m.live && m.hunt) {
                const float dx = m.x - b.x, dz = m.z - b.z;
                if (dx * dx + dz * dz < kRabbitHearsFoxM * kRabbitHearsFoxM) return &m;
            }
        return nullptr;
    }

    void behave(March *s, uint32_t i, float dt, float px, float pz) {
        // ONE THAT BOLTS TAKES THE REST WITH IT. Only an animal the PLAYER
        // spooked raises the alarm -- counting ones the alarm itself set off
        // would let two deer keep each other running for ever.
        const int herd = herdOf(s->kind);
        if (!s->flee && herd)
            for (const March &o : marchers_) {
                if (!o.live || &o == s || !o.spooked) continue;
                if (herdOf(o.kind) != herd) continue;
                const float dx = o.x - s->x, dz = o.z - s->z;
                if (dx * dx + dz * dz < kHerdAlarmM * kHerdAlarmM) {
                    s->flee = true;
                    break;
                }
            }
        // THE FIRST FRAME OF A FLIGHT: a deer freezes and stares, head up, and
        // stamps; a bear (most of the time) rears up to look and smell. Then
        // they go. Not again for a while -- a second alert on the way out would
        // read as indecision, not caution.
        if (s->flee && !s->wasFlee && clock_ > s->alertCool && !clips_[s->kind][kClipAlert].empty()) {
            const bool bear = fights(s->kind);
            if (!bear || rnd(i, 0x5C1u) < 0.7f) {
                // THE SKUNK'S WARNING IS LONG: it stands and stamps for two
                // seconds or more before it will go (see its row)
                if (s->kind == kMarchSkunk) s->gasDue = true;   // the warning ends in the spray
                s->alertT = bear ? kBearRearSec + rnd(i, 0x5C2u) * 1.2f
                            : (s->kind == kMarchSkunk || s->kind == kMarchPorcupine) ? 1.8f + rnd(i, 0x5C2u) * 0.9f
                                                     : 0.6f + rnd(i, 0x5C2u) * 0.5f;
                s->alertCool = clock_ + 15.0f;
                s->restT = 0.0f;
            }
        }
        s->wasFlee = s->flee;
        // -- A PAIR AT PLAY: bouts of ~24 s every 40, the roles swapping every
        //    3.5 s -- one runs at its mate, the other away, jinking (the steering
        //    is in stepSkunk). Both at the RUN, which is what `flee` gives the
        //    pace and the clip; a player close enough to spook either ends it.
        s->play = false;
        if (chaseKind(s->kind) && !s->spooked) {
            if (const March *mate = mateOf(*s)) {
                if (!mate->spooked) {
                    const uint32_t ch = hashU32(uint32_t(s->cx) * 911u + 7u, uint32_t(s->cz) * 919u + 11u);
                    const float off = hashUnit(0x7A11u, ch) * 40.0f;
                    if (fmodf(clock_ + off, 40.0f) < 24.0f) {
                        const int turn = int((clock_ + off) / 3.5f);
                        const bool first = s < mate;
                        s->play = true;
                        s->chaser = ((turn & 1) == 0) == first;
                        s->fx = mate->x, s->fz = mate->z;
                        s->restT = 0.0f;
                        s->seek = false;
                        s->flee = true;
                    }
                }
            }
        }
        huntRabbit(s, i);
        // THE NEUTRAL BEAR NOTICES YOU: walk up to one and it rears onto its
        // hind legs to look and smell -- and then goes back to what it was
        // doing. It does not run, and it does not come for you unless provoked.
        //
        // -- ...WHENEVER IT SEES YOU (user 2026-09-29: "have it where when the
        //    bear sees the player, it stands up") -----------------------------
        // It used to rear on crossing its 8 m flee sphere, four times in five --
        // which is most of the way to being on top of it. A bear SEES you from
        // kBearSeeM, and it stands up every time it first does (turning to face
        // you -- see the alert below), and again whenever you come back into
        // view after leaving it (kBearSeeM + 6 m, so the edge does not flicker).
        {
            // ...AND THE SILVERBACK STANDS AND BEATS HIS CHEST (2026-10-02): the
            // same edge, his alert is the display -- and its sound (displayEvents)
            const bool bear = s->kind == kMarchBear || s->kind == kMarchPolarBear || s->kind == kMarchSilverback;
            const float seeM = s->sawPlayer ? kBearSeeM + 6.0f : kBearSeeM;
            const bool sees = bear && !gLifeIgnoresPlayer && px * px + pz * pz < seeM * seeM;
            if (sees && !s->sawPlayer && s->angryUntil <= clock_ && clock_ > s->alertCool) {
                if (s->kind == kMarchSilverback) displayEv_.push_back({Vec3(s->x, s->y + 2.0f, s->z), s->kind});
                s->alertT = kBearRearSec + rnd(i, 0x5C4u) * 1.2f;
                s->alertCool = clock_ + 10.0f;
                s->restT = 0.0f;
                s->seek = false;
            }
            s->sawPlayer = sees;
        }
        if (fights(s->kind) && s->kind != kMarchBear && s->kind != kMarchPolarBear && s->angryUntil <= clock_ &&
            s->spooked && !s->wasSpooked && clock_ > s->alertCool && rnd(i, 0x5C3u) < 0.8f) {
            s->alertT = kBearRearSec + rnd(i, 0x5C4u) * 1.2f;
            s->alertCool = clock_ + 20.0f;
            s->restT = 0.0f;
        }
        s->wasSpooked = s->spooked;
        // A CUB KEEPS TO ITS MOTHER: toward her past 4 m, running past 9 m.
        s->follow = s->hurry = false;
        // ...AND AN ARCTIC GROUP TO ITS ELDEST (see groupKind): toward it past
        // a few bodies, running past twice that, so a herd grazes as a herd.
        if (groupKind(s->kind)) {
            const March *lead = nullptr;
            for (const March &o : marchers_)
                if (o.live && o.kind == s->kind && o.cx == s->cx && o.cz == s->cz && o.dying < 0.0f &&
                    (!lead || o.age > lead->age))
                    lead = &o;
            if (lead && lead != s) {
                const float fm = s->kind == kMarchCaribou ? 9.0f : s->kind == kMarchMuskOx ? 8.0f
                                 : s->kind == kMarchWalrus ? 7.0f : s->kind == kMarchAlligator ? 6.0f
                                 : s->kind == kMarchCamel ? 10.0f : 5.0f;   // a camel is ~3 m long
                const float dx = lead->x - s->x, dz = lead->z - s->z, d = sqrtf(dx * dx + dz * dz);
                s->fx = lead->x, s->fz = lead->z;
                s->follow = d > fm;
                s->hurry = d > 2.5f * fm;
                if (s->follow) s->restT = 0.0f;
            }
        }
        if (s->kind == kMarchBearCub || s->kind == kMarchGorilla || s->kind == kMarchGorillaBaby ||
            s->kind == kMarchChick) {
            const March *mom = nullptr;
            float best = 1e30f;
            const int pk = parentOf(s->kind);
            for (const March &o : marchers_) {
                if (!o.live || o.kind != pk) continue;
                const float dx = o.x - s->x, dz = o.z - s->z, d = dx * dx + dz * dz;
                if (o.cx == s->cx && o.cz == s->cz && d < best) best = d, mom = &o;
            }
            if (mom) {
                const float d = std::sqrt(best);
                const bool troop = s->kind == kMarchGorilla;   // a female a little further off her silverback
                const bool baby = s->kind == kMarchGorillaBaby;   // an infant close at its mother's side
                const bool chick = s->kind == kMarchChick;   // a chick at the hen's feet, running to catch her up
                s->fx = mom->x, s->fz = mom->z;
                s->follow = d > (chick ? 0.9f : baby ? 2.5f : troop ? 6.0f : 4.0f);
                s->hurry = d > (chick ? 2.2f : baby ? 6.0f : troop ? 14.0f : 9.0f);
                if (s->follow) s->restT = 0.0f;
            }
        }
        if (s->alertT > 0.0f) {
            s->alertT -= dt;
            // ...AND WHEN IT ENDS, IT THINKS AGAIN AT ONCE. The alert leaves it
            // facing you; without a fresh think it bolted the way it was
            // staring -- AT you -- until the whim clock ran out (V2_DEER_WATCH:
            // 1.5 m closer at 7 m/s before it turned).
            if (s->alertT <= 0.0f && !marchOldTurn()) s->whimAt = 0.0f, s->holdAt = 0.0f;
            // ...BUT NOT WITH YOU ON TOP OF IT: close in and it goes at once
            // (the bear still has to come down off its hind legs first).
            // (a neutral bear is only looking, so it stays up)
            if (px * px + pz * pz < 4.0f * 4.0f && !fights(s->kind) && s->kind != kMarchSkunk &&
                s->kind != kMarchPorcupine && s->kind != kMarchArmadillo)
                s->alertT = minf(s->alertT, 0.0f);
            // it faces you -- except the porcupine, which turns its BACK, quills first
            s->thWant = s->kind == kMarchPorcupine ? atan2f(px, pz) : atan2f(-px, -pz);
        }
        if (s->flee) s->seek = false;
        s->thirst += dt;
    }

    // THIRST. After a minute or two without a drink it looks for water within
    // ~35 m and walks there; at the bank it stops, turns to the water and
    // drinks. True when it has just begun drinking.
    bool thirstThink(March *s, uint32_t i, float hz) {
        if (!wet_) return false;
        // V2_THIRST_SEC: a TEST knob, so a headless run sees a drink in seconds.
        static const float kThirst = std::getenv("V2_THIRST_SEC") ? float(std::atof(std::getenv("V2_THIRST_SEC"))) : kThirstSec;
        const float need = kThirst * (0.7f + 0.6f * hashUnit(0x7417u, i));
        if (s->thirst < need) return false;
        // AT THE WATER: any bearing near the one it is going (or facing) that
        // has water just past its nose.
        const float reachW = hz + 0.9f;
        const float base = s->seek ? atan2f(s->goalX - s->x, s->goalZ - s->z) : s->th;
        for (int k = 0; k <= 4; ++k) {
            const float t = base + float((k + 1) / 2) * ((k & 1) ? 0.45f : -0.45f);
            if (wet_(s->x + sinf(t) * reachW, s->z + cosf(t) * reachW)) {
                s->thWant = t;
                s->act = kClipDrink;
                s->restT = 5.0f + 4.0f * rnd(i, 0x5B3u);
                s->thirst = 0.0f;
                s->seek = false;
                return true;
            }
        }
        if (!s->seek || clock_ > s->seekUntil) {
            s->seek = false;
            static const float kRing[] = {5.0f, 9.0f, 14.0f, 20.0f, 27.0f, 35.0f};
            const float a0 = rnd(i, 0x5B5u) * 6.2831853f;
            for (const float r : kRing)
                for (int k = 0; k < 16; ++k) {
                    const float a = a0 + float(k) * (6.2831853f / 16.0f);
                    const float wx = s->x + sinf(a) * r, wz = s->z + cosf(a) * r;
                    if (!wet_(wx, wz)) continue;
                    s->seek = true;
                    s->goalX = wx, s->goalZ = wz;
                    s->seekUntil = clock_ + 45.0f;
                    return false;
                }
            s->thirst = need * 0.5f;   // none near: it will think of it again later
        }
        return false;
    }

    // A REST IS SPENT GRAZING OR STANDING AND LOOKING ABOUT -- each its own
    // length. A deer grazes most of the time it stops; a bear noses about.
    void chooseAct(March *s, uint32_t i) {
        const float grazeP = s->kind == kMarchBear ? 0.45f : (s->kind == kMarchFox || s->kind == kMarchRedFox) ? 0.30f
                             : s->kind == kMarchMoose ? 0.70f : s->kind == kMarchPorcupine ? 0.60f
                             : s->kind == kMarchArmadillo ? 0.70f : s->kind == kMarchMouse ? 0.50f
                             : s->kind == kMarchSkunk ? 0.70f : s->kind == kMarchSquirrel ? 0.45f
                             : s->kind == kMarchMuskOx ? 0.75f : s->kind == kMarchWolf ? 0.25f   // nose down, not grazing
                             : s->kind == kMarchBeaver ? 0.60f : s->kind == kMarchHare ? 0.55f
                             : s->kind == kMarchChipmunk ? 0.50f : s->kind == kMarchGrouse ? 0.60f : 0.65f;
        if (rnd(i, 0x5B1u) < grazeP) {
            s->act = kClipGraze;
            s->restT = 4.0f + 5.0f * rnd(i, 0x5B2u);
        } else {
            s->act = kClipIdle;
            s->restT = 2.5f + 3.0f * rnd(i, 0x5B4u);
        }
    }

    // WHICH CLIP IS DRAWN, and where in it. The walk is march_ on the old
    // clock (s->frame, eased with the pace); every other clip runs on its own.
    void advanceClip(March *s, float dt, bool open, bool turnStep = false) {
        const int kd = s->kind;
        const bool old = marchOldTurn();
        int want = kClipWalk;
        // STILL MOVING, IT KEEPS ITS LEGS: a rest that begins at a walk used to
        // show the graze or the idle while the body slid on to a stop. Now the
        // walk plays on, slowing with the pace, until it is nearly still.
        const bool coasting = !old && s->spd > 0.3f * speed_[kd];
        // THE GAIT IS THE PACE: whenever its legs are moving, walk or run is
        // picked by how fast the body actually goes -- a deer swerving round a
        // trunk at 8 m/s showed the walk until it had slowed.
        // (a pair at play runs at kMarchPlayMaxV, so its gallop starts halfway to that)
        const float runV = (s->play && !s->spooked) ? minf(fleeSpeed_[kd], kMarchPlayMaxV) : fleeSpeed_[kd];
        const int gait = s->spd > 0.5f * (speed_[kd] + runV) ? kClipRun : kClipWalk;
        if (s->alertT > 0.0f) want = kClipAlert;
        else if (s->restT > 0.0f) want = coasting ? gait : s->act;
        else if (!old && (open || turnStep || coasting)) want = gait;   // stepping round -- see stepSkunk
        // (setting off: the walk from the first step, its rate ramping with the
        //  pace -- the idle here slid the standing pose up to walking speed)
        else if (!open || s->spd < 0.25f * speed_[kd]) want = (coasting && open) ? kClipWalk : kClipIdle;
        else if (s->spd > 0.5f * (speed_[kd] + fleeSpeed_[kd])) want = kClipRun;
        // a clip this animal has not got: stand, if it can; else walk
        if (want != kClipWalk && clips_[kd][want].empty())
            want = (want != kClipRun && !clips_[kd][kClipIdle].empty()) ? kClipIdle : kClipWalk;
        if (want != s->clip) {
            // WALK, RUN AND IDLE NEVER FLICKER: one of them held for less than
            // kMarchClipHoldSec is kept a moment longer. The alert and a rest's
            // own clip are intentions and go at once.
            auto loco = [](int c) { return c == kClipWalk || c == kClipRun || c == kClipIdle; };
            if (!old && loco(want) && loco(s->clip) && clock_ - s->clipAt < kMarchClipHoldSec) {
                want = s->clip;
            } else {
                // ...AND A GAIT CHANGE KEEPS ITS PLACE IN THE STRIDE: walk to run
                // and back carry the phase across, so the legs do not snap to
                // frame 0 of the other cycle.
                const int nWalk = int(march_[kd].size()), nRun = int(clips_[kd][kClipRun].size());
                if (!old && want == kClipRun && s->clip == kClipWalk && nWalk > 0 && nRun > 0)
                    s->cf = fmodf(s->frame, float(nWalk)) / float(nWalk) * float(nRun);
                else if (!old && want == kClipWalk && s->clip == kClipRun && nWalk > 0 && nRun > 0)
                    s->frame = fmodf(s->cf, float(nRun)) / float(nRun) * float(nWalk), s->cf = 0.0f;
                else
                    s->cf = 0.0f;
                s->clip = want;
                s->clipAt = clock_;
            }
        }
        if (want == kClipWalk) return;
        const mammalgen::ClipSpec cs = clipSpec_[kd][want];
        const int n = int(clips_[kd][want].size());
        // -- THE BAKED REAR-UP: RISE, HOLD STILL, COME DOWN ------------------
        //
        // (user 2026-09-28: "the bear glitches a bit when standing up. it
        //  glitches between standing up and resting".) Two things did it. The
        // hold was four poses of a five-second standing idle cycled at the
        // rise's quickened rate -- a bear twitching between stances -- and the
        // way down was the rise played backwards, which runs through the
        // crouch the artist put before the spring: the bear sank to the ground
        // and popped back up on all fours. Now the hold is ONE still frame and
        // the way down is the model's own Trans_StandHind_to_Stand, timed to
        // end as the alert does.
        if (want == kClipAlert && cs.hold >= 0 && cs.down > cs.hold && cs.down < n) {
            const int downN = n - cs.down;
            const float downSec = float(downN) / maxf(0.1f, cs.fps);
            if (s->alertT < downSec) {
                const float u = 1.0f - maxf(0.0f, s->alertT) / downSec;   // 0 -> 1 on the way down
                s->cf = float(cs.down) + u * float(downN - 1);
            } else if (s->cf < float(cs.hold)) {
                s->cf = minf(float(cs.hold), s->cf + dt * cs.fps);   // rising
            } else {
                s->cf = float(cs.hold);   // standing, still
            }
            return;
        }
        // -- ...AND THE SAME THREE PARTS FOR A HEAD THAT GOES DOWN TO EAT --
        //
        // (user 2026-09-28: "shouldnt the camel be reaching all the way down
        // to the ground to 'eat'".) The camel's graze and drink are the head
        // going down, the chewing (which loops), and the head coming back up
        // -- timed, like the rear-up, to end as the rest does, rather than the
        // head snapping up when the rest runs out.
        if ((want == kClipGraze || want == kClipDrink) && cs.hold > 0 && cs.down > cs.hold && cs.down < n) {
            const int downN = n - cs.down;
            const float downSec = float(downN) / maxf(0.1f, cs.fps);
            if (s->restT < downSec) {
                const float u = 1.0f - maxf(0.0f, s->restT) / downSec;
                s->cf = float(cs.down) + u * float(downN - 1);
            } else {
                s->cf += dt * cs.fps;
                if (s->cf >= float(cs.down))
                    s->cf = float(cs.hold) + fmodf(s->cf - float(cs.hold), float(cs.down - cs.hold));
            }
            return;
        }
        // THE BEAR COMES DOWN before it runs: the rise, played backwards, over
        // the alert's last moments. The rise is the clip up to its loop point.
        const float top = float(maxi(1, (cs.loopFrom > 0 ? cs.loopFrom : n) - 1));
        const float down = top / maxf(0.1f, cs.fps);
        if (want == kClipAlert && fights(kd) && s->alertT < down && s->cf >= top) {
            s->cf = top * maxf(0.0f, s->alertT) / down;
            return;
        }
        s->cf += dt * cs.fps;
        if (s->cf >= float(n)) {
            const int lf = mini(cs.loopFrom, n - 1);
            s->cf = float(lf) + fmodf(s->cf - float(lf), float(maxi(1, n - lf)));
        }
    }

    // Its instance: a free yaw, a walk frame, and -- for the porcupine only --
    // a bake table.
    //
    // THE NOTE THAT USED TO BE HERE SAID "no bake table, because a march has
    // nothing baked into it", and it was right about a strip nobody could
    // edit. The porcupine stands on the asset editor's deck now, so the wood
    // has to READ what that deck exports or the tool is nudging a table
    // nothing consumes -- which is the one failure a bake table exists to
    // prevent, and the reason the deck and the wood both draw through poseOf.
    //
    // The other three keep the identity bake, which is byte-for-byte what
    // BunnyBake{} was: src comes from the slot, offsets and turns are zero.
    void putSkunk(World &world, int slot, const March &s) const {
        if (!s.live || march_[s.kind].empty()) {
            world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
            return;
        }
        // THE CLIP IT IS IN -- walk unless advanceClip says otherwise.
        const bool inClip = s.clip != kClipWalk && s.clip >= 0 && s.clip < kClipCount &&
                            !clips_[s.kind][s.clip].empty();
        const std::vector<Frame> &strip = inClip ? clips_[s.kind][s.clip] : march_[s.kind];
        const int n = int(strip.size());
        const int fi = maxi(0, mini(n - 1, int(inClip ? s.cf : s.frame)));
        // THE SLOT IS WHEN, `src` IS WHICH FRAME PLAYS THEN -- see BunnyBake.
        // So the walk clock picks the SLOT and the table picks the frame, and
        // a reorder exported off the deck is expressible without touching a
        // .vox. Bounded by the table's own length, not the strip's, for the
        // reason the editor's enter() is.
        BunnyBake bk{fi, 0, 0, 0, 0, 0};
        if (s.kind == kMarchPorcupine && oldPorcupine() && fi < bunnyBakeCount(kStripPorcupine))
            bk = bunnyBake(kStripPorcupine)[fi];
        const int src = maxi(0, mini(n - 1, bk.src));
        // A BIG ANIMAL IS NEVER GROWN IN OR SHRUNK OUT -- born far off and out
        // of sight instead (see fillSkunks); scaled from nothing, a six-metre
        // camel was a thing swelling out of the ground.
        const bool big = farRing(s.kind);
        const BunnyPose p = poseOf(strip[size_t(src)], bk, s.th,
                                   big ? 1.0f : fadeOf(s.age, s.dying), Vec3(s.x, s.y, s.z), s.tiltP, s.tiltR);
        if (p.model < 0) {
            world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
            return;
        }
        // THE ANIMAL, NOT ITS BOX -- see World::place. Ten frames that are not
        // one size, under a transform that also carries the fade.
        const float anchor[3] = {p.ax, p.ay, p.az};
        // -- ...AND THE TURN, WHICH THE TRANSLATION CANNOT CARRY -----------
        //
        // (user 2026-09-21: "the life is still ghosting".)
        //
        // place() differences the model's BOX CENTRE, so it describes where the
        // animal WENT and nothing about where it FACED. A marcher turns at
        // kMarchYaw -- two radians a second -- and a body turning on the spot
        // moves every voxel of itself while its centre barely moves, so Ray
        // Reconstruction is told the surface held still and blends two
        // headings. That is the same artefact, in the same channel, that the
        // perched songbirds were reported for twice.
        //
        // THE PIVOT IS THE MOTION ANCHOR, not the box centre: the animal turns
        // about itself, and the anchor is the point this file already treats as
        // "where the animal is" (see the note over poseOf and
        // [[v2-flyer-motion-anchor]]). Using the box centre would describe a
        // turn about a point that is not on the animal.
        //
        // THE TURN IS NO LONGER HANDED IN: it is in p.m, and setFlyerInstance
        // derives it from there, about this same anchor (user 2026-09-24).
        world.setFlyerInstance(slot, p.model, p.m, p.tx, p.ty, p.tz, nullptr, true, nullptr,
                               anchor);
    }

    // A hash stream per bunny that moves with the clock, so two tenancies of
    // one slot do not produce the same animal.
    float rnd(uint32_t i, uint32_t salt) const {
        return hashUnit(salt, hashU32(i * 2654435761u, uint32_t(clock_ * 1000.0f)));
    }

    // -- THE FADE, WHICH IS THE BUTTERFLIES' ------------------------------
    static float fadeOf(float age, float dying) {
        const float in = saturate(age / kBunnyFadeSec);
        const float sm = in * in * (3.0f - 2.0f * in);
        const float out = dying >= 0.0f ? saturate(1.0f - dying / kBunnyFadeSec) : 1.0f;
        return kBunnyFadeMin + (1.0f - kBunnyFadeMin) * sm * out;
    }

    // The slot is given up when its SITE leaves range, never when the animal
    // does -- and it shrinks out over most of a second rather than vanishing.
    void recycle(const Vec3 &player, float dt) {
        for (Bunny &b : buns_) {
            if (!b.live) continue;
            const float dx = b.sx - player.x, dz = b.sz - player.z;
            const bool gone = dx * dx + dz * dz > kBunnyKeepM * kBunnyKeepM;
            b.age += dt;
            if (gone && b.dying < 0.0f) b.dying = 0.0f;
            if (!gone && b.dying >= 0.0f) b.dying = -1.0f;
            if (b.dying >= 0.0f) {
                b.dying += dt;
                if (b.dying >= kBunnyFadeSec) b.live = false;
            }
        }
    }

    bool claimed(int cx, int cz) const {
        for (const Bunny &b : buns_)
            if (b.live && b.cx == cx && b.cz == cz) return true;
        return false;
    }

    // -----------------------------------------------------------------------
    // FILL FROM THE LATTICE, which is this engine's rule for every population:
    // a site is a fact about the world, computed from its cell's coordinates,
    // and what a population does is CLAIM sites rather than invent them. So a
    // bunny you walk away from and come back to is the same bunny in the same
    // patch of wood.
    // -----------------------------------------------------------------------
    BirthGate birth_;
    float faceX_ = 0.0f, faceZ_ = 0.0f;   // see setFacing
    // WHERE THINGS WERE KILLED, one per gait -- see KillHold in core/noise.h.
    KillHold bunHold_, marchHold_;
    // WHEN A KIND THAT FOUND NO SITE MAY LOOK AGAIN -- see fillSkunks. On the
    // population's own clock, so a paused or scripted run agrees with it.
    static constexpr float kMarchRetrySec = 0.25f;
    static constexpr int kMarchBirthsPerFrame = 3;   // see fillSkunks
    float marchRetryAt_[kMarchKinds] = {};
    float bunRetryAt_ = 0.0f;

    template <typename GroundF>
    void fill(const Vec3 &player, const GroundF &ground) {
        int free = 0;
        for (size_t i = 0; i < buns_.size(); ++i)
            free += (buns_[i].live || bunHold_.held(int(i))) ? 0 : 1;
        if (!free) return;
        // The marchers' retry rule -- see fillSkunks. A rabbit in a dune field
        // has nowhere to be born, and the scan that says so need not run every
        // frame to go on saying it.
        if (clock_ < bunRetryAt_) return;

        const int r = int(kBunnySpawnM / kBunnyCellM) + 1;
        const int c0x = int(floorf(player.x / kBunnyCellM));
        const int c0z = int(floorf(player.z / kBunnyCellM));
        for (size_t i = 0; i < buns_.size(); ++i) {
            Bunny &b = buns_[i];
            if (b.live || bunHold_.held(int(i))) continue;   // see KillHold
            // IN HASH ORDER, NOT NEAREST FIRST -- see siteOrder in
            // core/noise.h. Nearest-first put both rabbits inside nine metres
            // of the player on a ninety-six metre disc, which is "the life
            // clusters around the player on spawn" and "further out it is
            // sparse" in one rule.
            int bcx = 0, bcz = 0;
            float bx = 0, bz = 0, best = 2.0f;
            bool found = false;
            for (int dz = -r; dz <= r; ++dz)
                for (int dx = -r; dx <= r; ++dx) {
                    const int cx = c0x + dx, cz = c0z + dz;
                    if (claimed(cx, cz)) continue;
                    float sx = 0, sz = 0;
                    siteOf(kBunnyCellM, kBunnySalt, cx, cz, &sx, &sz);
                    const float ex = sx - player.x, ez = sz - player.z;
                    const float d2 = ex * ex + ez * ez;
                    if (d2 > kBunnySpawnM * kBunnySpawnM) continue;
                    const float ord = siteOrder(kBunnySalt, cx, cz);
                    if (ord >= best) continue;
                    // NOT WHERE ONE WAS JUST KILLED -- see KillHold.
                    if (bunHold_.within(sx, sz, kKillQuietM)) continue;
                    // NOT WHERE YOU CAN WATCH IT ARRIVE -- see kBirthMinM. It
                    // matters less than it did now the claim is not
                    // nearest-first, but a hash order still lands on a near
                    // cell sometimes and thirty metres is thirty metres.
                    if (!birth_.may(d2)) continue;
                    // FLAT ENOUGH TO STAND ON. One probe and its four
                    // neighbours: a rabbit on a cliff face is worse than no
                    // rabbit, and this is the cheapest honest test there is.
                    const float g0 = ground(sx, sz);
                    const float sl = maxf(maxf(fabsf(ground(sx + 1.0f, sz) - g0),
                                               fabsf(ground(sx - 1.0f, sz) - g0)),
                                          maxf(fabsf(ground(sx, sz + 1.0f) - g0),
                                               fabsf(ground(sx, sz - 1.0f) - g0)));
                    if (sl > kBunnyStepM) continue;
                    // -- AND IN A WOOD ------------------------------------
                    //
                    // The rabbit is the one mammal with no row in kMarchSpec,
                    // so it is the one that never had this test -- and until
                    // there was a treeless band, not having it cost nothing.
                    // It costs five rabbits on a dune field now. Same shape as
                    // the marchers' gate twenty lines up, same mask, asked of
                    // the SITE rather than of the animal for the same reason.
                    // ...AND NOT THE SWAMP -- see marchSiteWoods; the rabbit is not on its roster.
                    // NOT THE BIRCH EITHER (2026-09-30): the cottontail is not the
                    // Boundary Waters' rabbit -- the snowshoe hare is (kMarchHare).
                    if (wood_ && !(wood_(sx, sz) & uint8_t(kWoodGreen & ~(kWoodSwamp | kWoodBirch)))) continue;
                    // ...NOR INSIDE ANYTHING. A site is a fact about the world
                    // and so is the boulder standing on it; the lattice does not
                    // know about the scatter, so this is where the two meet.
                    if (blocked(sx, sz, g0)) continue;   // water included -- see blocked()
                    best = ord;
                    bcx = cx;
                    bcz = cz;
                    bx = sx;
                    bz = sz;
                    found = true;
                }
            if (!found) {
                bunRetryAt_ = clock_ + kMarchRetrySec;
                break;
            }

            b = Bunny{};
            b.live = true;
            b.cx = bcx;
            b.cz = bcz;
            b.sx = bx;
            b.sz = bz;
            b.x = bx;
            b.z = bz;
            // BEFORE groundUnder, which reads it: the footprint it samples is
            // rotated into the animal's own frame.
            b.th = rnd(uint32_t(i), 0xB1u) * 6.2831853f;
            b.g = groundUnder(b, ground);
            b.y = b.g;
            b.state = kSit;
            b.hold = kBunnySitMin + rnd(uint32_t(i), 0xB2u) * (kBunnySitMax - kBunnySitMin);
        }
    }

    // -----------------------------------------------------------------------
    // ONE BUNNY.
    // -----------------------------------------------------------------------
    template <typename GroundF>
    void step(Bunny *b, uint32_t i, float dt, const Vec3 &player, const GroundF &ground) {
        // -- A PERSON TOO CLOSE ------------------------------------------
        const float px = b->x - player.x, pz = b->z - player.z;
        const float py = b->y - (player.y - 1.0f);
        if (!gLifeIgnoresPlayer && px * px + py * py + pz * pz < kBunnyThreatM * kBunnyThreatM)
            b->fleeUntil = clock_ + kBunnyFleeHold;
        const bool fleeing = clock_ < b->fleeUntil;

        b->t += dt * (fleeing ? kBunnyFleeMul : 1.0f);
        // CLEARED EVERY FRAME, and only the turn branch sets it. A spin field
        // that is merely left behind is worse than none: the rabbit would go on
        // publishing the last turn it made for the rest of its life, and a
        // motion vector that is wrong every frame is exactly what this is meant
        // to cure. setFlyerInstance drops a zero angle, so a sitting rabbit
        // publishes no spin at all.
        b->dth = 0.0f;

        switch (b->state) {
            case kSit:
                // A STARTLED RABBIT DOES NOT SIT. It is the one state the flee
                // cuts short outright rather than merely speeding up.
                if (b->t < b->hold && !fleeing) break;
                choose(b, i, player, fleeing, ground);
                break;

            case kTurn: {
                const float u = saturate(b->t / kBunnyTurnSec);
                // Eased, so the turn starts and finishes at rest -- a rabbit
                // swivels, it does not spin at a constant rate.
                const float wasTh = b->th;
                b->th = b->th0 + (b->th1 - b->th0) * (u * u * (3.0f - 2.0f * u));
                // The frame's own turn, for the motion vector -- see putBunny.
                b->dth = angleTo(b->th - wasTh);
                if (u >= 1.0f) {
                    b->th = b->th1;
                    // Straight into a hop when running: a turn that ends in a
                    // sit is how a fleeing animal gets caught.
                    if (fleeing) choose(b, i, player, true, ground);
                    else sit(b, i);
                }
                break;
            }

            case kHop: {
                const float u = saturate(b->t / kBunnyHopSec);
                b->x = b->hopFromX + sinf(b->th) * kBunnyHopM * u;
                b->z = b->hopFromZ + cosf(b->th) * kBunnyHopM * u;
                // THE ARC IS A SINE AND THE GROUND IS FOLLOWED UNDER IT, so a
                // bound across sloping ground lands on the slope rather than
                // at the height it took off from.
                if (u >= 1.0f) {
                    if (fleeing) choose(b, i, player, true, ground);
                    else sit(b, i);
                }
                break;
            }
        }

        // -- THE FLOOR, LAST AND UNCONDITIONALLY ----------------------------
        //
        // UP AT ONCE, DOWN GENTLY. A symmetric ease lags behind rising ground,
        // so every hop up a slope put the body under the terrain for a fraction
        // of a second -- and a wood is all slope, so that is a rabbit
        // permanently half buried. A thing standing ON the ground may never be
        // BELOW it, so the rise is not eased at all and only the fall is
        // smoothed. The butterflies' ground memory (kFlyGRefFallM) and the
        // songbirds' terrain follow are the same asymmetry for the same reason.
        //
        // AND IT IS THE LAST THING THAT HAPPENS, which is the other half. It
        // used to run inside the switch, BEFORE choose() could change the
        // heading -- so on the frame a hop began, the floor had been computed
        // for the footprint of the direction the animal was facing a moment
        // ago. Measured: 17 samples in 90,000 sat up to one voxel under the
        // ground, every one of them that frame. Applied here there is no state
        // change left for it to be stale against.
        // -- AND IF IT IS SOMEHOW INSIDE SOMETHING, IT COMES OUT -----------
        //
        // The fan refuses to hop into a boulder and the spawn refuses to be
        // born in one, which between them should make this unreachable. It is
        // here for the case neither covers: a chunk streaming in UNDER a bunny
        // that is already standing there. Steering cannot fix that -- the
        // animal is already inside -- so it is pushed out along the shortest
        // way, which is the same argument separateFish makes for the salmon.
        const std::vector<Solid> &allS = solidList();
        for (const uint32_t si : solidsNear(b->x, b->z, maxf(hx_, hz_) + 1.0f)) {
            const Solid &sd = allS[si];
            if (sd.top <= b->g + kBunnyStepM) continue;
            const float ex = sd.hx + hx_, ez = sd.hz + hz_;
            if (ex <= 0.0f || ez <= 0.0f) continue;
            const float ux = (b->x - sd.cx) / ex, uz = (b->z - sd.cz) / ez;
            const float q = ux * ux + uz * uz;
            if (q >= 1.0f || q < 1e-8f) continue;
            const float k = 1.0f / sqrtf(q);
            b->x = sd.cx + ux * ex * k;
            b->z = sd.cz + uz * ez * k;
        }

        const float gh = groundUnder(*b, ground);
        // A STEP DOWN IS EASED, A LEDGE IS A FALL (2026-09-30) -- see
        // stepSkunk's floor: making every 10 cm step a tiny drop is what made
        // the walkers stutter downhill.
        if (gh >= b->g) {
            b->g = gh;
            b->fallV = 0.0f;
        } else if (b->fallV < 0.0f || b->g - gh > kMarchStepDownM) {
            b->fallV -= kGravity * dt;
            b->g = maxf(gh, b->g + b->fallV * dt);
            if (b->g <= gh) b->fallV = 0.0f;
        } else {
            b->g = maxf(gh, b->g + (gh - b->g) * (1.0f - expf(-14.0f * dt)));
        }
        // -- THE RISE, AND A TURN GETS IT TOO ------------------------------
        //
        // A TURN IS A HOP THAT GOES NOWHERE. The three strips are the SAME
        // ELEVEN FRAMES -- measured off the .vox files, identical bounding
        // boxes, identical centroids and 54 voxels on every frame of all
        // three -- so a swivelling rabbit is already DRAWING itself leaving
        // the ground. Only the body was not moving with it, and the result is
        // the one the user reported: the animal that hops in place does not
        // match the one that hops forward.
        //
        // PHASED ON THE STATE'S OWN CYCLE rather than on kBunnyHopSec for
        // both, so the two constants happening to be equal today is not
        // load-bearing -- if a turn is ever given its own duration the arc
        // still starts and ends with it instead of drifting out of phase.
        //
        // kSit is the only state left on the floor, which is right: a sitting
        // rabbit holds frame 0, and frame 0 is the crouch.
        const float cyc = (b->state == kTurn) ? kBunnyTurnSec : kBunnyHopSec;
        const float arc =
            (b->state == kSit) ? 0.0f : sinf(saturate(b->t / cyc) * 3.14159265f);
        b->y = b->g + arc * kBunnyHopRiseM;
    }

    void sit(Bunny *b, uint32_t i) {
        b->state = kSit;
        b->t = 0.0f;
        b->hold = kBunnySitMin + rnd(i, 0xB3u) * (kBunnySitMax - kBunnySitMin);
    }

    // -----------------------------------------------------------------------
    // WHAT TO DO NEXT: hop if the ground ahead takes one, turn if it does not.
    //
    // THE HEADING IS DECIDED HERE AND NOWHERE ELSE, which is what keeps the
    // three forces on it -- the leash, the flee and the plain wander -- from
    // fighting each other frame by frame. A rabbit commits to a direction and
    // then executes it.
    // -----------------------------------------------------------------------
    template <typename GroundF>
    void choose(Bunny *b, uint32_t i, const Vec3 &player, bool fleeing, const GroundF &ground) {
        float want = b->th;
        const float lx = b->x - b->sx, lz = b->z - b->sz;
        const bool outside = lx * lx + lz * lz > kBunnyLeashM * kBunnyLeashM;
        if (fleeing) {
            // Directly away, with a little scatter so a pair startled together
            // does not leave along one line.
            want = atan2f(b->x - player.x, b->z - player.z) +
                   (rnd(i, 0xB4u) - 0.5f) * 0.8f;
        } else if (outside) {
            // HOME BEATS THE WANDER. The slot is recycled on the SITE, so a
            // bunny that had wandered a hundred metres off would be taken away
            // while it was still in plain view -- the same trap the lily pads
            // needed a leash for.
            want = atan2f(-lx, -lz) + (rnd(i, 0xB5u) - 0.5f) * 0.7f;
        } else {
            want = b->th + (rnd(i, 0xB6u) - 0.5f) * 2.4f;
        }

        // -- THE WHISKER FAN, SWEPT ABOUT WHAT IT WANTED ------------------
        //
        // The intent above is what it would LIKE to do; this is what the world
        // will let it. Seven headings measured, the freest wins, and a bias
        // toward the intent so a bunny with open ground all round still goes
        // where it meant to.
        {
            float best = -1e9f, bestTh = want;
            for (int k = -kBunnyWhiskers; k <= kBunnyWhiskers; ++k) {
                const float off = float(k) * kBunnyWhiskerRad;
                const float sc = clearAhead(*b, want + off, ground) - fabsf(off) * 0.35f;
                if (sc > best) { best = sc; bestTh = want + off; }
            }
            want = bestTh;
        }

        // Is the ground a bound away actually landable, and is anything in it?
        const float nx = b->x + sinf(want) * kBunnyHopM;
        const float nz = b->z + cosf(want) * kBunnyHopM;
        const bool landable =
            fabsf(ground(nx, nz) - b->g) <= kBunnyStepM && !blocked(nx, nz, b->g);

        const float roll = rnd(i, 0xB7u);
        const bool wantHop = fleeing || roll < kBunnyHopChance;
        // A TURN IS ALSO THE ANSWER TO A WALL, which is why the two are decided
        // together: a bunny facing a step it cannot take turns away from it
        // rather than standing there re-rolling a hop it will never be allowed.
        if (wantHop && landable && fabsf(angleTo(want - b->th)) < 0.5f) {
            b->state = kHop;
            b->t = 0.0f;
            b->th = want;
            b->hopFromX = b->x;
            b->hopFromZ = b->z;
            return;
        }

        b->state = kTurn;
        b->t = 0.0f;
        b->th0 = b->th;
        const float err = angleTo(want - b->th);
        // ...capped to one cycle of the strip, so several turns in a row is how
        // a big change of heading happens. The strip is what it is.
        const float d = clampf(err, -kBunnyTurnRad, kBunnyTurnRad);
        b->th1 = b->th + (fabsf(d) < 0.05f ? (rnd(i, 0xB8u) < 0.5f ? -kBunnyTurnRad : kBunnyTurnRad)
                                           : d);
        b->dirRight = (b->th1 > b->th) ? 1 : 0;
    }

    static float angleTo(float d) { return atan2f(sinf(d), cosf(d)); }

    // -----------------------------------------------------------------------
    // THE INSTANCE.
    //
    // WHICH STRIP IS PLAYING IS THE STATE, and the frame within it is the
    // state's own progress rather than a free-running clock -- a hop has to
    // land on the last frame exactly as the body lands, or the animal snaps.
    // -----------------------------------------------------------------------
    void put(World &world, int slot, const Bunny &b) const {
        if (!b.live || hop_.empty()) {
            world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
            return;
        }
        int si = kStripHop;
        float u = 0.0f;
        if (b.state == kHop) {
            u = saturate(b.t / kBunnyHopSec);
        } else if (b.state == kTurn) {
            si = b.dirRight ? kStripTurnR : kStripTurnL;
            if (stripOf(si).empty()) si = kStripHop;
            u = saturate(b.t / kBunnyTurnSec);
        }
        // -- A SITTING RABBIT IS DOING SOMETHING -----------------------------
        // A sit of a second or more plays one of its three sitting clips --
        // nibbling most often, then looking about, then grooming -- chosen per
        // sit (the slot and the sit's own length), from the crouch the hop ends
        // in, which is where every one of them starts.
        if (b.state == kSit && b.hold > 1.0f && !sitIdle_.empty() && !sitGraze_.empty() && !sitGroom_.empty() &&
            !gridBunny()) {
            const float r = hashUnit(0x51Du, hashU32(uint32_t(slot) * 2654435761u, uint32_t(b.hold * 1000.0f)));
            const bool look = r >= 0.45f && r < 0.75f;
            const std::vector<Frame> &st = r < 0.45f ? sitGraze_ : look ? sitIdle_ : sitGroom_;
            const int fs = int(b.t * (look ? 6.3f : 8.4f)) % int(st.size());
            const BunnyBake bk{fs, 0, 0, 0, 0, 0};
            const BunnyPose p = poseOf(st[size_t(fs)], bk, b.th, fadeOf(b.age, b.dying), Vec3(b.x, b.y, b.z));
            if (p.model < 0) {
                world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
                return;
            }
            const float anchor[3] = {p.ax, p.ay, p.az};
            world.setFlyerInstance(slot, p.model, p.m, p.tx, p.ty, p.tz, nullptr, true, nullptr, anchor);
            return;
        }
        const int n = frames(si);
        const int fi = maxi(0, mini(n - 1, int(u * float(n))));
        // -- THE 1 cm RABBIT NEVER LEAVES THE GRID -- see load -----------------
        // The heading in sixteen steps: the part under a quarter is the strip
        // turned in its voxels, the rest an exact quarter turn of the instance;
        // drawn at 1/10 and never faded (a fade is a scale, and a scale takes a
        // voxel off the lattice); the translation snapped to whole centimetres.
        if (gridBunny()) {
            int idx = int(std::lround(b.th / 0.39269908f));
            idx = ((idx % 16) + 16) % 16;
            const int sub = idx % 4, quarter = idx / 4;
            const std::vector<Frame> &st = hopYaw_[sub];
            const BunnyBake bk = bunnyBake(si)[maxi(0, mini(bunnyBakeCount(si) - 1, fi))];
            const int src = maxi(0, mini(int(st.size()) - 1, bk.src));
            constexpr float k = 0.1f;   // 1 cm over VOXEL_M
            BunnyPose p = poseOf(st[size_t(src)], bk, float(quarter) * 1.5707963f, k, Vec3(b.x, b.y, b.z));
            if (p.model < 0) {
                world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
                return;
            }
            for (float &e : p.m) e = std::round(e / k) * k;   // cosf(pi/2) is not 0 -- make the quarter exact
            auto snap = [](float v) { return std::round(v / 0.01f) * 0.01f; };
            p.tx = snap(p.tx), p.ty = snap(p.ty), p.tz = snap(p.tz);
            const float anchor[3] = {p.ax, p.ay, p.az};
            world.setFlyerInstance(slot, p.model, p.m, p.tx, p.ty, p.tz, nullptr, true, nullptr, anchor);
            return;
        }
        const BunnyPose p =
            pose(si, fi, b.th, fadeOf(b.age, b.dying), Vec3(b.x, b.y, b.z), nullptr);
        if (p.model < 0) {
            world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
            return;
        }
        // THE ANIMAL, NOT ITS BOX, AND HERE IT MATTERS. pose() takes the
        // horizontal half-box off and deliberately leaves the VERTICAL one on,
        // because what has to land on b.y is the rabbit's FEET -- so the centre
        // place() derived rose and fell with each frame's own height through
        // the hop and turn strips, which are not one size, and did it again
        // with the fade. None of that is the animal moving. See World::place,
        // and pose(), which works this point out with the bake's nudge IN it.
        const float anchor[3] = {p.ax, p.ay, p.az};
        // ...AND THE TURN, DERIVED FROM p.m BY setFlyerInstance rather than
        // handed in. Bunny::dth was set only inside kTurn, so the heading
        // choose() SNAPS at the start of most hops (up to half a radian in one
        // frame) was never said at all (user 2026-09-24, "creatures are
        // ghosting"). A derived turn cannot miss a branch.
        world.setFlyerInstance(slot, p.model, p.m, p.tx, p.ty, p.tz, nullptr, true, nullptr,
                               anchor);
    }

    // -----------------------------------------------------------------------
    // base.vox IS SOURCE ART, NOT A FRAME -- the same rule the salmon, the
    // dragonfly and the songbirds' strips follow.
    // -----------------------------------------------------------------------
    void loadStrip(World &world, const std::string &dir, int frames, std::vector<Frame> *out,
                   const char *what, float *hxOut, float *hzOut, int matchTol = 0) {
        std::vector<VoxModel> mo;
        mo.resize(size_t(frames));
        // THE GENERATED STRIPS ARE GROWN ON EVERY CORE FIRST -- pure functions
        // of the frame, and at twice the size (the camel, the deer, the bear)
        // each is eight times the voxels it was.
        std::vector<char> grown(size_t(frames), 0);
        {
            std::vector<std::future<void>> jobs;
            for (int f = 0; f < frames; ++f)
                jobs.push_back(std::async(std::launch::async, [&, f] {
                    VoxModel &o = mo[size_t(f)];
                    if (camelgen::camelFrameFor(dir, f, &o) || mammalgen::walkFrameFor(dir, f, &o))
                        grown[size_t(f)] = 1;
                }));
            for (auto &j : jobs) j.get();
        }
        // ...AND THE FILES READ SIDE BY SIDE TOO (the boot-time pass,
        // 2026-09-29). The first frame that will not load, in frame order, is
        // still the one reported, and still nothing of the strip is kept.
        {
            std::vector<std::string> errs(static_cast<size_t>(frames));
            std::vector<char> failed(size_t(frames), 0);
            std::vector<std::future<void>> jobs;
            for (int f = 0; f < frames; ++f) {
                if (grown[size_t(f)]) continue;
                jobs.push_back(std::async(std::launch::async, [&, f] {
                    // A GENERATED STRIP (the swamp's alligator and turtle) has no
                    // files at all -- see ai/reptilegen.h.
                    if (reptilegen::reptileFrame(dir, f, &mo[size_t(f)])) return;
                    char path[600];
                    std::snprintf(path, sizeof(path), "%s/%02d.vox", dir.c_str(), f);
                    if (!voxLoad(path, &mo[size_t(f)], &errs[size_t(f)])) failed[size_t(f)] = 1;
                }));
            }
            for (auto &j : jobs) j.get();
            for (int f = 0; f < frames; ++f)
                if (failed[size_t(f)]) {
                    char path[600];
                    std::snprintf(path, sizeof(path), "%s/%02d.vox", dir.c_str(), f);
                    std::fprintf(stderr, "v2: %s %s: %s -- skipped\n", what, path, errs[size_t(f)].c_str());
                    return;
                }
        }
        for (int f = 0; f < frames; ++f) {
            int sx = 0, sy = 0, sz = 0;
            // AVOIDING FOLIAGE ALWAYS, not only when the tolerance is loose.
            // A land animal wearing a leaf's id is the one palette mistake this
            // engine has a name for -- the fell collider reads that bit to tell
            // a trunk from a canopy -- and skipping those ids costs nothing at
            // the house tolerance, where almost nothing was matching them.
            const int m = world.addFlyerModel(mo[size_t(f)], what, &sx, &sy, &sz, true,
                                              matchTol > 0 ? matchTol : Palette::kModelMatch,
                                              /*avoidFoliage=*/true);
            if (m < 0) { out->clear(); return; }
            // MEASURED, NOT ASSUMED. Only the horizontal half is wanted and it
            // is the same in every frame of every strip -- the frames differ in
            // HEIGHT (8 and 10 rows), which is precisely why the vertical half
            // must not be used for anything.
            // ...AND INTO WHICHEVER ANIMAL ASKED. It used to write the class's
            // own pair, which was fine while there was one animal in this file
            // and silently wrong the moment there were two: the skunk's strip
            // loads last, so the rabbit would have gone hunting for boulders
            // with a skunk's shoulders.
            if (hxOut) *hxOut = 0.5f * float(sx) * VOXEL_M;
            if (hzOut) *hzOut = 0.5f * float(sz) * VOXEL_M;
            Frame fr;
            fr.model = m;
            fr.sx = sx;
            fr.sy = sy;
            fr.sz = sz;
            out->push_back(fr);
        }
    }

    // Not owned: see update(). Null until the first tick, which is why every
    // reader goes through the accessor rather than touching it -- a sensor that
    // dereferences a null list on frame one is a sensor nobody would trust.
    const std::vector<Solid> *solids_ = nullptr;
    // Is the ground here a beach? See blocked(). Optional -- an empty one means
    // "no beaches anywhere", which is what the offline report and the deck want.
    std::function<bool(float, float)> sand_;
    int curKind_ = -1;   // the kind being placed or stepped -- blocked() keeps the crab ON the beach
    // THE BEACH IS NO REFUGE (user 2026-09-30, the moose that "stuttered"
    // after a hit: /tp moose had put the player on Tahoe's sand, which every
    // land mammal refuses, and the angry moose stood at its edge for good).
    // True only inside the step of a marcher that is angry with you.
    bool sandOk_ = false;
    // Not owned in spirit -- rebound every tick from update(). Empty until the
    // first one, and blocked() checks it before calling.
    std::function<bool(float, float)> wet_;
    bool wetOk_ = false;   // this step's marcher swims -- see swims()
    float swimWatchAt_ = -10.0f;   // V2_SWIM_WATCH's clock
  public:
    // THE WATER'S SURFACE in metres at a point (only asked where wet_ says
    // there is water) -- the floor a swimmer floats on. Set by the app.
    std::function<float(float, float)> waterTop;
    // OPEN PASTURE at a point -- the grazers' ground (user 2026-10-04: "keep the
    // cows in open pasture. same thing with chickens"). Set by the app; see
    // grazer() and blocked().
    std::function<bool(float, float)> pasture;
    static bool grazer(int k) { return k == kMarchCow || k == kMarchChicken || k == kMarchRooster || k == kMarchChick; }
  private:
    const std::vector<Solid> &solidList() const {
        static const std::vector<Solid> kNone;
        return solids_ ? *solids_ : kNone;
    }
    // -- THE SOLIDS ON AN 8 m GRID ----------------------------------------------
    // blocked(), standOn() and the push-out walked the WHOLE list for every
    // probe; at 230 m of gather that is four times the old list, asked dozens of
    // times per animal per frame. Rebuilt when the list changes (the gather
    // refills it twice a second), each solid in every cell its world box covers.
    static constexpr float kSolidCellM = 8.0f;
    std::unordered_map<int64_t, std::vector<uint32_t>> solidGrid_;
    const Solid *solidGridData_ = nullptr;
    size_t solidGridSize_ = 0;
    float solidGridSum_ = 0.0f;
    mutable std::vector<uint32_t> solidSeen_, solidNear_;
    mutable uint32_t solidStamp_ = 0;
    mutable std::vector<Solid> standScratch_;
    static int64_t solidKey(int cx, int cz) { return (int64_t(cx) << 32) ^ int64_t(uint32_t(cz)); }
    void indexSolids() {
        const std::vector<Solid> &sl = solidList();
        float sum = 0.0f;
        if (!sl.empty()) sum = sl.front().cx + sl[sl.size() / 2].cz + sl.back().cx + sl.back().top;
        if (sl.data() == solidGridData_ && sl.size() == solidGridSize_ && sum == solidGridSum_) return;
        solidGridData_ = sl.data(), solidGridSize_ = sl.size(), solidGridSum_ = sum;
        solidGrid_.clear();
        for (uint32_t i = 0; i < uint32_t(sl.size()); ++i) {
            float cx = 0, cz = 0, hx = 0, hz = 0;
            solidWorldBox(sl[i], VOXEL_M, &cx, &cz, &hx, &hz);
            hx = maxf(hx, sl[i].hx), hz = maxf(hz, sl[i].hz);
            const int x0 = int(floorf((cx - hx) / kSolidCellM)), x1 = int(floorf((cx + hx) / kSolidCellM));
            const int z0 = int(floorf((cz - hz) / kSolidCellM)), z1 = int(floorf((cz + hz) / kSolidCellM));
            for (int gz = z0; gz <= z1; ++gz)
                for (int gx = x0; gx <= x1; ++gx) solidGrid_[solidKey(gx, gz)].push_back(i);
        }
        solidSeen_.assign(sl.size(), 0u);
        solidStamp_ = 0;
    }
    // Every solid whose box may reach within r of (x, z), each once.
    const std::vector<uint32_t> &solidsNear(float x, float z, float r) const {
        solidNear_.clear();
        if (solidSeen_.size() != solidList().size()) return solidNear_;
        if (++solidStamp_ == 0) {
            std::fill(solidSeen_.begin(), solidSeen_.end(), 0u);
            solidStamp_ = 1;
        }
        const int x0 = int(floorf((x - r) / kSolidCellM)), x1 = int(floorf((x + r) / kSolidCellM));
        const int z0 = int(floorf((z - r) / kSolidCellM)), z1 = int(floorf((z + r) / kSolidCellM));
        for (int gz = z0; gz <= z1; ++gz)
            for (int gx = x0; gx <= x1; ++gx) {
                const auto it = solidGrid_.find(solidKey(gx, gz));
                if (it == solidGrid_.end()) continue;
                for (const uint32_t i : it->second)
                    if (solidSeen_[i] != solidStamp_) solidSeen_[i] = solidStamp_, solidNear_.push_back(i);
            }
        return solidNear_;
    }
    std::vector<Frame> hop_, left_, right_;
    std::vector<Frame> hopYaw_[4];   // the 1 cm hop at 0/22.5/45/67.5 degrees -- see gridBunny
    std::vector<Frame> sitIdle_, sitGraze_, sitGroom_;   // what a sitting rabbit does -- see put()
    std::vector<Frame> frog_;   // borrowed from Critters -- see setFrogStrip
    std::vector<Frame> bonsai_; // the deck's bonsai -- see kStripBonsai and loadBonsai
    std::vector<Frame> toucan_; // borrowed from Birds -- see setToucanStrip
    std::vector<Bunny> buns_;
    // ...AND THE MARCHER'S OWN STRIP AND BODY. Kept apart from the rabbit's for
    // the reason loadStrip's out-params exist: two animals, two footprints, and
    // a sensor asked with the wrong one is a sensor that lies.
    // ONE STRIP AND ONE BODY PER SPECIES. Not one of each for the class: the
    // strips load in table order, so a shared half-box would leave every animal
    // wearing the last one's shoulders -- the bug loadStrip's out-params were
    // added to prevent when there were two of them.
    std::vector<Frame> march_[kMarchKinds];
    std::vector<Vec3> cubTears_;   // see cubCryTick
    // ...AND THE OTHER CLIPS, for a species that has them (kClipWalk is
    // march_ and stays empty here). See ai/mammalgen.h.
    std::vector<Frame> clips_[kMarchKinds][kClipCount];
    // ...AND WHAT THEY PLAY AT: the generator's table, or a baked manifest's
    mammalgen::ClipSpec clipSpec_[kMarchKinds][kClipCount] = {};
    // THE PACE, per kind: kMarchSpec's, unless a baked animal measured its own
    float speed_[kMarchKinds] = {}, fleeSpeed_[kMarchKinds] = {}, fps_[kMarchKinds] = {},
          fleeFps_[kMarchKinds] = {};
    bool baked_[kMarchKinds] = {};
    float manBodyHX_[kMarchKinds] = {}, manBodyHZ_[kMarchKinds] = {};
    std::vector<March> marchers_;
    // WHAT BIT THE PLAYER THIS FRAME, on the 20-point scale, or 0. See
    // MarchSpec::bite -- this class has no way to reach the player's vitals and
    // should not; it reports and the app spends.
    int bite_ = 0;
    const char *biteBy_ = "something";
    float marchHX_[kMarchKinds] = {0.2f, 0.2f, 0.2f, 0.2f};
    float marchHZ_[kMarchKinds] = {0.45f, 0.45f, 0.45f, 0.45f};
    // WHICH WOOD THIS POINT IS IN, 0 pine .. 1 birch. Held the way `wet_` is
    // and for the same reason: the fill asks it per candidate site and nothing
    // else in this file cares, so threading a third template parameter through
    // every sensor to save an indirect call would spread it over the class.
    std::function<uint8_t(float, float)> wood_;
    // NO PENGUINS IN THE REAL ARCTIC (2026-09-29): they are Antarctic birds. The
    // measured world's arctic is Lyngen, Norway; the classic world's penguin
    // island keeps them. Set by the app when the join has an arctic block.
    bool noPenguins_ = false;
  public:
    void setNoPenguins(bool v) { noPenguins_ = v; }
  private:
    float clock_ = 0.0f;
    float hx_ = 0.25f, hz_ = 0.4f;   // half the body, across and along -- see loadStrip
    bool ready_ = false;
};

}  // namespace v2
