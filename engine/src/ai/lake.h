// ---------------------------------------------------------------------------
// lake.h -- what lives ON and IN the water: lily pads, salmon, dragonflies.
//
// Ported from the JS engine (game/index.html), which is the reference for all
// three. Its own structure is a single `wbf` array of creature records
// discriminated by `B.kind`, with one enormous tick that branches on it; that
// does not survive the move to C++ intact and should not, so what is ported is
// each creature's BEHAVIOUR and its CONSTANTS, not the dispatch.
//
// THE THREE SHARE ONE THING AND IT IS THE REASON THEY SHARE A FILE: all of them
// need to know where the water is, every frame, cheaply. VoxelTerrain answers
// that honestly but slowly -- three noise evaluations and a depth rule per
// column -- and a fish asks it a dozen times a tick for its whiskers. So the
// water is sampled ONCE into a small local field (see WaterField) and all three
// read that.
//
// THEY ARE REAL INSTANCES, not sprites: they go in the flyer band, wear the
// same materials the wood does, and are lit by the same path tracer as
// everything else -- which is what "make sure they use the same lighting pass
// as the tools and everything else" asks for. Nothing here has its own shader.
// ---------------------------------------------------------------------------
#pragma once

#include <unordered_set>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <future>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "ai/duckgen.h"
#include "ai/fishgen.h"
#include "world/world.h"
#include "player/collide.h"
#include "world/shore.h"
#include "voxel/vox.h"
#include "world/voxelworld.h"

namespace v2 {

// -- THE MODELS -------------------------------------------------------------
//
// assets/life/salmon holds 00..11 plus base.vox, and base is SOURCE ART rather
// than a frame -- the JS engine skips it by name and so does this. The
// dragonfly is six frames the same way. The pads are three separate models,
// not a strip.
inline constexpr int kSalmonFrames = 12;
// ...AND THE BETTA HAS EIGHT, NOT TWELVE. Its art is assets/life/betta/00..07,
// and asking for the salmon's twelve made loadStrip open 08 and report
// "cannot open ... skipped" to stderr -- where a start-up warning among
// hundreds is exactly as good as silence. The strip length is per species
// because the ART is per species; there is no house number for it.
inline constexpr int kBettaFrames = 8;
// The cod's swim cycle -- eight frames baked out of source/wip/life/fish/cod.vox
// by `python tools/bake_desert_life.py cod`, the betta's route.
inline constexpr int kCodFrames = 8;
inline constexpr int kDflyFrames = 6;
inline constexpr int kLilyModels = 4;   // the fourth is the large pad in PINK flower -- see plLilyPad

// -- HOW MANY OF EACH ARE ALIVE AT ONCE -------------------------------------
//
// Small, and deliberately: these are things you come across on one lake, not a
// population. The flyer band is a fixed reservation (see kFlyerInstances), so
// every slot here costs a TLAS entry whether or not anything is in it.
// (MORE FISH, user 2026-12-01: "just increase the amount of fish, but keep the models" -- the real-world maps' lakes
//  had at most 32 fish in reach; these four are the only ones they spawn, see fillFish's richness gate)
inline constexpr int kSalmonCount = 72;   // was 10
// -- AND THE BASS, WHICH IS A SALMON THAT DOES NOT SCHOOL -------------------
//
// Same twelve-frame strip, same steering, same leap, same everything -- "make
// sure the bass follows the same mechanics as the salmon. the bass does not
// have a school of fish however." So it is not a second kind of animal in the
// code: it is a Fish with species 1, and the ONE place that asks is
// schoolsWith(), which decides whether it may found or join.
//
// ONE ARRAY, TWO RUNS. fish_ holds the salmon first and the bass after them,
// because the flyer band's slot layout has to be fixed per population -- a
// bass taking a salmon's slot mid-swim is a motion vector between two
// unrelated objects, which is the one thing that band exists to get right.
// (MORE FISH, user 2026-12-01: "just increase the amount of fish, but keep the models" -- the real-world maps' lakes
//  had at most 32 fish in reach; these four are the only ones they spawn, see fillFish's richness gate)
inline constexpr int kBassCount = 36;   // was 6
// ---------------------------------------------------------------------------
// ONE FRAME OF ONE STRIP: the model, and HALF ITS OWN BOX.
//
// The half-box is per FRAME and that is the whole point of this type existing.
// setFlyerInstance puts a model's own ORIGIN at the translation, so a caller
// that wants the body centred has to take the half-box off -- and a swim frame's
// box CHANGES WIDTH as the tail sweeps, by up to two voxels. Centring every
// frame on one stored half-box therefore slides the fish sideways by half that
// difference, in step with the tail beat.
//
// REPORTED AS "the animations of the fish look off centered... the koi looks
// fine though" (user 2026-09-13), and the koi is the clue that proves it: its
// box is 5 wide in ten of its twelve frames, so its error is 0.08 of a voxel
// and invisible, while the bass runs 5 to 7 wide and sits two thirds of a voxel
// off its own position. Measured across all six, the fixed half-box leaves a
// mean offset of -0.17, +0.67, +0.50, +0.50, +0.17 and -0.08 voxels; the
// frame's own box leaves 0.00 for every one of them, which is what a body
// centred on its own position means.
//
// AND THE BOX CENTRE IS THE AUTHORED ALIGNMENT, not a guess. MagicaVoxel
// centres every frame of a keyframed shape on the SAME node translation -- see
// the note in render/bow.h, which corrects for exactly this on the bow -- so
// asking each frame to stand on its own centre reproduces what the art was
// drawn against.
//
// NAMED FishFrame BECAUSE v2 ALREADY HAS A `Frame` at namespace scope. A
// member declared `std::vector<Frame>` binds to that one and the errors name
// the uses rather than the declaration; render/bunnies.h has the same note over
// the same trap.
// ---------------------------------------------------------------------------
struct FishFrame {
    int model = -1;
    float hx = 0.0f, hy = 0.0f, hz = 0.0f;   // half the frame's own box, in metres
};

// -- THE KOI, WHICH IS A BASS THAT LOOKS LIKE A KOI -------------------------
//
// "Same fish mechanics as the bass" -- so it is species 2 and the only thing it
// does differently is wear a different strip.
//
// ITS TWELVE FRAMES LIVE IN ONE FILE, which is the only way it differs from
// every other fish here: assets/life/koi.vox is keyframed onto a single shape
// node rather than exported as twelve numbered files. This note used to say the
// koi had no swim cycle at all -- it has one, and what it lacked was a reader.
// See loadFrames, and the note at the call.
inline constexpr int kKoiCount = 6;
// -- ...AND THE MINNOWS, WHICH SCHOOL LIKE THE SALMON -----------------------
//
// Species 3, and the one thing that makes it a schooling fish is that fill
// gives it a `want` -- see shortSchool, where `want > 0` is the whole test.
// There are more of them than of anything else because a minnow is 30 cm and a
// dozen of them is one modest shoal.
inline constexpr int kMinnowCount = 48;   // (12 -> 48 -- user 2026-12-01: "put fish in shallow water globally" -- fishShallow)
// -- THE CATFISH, WHICH IS ANOTHER BASS ------------------------------------
//
// Species 4, solitary, twelve frames. v1's world-fish list is salmon, minnow,
// betta, bass, blue_gill, catfish and koi -- and the BETTA is excluded from
// ordinary water there by construction (its own note: tick-creatures picks with
// `wk % (FISHES.length - 1)`, "an exclusion that names the betta only by it
// being LAST"). So against v1 the water here is still short one fish after this
// one: the BLUE_GILL. Its art is in assets/life/blue_gill and adding it is a
// count, a cell size, a salt and one line in fill -- see fillFish.
// (MORE FISH, user 2026-12-01: "just increase the amount of fish, but keep the models" -- the real-world maps' lakes
//  had at most 32 fish in reach; these four are the only ones they spawn, see fillFish's richness gate)
inline constexpr int kCatfishCount = 24;   // was 6
// -- THE BLUE GILL, WHICH COMPLETES v1'S WATER ------------------------------
//
// Species 5 and solitary. With this one v2 holds every fish v1 puts in ordinary
// water: salmon, minnow, bass, blue_gill, catfish and koi. The BETTA is the only
// name left on v1's list and it is not a world fish THERE either -- its picker
// is `wk % (FISHES.length - 1)`, which that engine's own note calls "an
// exclusion that names the betta only by it being LAST".
inline constexpr int kBluegillCount = 24;   // (6 -> 24, the shallows' fish too -- 2026-12-01)
// -- THE BETTA, AND IT IS THE CHERRY WOOD'S OWN FISH ------------------------
//
// (user 2026-09-21: "import the pink betta fish into the cherry forest
//  water/lakes. make them swim in schools like the salmon".)
//
// THE TWO NOTES ABOVE BOTH SAY THIS FISH IS DELIBERATELY ABSENT, and they are
// right about v1: its picker is `wk % (FISHES.length - 1)`, which that engine
// calls "an exclusion that names the betta only by it being LAST". So the
// betta was never in ordinary water THERE either, and nothing here is being
// reversed -- it is being given the one water v1 had no equivalent of.
//
// SPECIES 6, AND IT SCHOOLS. `want > 0` is the only thing in this file that
// separates a schooling fish from a solitary one, so "like the salmon" is one
// argument to fillFish and the salmon's own cell size.
//
// TEN, WHICH IS THE SALMON'S COUNT. A school wants enough fish to read as one
// (see kSchoolMin/kSchoolMax); six would be two short schools rather than one.
inline constexpr int kBettaCount = 10;
// -- THE COD, AND THE ARCTIC SEA IS THE WHOLE OF ITS WATER -------------------
//
// (user 2026-09-26: "import the cod fish animation in the artic sea".)
//
// SPECIES 7, SCHOOLING, TEN -- the betta's shape exactly, with the arctic's bit
// where the betta has the cherry's. Cod shoal, which is most of what they are,
// so they take the salmon's school spacing. The lake's site gate refuses the
// arctic's water to every population that does not name kWoodArctic (see
// gatherSites), and this is the one that does.
// (MORE FISH, user 2026-12-01: "just increase the amount of fish, but keep the models" -- the real-world maps' lakes
//  had at most 32 fish in reach; these four are the only ones they spawn, see fillFish's richness gate)
inline constexpr int kCodCount = 60;   // was 10
// -- THE GOLDFISH, IN EVERY WOOD'S WATER (user 2026-09-29: "add the goldfish to
//    the water. the goldfish travels in a school ... let the schools be between
//    1-4 goldfish") -------------------------------------------------------------
// SPECIES 8, SCHOOLING, EIGHT -- two to four small schools about a lake. Grown by
// fishgen (there is no hand-made goldfish), so it loads whichever set the other
// fish use.
inline constexpr int kGoldfishCount = 8;
// -- THE BOUNDARY WATERS' FISH (user 2026-09-30, the birch overhaul) ------------
// SPECIES 9-12, grown by fishgen (none is hand-made), BIRCH WATER ONLY: the
// northern pike and the lake trout alone on wide cells, the walleye in small
// schools of two to five, the yellow perch in schools of four to ten. And the
// salmon, bass, koi, catfish and goldfish are kept OUT of that water (fill's
// `notIn`) -- none of them is a Boundary Waters fish.
inline constexpr int kPikeCount = 6;
inline constexpr int kWalleyeCount = 8;
inline constexpr int kLakeTroutCount = 6;
inline constexpr int kPerchCount = 12;
inline constexpr int kBwcaFishCount = kPikeCount + kWalleyeCount + kLakeTroutCount + kPerchCount;
// -- ...AND THE SWAMP'S (user 2026-09-30: "add the bowfin and gar fish.
//    procedural of course.") -- SPECIES 13 and 14, fishgen's, SWAMP WATER
// ONLY, after the Boundary Waters' four in fish_ and in the band. The bowfin
// alone on its cell, the longnose gar in loose groups of two or three, the way
// they hang in a slough.
inline constexpr int kBowfinCount = 6;
inline constexpr int kGarCount = 6;
inline constexpr int kSwampFishCount = kBowfinCount + kGarCount;
// -- ...AND THE TROPICS' SEA (user 2026-10-02: "generate the sea turtles,
//    dolphins, reef fish ... add sting rays. add octopus. add sharks") ----------
// SPECIES 15-23, fishgen's, SALT WATER ONLY (see seaColumn: the tropics, at the
// Pacific's level), after the swamp's two in fish_ and in the band. The yellow
// tang in schools of three to eight over the reef, the Moorish idol in ones to
// threes, the bullethead parrotfish in small grazing schools, the humuhumu and
// the blacktip reef shark alone, the green sea turtle alone, the spinner dolphin
// in pods of three to eight, the stingray and the day octopus alone on the bed.
// The freshwater fish are kept OUT of it (notIn kWoodTropics) -- none of them
// swims off Kualoa.
inline constexpr int kYellowTangCount = 14, kIdolCount = 6, kParrotfishCount = 8, kTriggerCount = 5;
inline constexpr int kSharkCount = 3, kSeaTurtleCount = 5, kDolphinCount = 8, kStingrayCount = 4, kOctopusCount = 4;
// -- ...AND THE USER'S OWN REEF FISH (2026-10-05: "fetch my tropical fish from
//    the vox files. put them in the tropical ocean but also in the water within
//    the land. (lakes)") -- SPECIES 24-29, from source/wip/life/fish, copied to
//    life/reef: the blue tang, butterflyfish, clownfish, red snapper and royal
//    gramma swim their own 13-frame strips, the angelfish its keyframed .vox.
//    In ANY of the tropics' water, the sea and the island's ponds alike -- not
//    seaSpecies -- in small schools. (The yellow tang and the Moorish idol above
//    wear the user's models too, when life/reef has them -- see LakeLife::load.)
//    Counted INSIDE kSeaFishCount: every slot total adds that one constant.
inline constexpr int kBlueTangCount = 8, kButterflyfishCount = 8, kClownfishCount = 8, kRedSnapperCount = 6,
                     kRoyalGrammaCount = 8, kAngelfishCount = 6;
inline constexpr int kReefFishCount = kBlueTangCount + kButterflyfishCount + kClownfishCount + kRedSnapperCount +
                                      kRoyalGrammaCount + kAngelfishCount;
inline constexpr int kReefSpecies0 = 24;   // fish_ species 24..29
inline constexpr int kReefKinds = 6;
inline constexpr int kSeaFishCount = kYellowTangCount + kIdolCount + kParrotfishCount + kTriggerCount + kSharkCount +
                                     kSeaTurtleCount + kDolphinCount + kStingrayCount + kOctopusCount + kReefFishCount;
inline constexpr int kSeaSpecies0 = 15;   // fish_ species 15..23 are the sea's
inline constexpr bool seaSpecies(int s) { return s >= kSeaSpecies0 && s < kReefSpecies0; }
// HOW DEEP ITS WATER MUST BE, metres: a dolphin is a metre deep drawn, a turtle's
// beat sweeps half a metre each side; every other fish the old kFishShallowM
inline float fishMinDepthM(int s) {
    switch (s) {
        case 15: case 16: case 18: return 0.6f;   // tang, idol, humuhumu
        case 17: return 0.7f;                     // parrotfish
        case 19: return 1.3f;                     // reef shark
        case 20: return 1.2f;                     // turtle
        case 21: return 1.8f;                     // dolphin
        case 22: return 3.0f;                     // stingray -- further out than the beach's shallows (user 2026-10-05; was 0.7)
        case 23: return 0.8f;                     // octopus
        case 0: case 7: return 0.35f;             // salmon, cod -- THE SHALLOWS' FISH since 2026-12-01 ("replace the minnows and bluegill
                                                  //  [with] salmon and cod"; the minnows and blue gill out of the game)
        default: return 0.45f;                    // kFishShallowM
    }
}
// THE DEPTH IT KEEPS, as a band of the column (0 the bed, 1 the top): the ray and
// the octopus ON the bed, the dolphin under the surface, the turtle in the upper
// water; the parrotfish low over the reef it grazes
inline void fishHoldBand(int s, float *lo, float *hi) {
    switch (s) {
        case 17: *lo = 0.10f, *hi = 0.45f; break;
        case 19: *lo = 0.20f, *hi = 0.70f; break;
        case 20: *lo = 0.35f, *hi = 0.90f; break;
        case 21: *lo = 0.70f, *hi = 0.95f; break;
        case 22: case 23: *lo = 0.0f, *hi = 0.0f; break;
        default: *lo = 0.25f, *hi = 0.85f; break;
    }
}
// ...ITS PACE against kFishCruise's 2.2 m/s (a spinner dolphin cruises at 4-5,
// a green turtle at about one, an octopus walks), and how fast its strip plays
// against that pace (a turtle's beat is slow and long, as a ray's wave is)
inline float fishSpeedMul(int s) {
    switch (s) {
        case 15: case 16: case 18: return 0.6f;
        case 17: return 0.7f;
        case 19: return 1.2f;
        case 20: return 0.45f;
        case 21: return 2.0f;
        case 22: return 0.5f;
        case 23: return 0.18f;
        // the user's reef fish (24-29) potter like the tang and the idol
        case 24: case 25: case 26: case 27: case 28: case 29: return 0.6f;
        default: return 1.0f;
    }
}
inline float fishAnimMul(int s) {
    switch (s) {
        case 19: return 0.6f;
        case 20: return 0.35f;
        case 21: return 0.55f;
        case 22: return 0.45f;
        case 23: return 0.5f;
        default: return 1.0f;
    }
}
// ...AND HOW FAR OFF THE BED it sits: the octopus's arms hang 0.36 m under its
// box's middle, so that is where its middle rides
// (the shallows' small fish a hand over the bed -- 25 cm and 14 cm under the top left no room in 0.4 m of water)
inline bool fishShallow(int s) { return s == 0 || s == 7; }   // (salmon, cod -- see fishMinDepthM; minnow and blue gill until the same evening)
inline float fishBedClearM(int s) { return s == 23 ? 0.36f : s == 22 ? 0.22f : fishShallow(s) ? 0.05f : 0.25f; }
// ...AND WHO LEAPS: every fish here did, every 9-31 s. In the sea only the
// spinner dolphin -- it is named for its leaps.
inline bool fishLeaps(int s) { return !seaSpecies(s) || s == 21; }

// ---------------------------------------------------------------------------
// THE DUCKS, PORTED FROM v1: FOUR MOTHERS AND THREE DUCKLINGS EACH.
//
// Its numbers exactly -- DUCK_N = 4, BABY_N = 12, and its own comment says
// "every mother leads exactly 3 ducklings (user)". They live here rather than in
// a header of their own because a duck is a LAKE creature: it needs the water
// field, the site lattice, the fade and the recycling that everything else on
// this water already has, and giving it a second 44,100-column field of its own
// to answer the same question would be the expensive way to write the same
// behaviour.
//
// -- THE MOTHER: EDGE AVOIDANCE, THEN A WANDER --------------------------------
//
// v1's block, and its note names the request: "keep the ducks further away from
// the terrain". Eight rays at 45 degrees, each walked from 4 to 15 voxels; the
// first dry sample on a ray pushes back with weight (17 - d), so a near bank
// shoves harder than a far one. The resultant is a heading. With nothing in
// range it wanders gently instead, re-rolling every two to five seconds.
//
// THE WIND-UP GUARD IS NOT DECORATION. v1 carries a signed turn accumulator and,
// past four radians in one direction, unwinds the LONG way round rather than
// completing the loop -- without it a duck in a narrow inlet circles for ever,
// because every ray on one side is blocked and the resultant never changes sign.
//
// -- THE DUCKLINGS: A LINE, NOT A FLOCK ---------------------------------------
//
// Each steers at a spot 0.45 m directly behind its LEADER, and the leader is the
// mother for the first and the sibling ahead for the rest. That one rule is what
// makes a line rather than three ducklings converging on one point. Speed comes
// from the distance to that spot -- v1's three-step table, which is what lets a
// straggler scramble and a duckling in place idle.
// ---------------------------------------------------------------------------
inline constexpr int kDuckCount = 4;          // v1's DUCK_N -- the SLOTS (the band's layout); kDuckLive of them swim
// A QUARTER FEWER DUCKS (user 2026-10-13: "reduce the frequency of the ducks by 25%"): three families at once where
// the water has room for more (the open lake), and a quarter fewer sites on the lattice where it has not (a pond) --
// kDuckCellM 38 -> 44 m, the cell's area x 4/3. The slots stay four, so nothing after them moves.
inline constexpr int kDuckLive = 3;
inline constexpr int kBabyPerDuck = 3;        // "exactly 3 ducklings"
inline constexpr int kBabyCount = kDuckCount * kBabyPerDuck;   // v1's BABY_N = 12
// -- THE COMMON LOON (user 2026-09-30, the birch overhaul) -------------------
// Four, one to a wide 70 m cell, on the BIRCH's water only -- the Boundary
// Waters' bird. It swims slow and low, and every half-minute to a minute and a
// half it DIVES: slides forward and under (duckgen's dive clip) and is gone for
// twelve to thirty-five seconds, swimming on underwater, to come up somewhere
// else. Drawn from duckgen::kLoon; last in the lake's slots, after the ducks.
inline constexpr int kLoonCount = 4;
// -- THE FAR LILY PADS (user 2026-09-30: "give the lilly pads an infinite render
//    distance") -- see LakeLife::farPadTick. Last in the lake's slots, after the
//    loons, so no index before them moves.
inline constexpr int kFarPadSlots = 256;
inline constexpr float kLoonCellM = 70.0f;
inline constexpr uint32_t kLoonSalt = 0x100Du;
inline constexpr float kLoonDiveSec = 1.6f;   // the dive clip's sixteen frames

inline constexpr float kDuckCellM = 44.0f;    // one family per cell of the lattice (was 38: see kDuckLive)
inline constexpr uint32_t kDuckSalt = 0xD0CCu;
inline constexpr float kDuckSpeed = 0.70f;    // v1's 7 vox/s
// a fish leaping within kDuckStartleM of a duck sends her off -- see stepDuck
inline constexpr float kDuckStartleM = 6.0f, kDuckStartleS = 2.5f, kDuckStartleMul = 2.6f;
inline constexpr float kDuckYaw = 2.8f;       // its turn cap, rad/s
inline constexpr float kDuckAvoidGain = 2.8f, kDuckFollowGain = 2.2f;
inline constexpr float kDuckSeeMin = 0.4f, kDuckSeeMax = 1.5f, kDuckSeeStep = 0.3f;
inline constexpr float kDuckWindUp = 4.0f;    // radians of turn before it unwinds
inline constexpr float kDuckWanderMin = 2.0f, kDuckWanderMax = 5.0f;
// How far behind its leader a duckling swims. 0.9, NOT 0.45 (user 2026-10-05:
// "the ducks are too close to eachother ... restore them to how they were"):
// the old stop-go follower only scrambled past 0.9 m from a 0.45 m spot and
// held the mother's pace inside 0.35-0.9, so a line ran ~0.9-1 m a duck. The
// smooth follower (10-01) closes the gap exactly, which put them nose to tail.
inline constexpr float kDuckHeelM = 0.9f;
// v1's speed table for a duckling, by distance to its heel spot: scrambling,
// keeping up, or idling.
inline constexpr float kBabyFarM = 0.9f, kBabyNearM = 0.35f;
inline constexpr float kBabyFast = 1.0f, kBabyKeep = 0.7f, kBabyIdle = 0.15f;
// HOW MUCH OF THE SWELL A DUCK RIDES -- v1's DUCK_SWAY, halved on request there.
// A duck sitting rigidly at the still line while the water moves under it is the
// one thing that makes it read as a decal.
inline constexpr float kDuckSway = 0.5f;
// A duckling this far from its mother has lost the line and is put back behind
// her -- v1 recycles at 40 voxels for the same reason.
// 6, not 4, since the line is 0.9 m a duck: the fourth swims 3.6 m back.
inline constexpr float kBabyLostM = 6.0f;

// -- AN ORPHANED DUCKLING WEEPS -- v1's CRY_WAIT / CRY_MS / CRY_GAP ---------
//
// (user 2026-09-15: "the babies should cry".)
//
// v1's numbers exactly, in seconds rather than ms. The WAIT is the one that
// looks arbitrary and is not: v1's note says the tears "start after the
// mother's death poof has cleared", and the poof is sixteen smoke voxels living
// 1.0-1.5 s. 900 ms is the moment the column has thinned enough for a tear to
// be the thing you notice.
//
// ONE TEAR EVERY 260 ms, which v1 records as the user's own words -- "one after
// the other" -- rather than a stream. Three ducklings at that rate never need
// more than the four tear slots the band gives them.
inline constexpr float kCryWaitSec = 0.90f;
inline constexpr float kCrySec = 3.00f;
inline constexpr float kCryGapSec = 0.26f;
// How far the surface itself moves under it, before kDuckSway takes its share.
inline constexpr float kDuckBobM = 0.06f;
// -- AND SHE RIDES ONE VOXEL PROUDER OF IT (user 2026-09-14: "have the ducks
// one voxel higher on average in the water") --------------------------------
//
// ON TOP OF THE 0.45 HALF-BOX in putDuck, not instead of it. That constant is
// the WATERLINE -- where on her body the surface cuts, which is a fact about a
// duck -- and this is how deep she floats, which is a fact about buoyancy. One
// number each, so trimming the float does not move the waterline up her flank.
inline constexpr float kDuckRideM = VOXEL_M;
// -- A DUCK GOES ROUND A LILY PAD ------------------------------------------
//
// "Have ducks go around lillypads, not clip right through them." They are the
// one pair in this file that genuinely collides: everything else either shares
// the surface with nothing (the fish are under it, the dragonfly is over it) or
// is kept apart by the spawn rule and never moves far enough to meet again. A
// duck paddles a metre a second through water a pad is drifting across at a
// tenth of that, so they WILL meet, and nothing was watching for it.
//
// Three rules, and the shape of them is the fish's, learned the same way:
//
//   SEE IT -- the mother's ray fan stops at a leaf exactly as it stops at a
//             bank, so she turns away a metre and a half out and the whole
//             line follows her round it. This is what makes it read as going
//             AROUND rather than as bumping into.
//   SLIDE  -- a step that would put a body on a leaf is retried either side
//             before it is given up, which is separateFish's own lesson: a
//             refused step that only adds a turn becomes a spin when several
//             headings are refused at once.
//   PUSH   -- and after everything has moved, nothing is allowed to be
//             overlapping one. A steering term cannot promise that (a duck
//             turns at a finite rate and a pad drifts under it), which is
//             exactly why the salmon needed separateFish on top of its own
//             avoidance.
//
// THE PUSH IS RATE-LIMITED rather than resolved in one frame. In the steady
// state the overlap is a centimetre and the cap never binds; what it is for is
// the one case that can produce a big one -- something appearing on top of a
// duck -- where instantly resolving it is a teleport. Twice the paddle speed
// clears the worst possible overlap in about half a second.
inline constexpr float kDuckPadPushM = 1.4f;   // m/s, = 2 x kDuckSpeed
// The headings a refused step is retried at, either side of the one it wanted.
inline constexpr float kDuckSlideA = 0.6f, kDuckSlideB = 1.2f;
// How near counts as having MET a leaf, for the report. Half a metre outside
// touching, which at a duck's 0.7 m/s is most of a second of closing.
inline constexpr float kDuckNearPadM = 0.5f;
// MEASURED, both halves of it, over one 40,000-tick soak of the same lake with
// 4 duck families (16 bodies) and 24 leaves in it:
//
//                       closest approach   duck-ticks within 0.5 m   INSIDE a leaf
//     as it shipped          0.00 m              13,852               5,326 (0.833 m deep)
//     seeing / sliding / pushed
//                            0.51 m                   0                   0
//
// 0.833 m deep is a whole duck inside a large pad. The A/B ran off a temporary
// constant gating the three rules, which was then DELETED rather than left at
// true -- an always-true switch nothing will ever flip is the same dead weight
// as kLakeMinPlaceM, which sat in this file for a day meaning nothing.
//
// ...AND THE SOAK IS WHY THE FIRST RUN PROVED NOTHING. The default offline
// camera's lake reported 0 clashes with the avoidance switched OFF, because its
// ducks and its pads never came within 17.55 m of each other in eleven minutes
// of simulation. --cam-x/--cam-z put the camera in a lake big enough to hold
// both, and that is the only reason the numbers above exist. A zero from a run
// where nothing ever met is not a result, which is what `closest` is printed
// for.
// TWENTY-FOUR PADS, UP FROM TWELVE. They are the thing you see a lake BY at
// distance -- "I should be able to see lillypads far away in the water" -- and
// twelve spread over everything inside 170 m is a pad every fifty metres.
// -- ...AND SEVENTY-EIGHT, BECAUSE THE DISC GREW -------------------------
//
// (user 2026-09-21: "have the lillypads have the same render distance as the
//  terrain".)
//
// Twenty-four was twenty-four over a 170 m disc. The pads reach the chunk ring
// now (see kPadReachDefaultM), which is 3.26x the AREA, so holding the count
// would have spread the same pads over three times the water and thinned every
// lake you stand next to -- trading a pop at the edge for an empty middle.
// 24 x 3.26 = 78 keeps the density that was there.
//
// IT COSTS 54 SLOTS IN THE LAKE BAND, and kLakeSlots must be raised by exactly
// the same amount: the static_assert below is an EQUALITY, deliberately, for
// the reason its own note gives.
inline constexpr int kLilyCount = 39;   // halved (user 2026-09-27: "way to many lilly pads") -- was 78
inline constexpr int kDflyCount = 8;   // 4 anywhere + 4 more in the swamp -- see kDflyAnywhere
// DOUBLED IN THE SWAMP (user 2026-09-29: "double the count of dragon flies in
// the swamp"). The first kDflyAnywhere slots take any pond (halved there, user
// 2026-09-13); the rest are born only on swamp water, so every other lake keeps
// its four and the swamp has eight.
inline constexpr int kDflyAnywhere = 4;

// ---------------------------------------------------------------------------
// THE FISH, CONFIG FOR CONFIG FROM THE JS ENGINE'S FISH_CFG.
//
// Its numbers are VOXELS PER SECOND and both engines are 10 cm voxels, so they
// carry over as metres by dividing by ten. Kept as its own names so the two can
// be read side by side.
// ---------------------------------------------------------------------------
inline constexpr float kFishCruise = 2.2f;    // m/s      (JS baseSpeed 22)
inline constexpr float kFishFleeMul = 2.0f;   //          (JS fleeMult)
inline constexpr float kFishAnimFps = 24.0f;  //          (JS animFps)
// -- THE SPHERE OF INFLUENCE ------------------------------------------------
//
// 5.6 m, and a SPHERE rather than a ground circle -- the JS engine's threat
// scan includes the vertical gap, with the player's own offset, so swimming
// over a fish spooks it and standing on a bank above one does too. Its note
// records this being doubled from 2.8 m on request: "a fish now breaks well
// before you are on top of it".
inline constexpr float kFishThreatM = 5.6f;   // (JS threatR 56)
// ...and the state LINGERS after the threat leaves, which is the whole reason
// the number exists: without it a fish at the rim flickers between cruise and
// flee every frame the player shifts his weight.
inline constexpr float kFishFleeHold = 1.2f;  // seconds  (JS fleeHold)
inline constexpr float kFishYawRate = 2.2f;   // rad/s    (JS yawRate)
inline constexpr float kFishFleeYaw = 6.0f;   // rad/s    (JS fleeYawRate)
inline constexpr float kFishPitchMax = 0.30f; // rad      (JS pitchMax)
inline constexpr float kFishPitchGain = 1.6f; //          (JS pitchGain)
// How often the whiskers are re-sampled. The JS engine's note is worth keeping:
// "SENSE AT ~14 Hz, ACT EVERY FRAME ... at uncapped render rates the per-frame
// probing WAS the fish AI cost".
inline constexpr float kFishSenseSec = 0.07f;

// -- THE PADS ---------------------------------------------------------------
//
// "slow drift on the water + constant free rotation; movement heading (mth) is
// independent of the visual spin". 1.1 voxels a second.
inline constexpr float kLilyDrift = 0.11f;    // m/s      (JS 1.1)
inline constexpr float kLilySpinMax = 0.22f;  // rad/s, its own per pad
inline constexpr float kLilyTurnMin = 3.0f, kLilyTurnMax = 7.0f;   // s between wanders
inline constexpr float kLilyShoreTurn = 2.6f; // rad/s away from a dry lookahead

// -- THE DRAGONFLY ----------------------------------------------------------
//
// The JS engine says it outright: "Flies the butterfly's kind-0 code path
// VERBATIM; only its HOME differs (water, not meadow)". So this is the
// butterfly's wander with a water home and a tighter leash -- a dragonfly
// works one stretch of bank rather than a meadow.
// DOUBLED, 2.6 -> 5.2 (user 2026-09-13). That puts it just under the
// butterflies' 5.6, which is about right for the two insects side by side.
inline constexpr float kDflySpeed = 5.2f;     // m/s
inline constexpr float kDflyAccel = 2.5f;     // 1/s -- how quickly its speed eases to the wanted one
// -- ...AND THE SAME 2x RULE EVERY OTHER FLYER OBEYS ------------------------
//
// The butterflies have had this since they were written -- kFlyThreatM,
// kFlyFleeHold and kFlyFleeMul in butterflies.h, which are the JS engine's
// FLY_THREAT_R 30, FLY_FLEE_HOLD 1.2 and FLY_FLEE_MULT 2.0. The dragonfly was
// ported from the butterfly's flight path and did not get them.
//
// THE RADIUS IS THE FLYERS' OWN AND NOT THE FISH'S, and the JS note says why:
// "a fish cruises at 22 and a butterfly at 56, so the fish's 56-voxel sphere is
// two and a half seconds of fish travel but one second of butterfly travel --
// shared, it would leave every butterfly permanently spooked".
inline constexpr float kDflyThreatM = 3.0f;   // (JS FLY_THREAT_R 30)
inline constexpr float kDflyFleeHold = 1.2f;  // (JS FLY_FLEE_HOLD)
inline constexpr float kDflyFleeMul = 2.0f;   // (JS FLY_FLEE_MULT)
inline constexpr float kDflyLeashM = 9.0f;    // how far from its home it strays
inline constexpr float kDflyLoM = 0.35f, kDflyHiM = 1.30f;   // height over the water
// 24, THE SAME RATE EVERY OTHER STRIP IN THIS ENGINE PLAYS AT -- the
// butterflies' kFlyFps, the songbirds' kBirdFrameMs, the salmon's animFps and
// the JS engine's BIRD_FLAP. It was 30 for no reason anyone wrote down.
inline constexpr float kDflyFps = 24.0f;

// -- HOW LONG A DRAGONFLY MAY BE BLOCKED BEFORE IT GIVES UP ON ITS HEADING ---
//
// It got STUCK, and the cause was that a blocked step did not move it: the
// recovery set an intent toward home and returned, so a dragonfly whose home
// direction ALSO left the water simply stopped, in the air, for ever. And if it
// happened to be sitting exactly on its home the direction was atan2(0, 0),
// which is a constant -- so it could not even turn.
inline constexpr float kDflyStuckSec = 0.6f;

// ---------------------------------------------------------------------------
// THE LEAP, FROM THE JS ENGINE'S FISH_CFG.jump.
//
// Its units are voxels; both engines are 10 cm voxels, so they divide by ten.
//
//     cooldownMin/Max  9 / 31 s between attempts, over the species multiplier
//                      (salmon is 1.0 -- it is the one that leaps most)
//     vMin/vMax        65 / 88 vox/s up. The peak is v^2/2g, so 1.3 to 2.4 m
//                      clear of the surface. Its note records this being
//                      DOUBLED on request, and that the speed went up by
//                      sqrt(2) because height scales with the square.
//     gravity          165 vox/s^2 -- the arc's own fall, not the world's
//     forward          26 vox/s carried through the arc -> 2.0 to 2.8 m across
//     minDepth         5 vox. "only water this deep can launch a leap (never
//                      from a shelf it could land back onto)"
//
// THE ARC IS BALLISTIC AND UNSTEERED. v1 validates the splash-down at launch
// and then holds the line: "airborne is exempt ... a salmon's leap was
// validated at launch and must fly its arc at full speed", and bending the
// heading in the air "would curve the arc off its validated splash-down".
// ---------------------------------------------------------------------------
inline constexpr float kJumpCoolMin = 9.0f, kJumpCoolMax = 31.0f;
// REAL GRAVITY (2026-09-30, core/physrules.h) -- the launch scaled by
// sqrt(9.81 / 16.5) so a leap reaches the height it did; it hangs longer.
inline constexpr float kJumpVMin = 5.01f, kJumpVMax = 6.79f;
inline constexpr float kJumpGrav = kGravity;
inline constexpr float kJumpFwd = 2.6f;
inline constexpr float kJumpMinDepthM = 0.5f;
// -- HOW SHALLOW IS TOO SHALLOW TO SWIM IN --------------------------------
//
// Reported as "a fish was caught swimming in the sand". Two things put it
// there and this is the first: the step test only asked whether the
// destination cell was WET, not whether it was deep enough to hold a fish, so
// a salmon could swim onto a one-voxel shelf and then hold a depth inside it.
//
// The second is the field's own resolution. Cells are two metres (see
// WaterField::kCellM) and the depth is one sample per cell, so the bed under
// the fish can be up to a metre and a half from the bed that was measured. The
// clearance below is what absorbs that: swimming a quarter of a metre off the
// bed instead of an eighth means a sampling error has to be twice as large
// before any of it shows.
inline constexpr float kFishShallowM = 0.45f;   // a cell under this is not swimmable
// -- AND WHERE A FISH MAY BE BORN -------------------------------------------
//
// Twelve metres, against the engine-wide thirty, for the same reason as
// kPadBirthMinM and with more room: a fish is 0.6 m, it is UNDER a rippling
// surface, and from a bank you cannot see one arrive at twelve metres the way
// you can see a leaf unfold. What the thirty was costing is the same thing it
// cost the pads -- a pond smaller than sixty metres across has no site outside
// the floor at all, so it could not be stocked while you stood on it.
//
// THE CONE IS LEFT AT kBirthFarM for fish, unlike the pads. A fish that is
// born swims, so where it appears is not where it is seen a second later, and
// the case for pulling the cone in was the pads' stillness.
inline constexpr float kFishBirthMinM = 12.0f;
inline constexpr float kFishBedClearM = 0.25f;  // ...and it keeps this far off the bed
// ...AND THIS FAR OFF A BANK, beyond its own nose, tail and flanks -- see the
// whole-body test in stepFish (user 2026-09-29: "the fish should avoid touching
// the banks").
inline constexpr float kFishBankM = 0.3f;
// -- HOW THE LEAP STARTS, WHICH IS NOT WITH A TELEPORT ---------------------
//
// The first version put the fish AT the surface on the frame it decided to
// jump -- "f->y = topM - 0.14f" -- and set its pitch straight to the arc's,
// which from a metre down is a salmon appearing at the surface already nose-up
// and already at full speed. Reported as wanting "a clean smooth transition".
//
// There is nothing to fix in the arc: the arc was right. What was missing is
// the RUN-UP, which is the half of a leap that happens under water. So the
// fish now leaves from wherever it is, and the vertical speed it leaves with
// is EASED to the launch speed instead of being assigned -- over about a fifth
// of a second, which at 6.5 to 8.8 m/s is half a metre of water. The pitch
// follows from that speed rather than being set, so it rises with it and the
// nose comes up as the body does.
//
// GRAVITY ONLY ABOVE THE SURFACE. Under it the fish is swimming, and a swimming
// fish does not decelerate at 16.5 m/s^2 -- that is what makes the break
// through the surface the fastest moment of the leap rather than a corner in
// the curve.
// ---------------------------------------------------------------------------
// SALMON SWIM IN SCHOOLS OF THREE TO SIX.
//
// A SCHOOL IS A LEADER AND ITS FOLLOWERS, not a flocking simulation. Boids --
// separation, alignment, cohesion, three radii and six weights each -- is the
// general answer to "make them move as a group", and it is the wrong one here:
// what it buys is emergent structure nobody asked for, and what it costs is
// that the shape is never quite stable and never quite yours. A station keeping
// formation is one subtraction per fish and it holds its shape through a turn.
//
// THE STATION IS IN THE LEADER'S FRAME, which is the whole trick: the offsets
// are fixed, the frame rotates, so the V banks as a unit instead of unfolding
// every time the front fish turns.
//
// THE LEADER IS AN ORDINARY FISH. It whiskers, it holds a depth, it flees, it
// leaps. Nothing in stepFish knows it is being followed -- which is what keeps
// a school from being a second kind of animal with its own bugs.
inline constexpr int kSchoolMin = 3, kSchoolMax = 6;
// -- ...AND EACH SPECIES ITS OWN RANGE (user 2026-09-29: "make sure salmon
//    schools have vareity. all schools should have vareity in count") --------
// One 3..6 for everything, drawn once per founder, with ten salmon to share:
// the lake kept showing the same two schools of five. Each schooling fish now
// has a range of its own and a founder draws its want from it -- a salmon
// school is 2 to 8, a goldfish one 1 to 4 (a lone goldfish is a school of one).
// kSchoolMin/kSchoolMax stay as the fallback for a species without a row.
inline void schoolRange(int species, int *lo, int *hi) {
    switch (species) {
        case 0: *lo = 2, *hi = 8; break;    // salmon
        case 3: *lo = 3, *hi = 10; break;   // minnows
        case 6: *lo = 2, *hi = 8; break;    // betta
        case 7: *lo = 3, *hi = 8; break;    // cod
        case 8: *lo = 1, *hi = 4; break;    // goldfish
        case 10: *lo = 2, *hi = 5; break;   // walleye
        case 12: *lo = 4, *hi = 10; break;  // yellow perch
        case 14: *lo = 2, *hi = 3; break;   // longnose gar
        case 15: *lo = 3, *hi = 8; break;   // yellow tang
        case 16: *lo = 1, *hi = 3; break;   // Moorish idol
        case 17: *lo = 2, *hi = 5; break;   // parrotfish
        case 21: *lo = 3, *hi = 8; break;   // spinner dolphins, a pod
        default: *lo = kSchoolMin, *hi = kSchoolMax; break;
    }
}
// -- A SHOAL, NOT A FORMATION ----------------------------------------------
//
// The first version put every follower on a rank of a V, and that is exactly
// what was wrong with it: "dont have the school of salmon form a v formation.
// make it a bit more random ... make sure they are moving around within the
// group, not staying stationary."
//
// A V is what geese do because it buys them something. Fish do not hold a
// lattice -- a shoal is a CLOUD that travels, and every animal in it is
// constantly changing places inside a shape that stays roughly the same. So
// the station is now three things summed, and the second and third are what
// make it alive:
//
//   1. A BASE OFFSET drawn from a hash -- somewhere in a flattened disc behind
//      the leader, which is the shape of the cloud.
//   2. A SLOW WANDER on top of it, two sinusoids at rates that do not divide
//      into each other, so the path never repeats and no two fish drift in
//      step. Same trick as the butterflies' two-swell bob, for the same reason.
//   3. A RESHUFFLE every twenty to fifty seconds, which re-rolls the base. This
//      is what makes a fish at the back end up at the front -- a wander alone
//      keeps everybody in their own neighbourhood for ever.
//
// ...and then SEPARATION on top of all three, which is what stops the random
// offsets from ever putting two fish in the same place and is most of what
// reads as jostling.
inline constexpr float kSchoolSpreadM = 1.5f;    // the cloud's radius, across
inline constexpr float kSchoolDeepM = 1.9f;      // ...and along the swim, behind
inline constexpr float kSchoolBackM = 0.8f;      // how far behind its centre sits
inline constexpr float kSchoolWanderM = 0.45f;   // how far a fish drifts inside it
inline constexpr float kSchoolWanLo = 0.13f, kSchoolWanHi = 0.37f;   // rad/s
inline constexpr float kSchoolShuffleMin = 20.0f, kSchoolShuffleMax = 50.0f;
// PERSONAL SPACE, DEFENDED TWICE. The steering term below is what makes a fish
// LEAN AWAY from a neighbour, and it is most of what reads as jostling -- but it
// cannot be relied on to actually keep them apart, because a fish can only turn
// at kFishYawRate and a leaping one is not steering at all. Measured with only
// the steering term: the closest two fish in a twelve-thousand-tick run came
// within 0.01 m of each other, which is one salmon inside another.
//
// So there is a second, positional pass after everything has moved (see
// separateFish). Between them: the steering makes it look right, and the push
// makes it TRUE.
inline constexpr float kSchoolSepM = 0.85f;      // personal space, for steering
inline constexpr float kSchoolSepRate = 2.6f;    // ...and how hard it is leaned
inline constexpr float kFishBodyM = 0.62f;       // ...and how close two may ever be
inline constexpr float kSchoolApartM = 0.9f;   // the only spacing rule inside a school
// -- THE FOLLOWER MATCHES A VELOCITY, IT DOES NOT CHASE A POINT -------------
//
// THIS WAS MEASURED TWICE AND THE FIRST ANSWER WAS BACKWARDS. Steering at the
// station and adding speed proportional to the distance from it -- pure pursuit
// -- settled the average follower 2.14 m off station. Raising the gain to close
// harder made it 3.86 m. That is the signature of a pursuit loop against a turn
// rate limit: the fish arrives carrying the closing speed, cannot turn out of
// it fast enough, sails past, and comes back round.
//
// So the controller asks for a VELOCITY instead: the leader's own, plus a
// correction toward the station. On station the correction is zero and the fish
// is already going exactly where the leader is going, so there is nothing to
// overshoot -- the error decays instead of ringing. The gain is a rate, 1/s,
// and the cap is now only there for a fish that has been left a long way
// behind.
// 1.3, and it can be raised safely BECAUSE the controller is a velocity match
// rather than a pursuit -- there is no overshoot for a higher gain to amplify.
// Under the old pursuit loop, raising the gain made the error worse; here it
// simply shortens the time constant.
inline constexpr float kSchoolCloseRate = 1.3f;   // 1/s -- how fast the offset decays
inline constexpr float kSchoolCloseMax = 2.2f;    // m/s over the leader, for a straggler
inline constexpr float kSchoolDepthRate = 0.9f;   // 1/s -- the depth the school shares

inline constexpr float kJumpRiseRate = 14.0f;   // 1/s -- the ease onto launch speed
inline constexpr float kJumpPitchRate = 9.0f;   // 1/s -- and the nose onto the arc
inline constexpr float kJumpBreakM = 0.14f;     // half a body: where "out" begins

// How far any of this lives from the player before its slot is recycled, and
// how far out water is looked for. The BIRDS' own lesson applies (see
// v2-birds-popped-and-flickered): the gather has to be wider than the drop or
// a thing is recycled for want of data rather than for want of water.
// WIDER THAN IT WAS. Thirty metres of a lake is not much water to put thirty
// creatures in, and the result was exactly what it sounds like -- see the
// separation rule in fill().
// -- ...AND IT IS NOW THE WHOLE OF WHAT THE FIELD REACHES -----------------
//
// 45 m WAS THE CLUSTERING. Reported as "the dragonflies and fish spawn in
// clusters nearest the player which is wrong -- they need to spawn evened out
// through the lake at all times", and 45 against a 30 m floor is exactly that:
// a fifteen-metre-thick ANNULUS around the player, which every creature was
// born into and which walks with you. Nothing was spread over a lake because
// nothing was ever allowed more than forty-five metres from your feet.
//
// 170 m, just inside the drop radius, so the eligible water is the whole lake
// rather than a band of it -- and WaterField::pick is uniform over wet cells,
// so uniform over the eligible water is what "evened out through the lake"
// means arithmetically.
inline constexpr float kLakePlaceM = 170.0f;
// -- ...AND NOTHING IS BORN NEARER THAN THIS -------------------------------
//
// Reported as "the lillypads seem to just appear in front of me randomly", and
// that is exactly what was happening: fill() accepted any wet spot inside the
// place radius, INCLUDING one five metres away, and it runs every frame. Walk
// along a shore and pads behind you pass the drop radius, free their slots, and
// the next frame puts them back wherever there happens to be water -- which is
// as likely to be at your feet as at the far side.
//
// A pad drifts at 0.11 m/s, so it is scenery: once placed it stays where it
// was put, and the only thing that ever moves it is the player walking. That
// makes the spawn distance the whole of the problem.
//
// Thirty metres. Far enough that an arrival is a speck at the edge of
// attention rather than an event in front of you, and still inside the place
// radius so there is room to find a spot.
// TWELVE, down from thirty. The floor mattered when the ceiling was 45 -- it
// was half the band, and everything was being respawned constantly because the
// drop radius was 60 m. With the lake itself as the spawn area and a 180 m
// drop, a creature is recycled rarely enough that "it appeared in front of me"
// is a rare event rather than the steady state -- and a floor of thirty metres
// would empty any lake smaller than that, which is most of them.
//
// -- AND THEN IT WAS NEITHER TWELVE NOR ENFORCED ---------------------------
//
// Reported again on 2026-09-14: "I saw lillypads just appear in front of me.
// they seemed to just grow out of nowhere ... every biome should share similar
// mechanics. make sure there are no entities that do this, they all share the
// same spawning mechanics."
//
// The constant was still here and NOTHING READ IT. The rewrite that moved the
// spawn onto the site lattice replaced the whole place/min band with one
// distance test in gatherSites, and only the ceiling survived the move -- so
// for a day the floor was twelve metres in a comment and zero in the code,
// which is the worst of the three possible values. `grep kLakeMinPlaceM`
// returned exactly one line: this one.
//
// The rest of the reasoning above was wrong as well, and worth keeping so it is
// not rediscovered: a floor does NOT empty a small lake. It is a distance from
// the PLAYER, not a size of water -- you walk up to a pond and its sites pass
// through the whole band on the way in, so it is populated long before you
// reach it. What empties a lake is having no slots left to give it, which is a
// different fault with a different fix (see yieldSite).
//
// The number is kBirthMinM in core/noise.h now, shared with the butterflies,
// the rabbits and the perched songbirds, because "they all share the same
// spawning mechanics" is the request and one constant is the only way to be
// sure of it.
// -- NOTHING SPAWNS ON TOP OF ANYTHING ELSE --------------------------------
//
// v1 does this and its note says why it had to: "sometimes the fish cluster up
// in one area. fix this", answered with a spawn rule that places them a fixed
// distance apart. Its measurement is worth keeping -- nearest-neighbour
// distance at spawn was "min 33 / median 72" voxels, and it had been much
// worse.
//
// TWO NUMBERS, because "two fish in the same place" and "a fish under a lily
// pad" are different degrees of wrong. Same-kind spacing is generous enough
// that a population reads as spread; cross-kind only has to stop them
// intersecting, and a dragonfly over a pad is a picture rather than a fault.
inline constexpr float kLakeApartM = 5.0f;      // between two of a kind
inline constexpr float kLakeApartAnyM = 1.8f;   // between any two things
// -- HOW FAR IT MAY GET BEFORE ITS SLOT IS TAKEN BACK -----------------------
//
// 60 m was visible, and it was reported: "the salmon, lillypads, and
// dragonflies disappear when flown out of distance. dont let them disappear."
// 100 m is the same number the perched songbirds settled on for the same
// reason -- see v2-birds-popped-and-flickered, where one radius doing three
// jobs produced exactly this.
// 180 m NOW, and with a FADE under it. Reported again on 2026-09-13: "the
// dragonflies and fish are still disappearing ... it happens when the view
// distance is too great. give them the same treatment as the butterflies."
//
// The butterflies' treatment is two things and only one of them is a number:
// a keep radius past the range the animal can be made out at, AND a fade so
// that whatever happens at the edge of it happens over most of a second rather
// than between two frames. Both are here now -- see kLakeFadeSec.
//
// 180 m is where a 60 cm salmon is a fifth of a pixel at 1080p. There is no
// radius at which a fixed number of instances covers an unbounded view, so this
// is the honest version of "infinite": far enough that the recycling happens
// below the resolution of the screen.
inline constexpr float kLakeDropM = 180.0f;
// -- ...AND THE LILY PADS GO AS FAR AS THE GROUND DOES ----------------------
//
// (user 2026-09-21: "have the lillypads have the same render distance as the
//  terrain".)
//
// A pad is the only lake creature that sits ON the surface in plain sight, so
// it is the one whose 180 m edge you can actually watch things vanish at while
// the hillside behind it carries on to the chunk ring. This is that ring --
// viewChunks x CHUNK_VOX x VOXEL_M, 307 m at the default 12 -- and it is a
// RUNTIME value rather than a constant because --view moves the ring and a
// constant would silently stop matching it.
//
// BOTH RADII MOVE, and that is the half that is easy to miss: a drop radius on
// its own only keeps pads you were once close to. Sites are gathered to the
// same distance, so the far side of a lake has pads before you walk to it.
//
// AND THE COUNT MOVES WITH THE AREA, or the same 24 pads spread over 3.3x the
// disc and every lake gets emptier near you -- which is a worse bug than the
// one being fixed. See kLilyCount.
inline constexpr float kPadReachDefaultM = 307.2f;   // 12 x 256 x 0.1
// ...and the hysteresis under it, so a creature sitting exactly on the line is
// not claimed and dropped on alternate frames.
inline constexpr float kLakeFadeSec = 0.8f;
inline constexpr float kLakeFadeMin = 0.08f;
// -- ...AND THE FIELD HAS TO BE WIDER THAN THAT -----------------------------
//
// THIS IS THE HALF THAT IS EASY TO MISS. A fish steers by WaterField::at, and
// outside the field that answers "no water" -- so a fish beyond the sampled
// square does not merely lose its bearings, it turns hard every frame and
// stops. Raising the drop radius without raising this would trade a
// disappearing fish for a frozen one.
//
// 220 m against a 100 m drop, so a live creature is always well inside the
// data. It is 48,400 columns a rebuild against 6,400 -- and the rebuild only
// happens when the PLAYER leaves the trustworthy middle, which at this size is
// every sixty metres of walking.
// 420 m, AND THE CELL WENT UP WITH IT -- see WaterField::kCellM. A field has to
// cover the drop radius from both sides, so 180 m of drop needs 360 m of field
// plus a margin to rebuild in. At the old one-metre cell that would have been
// 176,400 columns a rebuild against 48,400; at two metres it is 44,100, which
// is FEWER than the 220 m field cost, over nearly twice the reach.
inline constexpr float kLakeFieldM = 420.0f;  // the sampled square, per side

// The lattice every population in this engine is born on now lives in
// core/noise.h beside the hash it is built from -- see siteOf there. It moved
// when the bunnies became the third caller.
//
// HOW BIG A CELL IS PER POPULATION, which is the only dial density has. A pad
// every nine metres of water is a lake with pads on it; a school of salmon
// every thirty is a lake with two or three schools in it.
inline constexpr float kPadCellM = 9.0f;
inline constexpr float kDflyCellM = 26.0f;
inline constexpr float kSchoolCellM = 34.0f;
inline constexpr float kBassCellM = 21.0f;
inline constexpr float kKoiCellM = 27.0f;
inline constexpr float kMinnowCellM = 30.0f;
inline constexpr float kCatfishCellM = 24.0f;
inline constexpr float kBluegillCellM = 22.0f;
// The salts keep the four lattices independent -- without them a pad, a bass
// and a dragonfly would all want the exact same point in every cell.
inline constexpr uint32_t kPadSalt = 0x11A9u, kDflySalt = 0xD91Fu;
inline constexpr uint32_t kSchoolSalt = 0xF15Bu, kBassSalt = 0xBA55u;
inline constexpr uint32_t kKoiSalt = 0x6001u, kMinnowSalt = 0x111Du;
inline constexpr uint32_t kCatfishSalt = 0xCA75u;
inline constexpr uint32_t kBluegillSalt = 0x81C6u;
// The betta shoals on the salmon's own spacing -- see kBettaCount.
inline constexpr float kBettaCellM = kSchoolCellM;
inline constexpr uint32_t kBettaSalt = 0xB37Au;
inline constexpr float kCodCellM = kSchoolCellM;
inline constexpr float kGoldfishCellM = 26.0f;   // small, and a little more common than a salmon school
inline constexpr uint32_t kGoldfishSalt = 0x601Du;
inline constexpr float kPikeCellM = 34.0f, kWalleyeCellM = 30.0f, kLakeTroutCellM = 38.0f, kPerchCellM = 24.0f;
inline constexpr float kBowfinCellM = 26.0f, kGarCellM = 30.0f;
inline constexpr uint32_t kBowfinSalt = 0xB0F1u, kGarSalt = 0x6A72u;
inline constexpr uint32_t kPikeSalt = 0x91CEu, kWalleyeSalt = 0x3A11u, kLakeTroutSalt = 0x7120u, kPerchSalt = 0xAE8Cu;
inline constexpr uint32_t kCodSalt = 0xC0D5u;
// the sea's (2026-10-02)
inline constexpr float kYellowTangCellM = 30.0f, kIdolCellM = 34.0f, kParrotfishCellM = 32.0f, kTriggerCellM = 36.0f;
inline constexpr float kSharkCellM = 90.0f, kSeaTurtleCellM = 60.0f, kDolphinCellM = 140.0f, kStingrayCellM = 44.0f,
                       kOctopusCellM = 40.0f;
inline constexpr uint32_t kYellowTangSalt = 0x7A46u, kIdolSalt = 0x1D01u, kParrotfishSalt = 0x9A70u, kTriggerSalt = 0x7216u;
inline constexpr uint32_t kSharkSalt = 0x5A4Bu, kSeaTurtleSalt = 0x7E57u, kDolphinSalt = 0xD01Fu, kStingraySalt = 0x5A7Eu,
                          kOctopusSalt = 0x0C7Au;
// A lily pad is leashed to its site for the reason a butterfly is leashed to
// its home: the slot is given up when the SITE leaves range, so a pad that had
// drifted a hundred metres from it would be recycled somewhere it is plainly
// visible. Five metres is a lake-sized wander.
inline constexpr float kLilyLeashM = 5.0f;
// -- WHERE A PAD MAY BE BORN, WHICH IS NOT WHERE A RABBIT MAY ---------------
//
// Six metres, against the engine-wide thirty. See BirthGate::mayAt for the
// argument in full: the floor is a proxy for `could this be watched arriving`
// and for something that never moves the view cone answers that question
// exactly, so the floor is only there to keep a leaf from unfolding at arm's
// reach. At thirty it was refusing every site on any pond smaller than sixty
// metres across -- so a small lake could not be populated at all while you
// stood on it, and only filled once you walked away and the yield rule or the
// drop radius moved the slots for you. That is the delay that has been
// reported three times.
//
// THE CONE IS UNTOUCHED AND IS STILL DOING THE REAL WORK: nothing is born in
// the hundred and forty degrees you are facing, at any distance under
// kBirthFarM. A pad born six metres BEHIND you is simply there when you turn
// round, which is what scenery is supposed to be.
inline constexpr float kPadBirthMinM = 6.0f;
// -- HOW FAST A SLOT MAY MOVE TO BETTER WATER -- see yieldSite --------------
//
// ONE EVERY TWO SECONDS WAS THE OTHER HALF OF "THE LIFE IN THE WATER HAS A VERY
// DELAYED SPAWN" (user 2026-09-14). Walk from one pond to the next while the
// first is still inside the 180 m drop radius and it holds every slot, so the
// pond at your feet can only fill as fast as this rule releases them: at one
// per two seconds, twenty-four lily pads is FORTY-EIGHT SECONDS of standing at
// an empty lake.
//
// FOUR AT A TIME, EVERY SECOND. That is a lake populated in six seconds rather
// than a minute, and it is safe for the reason the rule is safe at all: a
// retiring creature is at least kYieldMarginM further away than the site that
// wants its slot, and the site it is being retired FOR has nothing within
// kYieldLonelyM of it. Nothing visible moves; what changes is where the
// population is, and it changes at walking pace instead of at a crawl.
//
// STILL NOT UNBOUNDED. A cap is what keeps this from swapping a whole
// population between two frames the moment a better lake comes into range --
// which would be a different complaint with the same cause.
inline constexpr float kYieldEverySec = 1.0f;
inline constexpr int kYieldPerPass = 4;

// -- A LILY PAD IS A DISC, AND THE SHORE IS SOLID ---------------------------
//
// "Have the lillypads bounce off the sandy shore, instead of clipping through
// it." They clipped for two reasons that compound, and only one of them is the
// missing bounce:
//
//   * A PAD WAS A POINT. The lookahead asked whether the water was wet three
//     metres ahead of its CENTRE, so half a leaf could be over sand and every
//     test in the file still said yes. The leaves are 0.5 to 0.9 m across.
//   * THE FIELD CANNOT ANSWER THIS. WaterField is sampled on a two-metre
//     lattice and each cell carries the wetness of its own CORNER column, so
//     "is it wet here" is only right to within a cell -- a pad can be most of
//     two metres inland with its cell still reading wet. That is the clipping,
//     and no amount of lookahead in the field fixes it, because the field does
//     not know where the shore is to better than 2 m.
//
// So the field stays the BROAD phase (is there a bank anywhere near this pad)
// and the terrain itself is the NARROW one (exactly where does the water end).
// The terrain is asked per column, which is what the shore actually is, and it
// is only asked for pads the field says are near a bank -- typically two or
// three of the twenty-four.
// The rim points themselves are kShoreRimSamples in scene/shore.h, which is
// where the disc test lives.
inline constexpr float kLilyBankM = 0.06f;        // a little clear of the bank
// How far from a pad a dry cell has to be before the exact test is worth
// running. A cell is 2 m and a pad is under half a metre, so anything inside
// three metres could be a bank the leaf can reach this second.
inline constexpr float kLilyNearBankM = 3.0f;
// A pad that is somehow ALREADY over land walks out at this rate. It is a
// recovery, not a behaviour: the same shape as recoverFish, and it exists
// because a lake can be re-carved under a leaf (an axe, a chunk streaming in,
// the field rebuilding somewhere new) and a pad with every heading refused
// would otherwise sit in the sand for ever.
inline constexpr float kLilyPushM = 0.6f;         // m/s out of the bank
// ...AND IF THAT DOES NOT WORK, IT IS NOT A PAD'S PLACE. Measured: a leaf can
// end up in a finger of water narrower than itself, where the middle is wet,
// the push has somewhere to go, and the disc still fits nowhere -- 1 of 24 in
// tests/lily_shore_test.cpp. Pushing for ever there is a lily pad lying in the
// sand for the rest of the session. Six seconds of getting nowhere and it
// retires instead: the slot comes back and fill() puts a pad somewhere a pad
// fits. The fish have the same rule and the same reasoning -- recoverFish
// recycles one it cannot get back to water.
inline constexpr float kLilyStuckSec = 6.0f;
// A bounce puts a little turn into the leaf, because a leaf that glances off a
// bank and carries on spinning at exactly its old rate reads as a sprite. It is
// CLAMPED to the spin a pad is allowed to have anyway -- this may add character
// to the drift, never a new kind of motion.
inline constexpr float kLilyBounceSpin = 0.35f;

// ---------------------------------------------------------------------------
// A DRAGONFLY SETTLES ON A LILY PAD.
//
// PORTED FROM THE JS ENGINE'S LADYBUG, which is the creature that already
// solved this: "it cruises 6-16 s, settles, sits 3-7 s holding frame 00, then
// climbs back." Four phases and the timings are its, because they are what make
// a landing read as a landing rather than as a hover.
//
// THREE OF ITS HARD-WON RULES CARRY OVER EXACTLY:
//
//   THE DESCENT SUSPENDS THE FLIGHT. Its note is blunt about why -- the
//   altitude servo and the wander are "what makes it a flyer; there is no way
//   to reach the ground with them running". So phases 1-3 below return before
//   any of the ordinary steering is reached.
//
//   THE TARGET IS PINNED AT COMMIT. v1 pins the COLUMN and comes straight down
//   it, because "letting it keep drifting while it descended is why it arrived
//   high: the target height was computed for the column it committed over, and
//   by touchdown it was somewhere else entirely."
//
//   A FRIGHTENED ONE ABANDONS THE LANDING and there is a DEADLINE on the
//   descent, "so a descent can never become a permanent snag".
//
// AND ONE THING IS DELIBERATELY NOT v1'S. Its pinned column is a fixed point on
// the ground; ours is a lily pad, and a lily pad DRIFTS. So what is pinned here
// is not a place but a FRAME: the offset from the pad's centre, in the pad's own
// rotating basis. Riding that frame is what "the dragonfly should glide with the
// lillypad as it moves over the water" means -- it holds its spot on the leaf
// while the leaf goes where it likes, and turns with the leaf's own spin.
// ---------------------------------------------------------------------------
inline constexpr float kDflyFlyMin = 6.0f, kDflyFlyMax = 16.0f;    // between attempts
inline constexpr float kDflySitMin = 3.0f, kDflySitMax = 7.0f;     // and how long it rests
inline constexpr float kDflyRetryMin = 2.0f, kDflyRetryMax = 5.0f; // ...if none was in reach
inline constexpr float kDflyDropRate = 2.2f;    // 1/s, v1's own ease onto the surface
inline constexpr float kDflyDropMaxS = 3.5f;    // the deadline on a descent
inline constexpr float kDflyReachM = 3.0f;      // how near a pad must be to commit
inline constexpr float kDflyPerchM = 0.10f;     // how far above the leaf it sits
// HOW MUCH OF THE LEAF IT MAY SIT ON, as a fraction of the leaf's own half
// width. A constant was wrong in both directions at once: 0.45 m is outside a
// small pad (half width 0.2 m) and wastes most of a large one. 0.55 keeps the
// body inside the leaf whatever size the leaf is.
inline constexpr float kDflyOnPadFrac = 0.55f;

// -- THE BAND'S RESERVATION MUST BE EXACTLY WHAT publish() WRITES ------------
//
// kLakeSlots is a contract, not a preference: the band is one fixed layout and
// the songbirds are addressed from the end of this run. Raising the counts here
// without raising it there had the lake write 44 slots into a 26-slot
// reservation -- it overwrote nine songbirds and all three pause-room buttons,
// and the only symptom anybody saw was that the buttons had gone. Nothing threw,
// because setFlyerInstance's bounds check is against the BAND, which was still
// the right size; it was the tenancy inside it that was wrong.
static_assert(kSalmonCount + kBassCount + kKoiCount + kMinnowCount + kCatfishCount +
                      kBluegillCount + kBettaCount + kCodCount + kGoldfishCount + kBwcaFishCount + kSwampFishCount + kSeaFishCount +
                      kLilyCount + kDflyCount + kDuckCount + kBabyCount + kLoonCount + kFarPadSlots ==
                  kLakeSlots,
              "LakeLife publishes kSalmonCount + kBassCount + kLilyCount + kDflyCount slots; "
              "kLakeSlots in gpu/world.h must reserve exactly that many");

// ---------------------------------------------------------------------------
// WHERE THE WATER IS, SAMPLED ONCE.
//
// A square of one-metre cells centred on the player. Each cell knows whether it
// is wet and, if so, where its surface and its bed are.
//
// ONE METRE, WHICH IS COARSER THAN A FISH. A salmon is about 0.6 m and its
// whiskers reach a few body lengths, so the field is not a collision surface --
// it is a map of which water exists. The fish's own clearance comes from
// testing several cells along a heading, exactly as the JS engine's fishReach
// walks its voxels; the resolution difference costs a fish the last few
// centimetres of a bank, which is under its own body width.
//
// REBUILT ON MOVEMENT, NOT ON A CLOCK. The field is only wrong when the player
// has left it, so that is what triggers it -- and it is rebuilt with a margin
// so the rebuild happens before the edge is reached rather than at it.
// ---------------------------------------------------------------------------
class WaterField {
  public:
    // -- TWO METRES, WHICH IS COARSER THAN IT WAS AND HAD TO BE -----------
    //
    // The field's cost is its CELL COUNT, and the reach that was wanted is four
    // times the area. At one metre that is 176,400 columns; at two it is 44,100,
    // which is less than the old field cost for less than half the reach.
    //
    // WHAT IT COSTS is the last metre of a bank: reach() walks in cells, so a
    // fish now keeps a two-metre berth from a shore instead of a one-metre one.
    // A salmon is 0.6 m and a lake is tens of metres, so this is a fish that
    // swims slightly further out -- not a fish that behaves differently.
    static constexpr float kCellM = 2.0f;
    static constexpr int kN = int(kLakeFieldM / kCellM);   // 210 x 210 = 44,100 columns

    // -----------------------------------------------------------------------
    // HAS THE PLAYER LEFT THE PART OF THE FIELD THAT IS TRUSTWORTHY?
    //
    // The condition that has to hold is that EVERY LIVE CREATURE is inside the
    // sampled square -- a creature may be kLakeDropM from the player, so the
    // player may be at most (half - drop) from the centre. This subtracted HALF
    // the drop, which is a bound that does not mean anything, and at a 60 m
    // drop it happened not to matter.
    //
    // It costs one rebuild every (half - drop) metres of walking: at 220 m and
    // a 100 m drop that is every ten metres, and a rebuild measures 5.97 ms on
    // this terrain. That is the price of nothing ever popping, and it is paid
    // on the frame thread -- if it ever shows, the fix is to build it on a
    // worker rather than to shrink it.
    // -----------------------------------------------------------------------
    static constexpr float kSafeM = kLakeFieldM * 0.5f - kLakeDropM;   // 210 - 180 = 30 m
    static_assert(kSafeM > 8.0f, "the field must be wider than the drop radius, with room to "
                                 "rebuild in -- otherwise stale() is true every frame");

    // MEASURED AGAIN next tick, where the player is (the WORLD box's water came back, 2026-10-11)
    void invalidate() { built_ = false; }
    // ...AND WHEN THE NEXT ONE SHOULD START (LakeLife::update builds it on a worker, 2026-10-14): kSoonM short of stale
    static constexpr float kSoonM = 20.0f;   // (20, not 10 -- 2026-11-30: at 25 m/s the worker did not finish in the last 10 m)
    bool soon(const Vec3 &p) const {
        if (!built_) return true;
        return fabsf(p.x - cx_) > kSafeM - kSoonM || fabsf(p.z - cz_) > kSafeM - kSoonM;
    }
    bool stale(const Vec3 &p) const {
        if (!built_) return true;
        return fabsf(p.x - cx_) > kSafeM || fabsf(p.z - cz_) > kSafeM;
    }

    void rebuild(const VoxelTerrain &t, const Vec3 &p) {
        t_ = &t;
        cx_ = p.x;
        cz_ = p.z;
        wet_.assign(size_t(kN) * kN, 0);
        top_.assign(size_t(kN) * kN, 0.0f);
        bed_.assign(size_t(kN) * kN, 0.0f);
        TerrainMemo memo;
        any_ = false;
        // i ON THE INSIDE, which is what keeps the generator's lattice cache
        // warm -- the same reason the chunk mesher walks its columns this way.
        for (int j = 0; j < kN; ++j) {
            const float z = cz_ + (float(j) - kN * 0.5f) * kCellM;
            for (int i = 0; i < kN; ++i) {
                const float x = cx_ + (float(i) - kN * 0.5f) * kCellM;
                const int ci = int(floorf(x / VOXEL_M)), cj = int(floorf(z / VOXEL_M));
                const int line = t.lakeLineAt(t.wx(ci), t.wx(cj), memo);
                if (line == VoxelTerrain::kNoWaterVox) continue;
                const int h = t.heightVox(ci, cj, memo);
                if (!t.wetColumn(ci, cj, h, line, memo)) continue;
                const size_t k = size_t(j) * kN + size_t(i);
                wet_[k] = 1;
                bed_[k] = float(h + 1) * VOXEL_M;
                top_[k] = float(line + 1) * VOXEL_M;
                any_ = true;
            }
        }
        findLake();
        built_ = true;
    }

    // -----------------------------------------------------------------------
    // WHICH OF THE WET CELLS ARE ONE BODY OF WATER.
    //
    // THE SPAWN NEEDS THIS AND NOTHING ELSE DOES. "They need to spawn evened
    // out through the lake at all times" -- through THE LAKE, and a field is
    // not a lake. It is a 420 m square that may hold one pond, or a pond and
    // half a river, or a shoreline running off two edges.
    //
    // Picking uniformly over every wet cell in it gets the arithmetic right and
    // the answer wrong: uniform over AREA puts most of the population in the
    // outer annulus, because that is where most of the area is. Measured on the
    // first build of this: 99 / 153 / 170 m nearest / mean / farthest, which is
    // a ring at the horizon -- the original clustering complaint turned inside
    // out.
    //
    // So the field floods out from the wet cell NEAREST THE PLAYER and keeps
    // the connected component it finds. That is the water you are standing at,
    // and uniform over it is what "evened out through the lake" means. A lake
    // forty metres across gets all of them; one that runs past the field's edge
    // gets them spread to the edge.
    //
    // ONE BFS OVER AT MOST 44,100 CELLS, on the frame that already walked all
    // of them through the terrain generator -- it is a rounding error against
    // the rebuild it rides on.
    // -----------------------------------------------------------------------
    void findLake() {
        lake_.clear();
        if (!any_) return;
        // The seed: the wet cell nearest the middle, which is the player.
        const int mid = kN / 2;
        int seed = -1;
        int bestD2 = 2 * kN * kN + 1;
        for (int j = 0; j < kN; ++j)
            for (int i = 0; i < kN; ++i) {
                const size_t k = size_t(j) * kN + size_t(i);
                if (!wet_[k]) continue;
                const int dx = i - mid, dz = j - mid;
                const int d2 = dx * dx + dz * dz;
                if (d2 < bestD2) { bestD2 = d2; seed = int(k); }
            }
        if (seed < 0) return;

        seen_.assign(size_t(kN) * kN, 0);
        std::vector<int> stack;
        stack.push_back(seed);
        seen_[size_t(seed)] = 1;
        while (!stack.empty()) {
            const int k = stack.back();
            stack.pop_back();
            lake_.push_back(k);
            const int i = k % kN, j = k / kN;
            const int ni[4] = {i - 1, i + 1, i, i};
            const int nj[4] = {j, j, j - 1, j + 1};
            for (int e = 0; e < 4; ++e) {
                if (ni[e] < 0 || nj[e] < 0 || ni[e] >= kN || nj[e] >= kN) continue;
                const size_t n = size_t(nj[e]) * kN + size_t(ni[e]);
                if (seen_[n] || !wet_[n]) continue;
                seen_[n] = 1;
                stack.push_back(int(n));
            }
        }
    }

    // How many cells the lake is, and how far its far side runs -- the offline
    // report prints both, and fill() has nothing to spread over without it.
    size_t lakeCells() const { return lake_.size(); }

    bool any() const { return any_; }
    bool built() const { return built_; }
    float centreX() const { return cx_; }
    float centreZ() const { return cz_; }

    // Is there water here, and how deep? Outside the field the answer is NO --
    // which is the safe direction: a fish that swims off the edge of what we
    // know is turned back rather than allowed to leave the lake.
    // -----------------------------------------------------------------------
    // THE SURFACE AT THIS EXACT COLUMN, NOT AT THE CELL IT FALLS IN.
    //
    // (user 2026-09-14: "lillypads are underwater when on a slopped water
    // lake.")
    //
    // THE FIELD IS SAMPLED EVERY TWO METRES and top_ holds one height per cell,
    // taken at that cell's own column. That is the right resolution for
    // steering a fish and the wrong one for FLOATING something, because the
    // water line is not constant across a lake -- lakeLineAt takes x and z, and
    // a body that spans a band seam has a stepped surface. A leaf handed its
    // cell's height is up to a cell away from where it is actually sitting, and
    // on the high side of the step that puts it UNDER the water.
    //
    // The note this replaces said the line is "a property of the lake rather
    // than of the column under it", and that was the assumption: true of a flat
    // pond and not of this world's lakes.
    //
    // ASKED OF THE TERRAIN, not of the field, because the field has no finer
    // answer to give. It costs one lakeLineAt per floating thing per frame --
    // twenty-four pads and sixteen ducks -- against a cell lookup, and it is
    // the same call the field's own rebuild makes.
    // -----------------------------------------------------------------------
    static bool exactTop(const VoxelTerrain &t, TerrainMemo &memo, float x, float z, float *topM) {
        const int i = int(floorf(x / VOXEL_M)), j = int(floorf(z / VOXEL_M));
        const int line = t.lakeLineAt(t.wx(i), t.wx(j), memo);
        if (line == VoxelTerrain::kNoWaterVox) return false;
        *topM = float(line + 1) * VOXEL_M;
        return true;
    }

    bool at(float x, float z, float *topM = nullptr, float *bedM = nullptr) const {
        const int i = int(floorf((x - cx_) / kCellM + kN * 0.5f));
        const int j = int(floorf((z - cz_) / kCellM + kN * 0.5f));
        if (!built_ || i < 0 || j < 0 || i >= kN || j >= kN) return false;
        const size_t k = size_t(j) * kN + size_t(i);
        if (!wet_[k]) return false;
        if (topM) *topM = top_[k];
        if (bedM) *bedM = bed_[k];
        return true;
    }

    // IS THIS INSIDE THE SAMPLED SQUARE AT ALL? A DIFFERENT QUESTION FROM at().
    //
    // at() answers "is there water here", and false covers two completely
    // different situations: dry land inside the field, and anywhere at all
    // outside it. Everything that reads at() was treating them the same, and
    // that is the whole of "a fish got stuck in the air" -- see LakeLife::update.
    // -- THE WATER AT ONE POINT, EXACTLY -- the 10 cm column under it, not
    //    the 2 m cell (user 2026-09-29: "the fish swim through the sand ... the
    //    fish should avoid touching the banks"). A cell is sampled at ONE
    //    corner, and on a bank the bed climbs most of a metre across it, so a
    //    cell that reads deep can have sand where the fish's body is. Asked only
    //    near a bank -- see nearBank -- because it is two heightM calls.
    bool exact(float x, float z, float *topM, float *bedM) const {
        if (!t_) return at(x, z, topM, bedM);
        TerrainMemo memo;
        const int ci = int(floorf(x / VOXEL_M)), cj = int(floorf(z / VOXEL_M));
        const int line = t_->lakeLineAt(t_->wx(ci), t_->wx(cj), memo);
        if (line == VoxelTerrain::kNoWaterVox) return false;
        const int h = t_->heightVox(ci, cj, memo);
        if (!t_->wetColumn(ci, cj, h, line, memo)) return false;
        *topM = float(line + 1) * VOXEL_M;
        *bedM = float(h + 1) * VOXEL_M;
        return true;
    }
    // Could a body `reachM` across, centred here, touch anything but deep
    // water? False only when this cell and every cell round it is wet and at
    // least `deepM` deep -- then the coarse field is the truth and exact() is
    // not needed.
    bool nearBank(float x, float z, float reachM, float deepM) const {
        const int r = int(ceilf(reachM / kCellM)) + 1;
        const int i0 = int(floorf((x - cx_) / kCellM + kN * 0.5f));
        const int j0 = int(floorf((z - cz_) / kCellM + kN * 0.5f));
        for (int dj = -r; dj <= r; ++dj)
            for (int di = -r; di <= r; ++di) {
                const int i = i0 + di, j = j0 + dj;
                if (i < 0 || j < 0 || i >= kN || j >= kN) return true;
                const size_t k = size_t(j) * kN + size_t(i);
                if (!wet_[k] || top_[k] - bed_[k] < deepM) return true;
            }
        return false;
    }

    bool covers(float x, float z) const {
        const int i = int(floorf((x - cx_) / kCellM + kN * 0.5f));
        const int j = int(floorf((z - cz_) / kCellM + kN * 0.5f));
        return built_ && i >= 0 && j >= 0 && i < kN && j < kN;
    }

    // The nearest wet cell to a point, searched in rings. For getting something
    // that should not be on dry land back off it.
    bool nearestWet(float x, float z, int maxCells, float *wx, float *wz) const {
        if (!built_) return false;
        const int i0 = int(floorf((x - cx_) / kCellM + kN * 0.5f));
        const int j0 = int(floorf((z - cz_) / kCellM + kN * 0.5f));
        for (int r = 0; r <= maxCells; ++r)
            for (int dj = -r; dj <= r; ++dj)
                for (int di = -r; di <= r; ++di) {
                    // The RING only -- the inside of it was covered by a
                    // smaller r, and walking the whole square each time turns
                    // this from O(r) into O(r^2) for no new answers.
                    if (r > 0 && abs(di) != r && abs(dj) != r) continue;
                    const int i = i0 + di, j = j0 + dj;
                    if (i < 0 || j < 0 || i >= kN || j >= kN) continue;
                    if (!wet_[size_t(j) * kN + size_t(i)]) continue;
                    *wx = cx_ + (float(i) - kN * 0.5f) * kCellM + 0.5f * kCellM;
                    *wz = cz_ + (float(j) - kN * 0.5f) * kCellM + 0.5f * kCellM;
                    return true;
                }
        return false;
    }

    // HOW FAR OPEN WATER RUNS ALONG A HEADING, in metres, to a limit. The JS
    // engine's fishReach, and it is the compass for every steering decision the
    // fish makes: cruise picks the freest whisker, flee picks the freest escape.
    // minDepthM: water shallower than this counts as a WALL, not as water.
    //
    // The fish's whiskers used plain at(), which is "is it wet" -- so a lake's
    // shelf read as open water and a cruising fish would steer happily into
    // ten metres of ankle-deep. The step test then refused it cell by cell and
    // the fish turned hard against a shore it had aimed at. In a school that
    // is worse than untidy: the hard turn is what breaks the formation, and the
    // average follower went from 0.36 m off station to 2.20 m when the step
    // test learned about depth and the whiskers did not.
    float reach(float x, float z, float th, float maxM, float minDepthM = 0.0f) const {
        const float sx = sinf(th), sz = cosf(th);
        float d = kCellM;
        while (d <= maxM) {
            float t = 0.0f, b = 0.0f;
            if (!at(x + sx * d, z + sz * d, &t, &b) || (t - b) < minDepthM) return d - kCellM;
            d += kCellM;
        }
        return maxM;
    }

    // One wet cell, picked by a hash -- for spawning. Returns false on a dry
    // field, which is most of the world.
    bool pick(uint32_t h, float *x, float *z, float *topM, float *bedM) const {
        if (lake_.empty()) return false;
        for (int tries = 0; tries < 24; ++tries) {
            const uint32_t q = hashU32(h, uint32_t(tries));
            // STRAIGHT INTO THE LAKE'S OWN CELL LIST. Rejection sampling over
            // the square was the old form and it is the wrong tool now: a lake
            // is a few per cent of a 420 m field, so twenty-four tries would
            // usually find nothing at all and the population would starve.
            const size_t k = size_t(lake_[q % uint32_t(lake_.size())]);
            const int i = int(k % size_t(kN)), j = int(k / size_t(kN));
            if (!wet_[k]) continue;
            // -- SOMEWHERE IN THE CELL, NOT AT ITS CORNER -------------------
            //
            // The cell is two metres now, and returning its corner would put
            // every lily pad in the wood on one two-metre lattice -- which does
            // not read as scattered, it reads as planted. The offset stays
            // inside the cell (0.15..0.85 of it) so the position still maps
            // back to the cell whose depth is being reported.
            const float jx = 0.15f + hashUnit(0x9C1u, q) * 0.70f;
            const float jz = 0.15f + hashUnit(0x9C2u, q) * 0.70f;
            *x = cx_ + (float(i) - kN * 0.5f) * kCellM + jx * kCellM;
            *z = cz_ + (float(j) - kN * 0.5f) * kCellM + jz * kCellM;
            *topM = top_[k];
            *bedM = bed_[k];
            return true;
        }
        return false;
    }

  private:
    float cx_ = 0.0f, cz_ = 0.0f;
    bool built_ = false, any_ = false;
    const VoxelTerrain *t_ = nullptr;   // the world this field was cut from -- see exact()
    std::vector<uint8_t> wet_;
    std::vector<float> top_, bed_;
    std::vector<int> lake_;    // the connected body the player is at -- findLake
    std::vector<uint8_t> seen_;
};

// ---------------------------------------------------------------------------
// EVERYTHING THAT LIVES ON THE LAKE.
// ---------------------------------------------------------------------------
class LakeLife {
  public:
    bool ready() const { return ready_; }

    // -----------------------------------------------------------------------
    // The three model sets. A missing set disables only itself -- a world with
    // no dragonfly art still gets its fish.
    // -----------------------------------------------------------------------
    bool load(World &world, const std::string &lifeDir, const std::string &decorDir);

    // -----------------------------------------------------------------------
    // ONE TICK. The field first, because everything else reads it.
    // -----------------------------------------------------------------------
    // `look` is which way the player is FACING, for the birth cone -- see
    // kBirthConeCos. Zero (the default) tests distance only, which is what the
    // offline renders pass and why their reports are comparable across this
    // change.
    // HOW FAR THE LILY PADS REACH -- see kPadReachDefaultM. Public because the
    // app sets it from the world's own chunk ring each frame, so it follows
    // --view rather than being a constant that quietly stops matching.
    float padReachM = kPadReachDefaultM;
    // ...AND HOW FAR THE STILL ONES GO: the far ring's edge, set by the app
    // from World::farChunks. See farPadTick.
    float farPadReachM = kPadReachDefaultM;

    // -----------------------------------------------------------------------
    // THE FAR LILY PADS -- AS FAR AS THE WORLD IS DRAWN
    //
    // (user 2026-09-30: "give the lilly pads an infinite render distance".)
    //
    // The live pads are 39 slots that drift, spin and get shoved by ducks, and
    // they can only be born where the water field says water -- a 420 m square
    // round the player, so a lake's pads stopped ~210 m out while its shore
    // went on to the far ring at 768 m. Nothing a fixed pool does can reach an
    // unbounded view; so past them the pads are STILL -- scenery -- placed on
    // the very lattice sites a live pad would be born on, with the same leaf and
    // the same turn (both are hashes of the cell), so a live pad born on one
    // lands exactly where the still one was.
    //
    // THE SAME DENSITY, NOT A GUESS AT ONE. The live pool takes the 39 sites of
    // lowest siteOrder in its disc (gatherSites sorts by it). The order of the
    // 39th is therefore the pool's own threshold, and every site at or under it
    // is a pad -- near or far, the same fraction of the water. A still pad is
    // drawn on any such site no live pad holds: past the disc, and inside it
    // until a live one is born there (a birth waits for you to look away).
    //
    // Sites are found per 72 m tile, a few tiles a frame, and kept; the set is
    // drawn nearest first up to kFarPadSlots, past which a pad is a speck.
    // -----------------------------------------------------------------------
    struct FarPad {
        float x = 0, y = 0, z = 0, th = 0, order = 0;
        int model = 0, cx = 0, cz = 0;
    };
    static constexpr int kFarTileCells = 8;   // 8 x 9 m = 72 m a tile
    static constexpr int kFarTilesPerTick = 6;
    static constexpr float kFarPadEverySec = 0.5f;
    static constexpr float kFarPadMaxFrac = 0.1f;   // of the water's sites, at most -- see farPadTick
    void farPadTile(int tx, int tz, std::vector<FarPad> *out);
    void farPadTick(const Vec3 &player);
    static bool farWhy() {
        static const bool on = std::getenv("V2_FARPAD_WHY") != nullptr;
        return on;
    }
    void putFarPad(World &world, int slot, const FarPad *f) const {
        if (!f || lily_.empty()) {
            world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
            return;
        }
        float m[9];
        yawMat(f->th, m);
        // the half-box through the turn -- see putPad
        const size_t mi = size_t(f->model);
        const float hxx = mi < lilyHX_.size() ? lilyHX_[mi] : 0.0f;
        const float hzz = mi < lilyHZ_.size() ? lilyHZ_[mi] : 0.0f;
        const float ox = m[0] * hxx + m[2] * hzz;
        const float oz = m[6] * hxx + m[8] * hzz;
        const float anchor[3] = {f->x, f->y, f->z};
        world.setFlyerInstance(slot, lily_[mi], m, f->x - ox, f->y, f->z - oz, nullptr, true, nullptr, anchor);
    }
    std::map<std::pair<int, int>, std::vector<FarPad>> farTiles_;   // by tile -- see farPadTile
    std::vector<FarPad> farPads_;
    std::vector<float> farOrders_;
    std::vector<std::pair<float, const FarPad *>> farShow_;
    TerrainMemo farMemo_;
    float farAt_ = 0.0f;
    bool farDirty_ = false;

    // -- WHICH WOOD A COLUMN IS IN, as a kWood* bit -----------------------
    //
    // (user 2026-09-21: the betta is "the cherry forest water/lakes".)
    //
    // NOTHING IN THIS FILE HAS EVER ASKED. Water is water and a salmon has no
    // opinion about the trees on the bank -- the same reasoning the
    // butterflies give. The betta is the first lake creature that belongs to
    // ONE BAND, so this is the gate, held the way Bunnies holds its own and
    // for the same reason: one population asks it, per candidate site, and
    // threading a template parameter through every filler to save an indirect
    // call would spread it over the class.
    //
    // ASKED OF THE SITE, NOT OF THE FISH. A betta may drift across the seam
    // afterwards and that is fine; a population that thinned every time one of
    // them did would not be.
    std::function<uint8_t(float, float)> wood;
    // OPEN WATER -- THE REAL-WORLD MAP'S LAKES (user 2026-10-11: "port all the fish from v1.6 into
    // the current v1.7"): the streamed map (Tahoe) has no woods, no tropics map and no sea, so every
    // band gate (woods / notIn) and the salt-water gate would keep all but the seven fresh-water fish
    // out of it. While set, every fish of v1.6 -- the fresh water's, the birch's, the swamp's, the
    // cherry's betta, the arctic's cod, the tropics' sea and reef fish -- lives in any lake deep enough
    // for it; and only the fish -- and the dragonflies (same day: "also import the dragonflies from
    // v1.6"), every slot on any lake -- and the ducks and lily pads (2026-10-12: "import the ... ducks,
    // lillpads"; a pad only where the water is a pond-lily's depth); no loons (the world is built back
    // one thing at a time). Set per frame by the app.
    bool openWater = false;
    // A STOCKED WATER (user 2026-11-22, /fishing 2: "at those coords there were no fish, maybe because it was too shallow,
    // add some fish there"): within stockR m of (stockX, stockZ) -- local metres, the app keeps it on its world point --
    // a fish needs only its own depth (fishMinDepthM, 0.45 m), not the open water's 1.2 m. stockR 0: none
    float stockX = 0.0f, stockZ = 0.0f, stockR = 0.0f;
    // THE WATER WAS PAINTED AGAIN (the WORLD box's water on, its repaint finished): the field is cut
    // fresh next tick -- it only re-measures as the player moves, and was cut dry
    // (MEASURED AGAIN OFF THE FRAME -- user 2026-11-30, "theres hitching really bad": every ground repaint threw the field
    //  away and the next frame measured it again on the frame, 200 ms a time while flying. Now it is asked for, built on
    //  the worker, and swapped in when done -- the old field serves until then; see LakeLife::update)
    void remeasure();

    // THE LOON -- see kLoonCount. `diveAt` >= 0 while the dive clip plays;
    // `under` while it is gone below.
    struct Loon {
        bool live = false;
        int cx = 0, cz = 0;
        float x = 0, y = 0, z = 0, th = 0;
        float tRe = 0.0f, age = 0.0f, dying = -1.0f;
        float nextDive = 0.0f, diveAt = -1.0f, underUntil = 0.0f;
        bool under = false;
    };

    void update(float dt, const VoxelTerrain &terrain, const Vec3 &player,
                const Vec3 &look = Vec3(0.0f, 0.0f, 0.0f));

    // -- THE LOON'S DAY: a slow low swim, a wander, and the dive ---------------
    void stepLoon(Loon *l, uint32_t i, float dt);

    // ONE LOON a wide cell, the birch's water only -- see kLoonCount.
    void fillLoons(const Vec3 &player);

    // A loon at the surface: swimming, or preening, or looking about in spells
    // as the ducks do (duckFrame) -- and while it dives, the dive once. Under
    // the water it is not drawn at all.
    void putLoon(World &world, int slot, const Loon &l) const;

    // -----------------------------------------------------------------------
    // ...AND WHERE THE THREE OF THEM ARE, AS INSTANCES.
    //
    // The slot layout is FIXED per population for the reason the flyer band
    // itself is: a lily taking a fish's slot mid-drift is a motion vector
    // between two unrelated objects, which is the one thing the band exists to
    // get right.
    // -----------------------------------------------------------------------

    // -----------------------------------------------------------------------
    // EVERY LIVE MEMBER, FOR --clip-test. See LifeAt in scene/collide.h.
    //
    // Appends rather than assigns: the check wants every population in one
    // list, and a population that clears the vector is a population that hides
    // the eight before it.
    // -----------------------------------------------------------------------
    void livePoints(std::vector<LifeAt> *out) const;

    void publish(World &world) {
        if (!ready_) return;
        const int base = kButterflySlots + kBirdSlots;
        int slot = base;
        for (const Fish &f : fish_) putFish(world, slot++, f);
        for (const Pad &p : pads_) putPad(world, slot++, p);
        for (const Dfly &d : flies_) putDfly(world, slot++, d);
        for (const Duck &d : ducks_) putDuck(world, slot++, d);
        for (const Loon &l : loons_) putLoon(world, slot++, l);
        for (int k = 0; k < kFarPadSlots; ++k)
            putFarPad(world, slot++, size_t(k) < farPads_.size() ? &farPads_[size_t(k)] : nullptr);
        world.flushFlyerInstances();
    }

    // -- HOW FAR OUT THE POPULATION REACHES, for the offline report --------
    //
    // It is here because "they spawn in clusters nearest the player" is a claim
    // about a DISTRIBUTION, and the only honest way to answer it is to print
    // one. Nearest, mean and farthest over everything alive: a band spawn shows
    // as three numbers within a few metres of each other, a spread one does not.
    void spread(const Vec3 &p, float *lo, float *mean, float *hi) const {
        *lo = 1e9f;
        *hi = 0.0f;
        *mean = 0.0f;
        int n = 0;
        auto take = [&](float x, float z) {
            const float d = sqrtf((x - p.x) * (x - p.x) + (z - p.z) * (z - p.z));
            *lo = minf(*lo, d);
            *hi = maxf(*hi, d);
            *mean += d;
            ++n;
        };
        for (const Fish &f : fish_) if (f.live) take(f.x, f.z);
        for (const Pad &q : pads_) if (q.live) take(q.x, q.z);
        for (const Dfly &d : flies_) if (d.live) take(d.hx, d.hz);
        if (n == 0) { *lo = 0.0f; return; }
        *mean /= float(n);
    }

    // -- THE SCHOOLS, AS A STRING ------------------------------------------
    //
    // "swim in schools of 3-6" is a claim about a partition, and the only way
    // to check a partition is to print it. Writes "4 + 3 + 3" and returns how
    // many schools that was; a lake where every fish is its own school prints
    // ten ones, which is the failure this is here to catch.
    // How far the followers are from where they are supposed to be, averaged.
    // A formation that holds reads well under a metre; one that has quietly
    // become "five fish near each other" reads several.
    float stationErr() const {
        float sum = 0.0f;
        int n = 0;
        for (const Fish &f : fish_)
            if (f.live && f.lead >= 0) { sum += f.schoolErr; ++n; }
        return n ? sum / float(n) : 0.0f;
    }

    int schools(char *out, size_t n, int species) const;

    // How many of each swim here -- the offline report prints it, and it is the
    // only way to tell "the bass never loaded" from "the bass are behind you".
    int ducksLiving(bool mothers) const {
        int n = 0;
        for (const Duck &d : ducks_)
            if (d.live && ((d.mom < 0) == mothers)) ++n;
        return n;
    }

    // How often a duck met a lily pad, and how often it was INSIDE one. Both
    // are body-tick counts accumulated since the lake was loaded; the second
    // must be zero. See duckOffPads.
    // NOT named *near*. windows.h still defines near and far as empty macros
    // from the segmented-memory era, so the parameter simply DISAPPEARS and the
    // line below compiles as *= padNear_ -- reported as C2059 at the assignment,
    // which names neither the macro nor the header. birds.h and app.h each
    // carry this note already; this is the fourth time in the project.
    void duckPads(long *nearN, long *clash, float *worst, float *closest) const {
        *nearN = padNear_;
        *clash = padClash_;
        *worst = padWorst_;
        // ...AND HOW CLOSE THE TWO POPULATIONS EVER ACTUALLY GET, which is the
        // question that has to be answered before the two numbers above mean
        // anything: a run where no duck was ever within twenty metres of a leaf
        // reports zero clashes whatever the code does.
        *closest = padClosest_;
    }

    // -----------------------------------------------------------------------
    // WHERE THE BANK IS, for anything that lives BESIDE the water rather than
    // in it.
    //
    // THE FROG IS THE ONLY CALLER and that is why this is here rather than in
    // render/critters.h: the water field is 420 m of sampled columns this file
    // already rebuilds and already owns, and a second population re-deriving
    // "where is the lake" off the terrain would be a SECOND DEFINITION OF WET
    // in the engine -- exactly the drift wetColumnAt exists to prevent.
    //
    // A SPOT IN THE WATER, THEN A STEP OUT OF IT. pick() lands IN the lake --
    // it is what the fish spawn through -- and the walk outward from there is
    // what makes this a bank rather than a puddle. v1 arrives at the same place
    // from the other end: its DES_WATER is a SHORE RADIUS and not a wet test,
    // "because a frog sits ON the bank, not in the lake".
    void bankSpots(uint32_t seed, int want, std::vector<Vec3> *out) const {
        out->clear();
        if (!field_.built() || !field_.any()) return;
        for (int k = 0; k < want * 8 && int(out->size()) < want; ++k) {
            float wx = 0.0f, wz = 0.0f, top = 0.0f, bed = 0.0f;
            if (!field_.pick(hashU32(seed, uint32_t(k)), &wx, &wz, &top, &bed)) return;
            const float a = hashUnit(0x5A1u, hashU32(seed, uint32_t(k) * 13u + 7u)) * 6.2831853f;
            for (int r = 1; r <= 8; ++r) {
                const float bx = wx + cosf(a) * float(r);
                const float bz = wz + sinf(a) * float(r);
                if (field_.at(bx, bz)) continue;   // still in the lake
                out->push_back(Vec3(bx, 0.0f, bz));
                break;
            }
        }
    }

    void census(int *byFish, int *pads, int *flies) const {
        for (int i = 0; i < kFishSpecies; ++i) byFish[i] = 0;
        *pads = *flies = 0;
        for (const Fish &f : fish_)
            if (f.live) ++byFish[f.species & (kFishSpecies - 1)];
        for (const Pad &p : pads_) *pads += p.live ? 1 : 0;
        for (const Dfly &d : flies_) *flies += d.live ? 1 : 0;
    }

    int living() const {
        int n = 0;
        for (const Fish &f : fish_) n += f.live;
        for (const Pad &p : pads_) n += p.live;
        for (const Dfly &d : flies_) n += d.live;
        for (const Duck &d : ducks_) n += d.live;
        return n;
    }

    // -- WHERE THE NEAREST ONE IS, per population ----------------------------
    //
    // What /locate salmon, /locate duck and the rest are taken to. Four
    // functions rather than one with a selector, because the four containers
    // hold four unrelated structs and the only thing a selector would buy is
    // one switch here instead of one switch in the caller.
    //
    // THE FISH IS THE ONLY ONE THAT ASKS WHICH. Six species share `fish_` and
    // are told apart by `species`, laid out in the fill order at the top of
    // fillAll -- 0 salmon, 1 bass, 2 koi, 3 minnow, 4 catfish, 5 blue gill.
    // Pass -1 for any of them.
    //
    // XZ ONLY, like Bunnies::nearest and Bees::nearest: a catfish on the bed
    // is not further off than a salmon at the surface above it, and the
    // arrival is a spot on the shore either way -- see standNear in app.h.
    // The nearest loon at the surface -- for /tp loon.
    bool nearestLoon(const Vec3 &p, Vec3 *at, float *dist) const {
        float best = 1e30f;
        for (const Loon &l : loons_) {
            if (!l.live || l.under) continue;
            const float d = sqrtf((l.x - p.x) * (l.x - p.x) + (l.z - p.z) * (l.z - p.z));
            if (d < best) best = d, *at = Vec3(l.x, l.y, l.z);
        }
        if (best > 1e29f) return false;
        *dist = best;
        return true;
    }
    bool nearestFish(const Vec3 &p, int species, Vec3 *at, float *dist) const {
        float best = 1e30f;
        for (const Fish &f : fish_) {
            if (!f.live || (species >= 0 && f.species != species)) continue;
            const float dx = f.x - p.x, dz = f.z - p.z;
            const float d = dx * dx + dz * dz;
            if (d >= best) continue;
            best = d;
            if (at) *at = Vec3(f.x, f.y, f.z);
        }
        if (best > 1e29f) return false;
        if (dist) *dist = sqrtf(best);
        return true;
    }

    // A MOTHER, NOT A DUCKLING. The three in the line are hers and are within
    // a couple of metres of her, so sending the player to whichever of the
    // four happens to be nearest would be the same trip with a worse aim.
    bool nearestDuck(const Vec3 &p, Vec3 *at, float *dist) const {
        float best = 1e30f;
        for (const Duck &d : ducks_) {
            if (!d.live || d.mom >= 0) continue;
            const float dx = d.x - p.x, dz = d.z - p.z;
            const float q = dx * dx + dz * dz;
            if (q >= best) continue;
            best = q;
            if (at) *at = Vec3(d.x, d.y, d.z);
        }
        if (best > 1e29f) return false;
        if (dist) *dist = sqrtf(best);
        return true;
    }

    bool nearestPad(const Vec3 &p, Vec3 *at, float *dist) const {
        float best = 1e30f;
        for (const Pad &q : pads_) {
            if (!q.live) continue;
            const float dx = q.x - p.x, dz = q.z - p.z;
            const float d = dx * dx + dz * dz;
            if (d >= best) continue;
            best = d;
            if (at) *at = Vec3(q.x, q.y, q.z);
        }
        if (best > 1e29f) return false;
        if (dist) *dist = sqrtf(best);
        return true;
    }

    bool nearestDfly(const Vec3 &p, Vec3 *at, float *dist) const {
        float best = 1e30f;
        for (const Dfly &d : flies_) {
            if (!d.live) continue;
            const float dx = d.x - p.x, dz = d.z - p.z;
            const float q = dx * dx + dz * dz;
            if (q >= best) continue;
            best = q;
            if (at) *at = Vec3(d.x, d.y, d.z);
        }
        if (best > 1e29f) return false;
        if (dist) *dist = sqrtf(best);
        return true;
    }

    // -----------------------------------------------------------------------
    // THAT ONE IS DEAD -- this population's half of a kill. See the same method
    // in render/butterflies.h for the whole of the reasoning; `i` is the index
    // within THIS population's run of the instance band and App::killLifeAt
    // does the arithmetic.
    // -----------------------------------------------------------------------
    // FOUR POPULATIONS IN ONE RUN, in publish()'s own order: fish, pads,
    // dragonflies, ducks. A PAD IS NOT ALIVE and lifeAtSlot never offers one,
    // but this refuses it anyway -- the two tables are in different files and
    // only one of them can be the authority on what a slot holds.
    // Where a tear should be born this tick, and the drain that empties it.
    // See cryTick.
    const std::vector<Vec3> &tearsThisTick() const { return tears_; }
    // WHERE A FISH BROKE THE SURFACE THIS TICK, going out or coming back in
    // (user 2026-09-30, points 4 and 5: "a fish jump startles the ducks" and
    // "ripples") -- the app throws a ring of spray there, and a duck near one
    // scatters (see kDuckStartleM).
    const std::vector<Vec3> &splashesThisTick() const { return splashes_; }
    // THE SHARK HUNTS YOU (user 2026-10-11: "have the shark attack the person. hostile on sight
    // similar to the cheetah"): the cats' rule in the water -- you in its water and inside
    // kSharkHuntM (let go past kSharkLoseM), it turns on you at kSharkChargeMps, holds your depth,
    // and at its jaws bites kSharkBite (one heart) once every kSharkBiteCool s. The damage this tick,
    // taken by the app (vitals) -- 0 most ticks.
    int biteThisTick() const { return bite_; }
    // A TEST'S SHARK (/sharkhere, 2026-10-18 -- the circling): the first live one put at (x, y, z), its hunt reset
    // where a live fish swims (the /dive test -- a sure spot under the water)
    bool fishAt(float *x, float *y, float *z) const { for (const Fish &f : fish_) if (f.live && f.species != 19) { *x = f.x, *y = f.y, *z = f.z; return true; } return false; }
    // THE FISH THAT TOUCH THE SURFACE (water.bat's ripples -- user 2026-11-28: "have the fish cause ripples in the water,
    // like the player seems to cause ripples"): every live fish (not one leaving) within r of (cx, cz), as fn(x, y, z, speed)
    template <class Fn> void forEachFishNear(float cx, float cz, float r, Fn &&fn) const {
        for (const Fish &f : fish_) {
            if (!f.live || f.dying >= 0.0f) continue;
            const float dx = f.x - cx, dz = f.z - cz;
            if (dx * dx + dz * dz < r * r) fn(f.x, f.y, f.z, f.spd);
        }
    }
    // -- THE FISHING ROD'S BOBBER (user 2026-10-24: "build catching") -------------------------------------------------
    // lureFish: the nearest live fish within r of the bobber (not the shark, the sea turtle or the dolphin) is sent for
    // it -- its fish_ index (= its slot in the lake's run of the band), or -1. setLure: where the bobber is now, and
    // whether it is on the hook (held under the bobber, thrashing) or still coming (swims there under the surface).
    // lureDist: how far the lured fish is from the bobber (-1: none, or it is gone). freeLure: let go, it swims on.
    int lureFish(const Vec3 &at, float r) {
        freeLure();
        float best = r * r;
        for (size_t i = 0; i < fish_.size(); ++i) {
            const Fish &f = fish_[i];
            if (!f.live || f.dying >= 0.0f || f.jumpOn || f.species == 19 || f.species == 20 || f.species == 21) continue;
            const float d = (f.x - at.x) * (f.x - at.x) + (f.z - at.z) * (f.z - at.z);
            if (d < best) best = d, lure_ = int(i);
        }
        lureAt_ = at, lureHooked_ = false;
        return lure_;
    }
    void setLure(const Vec3 &at, bool hooked) { lureAt_ = at, lureHooked_ = hooked; }
    float lureDist() const {
        if (lure_ < 0 || !fish_[size_t(lure_)].live) return -1.0f;
        const Fish &f = fish_[size_t(lure_)];
        return sqrtf((f.x - lureAt_.x) * (f.x - lureAt_.x) + (f.z - lureAt_.z) * (f.z - lureAt_.z));
    }
    int lureSpecies() const { return lure_ >= 0 ? fish_[size_t(lure_)].species : -1; }
    void freeLure() {
        if (lure_ >= 0 && fish_[size_t(lure_)].live) {   // (it bolts, away from the bobber)
            Fish &f = fish_[size_t(lure_)];
            f.fleeUntil = clock_ + 3.0f, f.thrX = lureAt_.x, f.thrZ = lureAt_.z;
        }
        lure_ = -1, lureHooked_ = false;
    }
    bool pullShark(float x, float y, float z) {
        for (Fish &f : fish_)
            if (f.live && f.species == 19) {
                f.x = x, f.y = y, f.z = z;
                f.hunting = false, f.circleUntil = -1.0f;
                return true;
            }
        return false;
    }
    // (user 2026-10-18: "have the shark go 2x slower when its chasing the player. its too fast. just make it go as
    // fast as the walking shark. also increase the circle swimming hunting radius of the shark by 2x"): the charge
    // is its own cruise now -- kFishCruise 2.2 x the shark's fishSpeedMul 1.2 = 2.64 m/s (was the cats' 9.8) --
    // and it notices you from twice as far (25 -> 50 m, lets go 32 -> 64)
    // ...and a quarter faster than that (user, same day: "increase the sharks attack speed by 25%"): 3.3 m/s
    static constexpr float kSharkHuntM = 50.0f, kSharkLoseM = 64.0f,
                           kSharkChargeMps = kFishCruise * 1.2f * 1.25f;   // fishSpeedMul(19) x 1.25
    static constexpr float kSharkJawsM = 1.8f, kSharkBiteCool = 1.0f;
    // IT CIRCLES BEFORE IT STRIKES (user 2026-10-18: "can you have the shark circle the player before attacking"): it
    // spirals in to a ring kSharkCircleM round you, goes round for kSharkCircleSec, then charges straight in; after a
    // bite it peels back out to the ring and goes round kSharkReCircleSec before the next pass. Only a charge bites.
    static constexpr float kSharkCircleM = 6.0f, kSharkCircleSec = 7.0f, kSharkReCircleSec = 4.0f;
    static constexpr int kSharkBite = 2;

    // -----------------------------------------------------------------------
    // ...AND WHAT THE DUCKS ARE DOING, FOR --duck-test.
    //
    // A family is the one population whose members depend on each OTHER, so
    // "the brood outlived the mother" is not a question any general life probe
    // can answer -- it needs the mother index, the brood index and the orphan
    // flag together.
    // -----------------------------------------------------------------------
    // The ducks_ index of a live mother whose whole brood is live, or -1.
    int firstFamily() const {
        for (int i = 0; i < kDuckCount; ++i) {
            if (!ducks_[size_t(i)].live || ducks_[size_t(i)].mom >= 0) continue;
            int n = 0;
            for (int b = 0; b < kBabyPerDuck; ++b)
                if (ducks_[size_t(kDuckCount) + size_t(i) * kBabyPerDuck + size_t(b)].live) ++n;
            if (n == kBabyPerDuck) return i;
        }
        return -1;
    }
    // The ducks_ index of one of a mother's ducklings.
    static int babyIndex(int mom, int sib) {
        return kDuckCount + mom * kBabyPerDuck + sib;
    }
    bool duckProbe(int i, bool *live, bool *orphan, bool *crying, Vec3 *at) const {
        if (i < 0 || size_t(i) >= ducks_.size()) return false;
        const Duck &d = ducks_[size_t(i)];
        *live = d.live;
        *orphan = d.orphan;
        *crying = d.cryTo > 0.0f;
        *at = Vec3(d.x, d.y, d.z);
        return true;
    }
    // Where a duck sits in the LAKE's own slot run -- the publish order is
    // fish, pads, dragonflies, then ducks. The caller adds the band's base.
    static int duckLocalSlot(int i) {
        return kSalmonCount + kBassCount + kKoiCount + kMinnowCount + kCatfishCount +
               kBluegillCount + kBettaCount + kCodCount + kGoldfishCount + kBwcaFishCount + kSwampFishCount + kSeaFishCount +
               kLilyCount + kDflyCount + i;
    }

    // Every one HELD WHERE IT DIED -- see KillHold in core/noise.h -- at its
    // own vector's index.
    bool killSlot(int i);

    // -- A LILY PAD BROKEN (user 2026-10-18: "let the lillypads be broken and absorbed as well") ------------------
    // padUnderRay: the nearest live pad whose leaf the ray crosses within reach (its disc at mid-leaf, its own
    // radius). breakPad: it goes, and its site stays empty this session (near and far), with what the app needs to
    // crumble it where it lay: its voxels, its model (for the colours), its middle at the water line and its spin.
    struct PadHit { int i = -1; float t = 0.0f; };
    PadHit padUnderRay(const Vec3 &eye, const Vec3 &dir, float reach) const;
    struct PadTaken { bool ok = false; const VoxModel *vox = nullptr; int model = -1; Vec3 at{0.0f, 0.0f, 0.0f}; float th = 0.0f; };
    PadTaken breakPad(int i);

  private:
    // -- one creature each ---------------------------------------------------
    struct Fish {
        bool live = false;
        // -- HOW LONG IT HAS BEEN HERE, AND HOW LONG IT HAS BEEN LEAVING ----
        //
        // The butterflies' own pair (see kFlyFadeSec). age drives the grow-in,
        // dying the shrink-out, and dying < 0 means "not leaving" rather than
        // zero, because zero is the first frame of a departure.
        float age = 0.0f, dying = -1.0f;
        float x = 0, y = 0, z = 0;
        float th = 0;        // heading
        // -- HOW FAR IT TURNED THIS FRAME -----------------------------------
        //
        // (user 2026-09-21: "apply motion vectors to the life that does use
        //  them".)
        //
        // place() differences the model's box centre, which says where the
        // fish WENT and nothing about where it FACED -- and a fish turns
        // constantly. See the same field on March and the spin channel in
        // setFlyerInstance; the perched songbirds have used it since they were
        // reported for exactly this.
        float dth = 0.0f;
        float om = 0;        // turn rate, eased
        float spd = kFishCruise;
        float pitch = 0;
        float vy = 0;
        float hold = 0;      // the depth it is holding, 0..1 of the column
        float animClk = 0;   // frames, on the SIM clock -- see stepFish
        float fleeUntil = -1.0f;
        float thrX = 0, thrZ = 0;
        float senseAt = 0, holdAt = 0, fleeAt = 0;
        bool hunting = false;    // the shark, after you -- see kSharkHuntM
        float biteAt = 0.0f;     // ...and when it may bite again
        float boxedSec = 0.0f;   // ...how long every heading has been refused it (stepFish: past kFishBoxedSec it is let go)
        float circleUntil = -1.0f;   // ...circling you until then, then the charge (-1: not on its ring yet) -- kSharkCircleM
        float circleDir = 1.0f;      // ...which way round
        float smTh = 0.0f;        // the heading the SCHOOL sees -- see stepFish
        float schoolErr = 0.0f;   // metres off station -- see kSchoolCloseRate
        float schoolSpd = kFishCruise;   // ...and what the station controller asked for
        float navTh = 0;     // long-range intent, bent by the whiskers
        // -- THE LEAP. jumpV is only meaningful while airborne; jumpOn says so
        //    rather than a sentinel value, because 0 is a real vertical speed
        //    at the top of the arc.
        bool jumpOn = false;
        bool broke = false;    // this leap has broken the surface -- its splash is out
        float jumpV = 0.0f;
        float jumpTop = 0.0f;  // the launch speed being eased onto -- see kJumpRiseRate
        float jumpAt = 0.0f;   // when the next attempt is allowed
        int pose = 0, poseWas = 0;
        // -- THE SCHOOL. lead is the INDEX of the fish this one follows, or -1
        //    for a leader. want is how many the school is trying to be and is
        //    only meaningful on a leader; slotR/slotF are this fish's station in
        //    the leader's own frame.
        int lead = -1;
        int want = 0;
        int species = 0;          // 0 salmon, 1 bass -- see kBassCount
        int cx = 0, cz = 0;       // the lattice cell it was born in, if it owns one
        bool owns = false;
        // The BASE offset in the leader's frame -- see kSchoolSpreadM. wan* are
        // this fish's own drift about it, and shuffleAt is when the base is
        // re-rolled so it changes places with the rest of the shoal.
        float slotR = 0.0f, slotF = 0.0f;
        float wanRA = 0.0f, wanRB = 0.0f, wanPA = 0.0f, wanPB = 0.0f;
        float shuffleAt = 0.0f;
        float holdOff = 0.0f;   // its own depth inside the shoal
    };
    struct Pad {
        bool live = false;
        int cx = 0, cz = 0;        // the site it belongs to -- see siteOf
        float sx = 0.0f, sz = 0.0f;
        // -- HOW LONG IT HAS BEEN HERE, AND HOW LONG IT HAS BEEN LEAVING ----
        //
        // The butterflies' own pair (see kFlyFadeSec). age drives the grow-in,
        // dying the shrink-out, and dying < 0 means "not leaving" rather than
        // zero, because zero is the first frame of a departure.
        float age = 0.0f, dying = -1.0f;
        // GIVING UP A SLOT ON PURPOSE, which is not the same as being out of
        // range -- see yieldSite. It has to be a field of its own because
        // recycle() CANCELS a fade whenever the creature is back inside the
        // drop radius, and a retiring pad never left it.
        bool retire = false;
        float stuck = 0.0f;  // seconds aground with nowhere to go -- kLilyStuckSec
        float x = 0, y = 0, z = 0;
        float th = 0;        // the MODEL's spin -- independent of where it drifts
        float spin = 0;
        float mth = 0;       // the drift heading
        float turnAt = 0;
        int model = 0;
    };
    struct Duck {
        bool live = false;
        int cx = 0, cz = 0;        // the family's lattice cell -- mothers only
        int mom = -1;              // -1 for a mother; otherwise her index in ducks_
        int sib = 0;               // 0, 1 or 2 -- its place in the line
        float x = 0, y = 0, z = 0;
        float th = 0, om = 0, omT = 0;
        float v = 0.0f;            // the speed it is actually swimming at, eased -- see stepDuckBody
        float turnAcc = 0.0f;      // signed wind-up -- see kDuckWindUp
        float tRe = 0.0f;          // when the wander may pick a new heading
        float age = 0.0f, dying = -1.0f;
        // -- ORPHANED (user 2026-09-15: "the babies should not dissapeare when
        //    the mother dies, but stay on the field, and wander in random
        //    directions without their mother") ---------------------------
        //
        // v1 calls this `mom5.slain` and asks it in four places; it is kept on
        // the DUCKLING here rather than on the mother for one reason, and it is
        // the reason v1's version is fragile: a mother slot is REFILLED. Ask
        // "is my mother dead" of a slot and the answer flips back to no the
        // moment a stranger is placed in it, and a brood that had been paddling
        // the lake alone for a minute falls in behind her.
        //
        // Once true this is never read back off `mom` again -- see every
        // `orphan ||` below, which is the same list of four.
        bool orphan = false;
        // ...and the weeping. cryTo is the moment it stops, cryNext the moment
        // the next tear is due, cryEye a free-running counter that alternates
        // cheeks. v1's CRY_WAIT/CRY_MS/CRY_GAP, and its note on why cryEye is
        // NOT wrapped to the eye list: baby.vox has ONE black head voxel, so
        // `% length` pinned the alternation to a single cheek for ever.
        float cryFrom = -1.0f, cryTo = -1.0f, cryNext = -1.0f;
        int cryEye = 0;
        float scareUntil = -1.0f, scareTh = 0.0f;   // a leap beside her -- see kDuckStartleM
    };

    struct Dfly {
        bool live = false;
        int cx = 0, cz = 0;        // the site it belongs to -- see siteOf
        float age = 0.0f, dying = -1.0f;   // see the note on Fish
        bool retire = false;               // ...and see Pad::retire
        float x = 0, y = 0, z = 0;
        float hx = 0, hz = 0;   // its home stretch of water
        float th = 0, wantTh = 0;
        float turnAt = 0;
        float phase = 0;
        float fleeUntil = -1.0f;   // see kDflyFleeHold
        float stuck = 0.0f;        // seconds of getting nowhere -- see kDflyStuckSec
        // -- THE LANDING. ph is 0 flying / 1 descending / 2 sitting / 3 climbing
        //    out; pad is the leaf it has claimed, or -1. pox/poz and pth are its
        //    place and heading IN THE PAD'S OWN FRAME, which is what it rides.
        int ph = 0;
        int pad = -1;
        float pox = 0.0f, poz = 0.0f, pth = 0.0f;
        float phAt = 0.0f, dropAt = 0.0f;
        int pose = 0, poseWas = 0; // for the wing motion vector
        float v = 0.0f;            // its speed now, eased -- see stepDfly
    };

    // =======================================================================
    // THE FISH.
    // =======================================================================
    // -----------------------------------------------------------------------
    // NO TWO FISH OCCUPY THE SAME WATER.
    //
    // A POSITIONAL PASS, AFTER EVERYTHING HAS MOVED, and that is the point of
    // it: steering is an intention and this is a fact. A fish mid-leap is not
    // steering, a fleeing fish is steering somewhere else, and a fish already
    // inside another one has nowhere useful to point -- none of those cases can
    // be fixed by a term in a desired velocity, and all of them are fixed by
    // moving the two apart.
    //
    // HALF THE OVERLAP EACH, which is what makes it symmetric: push one fish
    // the whole way and the pair drifts, because whichever was second in the
    // loop wins. Ten fish, so the n^2 is sixty compares.
    //
    // ...AND IT WILL NOT PUSH ANYTHING ONTO A BANK. The horizontal half is only
    // taken if the destination is water a fish fits in; the vertical half is
    // always safe, because the depth servo clamps it on the next step.
    // -----------------------------------------------------------------------
    void separateFish();

    // -----------------------------------------------------------------------
    // A FISH THAT IS NOT OVER WATER SWIMS TO SOME.
    //
    // It keeps its height and glides -- it does NOT fall, because there is no
    // terrain height in the field for a dry cell and dropping it blind would
    // put it inside a hill. The moment it is over water again the ordinary step
    // takes it, and the depth servo brings it down at its own rate, which reads
    // as a dive rather than as a teleport.
    //
    // AND IF THERE IS NO WATER WITHIN REACH IT IS RECYCLED. Thirty-two metres
    // of searching is well past anywhere a leap could have thrown it; beyond
    // that the fish is somewhere it has no business being and the honest thing
    // is to give the slot back rather than to fly it across the wood.
    // -----------------------------------------------------------------------
    void recoverFish(Fish *f, float dt) {
        f->jumpOn = false;
        float wx = 0.0f, wz = 0.0f;
        if (!field_.nearestWet(f->x, f->z, 16, &wx, &wz)) {
            f->live = false;
            return;
        }
        const float ex = wx - f->x, ez = wz - f->z;
        const float e = sqrtf(ex * ex + ez * ez);
        if (e > 1e-4f) f->th = atan2f(ex, ez);
        const float sp = clampf(e * 2.0f, kFishCruise, 6.0f);
        f->x += sinf(f->th) * sp * dt;
        f->z += cosf(f->th) * sp * dt;
        f->pitch += (0.0f - f->pitch) * (1.0f - expf(-4.0f * dt));
        f->animClk += dt * kFishAnimFps;
        f->vy = 0.0f;
    }

    // -----------------------------------------------------------------------
    // A PLACE IN THE SHOAL, AND HOW THIS FISH DRIFTS ABOUT IT.
    //
    // The disc is FLATTENED ALONG THE SWIM and pushed back, which is the shape
    // a travelling shoal actually has -- wider than it is deep would be a wall
    // of fish, and centred on the leader would put half of them in front of it.
    // sqrt on the radius is what makes the draw uniform over the AREA; without
    // it everything bunches at the middle, which is the clumping this whole
    // exercise is about.
    // -----------------------------------------------------------------------
    void rollSlot(Fish *f, uint32_t h) {
        const float a = hashUnit(0x5C1u, h) * 6.2831853f;
        const float r = sqrtf(hashUnit(0x5C2u, h));
        f->slotR = cosf(a) * r * kSchoolSpreadM;
        f->slotF = sinf(a) * r * kSchoolDeepM - kSchoolBackM;
        f->wanRA = kSchoolWanLo + hashUnit(0x5C3u, h) * (kSchoolWanHi - kSchoolWanLo);
        f->wanRB = kSchoolWanLo + hashUnit(0x5C4u, h) * (kSchoolWanHi - kSchoolWanLo);
        f->wanPA = hashUnit(0x5C5u, h) * 6.2831853f;
        f->wanPB = hashUnit(0x5C6u, h) * 6.2831853f;
        f->holdOff = (hashUnit(0x5C7u, h) - 0.5f) * 0.34f;
        f->shuffleAt = clock_ + kSchoolShuffleMin +
                       hashUnit(0x5C8u, h) * (kSchoolShuffleMax - kSchoolShuffleMin);
    }

    void stepFish(Fish *f, const Fish *lead, float dt, const Vec3 &player);

    // =======================================================================
    // THE DUCKS.
    // =======================================================================
    //
    // v1's mother: eight rays of edge avoidance, a gentle wander when nothing is
    // in range, and a wind-up guard so a duck in an inlet does not circle. See
    // the note over kDuckCount for the argument behind each.
    // How wide a body is, for the one thing it can bump into. See kDuckPadPushM.
    float duckRadius(const Duck &d) const { return d.mom < 0 ? duckR_ : babyR_; }

    // A duckling's eye voxels in MODEL space, metres from its centre, and the
    // tear positions queued this tick. See scanBabyEyes and cryTick.
    std::vector<Vec3> babyEyes_;
    std::vector<Vec3> tears_;
    std::vector<Vec3> splashes_;   // see splashesThisTick
    int bite_ = 0;                 // see biteThisTick
    int lure_ = -1;                // the fish the rod's bobber has, coming or hooked -- see lureFish
    Vec3 lureAt_{0.0f, 0.0f, 0.0f};
    bool lureHooked_ = false;
    void stepLured(float dt);

    // IS A LILY PAD IN THIS CIRCLE? Asked of every live leaf, which is
    // twenty-four distance tests -- the pads are a flat array and there is
    // nothing here worth a grid for.
    bool padAt(float x, float z, float r) const {
        for (const Pad &q : pads_) {
            if (!q.live) continue;
            const float dx = x - q.x, dz = z - q.z;
            const float rr = r + padRadius(q.model);
            if (dx * dx + dz * dz < rr * rr) return true;
        }
        return false;
    }

    // ...AND THE SAME QUESTION THE OTHER WAY ROUND, for the spawn. Neither of
    // these two may be PUT DOWN on the other -- the push would sort it out over
    // half a second, but half a second of a duck sitting in a leaf is exactly
    // the picture this is here to prevent, and a site nobody is standing on is
    // one cell away.
    bool duckAt(float x, float z, float r) const {
        for (const Duck &e : ducks_) {
            if (!e.live) continue;
            const float dx = x - e.x, dz = z - e.z;
            const float rr = r + duckRadius(e);
            if (dx * dx + dz * dz < rr * rr) return true;
        }
        return false;
    }

    void stepDuck(Duck *d, uint32_t i, float dt, const Vec3 &player);

    // -----------------------------------------------------------------------
    // THE WEEPING -- v1's cry block, one tear at a time, alternating cheeks.
    //
    // (user 2026-09-15: "the babies should cry".)
    //
    // IT ONLY QUEUES POINTS. Particles belongs to the app and a lake has no
    // business reaching into it; this is the same shape as
    // Arrows::landedThisTick, and it also puts the spawn outside the tick --
    // which matters, because a tear is a band slot and the band is published
    // once a frame.
    //
    // THE COUNTER IS FREE-RUNNING, NOT WRAPPED TO THE EYE LIST, and that is the
    // whole of v1's own bug report on this line: baby.vox is one voxel wide at
    // the head, so it has exactly ONE black voxel, and `% length` pinned the
    // alternation to a single cheek for ever. The cheek comes from the parity
    // of the counter; the eye comes from the counter modulo however many eyes
    // the art actually has.
    void cryTick();

    // A duckling holds a spot behind its LEADER: the mother for the first, the
    // sibling ahead for the rest. One rule, and it is what makes a LINE rather
    // than three ducklings converging on the same point.
    //
    // -- ...AND THE LINE CLOSES UP WHEN A LINK DIES --------------------------
    //
    // (user 2026-09-20: "if you shoot one of the baby ducks behind the mother
    //  duck, the rest of the baby ducks lose there tracking. make sure that
    //  even if one of the babies dies, they still follow the mother.")
    //
    // THIS USED TO BE ONE INDEX AND A `return`. A duckling heeled behind the
    // sibling immediately ahead, and if that sibling was shot the lookup found
    // a dead slot and the function gave up -- so the survivors were not merely
    // following the wrong body, they were not STEERED AT ALL: no heading, no
    // speed, no step. Shooting the first of three stranded the other two.
    //
    // So the leader is SEARCHED FOR rather than computed: back up the line to
    // the nearest sibling still alive, and the mother if none of them is. v1
    // says the same thing twice -- its duckling takes `mom5` the moment
    // `wbf[wk - 1]` is not init, and its ant lines (the same chain, reused)
    // describe the rule as "falling back up the chain when a link dies".
    //
    // A DEAD MOTHER IS NOT THIS CASE and never reaches here: her ducklings are
    // marked orphan and go down the adult's path, which is the branch above.
    void stepDuckling(Duck *d, uint32_t i, float dt);

    // What both of them do once a heading and a speed are chosen.
    void stepDuckBody(Duck *d, float dt, float spdWant);

    // -----------------------------------------------------------------------
    // ...AND AFTER EVERYTHING HAS MOVED, NOTHING IS INSIDE A LEAF.
    //
    // SEPARATION HAS TO BE POSITIONAL, NOT STEERED. The salmon taught this file
    // that once already -- a steering term is what makes a body LEAN away and is
    // most of what reads as life, but it cannot promise anything, because a duck
    // turns at a finite rate and a pad drifts along underneath it at its own
    // pace with no idea anyone is there.
    //
    // THE DUCK MOVES AND THE PAD DOES NOT, deliberately. Shoving the leaf would
    // look better for exactly one frame and would then have to answer for where
    // it put it: the whole of scene/shore.h exists to guarantee a pad is never
    // over sand, and a duck herding leaves onto a bank would be arguing with it.
    //
    // RATE-LIMITED, because resolving a big overlap in one frame is a teleport.
    // In the steady state the fan and the step test keep the overlap to about a
    // centimetre a frame and the cap never binds.
    // -----------------------------------------------------------------------
    void duckOffPads(float dt);

    // =======================================================================
    // THE LILY PADS.
    // =======================================================================

    float padRadius(int model) const {
        const size_t mi = size_t(model);
        return mi < lilyR_.size() ? lilyR_[mi] : 0.3f;
    }

    void stepPad(Pad *p, float dt, const VoxelTerrain &terrain);

    // =======================================================================
    // THE DRAGONFLY -- the butterfly's wander with a water home.
    // =======================================================================
    // -- WHERE A DRAGONFLY MAY FLY, AND OVER WHAT ---------------------------
    //
    // Water, anywhere: the field's answer, and the floor is its top. ...AND IN
    // THE SWAMP, ANYWHERE AT ALL (user 2026-09-30: "the dragon flies in the
    // swamp dont have to be confined to water, they can fly everywhere"): over
    // swamp ground the floor is the ground, and the same height band rides
    // over it. Outside the swamp they keep to the water as they always have.
    static constexpr float kDflySwampLeashM = 30.0f;   // a swamp one strays this far from home
    bool dflyAir(float x, float z, float *floorM) const {
        if (field_.at(x, z, floorM)) return true;
        if (!terrain_ || !wood || !(wood(x, z) & kWoodSwamp)) return false;
        *floorM = float(terrain_->heightVox(int(floorf(x / VOXEL_M)), int(floorf(z / VOXEL_M))) + 1) * VOXEL_M;
        return true;
    }
    bool dflyRoams(const Dfly &d) const { return wood && (wood(d.hx, d.hz) & kWoodSwamp); }
    void stepDfly(Dfly *d, float dt, const Vec3 &player);

    // -----------------------------------------------------------------------
    // IS THERE A LEAF WORTH SETTLING ON?
    //
    // ONE DRAGONFLY TO A PAD. Two of them on the same leaf would occupy the
    // same few centimetres of it -- there is no room on a lily pad for a
    // spacing rule, so the rule is simply that the leaf is taken.
    //
    // IT COMMITS ONLY FROM NEARLY OVERHEAD. v1 proves its column clear before
    // committing and then comes straight down it; the analogue here is that the
    // pad has to be within reach ALREADY, so the descent is a drop rather than
    // an approach. A dragonfly that had to fly to its pad while descending is
    // the same bug v1 measured as "arrived high".
    // -----------------------------------------------------------------------
    void tryLand(Dfly *d);

    // -----------------------------------------------------------------------
    // DESCENDING, SITTING, OR CLIMBING BACK OUT.
    //
    // THE LEAF IS THE FRAME OF REFERENCE for all three, which is the whole of
    // "glide with the lillypad": the offset pinned at commit is rotated by the
    // pad's CURRENT heading every frame, so the dragonfly is carried by the
    // pad's drift and turned by its spin without either being simulated here.
    // -----------------------------------------------------------------------
    void stepPerch(Dfly *d, float dt, bool fleeing);

    // =======================================================================
    // RECYCLING, AND IT FOLLOWS THE BIRDS' HARD-WON RULE.
    //
    // A slot is given up only when it is well outside where it can be made out,
    // and it is NEVER given up before its replacement exists -- see
    // v2-birds-popped-and-flickered, which is the same mistake made once
    // already in this engine. fill() below only ever writes a slot it has a
    // real spot for.
    // =======================================================================
    // Uniform, so the 3x3 stays a rotation times a number -- the tracer
    // normalises it back for the normal. Exactly the butterflies' form.
    // -- IT SHRINKS OUT AND IT DOES NOT GROW IN -----------------------------
    //
    // "The lillypads are still just appearing in. They're doing this effect
    // where they start off small and grow in size until full sized has been
    // reached. Fix." (user 2026-09-14.)
    //
    // The grow-in was the butterflies' own treatment, copied here when the
    // complaint was about things VANISHING, and the two halves are not
    // symmetrical. A departure happens at a hundred and eighty metres, where
    // the whole animal is a pixel and the fade is genuinely invisible. An
    // arrival happens wherever the nearest free site is -- and eight tenths of a
    // second of something swelling from 8% of its size is MOTION, which is the
    // one thing the eye is built to catch. It made every birth more visible
    // than the pop it was hiding.
    //
    // So a creature arrives at its full size and leaves by shrinking, and what
    // stops the arrival being seen is the spawn rule instead: outside thirty
    // metres and outside the view cone, which is where the guarantee belongs.
    // See kBirthConeCos.
    static float fadeOf(float age, float dying) {
        (void)age;
        const float out = dying >= 0.0f ? saturate(1.0f - dying / kLakeFadeSec) : 1.0f;
        return kLakeFadeMin + (1.0f - kLakeFadeMin) * out;
    }

    // -- ...AND IT LEAVES OVER MOST OF A SECOND, NOT BETWEEN TWO FRAMES -----
    //
    // "give them the same treatment as the butterflies." A slot that is simply
    // switched off is a thing that VANISHES, however far away it is, and the
    // eye is very good at a discontinuity it did not cause. Shrinking it out
    // turns the same event into something that reads as distance.
    //
    // COMING BACK INSIDE CANCELS IT, for the reason the butterflies' does: at
    // the boundary a creature crosses the line repeatedly, and a departure that
    // could not be called off would make it flicker instead of vanish -- which
    // is worse.
    void recycle(const Vec3 &player, float dt);

    // -----------------------------------------------------------------------
    // A SCHOOL WHOSE LEADER HAS GONE PICKS ANOTHER ONE.
    //
    // Without this the followers keep pointing at a dead slot, fall back to
    // their whiskers, and the school quietly dissolves into five fish that
    // happen to be near each other -- which is what it was there not to be.
    // Worse, fill() would then refill that slot as a BRAND NEW leader and the
    // old school would be orphaned for good.
    //
    // The lowest-numbered follower takes the lead and keeps the school's target
    // size; the rest re-rank behind it, so the V closes up rather than leaving
    // a hole where the front fish was.
    // -----------------------------------------------------------------------
    void promoteSchools();

    // -----------------------------------------------------------------------
    // EVERY CANDIDATE SITE OF ONE POPULATION THAT IS IN RANGE AND OVER WATER.
    //
    // Gathered ONCE per fill pass and popped from as slots are taken, which is
    // the butterflies' own arrangement and for their reason: two slots can then
    // never claim the same site, and the scan is paid once rather than per slot.
    // It is only gathered at all when something is actually waiting.
    //
    // NEAREST FIRST. Not because near sites are better -- they are all equally
    // real -- but because a fixed population should fill the water you are
    // looking at before the water behind the hill, and because a slot freed at
    // the far edge should come back at the far edge rather than jump to your
    // feet.
    // -----------------------------------------------------------------------
    struct Site {
        float x, z, top, bed, d2;
        int cx, cz;
    };

    // `birthMinM` is this population's own birth floor -- see BirthGate::mayAt.
    // Defaulted, so every caller that has not thought about it keeps the
    // engine-wide thirty metres.
    // `placeM` is how far out sites are looked for. Defaulted to kLakePlaceM,
    // which is what every population had when there was one number -- the LILY
    // PADS take the chunk ring instead, see padReachM.
    // THE ONE GATE ON A COLUMN, for every population that draws a home from
    // gatherSites -- and for the far lily pads, which must be refused exactly
    // where the live ones are (see farPadTick). `woods` names the bands this
    // population belongs to anyway (the betta's cherry, the swamp's pads).
    // THE SEA (2026-10-02): the tropics' water at the Pacific's level -- a stream
    // or a pond up the valley stands higher, and none of the sea's nine goes there
    bool seaColumn(float top) const {
        return terrain_ && terrain_->hasTropicsMap() && std::fabs(top - terrain_->tropicsSeaM()) < 0.6f;
    }
    bool seaOnly_ = false;   // gatherSites asked for the sea's own (see fillFish)
    bool stockNow_ = false;  // ...and for fish, so the stocked water's own depth applies (see stockR)
    bool columnOpen(float x, float z, uint8_t woods) const;

    void gatherSites(const Vec3 &player, float cellM, uint32_t salt, float minDepthM,
                     float birthMinM = kBirthMinM, float birthFarM = kBirthFarM,
                     float placeM = kLakePlaceM, uint8_t woods = 0);

    // Is this cell already somebody's? Checked against the population that owns
    // the lattice, so a pad and a dragonfly may share a cell index without ever
    // colliding -- they are different grids with different salts.
    template <typename V, typename F>
    static bool claimed(const V &v, int cx, int cz, F owns) {
        for (const auto &e : v)
            if (e.live && owns(e) && e.cx == cx && e.cz == cz) return true;
        return false;
    }

    // How many fish are in the school led by `li`, counting the leader.
    int schoolSize(int li) const {
        int n = fish_[size_t(li)].live ? 1 : 0;
        for (const Fish &f : fish_)
            if (f.live && f.lead == li) ++n;
        return n;
    }

    // A live leader whose school is under strength, or -1. The FIRST one found,
    // so schools fill in order and a new one is only founded when every
    // existing school is complete.
    //
    // ...AND THEN A SECOND PASS UP TO kSchoolMax, WHICH IS THE REMAINDER RULE.
    //
    // Ten fish do not divide into schools of three to six without a remainder,
    // and an early build printed "6 + 3 + 1": the last fish founded a school of
    // its own and there was nothing left to fill it with. A school of one is not
    // a school. So a fish that cannot found a VIABLE school -- one with at least
    // kSchoolMin slots free to grow into -- joins the smallest school still
    // under kSchoolMax instead, and "6 + 3 + 1" becomes "6 + 4".
    //
    // `want > 0` IS WHAT MAKES A BASS A BASS. It is the only test in this file
    // that separates the two species, and it appears twice below because both
    // passes could otherwise hand a lone fish a school to lead.
    // PER SPECIES, AND THAT IS NOT A DETAIL. Two of the four fish school, and
    // a minnow that joined a salmon's school would be holding a station sized
    // for a fish three times its length -- and swimming at the salmon's cruise
    // to keep it. `lo`/`hi` bound the run of slots this species owns, so the
    // free-slot count below is its own and not the whole lake's.
    int shortSchool(int species, size_t lo, size_t hi) const;

    // The spacing test for a SCHOOLMATE. Inside a school, five metres apart is
    // not a school -- see kSchoolApartM.
    bool crowdedFish(float x, float z, float r) const {
        for (const Fish &f : fish_) {
            if (!f.live) continue;
            const float dx = x - f.x, dz = z - f.z;
            if (dx * dx + dz * dz < r * r) return true;
        }
        return false;
    }

    // -----------------------------------------------------------------------
    // ONE SPECIES' WORTH OF SLOTS.
    //
    // `schools` is the whole difference between a salmon and a bass. When it is
    // true a new fish JOINS BEFORE IT FOUNDS -- which is what makes three to six
    // actually happen, since found-first would give ten schools of one and then
    // never fill any of them, because a slot only ever comes free one at a time.
    // Only the FOUNDER takes a lattice site; the rest of a school is placed
    // relative to its leader, because a school is one thing.
    // -----------------------------------------------------------------------
    // `woods` is a kWood* mask, or 0 for "any water" -- which is what every
    // fish but the betta is. See LakeLife::wood.
    // `notIn`: woods whose water this fish is NOT born in (the birch's, for
    // the five that are not Boundary Waters fish -- 2026-09-30).
    void fillFish(const Vec3 &player, size_t lo, size_t hi, int species,
                  const std::vector<FishFrame> &strip, float cellM, uint32_t salt, bool schools,
                  uint8_t woods = 0, uint8_t notIn = 0);

    void fill(const VoxelTerrain &terrain, const Vec3 &player);

    // -----------------------------------------------------------------------
    // ...AND ONE SLOT MAY MOVE TO BETTER WATER. See kYieldMarginM.
    //
    // The floor alone is only half the fix. A population is a fixed number of
    // slots over an unbounded lattice: walk from one pond to another and the
    // first pond's pads hold every slot until they pass the drop radius, so the
    // pond you are standing in is EMPTY -- and then, the moment those pads
    // finally die, the freed slots take the nearest free sites, which are the
    // ones at your feet. That is the whole mechanism behind "I saw lillypads
    // just appear in front of me", and the floor would merely have moved the
    // arrival from twelve metres to thirty.
    //
    // So a holder that is much further away than an unclaimed site gives up:
    // it starts the ordinary fade, at a distance where that fade is what it was
    // measured for, and its slot comes back for the near site a second later.
    //
    // ONE PER PASS, on a timer rather than per frame. A lake that is suddenly
    // better than the one behind you should refill over a few seconds, the way
    // it would have if you had walked to it -- not swap its whole population
    // between two frames.
    //
    // MEASURED FROM THE SITE for a pad and a dragonfly, which is the same point
    // recycle() judges them at, or the two rules would disagree about which one
    // is furthest.
    // -----------------------------------------------------------------------
    template <typename V, typename OwnsF>
    void yieldSite(V &v, const Vec3 &player, float cellM, uint32_t salt, OwnsF owns,
                   float birthMinM = kBirthMinM, float birthFarM = kBirthFarM,
                   const KillHold *kills = nullptr) {
        for (int n = 0; n < kYieldPerPass; ++n)
            if (!yieldOne(v, player, cellM, salt, owns, birthMinM, birthFarM, kills)) return;
    }

    // One retirement, or false when there is nothing worth retiring for. The
    // caller runs it a few times a pass -- see kYieldPerPass.
    template <typename V, typename OwnsF>
    bool yieldOne(V &v, const Vec3 &player, float cellM, uint32_t salt, OwnsF owns,
                  float birthMinM = kBirthMinM, float birthFarM = kBirthFarM,
                  const KillHold *kills = nullptr) {
        // THE SAME FLOOR THE FILL USES, or this rule hunts for sites the fill
        // is not allowed to take and retires a pad for nothing.
        // THE SAME REACH THE FILL USED, or a pad yields a site it can never be
        // re-placed on -- see padReachM. The pads are the only caller with a
        // reach of their own, so the test is on the salt.
        gatherSites(player, cellM, salt, 0.15f, birthMinM, birthFarM,
                    salt == kPadSalt ? padReachM : kLakePlaceM,
                    (salt == kPadSalt || salt == kDflySalt) ? uint8_t(kWoodSwamp) : uint8_t(0));
        const Site *want = nullptr;
        for (const Site &st : sites_) {
            if (claimed(v, st.cx, st.cz, owns)) continue;   // sorted, nearest first
            // WATER YOU EMPTIED IS NOT "WATER WITH NOTHING IN IT". Without this
            // the rule below read a pond you had just shot clear as exactly the
            // lonely water it exists to fill, and sent it a replacement from
            // the far edge. See KillHold.
            if (kills && kills->within(st.x, st.z, kKillQuietM)) continue;
            // -- AND IT HAS TO BE WATER WITH NOTHING IN IT ------------------
            //
            // WITHOUT THIS THE RULE NEVER STOPS FIRING. The lattice is nine
            // metres, so on any lake there is ALWAYS an unclaimed site a few
            // metres from a claimed one -- and every one of them is nearer than
            // the far half of the population, so a slot was being retired and
            // re-placed every two seconds for ever. That is a pad quietly
            // appearing somewhere twice a minute with nothing wrong, which is
            // the other half of what "the lillypads are still just appearing
            // in" was.
            //
            // What the rule is FOR is water that has nothing in it at all --
            // the pond you walked to while the pond behind you held every slot.
            // So the site has to be LONELY before it is worth a slot, and a
            // lake that already has pads near that spot is left alone.
            bool lonely = true;
            for (const auto &e : v) {
                if (!e.live) continue;
                const float dx = siteXOf(e) - st.x, dz = siteZOf(e) - st.z;
                if (dx * dx + dz * dz < kYieldLonelyM * kYieldLonelyM) { lonely = false; break; }
            }
            if (!lonely) continue;
            want = &st;
            break;
        }
        if (!want) return false;
        const float ds = sqrtf(want->d2);

        int worst = -1;
        float worstD = 0.0f;
        for (size_t i = 0; i < v.size(); ++i) {
            if (!v[i].live || v[i].retire) continue;
            const float dx = siteXOf(v[i]) - player.x, dz = siteZOf(v[i]) - player.z;
            const float d = sqrtf(dx * dx + dz * dz);
            if (d > worstD) { worstD = d; worst = int(i); }
        }
        if (worst < 0 || worstD < ds + kYieldMarginM) return false;
        v[size_t(worst)].retire = true;
        return true;
    }

    // Where a pad and a dragonfly are JUDGED from -- their site, not where they
    // have drifted or flown to. One overload each so yieldSite stays one
    // function; recycle() makes the same distinction by hand.
    static float siteXOf(const Pad &e) { return e.sx; }
    static float siteZOf(const Pad &e) { return e.sz; }
    static float siteXOf(const Dfly &e) { return e.hx; }
    static float siteZOf(const Dfly &e) { return e.hz; }

    // The nearest site nobody has taken, or null. POPPED: taking one removes it
    // from the list, so the next slot in the same pass cannot pick it again
    // before the claim it made is visible.
    template <typename TakenF>
    // `woods` is a kWood* mask, or 0 for anywhere -- see LakeLife::wood. The
    // test is on the SITE, which is the same rule every banded population in
    // this engine uses.
    // `kills` and [lo, hi) are the population's KillHold and the slots of the
    // species being placed -- see KillHold in core/noise.h. Null for the pads,
    // which nothing kills.
    const Site *freeSite(TakenF taken, uint8_t woods = 0, const KillHold *kills = nullptr,
                         int lo = 0, int hi = INT_MAX, uint8_t notIn = 0) {
        while (!sites_.empty()) {
            const Site &st = sites_.front();
            if (taken(st.cx, st.cz) || (woods && wood && !(wood(st.x, st.z) & woods)) ||
                (notIn && wood && (wood(st.x, st.z) & notIn)) ||
                (kills && kills->within(st.x, st.z, kKillQuietM, lo, hi))) {
                sites_.erase(sites_.begin());
                continue;
            }
            held_ = st;
            sites_.erase(sites_.begin());
            return &held_;
        }
        return nullptr;
    }

    // Everything a new fish has in common whether it is a salmon or a bass.
    void bornFish(Fish *f, const Site &st, int species, uint32_t h);

    // =======================================================================
    // THE INSTANCES.
    //
    // Every one of these is a turn about Y and a translation, which is the form
    // World::place is written against -- see the note there about why a
    // quarter-turn-only scene needs no adjugate. The fish is the one exception
    // and it earns it: a salmon climbing needs a nose, so it carries a PITCH as
    // well, and the product of two rotations is still orthonormal.
    // =======================================================================
    // -----------------------------------------------------------------------
    // WHICH WAY IS FORWARD, AND THE ANSWER IS -Z.
    //
    // `m` is read by rows (see World::place), so its COLUMNS are the images of
    // the model's own axes -- column 2 is where the model's local +z goes.
    // This maps local +z to the heading, which is right only if the model's
    // NOSE is at +z.
    //
    // IT IS NOT, AND BOTH STRIPS SWAM BACKWARDS BECAUSE OF IT. vox.h::toWorld
    // is explicit -- "the model's z becomes the world's y, and its y becomes
    // the world's z" -- and the JS engine says where the head is in the frame
    // BEFORE that swap: the fish's "long axis = model y, head at -y", and its
    // flyers' "the beak (model -depth) points along it". Model -y is world -z.
    //
    // So the nose is at local -z and the heading has to land there. Adding pi
    // to the angle is the whole fix and it keeps the matrix a proper rotation;
    // negating the column instead would flip the determinant and MIRROR the
    // model, which on a fish is a different bug wearing the same symptom.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // WHERE A DUCKLING'S EYES ARE -- v1's DUCKB_EYES scan.
    //
    // (user 2026-09-15: "the babies should cry".)
    //
    // THE TEARS HAVE TO COME FROM SOMEWHERE ON THE HEAD and a model knows where
    // that is: the eye is the BLACK voxel. Found once, at load, in the model's
    // own cells, so nothing downstream has to carry a hand-measured offset that
    // a re-authored baby.vox would silently invalidate.
    //
    // ONLY THE UPPER HALF IS SEARCHED, which is v1's rule and v1's reason: "a
    // duckling's feet are black too, and tears from the feet would be a
    // different effect entirely".
    //
    // THE HALF-EXTENT IS SUBTRACTED HERE, which is the one thing v1 got wrong
    // the first time and wrote a paragraph about: the offset wanted is from the
    // model's CENTRE, and using the raw cell index put every tear "a half-model
    // up-and-across from the duckling instead of at its eye -- bigger than the
    // duckling". +0.5 puts it at the middle of the cell rather than its corner.
    //
    // The .vox layout is x,y,z with Z up -- see VoxModel::at and the flip in
    // addFlyerModel -- so the model-space vector handed back is built in the
    // world convention the publish uses: x across, y UP (the model's z), z
    // along.
    void scanBabyEyes(const VoxModel &mo) {
        babyEyes_.clear();
        const float cx = 0.5f * float(mo.sx), cy = 0.5f * float(mo.sy),
                    cz = 0.5f * float(mo.sz);
        for (int z = mo.sz / 2; z < mo.sz; ++z)          // the head half, never the feet
            for (int y = 0; y < mo.sy; ++y)
                for (int x = 0; x < mo.sx; ++x) {
                    const uint8_t v = mo.at(x, y, z);
                    if (!v) continue;
                    const std::array<uint8_t, 4> &c = mo.pal[size_t(v) - 1];
                    if (c[0] > 40 || c[1] > 40 || c[2] > 40) continue;   // black only
                    babyEyes_.push_back(Vec3((float(x) + 0.5f - cx) * VOXEL_M,
                                             (float(z) + 0.5f - cz) * VOXEL_M,
                                             (float(y) + 0.5f - cy) * VOXEL_M));
                }
        std::printf("  duckling eyes  %d\n", int(babyEyes_.size()));
    }

    static void yawMat(float th, float *m) {
        const float c = cosf(th + 3.14159265f), s = sinf(th + 3.14159265f);
        m[0] = c;  m[1] = 0; m[2] = s;
        m[3] = 0;  m[4] = 1; m[5] = 0;
        m[6] = -s; m[7] = 0; m[8] = c;
    }

    const std::vector<FishFrame> &seaStrip(int species) const {
        return species == 15 ? tang_ : species == 16 ? idol_ : species == 17 ? parrotfish_ : species == 18 ? trigger_
             : species == 19 ? shark_ : species == 20 ? seaturtle_ : species == 21 ? dolphin_ : species == 22 ? stingray_
             : octopus_;
    }
    const std::vector<FishFrame> &stripFor(int species) const {
        // the user's reef fish FIRST (2026-10-05): past every other test they fell
        // to the salmon below -- "I dont see any of the fish" / "remove salmon from
        // the tropical waters" were the same bug
        return (species >= kReefSpecies0 && species < kReefSpecies0 + kReefKinds) ? reef_[species - kReefSpecies0]
             : seaSpecies(species) ? seaStrip(species)
             : species == 14  ? gar_
             : species == 13  ? bowfin_
             : species == 12  ? perch_
             : species == 11 ? laketrout_
             : species == 10 ? walleye_
             : species == 9  ? pike_
             : species == 8  ? goldfish_
             : species == 7 ? cod_
             : species == 6 ? betta_
             : species == 5 ? bluegill_
             : species == 4 ? catfish_
             : species == 3 ? minnow_
             : species == 2 ? koi_
             : species == 1 ? bass_
                            : salmon_;
    }

    void putFish(World &world, int slot, const Fish &f) const;

    void putPad(World &world, int slot, const Pad &p) const;

    void putDfly(World &world, int slot, const Dfly &d) const;

    // WHICH FRAME A GROWN DUCK IS SHOWING (user 2026-09-29: "give all the life
    // in the list dynamic animations"). Every seven seconds -- offset per duck,
    // so a family is not in step -- it is hashed whether this spell is spent
    // paddling, dabbling (tipped up), preening or looking round; the chosen
    // clip plays once and it paddles out the rest of the spell. Ducklings
    // dabble less and look about more.
    int duckFrame(int slot, bool baby) const {
        constexpr float kSpell = 7.0f;
        const float tt = clock_ + hashUnit(0xD0C0u, uint32_t(slot)) * kSpell;
        const int w = int(tt / kSpell);
        const float tw = tt - float(w) * kSpell;
        const float r = hashUnit(0xD0C1u, hashU32(uint32_t(slot) * 2654435761u, uint32_t(w)));
        int clip = duckgen::kSwim;
        if (r >= (baby ? 0.60f : 0.45f))
            clip = r < (baby ? 0.70f : 0.70f) ? duckgen::kDabble : r < 0.86f ? duckgen::kPreen : duckgen::kLook;
        const float fps = duckgen::fpsOf(clip);
        if (clip != duckgen::kSwim && tw > float(duckgen::framesOf(clip)) / fps) clip = duckgen::kSwim;
        const float ct = clip == duckgen::kSwim ? tt : tw;
        int off = 0;
        for (int c = 0; c < clip; ++c) off += duckgen::framesOf(c);
        return off + int(ct * fps) % duckgen::framesOf(clip);
    }

    void putDuck(World &world, int slot, const Duck &d) const;

    // -----------------------------------------------------------------------
    // base.vox IS SOURCE ART, NOT A FRAME. Both strips ship one and the JS
    // engine skips it by name; loading it would put a still pose in the middle
    // of the cycle once per second.
    // -----------------------------------------------------------------------
    // A STRIP OUT OF ONE FILE, for art keyframed in MagicaVoxel rather than
    // exported to numbered files. loadStrip's sibling: same output, same
    // half-box bookkeeping, different packaging.
    //
    // BOTH OF THEM RECORD THE HALF-BOX PER FRAME. There used to be one
    // `lastHX_` here, carrying whatever the LAST frame happened to measure, and
    // the caller copied it into a per-species slot -- so eleven frames of every
    // strip were centred on a twelfth frame's box. See the note over FishFrame
    // for what that looked like.
    // -----------------------------------------------------------------------
    static FishFrame frameOf(int model, int sx, int sy, int sz) {
        FishFrame f;
        f.model = model;
        f.hx = 0.5f * float(sx) * VOXEL_M;
        f.hy = 0.5f * float(sy) * VOXEL_M;
        f.hz = 0.5f * float(sz) * VOXEL_M;
        return f;
    }

    void loadFrames(World &world, const std::string &path, std::vector<FishFrame> *out,
                    const char *what) {
        std::vector<VoxModel> mo;
        std::string err;
        if (!voxLoadAll(path, &mo, &err)) {
            std::fprintf(stderr, "v2: %s %s: %s -- skipped\n", what, path.c_str(),
                         err.c_str());
            return;
        }
        for (const VoxModel &m : mo) {
            int sx = 0, sy = 0, sz = 0;
            const int id = world.addFlyerModel(m, what, &sx, &sy, &sz, true, 1);   // (exact colours, user 2026-11-30)
            if (id < 0) { out->clear(); return; }
            out->push_back(frameOf(id, sx, sy, sz));
        }
        std::printf("  lake     %s %zu frames out of one file\n", what, mo.size());
    }

    // THE HAND-MADE MALLARDS AND FISH ARE BACK (user 2026-09-29: "bring back
    // the original 10cm mallards. bring back all of the original fish") -- an
    // exception to the one-generation rule, by the user's word. The grown ones
    // stay in code: V2_DUCK_GEN=1 / V2_FISH_GEN=1.
    static bool oldDucks() {
        static const bool v = std::getenv("V2_DUCK_GEN") == nullptr;
        return v;
    }
    static bool oldFish() {
        static const bool v = std::getenv("V2_FISH_GEN") == nullptr;
        return v;
    }
    // ONE GROWN FISH: its strip from fishgen, registered as loadStrip registers
    // a file's -- exact colours (matchTol 1), as every grown animal's are
    // -- THE USER'S GOLDFISH (user 2026-09-29: "your using the wrong goldfish
    //    model. the goldfish model is located: ...source/wip/life/fish") ----
    // life/goldfish.vox, head at y = 0 like every hand-made strip.
    //
    // ITS SWIM IS IN THE FILE, AS KEYFRAMES (user, the same evening: "audit the
    // goldfish, they are not playing through their frames correctly"). The
    // fish is seven one-voxel-wide slices, each on its own nTRN with a
    // translation keyed on frames 0..7 -- the body flexes by moving the slices
    // side to side. voxLoad composes frame 0 only, and this used to invent a
    // tail swing on top of that one (bent) pose. Now each frame is composed
    // at its own keys (voxWantFrame) and laid on ONE grid, the union of all
    // eight frames' bounds, so nothing but the slices moves between frames.
    void loadGoldfish(World &world, const std::string &lifeDir);
    // A keyframed .vox (the goldfish's packaging): every frame of it, on one grid.
    // False, and `out` left empty, when the file will not load.
    bool loadSceneFish(World &world, const std::string &path, std::vector<FishFrame> *out, const char *what);
    void loadGen(World &world, fishgen::Species sp, std::vector<FishFrame> *out, const char *what) {
        const int frames = fishgen::framesOf(sp);
        for (int f = 0; f < frames; ++f) {
            const VoxModel mo = fishgen::frame(sp, f);
            int sx = 0, sy = 0, sz = 0;
            const int m = world.addFlyerModel(mo, what, &sx, &sy, &sz, true, 1);
            if (m < 0) { out->clear(); return; }
            out->push_back(frameOf(m, sx, sy, sz));
        }
    }
    void loadStrip(World &world, const std::string &dir, int frames,
                   std::vector<FishFrame> *out, const char *what);

  public:
    // THE SEA'S LIFE, RELOADED LIVE (user 2026-10-05: "can we make the animals
    // reload live?"): `dir` is the life folder that changed ("reef", "dolphin",
    // "salmon"); every strip read from it is read again into a temporary and
    // swapped in only when it loads, so a half-written file keeps the old
    // frames. Returns how many were reloaded. Fish take their frame modulo the
    // strip's length every tick, so a strip that changes length is safe.
    int reloadLifeDir(World &world, const std::string &lifeDir, const std::string &dir);

  private:

    bool ready_ = false;
    float clock_ = 0.0f;
    WaterField field_;
    // THE NEXT FIELD, BUILT ON A WORKER (2026-10-14 optimisation pass: the rebuild above -- 44,100 columns, each asked
    // of the streamed ground twice -- measured 10-31 ms on the frame at the shore, every 30 m walked: the "life" hitch).
    // Started kSoonM before the field goes stale, swapped in when done; the frame builds it only on a first build or an
    // invalidate (the WORLD box's water), or if the eye outruns the worker
    std::future<WaterField> fieldNext_;
    std::vector<Site> sites_;   // the candidate list, reused between passes
    Site held_{};               // what freeSite last handed back
    std::vector<FishFrame> salmon_, bass_, koi_, minnow_, catfish_, bluegill_, betta_, cod_, goldfish_, dfly_;
    std::vector<FishFrame> pike_, walleye_, laketrout_, perch_;   // the Boundary Waters' (2026-09-30)
    std::vector<FishFrame> bowfin_, gar_;                           // ...and the swamp's (2026-09-30)
    std::vector<FishFrame> tang_, idol_, parrotfish_, trigger_, shark_,   // ...and the tropics' sea (2026-10-02)
        seaturtle_, dolphin_, stingray_, octopus_;
    std::vector<FishFrame> reef_[kReefKinds];   // ...and the user's reef fish, species 24.. (2026-10-05)
    std::vector<Loon> loons_;
    std::vector<int> loonM_;
    float loonHX_ = 0.0f, loonHY_ = 0.0f, loonHZ_ = 0.0f;
    // The pads are not a strip -- three separate models, one picked per pad --
    // and they already carry their own extents in lilyHX_/lilyHZ_ below.
    std::vector<int> lily_;
    std::vector<VoxModel> lilyVox_;   // each model's voxels, for breakPad's crumble (2026-10-18)
    // sites whose pad was broken this session -- never refilled, near (fillPads) or far (farPadTile)
    std::unordered_set<uint64_t> padGone_;
    static uint64_t padSiteKey(int cx, int cz) { return (uint64_t(uint32_t(cx)) << 32) | uint64_t(uint32_t(cz)); }
    std::vector<float> lilyHalf_, lilyHX_, lilyHZ_, lilyR_;
    // Kept across pads and across frames rather than made per call: it is a
    // cache that validates itself, and consecutive rim samples of one leaf are
    // centimetres apart.
    TerrainMemo padMemo_;
    // Borrowed for the length of one update() -- see the note there.
    const VoxelTerrain *terrain_ = nullptr;
    BirthGate birth_;
    float yieldAt_ = 0.0f;
    long padNear_ = 0, padClash_ = 0;
    float padWorst_ = 0.0f, padClosest_ = 1e9f;
    // HOW MANY KINDS OF FISH THERE ARE, and a power of two because the only
    // readers left mask with it -- see census(), which counts the live ones.
    //
    // IT USED TO SIZE A PER-SPECIES HALF-BOX, and the note here used to explain
    // why eight rather than four: a fifth fish folding onto the salmon's entry
    // would have been drawn half a salmon out of place with nothing to say so.
    // That table is gone -- the half-box belongs to the FRAME now, and the
    // frame carries it (see FishFrame) -- so a new fish cannot be mis-sized by
    // forgetting to widen anything.
    static constexpr int kFishSpecies = 32;   // a POWER OF TWO -- census masks with it (24 in use: + the sea's nine, 2026-10-02)
    std::vector<Fish> fish_;
    std::vector<Duck> ducks_;
    std::vector<int> duckM_, duckB_;   // the two models: mother, duckling (grown: every clip's frames)
    bool genDucks_ = false;            // the grown ones -- see duckFrame
    float duckHX_ = 0.0f, duckHY_ = 0.0f, duckHZ_ = 0.0f;
    float duckR_ = 0.25f, babyR_ = 0.15f;
    float babyHX_ = 0.0f, babyHY_ = 0.0f, babyHZ_ = 0.0f;
    std::vector<Pad> pads_;
    std::vector<Dfly> flies_;
    // WHERE EACH WAS KILLED, by its own vector's index -- see KillHold. The
    // pads have none: a lily pad is not life.
    KillHold fishHold_, dflyHold_, duckHold_;
};

}  // namespace v2
