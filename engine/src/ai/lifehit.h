#pragma once
// ---------------------------------------------------------------------------
// lifehit.h -- v1'S KILL MECHANICS, ported.
//
// "1. when hitting life, it turns an emmisive red ... 2. when killing life, the
// life breaks apart into multiple pieces ... 5. then lastly, have life drop a
// raw steak. there are unique animals that dont drop anything, like the song
// birds and worms." (user 2026-09-14.)
//
// ---------------------------------------------------------------------------
// THE BAND IS THE SEAM, AND THAT IS THE WHOLE DESIGN
// ---------------------------------------------------------------------------
//
// v1 keeps every creature in ONE array (`wbf`) split into named bands, so
// "which animal is under the crosshair", "how many hits does it take" and "does
// it leave a carcass" are all one index into one list. v2 keeps seven
// populations in seven files with nothing in common -- but every one of them
// draws through the SAME instance band (see kFlyerInstances), because that is
// the engine's only route to an instance whose transform changes every frame.
//
// So the band is this engine's `wbf`. A slot in it is an animal, its transform
// is where that animal is, and World::flyerAt hands over both. That is what
// makes this file a table and an aim test rather than seven copies of both.
//
// WHAT IT STILL CANNOT DO is retire the animal: the population owns whether its
// member is alive, and nothing here can reach into it. That is one method per
// population (`killSlot`) and App::killLifeAt is the dispatcher -- the same
// shape as App::nearestLife, and for the same reason.
//
// ---------------------------------------------------------------------------
// WHICH ANIMALS LEAVE MEAT -- MEASURED OFF v1, NOT GUESSED
// ---------------------------------------------------------------------------
//
// v1's `dropsMeat(j)` is three rules, and the user asked for exactly this to be
// investigated rather than invented:
//
//   * TRUE for the whole land-mammal run, MAM_0..MAM_END -- bunny, armadillo,
//     skunk, porcupine (and its flamingo, which v2 has not got).
//   * TRUE for kind 6, the FISH, which its dropMeat floats to the waterline
//     rather than leaving on the seabed.
//   * TRUE for the desert band's named species only: DES_MEAT = {desert_mouse,
//     cobra, scorpion, gecko, grass_snake, frog}.
//   * FALSE for everything else, and its note says which and why: "ant, fly,
//     spider and now the BEE leave nothing, the same line the user drew asking
//     for no drops off the bugs".
//
// Falling out of that, and matching what the user said to expect:
//
//   MEAT  bunny, skunk, armadillo, porcupine, mouse, snake, frog,
//         and all six fish
//   NONE  worm, ant, fly, ladybug, firefly, butterfly, bee,
//         songbird (perched AND flying), duck, duckling, dragonfly
//
// THE DUCK IS THE ONE WORTH SAYING OUT LOUD. It is not a bug and it is plainly
// game, but v1 keeps its ducks in the DUCK_0 band -- BELOW MAM_0 -- so
// dropsMeat is false for them there, and the ask was to follow v1 rather than
// to redraw the line. One word in the table changes it.
//
// ---------------------------------------------------------------------------
// HOW MANY BLOWS -- ALSO v1'S
// ---------------------------------------------------------------------------
//
//   HITS_TO_KILL        3    any ordinary tool, or an empty hand
//   the AXE             1    "the axe is the killing tool and ignores this"
//   DES_FRAIL           1    ant, fly, scorpion, spider, bee, ladybug
//   the FLY_0 band      1    butterflies, moths, fireflies, dragonflies
//   the WORM band       1    "something that size surviving three blows reads
//                            as absurd for the same reason"
//
// v1's arrow and knife counts (1 and 2) are left out: v2's bow does not shoot
// at life yet and it has no knife. Adding either is one line here.
// ---------------------------------------------------------------------------
#include <cstring>
#include <cmath>
#include <cstdio>
#include <vector>

#include "world/world.h"
#include "core/vecmath.h"
// FOR THE COUNTS, AND ONLY FOR THE COUNTS. The table below is the band's
// own layout read back, so it has to name the same constants the two
// populations with sub-runs publish with -- a literal here is a table that
// goes quietly wrong the day somebody adds a fish.
#include "ai/critters.h"
#include "ai/lake.h"

namespace v2 {

// v1's melee reach, shared with its own swing so the two can never drift:
// REACH_H 53 vox, REACH_3D 107, AIM_FORGIVE 1.6.
inline constexpr float kLifeReachM = 5.3f;
inline constexpr float kLifeReach3dM = 10.7f;
// -- 0.16, AND DOUBLING IT WAS TRIED AND REVERTED -------------------------
//
// (user 2026-09-20: "I am clearly hitting the life, but it is not picking up".)
//
// MEASURED FIRST, with --aim-test, which points at the box centre of every live
// animal from 2.5 m: EVERY land animal already answered. The geometry is not
// what is missing, so widening it was a guess -- and the guess measured worse.
// At 0.32 the misses went 22 -> 34 of 132, because a fatter box on a NEIGHBOUR
// intercepts the ray first in a school: the fish and the ducklings started
// answering for each other.
//
// What --aim-test does say is that two classes are unreachable and both are
// correct: a songbird perched 13-31 m up a trunk is past kLifeReach3dM, and
// overlapping school members resolve to whichever box the ray meets first.
inline constexpr float kAimForgiveM = 0.16f;
// A BOX THIS BIG (its largest half extent, metres) IS AN ANIMAL AN ARROW MUST
// HIT BY ITS VOXELS -- see LifeHits::along. A deer's is 1.5 m and up; a fly's,
// a songbird's, a rabbit's are well under.
inline constexpr float kBodyAimM = 0.6f;
// -- ...AND THE NEAR MISS, WHICH ONLY COUNTS WHEN NOTHING WAS HIT -------------
//
// (user 2026-09-28: "improve the hitboxes of the alligator. improve the
//  hitboxes of all of life. I can't hit them accurately. I feel like I should
//  be hitting them but I'm not.")
//
// The note above is right that a fatter box STEALS in a school -- but only
// because the fat box competed on equal terms with the true one. Here it does
// not: every box the ray passes through (grown by kAimForgiveM) is asked
// FIRST, and only when none is does the near miss get a turn. So a fish in a
// school is still decided by the ray, and a lone rabbit you swung a hand's
// width past is no longer a whiff. The slack grows with distance because what
// a player can hold steady is an ANGLE, not a length: 0.25 m at your boots,
// 0.5 m at the edge of the reach.
inline constexpr float kNearMissM = 0.25f, kNearMissPerM = 0.05f;
// -- AND THE ANIMAL THAT WAS UNDER THE CROSSHAIR A MOMENT AGO -----------------
//
// A blow lands on the swing's IMPACT frame, a fifth of a second or more after
// the click, and the aim is asked THEN. A charging alligator covers most of a
// metre in that time: you clicked on it and the blade arrived where it had
// been. So the app keeps the last animal the crosshair was on, and when the
// impact finds nothing it still takes that one if it is within kStickyM of the
// ray and was under the crosshair within kStickyMs.
inline constexpr float kStickyM = 0.9f;
inline constexpr double kStickyMs = 400.0;
// v1's HITS_TO_KILL and HURT_MS. "ONE blink, half a second" -- and its note on
// why not shorter: an 83 ms flash is inside the temporal filter's own blend and
// is very nearly invisible on screen. The same is true here, more so.
inline constexpr int kHitsToKill = 3;
inline constexpr double kHurtMs = 500.0;
// ...and v1 steps the fade in twelve phases at 24 fps rather than running it
// smooth, "so it reads as a deliberate blink".
inline constexpr int kHurtPhases = 12;

// ---------------------------------------------------------------------------
// WHAT LIVES IN A SLOT.
//
// `name` is null for a slot that is not an animal at all -- the pause room's
// buttons, the asset editor's gizmo arrows, the particles, and the lily pads,
// which are the one thing in the lake's own run that is not alive.
// ---------------------------------------------------------------------------
struct LifeKind {
    const char *name = nullptr;
    bool meat = false;    // v1's dropsMeat
    bool frail = false;   // v1's one-hit rule
    // BLOWS TO KILL, when not kHitsToKill -- the adult bear (2 m at the
    // shoulder) takes 8, and an axe or an arrow counts double against it, so
    // it lives long enough to turn on you. 0 means the ordinary rule.
    int tough = 0;
    // ARROWS TO KILL, when not the ordinary one (user 2026-09-28: "make the
    // deer take 3 arrow shots to be killed. same with the bear. same with the
    // camel."). 0 means the ordinary rule.
    int arrows = 0;
    // AXE BLOWS TO KILL, when not the axe's one (user 2026-09-28: "make the
    // axe also take 3 hits to kill the bear, camel, and deer. other tools make
    // it 10 hits." -- the other tools are `tough`). 0 means the ordinary rule.
    int axe = 0;
    // STEAKS LEFT BEHIND, when not one (the bear, the deer and the camel: two).
    int steaks = 1;
    bool alive() const { return name != nullptr; }
};

// ---------------------------------------------------------------------------
// ...AND THE TABLE THAT SAYS SO, WHICH IS THE BAND'S OWN LAYOUT READ BACK.
//
// ONE RUN PER POPULATION, in the order gpu/world.h reserves them and each
// file's own publish() writes them. Every count below is the same constant that
// publish uses, never a literal -- a population that grows moves this with it.
// ---------------------------------------------------------------------------
inline LifeKind lifeAtSlot(int slot) {
    if (slot < 0 || slot >= kFlyerInstances) return {};
    int s = slot;
    // -- butterflies (render/butterflies.h) -- v1's FLY_0 band: one hit -----
    if (s < kButterflySlots) return {"butterfly", false, true};
    s -= kButterflySlots;
    // -- the songbirds in the trees (render/birds.h) ------------------------
    if (s < kBirdSlots) return {"songbird", false, false};
    s -= kBirdSlots;
    // -- the lake, in its publish order: fish, pads, dragonflies, ducks -----
    if (s < kLakeSlots) {
        const int fish = kSalmonCount + kBassCount + kKoiCount + kMinnowCount + kCatfishCount +
                         kBluegillCount;
        if (s < fish) {
            // -- ...EXCEPT THE MINNOW, WHICH LEAVES NOTHING -----------------
            //
            // (user 2026-09-22: "when killing a minow, it should not drop any
            //  meat".)
            //
            // THE SAME CALL THE BETTA MAKES, one note below, and for the same
            // reason: a minnow is 30 cm of fish (see kMinnowCellM) and a steak
            // off one is the joke the betta note is already making. The five
            // that still pay -- salmon, bass, koi, catfish, bluegill -- are all
            // things you would actually eat.
            //
            // COUNTED IN THE FILL'S OWN TERMS, not against a hard offset. The
            // band is laid out by fillFish in LakeLife::publish -- salmon,
            // bass, koi, MINNOW, catfish, bluegill, betta -- so the minnow's
            // run starts after the three before it and is kMinnowCount long.
            // Written as a sum of the same constants, a count that changes
            // moves this with it; written as 22 it would not, and the note
            // below is what a population moving out of register looks like.
            const int beforeMinnow = kSalmonCount + kBassCount + kKoiCount;
            const bool minnow = s >= beforeMinnow && s < beforeMinnow + kMinnowCount;
            // v1: kind 6 leaves meat -- for the fish that are a meal.
            return {minnow ? "minnow" : "fish", !minnow, false};
        }
        s -= fish;
        // -- THE BETTA, WHICH IS A FISH THAT LEAVES NOTHING ----------------
        //
        // (user 2026-09-21: "double check and make sure the betta fish can be
        //  killed like the other life. dont drop steak though".)
        //
        // AND WITHOUT THIS RUN IT WAS NOT KILLABLE AT ALL -- which is the
        // second half of what this note is for. `fish` above is a sum of the
        // six species that existed when it was written; the betta was added to
        // fish_ and to the band and NOT to that sum, so its ten slots fell
        // through into the lily pads' run and answered "not alive". Everything
        // after it -- pads, dragonflies, ducks -- was being read ten slots out
        // of register at the same time.
        //
        // THE NOTE OVER THIS TABLE SAYS WHY THAT IS THE SHAPE OF THE BUG: it
        // is the band's layout read BACK, so a population that grows has to
        // move this with it, and nothing checks that it did.
        //
        // `meat` FALSE IS THE ASK. It is a two-inch ornamental fish; a steak
        // off one is the joke v1 avoided by not putting it in the water.
        if (s < kBettaCount) return {"betta", false, false};
        s -= kBettaCount;
        // THE COD, which IS a meal -- it is most of the fish anybody eats.
        if (s < kCodCount) return {"cod", true, false};
        s -= kCodCount;
        // THE GOLDFISH, straight after the cod as fish_ holds it; no steak.
        if (s < kGoldfishCount) return {"goldfish", false, false};
        s -= kGoldfishCount;
        // THE BOUNDARY WATERS' FOUR (2026-09-30), straight after the goldfish as
        // fish_ holds them -- every one of them a meal.
        if (s < kPikeCount) return {"northern pike", true, false};
        s -= kPikeCount;
        if (s < kWalleyeCount) return {"walleye", true, false};
        s -= kWalleyeCount;
        if (s < kLakeTroutCount) return {"lake trout", true, false};
        s -= kLakeTroutCount;
        if (s < kPerchCount) return {"yellow perch", true, false};
        s -= kPerchCount;
        // ...AND THE SWAMP'S TWO (2026-09-30), straight after the perch
        if (s < kBowfinCount) return {"bowfin", true, false};
        s -= kBowfinCount;
        if (s < kGarCount) return {"longnose gar", true, false};
        s -= kGarCount;
        // ...AND THE TROPICS' SEA (2026-10-02), straight after the gar: the fish and
        // the octopus a meal; the turtle and the dolphin not
        if (s < kYellowTangCount) return {"yellow tang", true, false};
        s -= kYellowTangCount;
        if (s < kIdolCount) return {"moorish idol", true, false};
        s -= kIdolCount;
        if (s < kParrotfishCount) return {"parrotfish", true, false};
        s -= kParrotfishCount;
        if (s < kTriggerCount) return {"humuhumu", true, false};
        s -= kTriggerCount;
        if (s < kSharkCount) return {"reef shark", true, false};
        s -= kSharkCount;
        if (s < kSeaTurtleCount) return {"sea turtle", false, false};
        s -= kSeaTurtleCount;
        if (s < kDolphinCount) return {"dolphin", false, false};
        s -= kDolphinCount;
        if (s < kStingrayCount) return {"stingray", true, false};
        s -= kStingrayCount;
        if (s < kOctopusCount) return {"octopus", true, false};
        s -= kOctopusCount;
        if (s < kLilyCount) return {};                // a lily pad is not alive
        s -= kLilyCount;
        if (s < kDflyCount) return {"dragonfly", false, true};
        s -= kDflyCount;
        if (s < kDuckCount + kBabyCount) return {"duck", false, false};   // ...and its ducklings
        s -= kDuckCount + kBabyCount;
        if (s < kLoonCount) return {"loon", true, false};   // the Boundary Waters' (2026-09-30)
        return {};                                    // a still far lily pad -- see LakeLife::farPadTick
    }
    s -= kLakeSlots;
    // -- the songbirds in the air (render/birdflock.h) ----------------------
    if (s < kFlockSlots) return {"songbird", false, false};
    s -= kFlockSlots;
    // -- the bunnies. THE ASSET EDITOR DRAWS ITS GIZMO ARROWS THROUGH SLOTS
    //    1..3 OF THIS RUN (see assetedit.h), so the run is wider than the
    //    population and the spare slots are not animals. A slot nothing is
    //    drawn in answers false from flyerAt anyway, so this only has to be
    //    right about the ones that ARE drawn -- and the editor is not up while
    //    anything is being hit.
    if (s < kBunnySlots) return {"bunny", true, false};
    s -= kBunnySlots;
    // -- the four marchers, the worm and the snake (render/bunnies.h) -------
    //
    // ONE RUN, SIX SPECIES, and which one a slot holds is a property of the
    // MARCHER rather than of the slot: marchers_ is one vector of mixed kinds.
    // So this answers for the run and App::lifeKindAt refines it by asking
    // Bunnies what kind that marcher actually is -- the worm is the only one
    // of the six that leaves nothing, and it is also the only frail one.
    if (s < kMarchSlots) return {"marcher", true, false};
    s -= kMarchSlots;
    // -- the bees. v1's DES_FRAIL: one hit, no meat -------------------------
    if (s < kBeeSlots) return {"bee", false, true};
    s -= kBeeSlots;
    // -- the pause room's buttons ------------------------------------------
    if (s < kButtonSlots) return {};
    s -= kButtonSlots;
    // -- the small life (render/critters.h), in ITS publish order -----------
    if (s < kCritterSlots) {
        if (s < kFireflyCount) return {"firefly", false, true};
        s -= kFireflyCount;
        if (s < kAntCount) return {"ant", false, true};
        s -= kAntCount;
        if (s < kHouseflyCount) return {"fly", false, true};
        s -= kHouseflyCount;
        if (s < kLbugCount) return {"ladybug", false, true};
        s -= kLbugCount;
        // v1's DES_MEAT -- and ONE blow with anything (user 2026-09-29: "hitting
        // the frog is inconsistent"). Every blow lands (V2_AIM_PROBE and
        // V2_AIM_DYN: 100% still and mid-leap), but three were needed off the
        // axe, and a frog leaps a metre between them -- the second and third
        // blow went where it had been.
        // the swamp's red-eyed tree frogs too; NO MEAT (user 2026-09-30: "dont let
        // the frog drop any meat")
        if (s < kFrogCount + kSwampFrogCount) return {"frog", false, true};
        return {};                                          // the spare margin
    }
    // -- THE BALD EAGLES, last in the band after the gas (user 2026-09-30: "let
    //    the eagles be hit") -- a meal, on the ordinary rules. Everything else
    //    back here -- particles, rounds, gas -- is not alive.
    if (slot >= kEagleSlot0 && slot < kEagleSlot0 + kEagleSlots) return {"eagle", true, false};
    // -- and the particles, which are not alive either ----------------------
    return {};
}

// ---------------------------------------------------------------------------
// ONE ANIMAL'S WOUND.
//
// v1 keeps `B.hits` on the creature and one global HURT box; here the animal is
// a band slot and the population knows nothing about being hit, so the whole of
// it lives in this file. `born` is what stops a wound outliving its owner: a
// slot that is recycled while a flash is running belongs to a different animal,
// and it must not inherit the last one's blood. See v1's own note on B.born,
// which is the same trick for the same reason.
// ---------------------------------------------------------------------------
struct Wound {
    int hits = 0;
    double flashT0 = -1e9;
    bool dying = false;
    Vec3 lastAt{0.0f, 0.0f, 0.0f};
};

// ---------------------------------------------------------------------------
class LifeHits {
  public:
    // =======================================================================
    // THE HITBOX IS THE ANIMAL'S OWN BOX.
    //
    // (user 2026-09-19: "adjust the hitboxes of the life and make sure they
    //  are accurate. I feel like Im shooting an arrow and its hitting the life
    //  but its not registering.")
    //
    // WHAT WAS HERE was v1's sphere of the MEAN half-extent, centred on what
    // World::flyerAt handed back. Three things were wrong with that and they
    // compound:
    //
    //   1. THE CENTRE WAS THE MOTION ANCHOR, which for a rabbit is its FEET
    //      and for a perched songbird is its toes. See World::flyerMid_ for
    //      how that happened -- it is the 2026-09-14 anchor fix, which was
    //      right, meeting a hit test that had always read the same field.
    //      Half of every marcher's hitbox was underground.
    //
    //   2. A SPHERE OF THE MEAN HALF-EXTENT FITS ALMOST NOTHING. The grass
    //      snake is 0.5 x 1.7 m and the mean gives a 0.37 m ball: it reaches
    //      neither end of the animal and sticks out past both its sides. The
    //      species it fits worst are the long thin ones you have to aim at.
    //
    //   3. AN ARROW ASKED AT A POINT, once per 5 ms step -- 0.24 m of flight
    //      at full draw. A shaft can pass clean through a small animal between
    //      two samples and neither sample be inside it. That is a hit that
    //      does not register with nothing wrong at either end of it.
    //
    // So: the axis-aligned box the instance is actually drawn in (flyerBox),
    // grown by kAimForgiveM, tested as a SEGMENT for anything that moves and
    // as a ray for the crosshair. One slab routine, three entry points.
    // =======================================================================

    // The classic slab test, on a segment from a to b. Returns the parameter
    // of the entry point in [0, 1], or -1. A start INSIDE the box returns 0,
    // which is what makes the point test below a special case of this one
    // rather than a second piece of arithmetic that can disagree with it.
    static float hitBox(const Vec3 &a, const Vec3 &b, const Vec3 &mid, const Vec3 &half) {
        float t0 = 0.0f, t1 = 1.0f;
        const float o[3] = {a.x, a.y, a.z};
        const float d[3] = {b.x - a.x, b.y - a.y, b.z - a.z};
        const float c[3] = {mid.x, mid.y, mid.z};
        const float h[3] = {half.x, half.y, half.z};
        for (int k = 0; k < 3; ++k) {
            const float lo = c[k] - h[k], hi = c[k] + h[k];
            if (d[k] > -1e-9f && d[k] < 1e-9f) {
                // Parallel to this pair of planes: it is either between them
                // for the whole segment or it never was.
                if (o[k] < lo || o[k] > hi) return -1.0f;
                continue;
            }
            float ta = (lo - o[k]) / d[k], tb = (hi - o[k]) / d[k];
            if (ta > tb) { const float sw = ta; ta = tb; tb = sw; }
            if (ta > t0) t0 = ta;
            if (tb < t1) t1 = tb;
            if (t0 > t1) return -1.0f;
        }
        return t0;
    }

    // -----------------------------------------------------------------------
    // WHAT IS UNDER THE CROSSHAIR -- v1's aimedCreature, on the band.
    //
    // A RAY AGAINST THE ANIMAL, NOT A CONE. v1 replaced its own 35-degree cone
    // with exactly this and said why: "proj = how far along the view it sits;
    // perp = how far the view ray passes from it." What has changed since is
    // only the SHAPE being missed by: v1's own note calls a sphere round the
    // box corners "far wider than the animal actually looks", and the box
    // itself is narrower than that sphere on every axis while still covering
    // the parts of the animal a sphere of the mean never reached.
    //
    // NEAREST ALONG THE RAY, not nearest by centre. Two animals overlapping the
    // crosshair used to be settled by which middle was closer, which on a snake
    // lying in front of a rabbit picks the rabbit.
    // -----------------------------------------------------------------------
    // HOW FAR THE RAY FROM `eye` ALONG unit `dir` (out to `len`) PASSES FROM
    // A BOX, and how far along it that happens. The ray's point nearest the
    // box's centre, then that point's distance to the box -- exact for a ray
    // aimed through the middle, a touch generous past a long box's end.
    static float missBox(const Vec3 &eye, const Vec3 &dir, float len, const Vec3 &mid,
                         const Vec3 &half, float *along) {
        const float cx = mid.x - eye.x, cy = mid.y - eye.y, cz = mid.z - eye.z;
        float t = cx * dir.x + cy * dir.y + cz * dir.z;
        t = t < 0.0f ? 0.0f : (t > len ? len : t);
        const float px = eye.x + dir.x * t, py = eye.y + dir.y * t, pz = eye.z + dir.z * t;
        auto out = [](float p, float c, float h) {
            const float d = std::fabs(p - c) - h;
            return d > 0.0f ? d : 0.0f;
        };
        const float ex = out(px, mid.x, half.x), ey = out(py, mid.y, half.y), ez = out(pz, mid.z, half.z);
        if (along) *along = t;
        return std::sqrt(ex * ex + ey * ey + ez * ez);
    }

    // IN REACH, measured to where the blow LANDS on the animal -- not to its
    // centre. A three-metre alligator's middle is a metre and a half past its
    // snout, and the old test turned away a swing at the snout from 4.5 m.
    static bool inReach(const Vec3 &eye, const Vec3 &dir, float t) {
        const float hx = dir.x * t, hz = dir.z * t;
        return std::sqrt(hx * hx + hz * hz) <= kLifeReachM && t <= kLifeReach3dM;
    }

    // -- ONE RULE FOR EVERY ANIMAL (user 2026-09-29: "hitting the camel is
    //    inconsistent. update the camels hitbox to be more accurate. double
    //    check that all life has consistent hitboxes") --------------------
    //
    // A BIG animal (a box half-extent of kBodyAimM or more: the deer, the
    // bear, the camel, the alligator) is judged by its VOXELS in every pass,
    // by the crosshair and the arrow alike. Its box is a baked grid -- every
    // frame of a clip laid over each other -- and the crosshair used to fall
    // back to that box: a swing at the air beside a camel landed, while an
    // arrow through the same air flew on, and the camel's acre of box won
    // every near miss beside it. A SMALL animal keeps the grown box, which for
    // a fly or a rabbit is its body give or take a hand's width.
    static bool bigBox(const Vec3 &half) { return maxf(half.x, maxf(half.y, half.z)) >= kBodyAimM; }

    // How near the ray from `eye` along unit `dir` (out to `len`) passes to a
    // big animal's voxels, looked for out to maxM, and where along it. Sampled
    // every 5 cm through the box grown by maxM -- the only part of the ray
    // that can come within maxM of the body.
    static float bodyMiss(const World &w, int slot, const Vec3 &eye, const Vec3 &dir, float len,
                          const Vec3 &mid, const Vec3 &half, float maxM, float *along) {
        const Vec3 tip{eye.x + dir.x * len, eye.y + dir.y * len, eye.z + dir.z * len};
        const Vec3 grown{half.x + maxM, half.y + maxM, half.z + maxM};
        const float t0 = hitBox(eye, tip, mid, grown);
        if (t0 < 0.0f) return 1e30f;
        const float t1 = 1.0f - hitBox(tip, eye, mid, grown);
        float best = 1e30f;
        for (float d = t0 * len; d <= t1 * len; d += 0.05f) {
            const Vec3 p{eye.x + dir.x * d, eye.y + dir.y * d, eye.z + dir.z * d};
            const float m = w.flyerBodyDist(slot, p, maxM);
            if (m < best) {
                best = m;
                if (along) *along = d;
                if (m <= 0.0f) break;
            }
        }
        return best;
    }

    // THE CROSSHAIR, in two passes -- see kNearMissM. `sticky` is the slot
    // that was under the crosshair within kStickyMs (or -1) -- see kStickyM.
    int aim(const World &w, const Vec3 &eye, const Vec3 &dir, int sticky = -1) const {
        int hit = aimExact(w, eye, dir);
        if (hit >= 0) return hit;
        // PASS 2: the nearest miss, as a fraction of the slack it is allowed
        int best = -1;
        float bestK = 1.0f;
        for (int i = 0; i < kFlyerInstances; ++i) {
            if (!lifeAtSlot(i).alive()) continue;
            Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
            if (!w.flyerBox(i, &mid, &half)) continue;
            float t = 0.0f;
            // a big one by its body, looked for out to the slack at the far
            // end of reach; a small one by its box
            const float miss =
                bigBox(half) ? bodyMiss(w, i, eye, dir, kLifeReach3dM, mid, half,
                                        kNearMissM + kNearMissPerM * kLifeReach3dM, &t)
                             : missBox(eye, dir, kLifeReach3dM, mid, half, &t);
            if (!inReach(eye, dir, t)) continue;
            const float k = miss / (kNearMissM + kNearMissPerM * t);
            if (k < bestK) bestK = k, best = i;
        }
        if (best >= 0) return best;
        // PASS 3: the animal you clicked on, if it has only just slipped off
        if (sticky >= 0 && sticky < kFlyerInstances && lifeAtSlot(sticky).alive()) {
            Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
            if (w.flyerBox(sticky, &mid, &half)) {
                float t = 0.0f;
                const float miss = bigBox(half)
                                       ? bodyMiss(w, sticky, eye, dir, kLifeReach3dM, mid, half, kStickyM, &t)
                                       : missBox(eye, dir, kLifeReach3dM, mid, half, &t);
                if (miss <= kStickyM && inReach(eye, dir, t)) return sticky;
            }
        }
        return -1;
    }

    // PASS 1: every box the ray passes through, nearest along the ray -- AFTER
    // PASS 0, the animal whose own VOXELS the ray meets first.
    //
    // (user 2026-09-28: "I cant damage the alligator".) A box is the model's
    // whole grid, and a baked animal's grid is every frame of every clip laid
    // over each other: the alligator's is six metres across round a body a
    // metre wide. Nearest-box-first then gives the blow to whatever box the
    // ray enters first -- a worm's or a fly's in front of the alligator, or
    // the alligator's own acre of air in front of the snake beside it. The
    // body itself decides first; the boxes, with their forgiveness, are only
    // for a ray that touched no body at all.
    int aimExact(const World &w, const Vec3 &eye, const Vec3 &dir) const {
        const int body = aimBody(w, eye, dir);
        if (body >= 0) return body;
        int best = -1;
        float bestT = 1e30f;
        for (int i = 0; i < kFlyerInstances; ++i) {
            if (!lifeAtSlot(i).alive()) continue;
            Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
            if (!w.flyerBox(i, &mid, &half)) continue;   // not drawn: not there
            if (bigBox(half)) continue;   // by its body, in pass 0 -- see bigBox
            // A CHEAP CULL FIRST, on the centre with the box's own size added
            // back -- the real reach test is on the entry point, below.
            const float dx = mid.x - eye.x, dy = mid.y - eye.y, dz = mid.z - eye.z;
            const float hr = std::sqrt(half.x * half.x + half.z * half.z);
            const float dh = std::sqrt(dx * dx + dz * dz) - hr;
            const float d3 = std::sqrt(dx * dx + dy * dy + dz * dz) - hr - half.y;
            if (dh > kLifeReachM || d3 > kLifeReach3dM) continue;
            // NO 0.2 m FLOOR ANY MORE. It was there because the centre could be
            // inside the player and a zero-length vector has no direction; the
            // box test needs no direction to the animal at all, and an animal
            // standing on your boots is one you can hit.
            // NOT `far`: windows.h still defines it as an empty macro from the
            // near/far pointer days, so `const Vec3 far{...}` compiles to
            // `const Vec3 {...}` and the error names neither the word nor the
            // reason. The SIXTH time in this project -- app.h, poi.h, birds.h
            // and lake.h all carry the same note.
            const Vec3 tip{eye.x + dir.x * kLifeReach3dM, eye.y + dir.y * kLifeReach3dM,
                           eye.z + dir.z * kLifeReach3dM};
            const Vec3 grown{half.x + kAimForgiveM, half.y + kAimForgiveM,
                             half.z + kAimForgiveM};
            const float t = hitBox(eye, tip, mid, grown);
            if (t < 0.0f || t >= bestT) continue;
            if (!inReach(eye, dir, t * kLifeReach3dM)) continue;   // where it LANDS
            bestT = t;
            best = i;
        }
        return best;
    }

    // PASS 0: march the ray through each box it enters, 5 cm at a time, and
    // keep the nearest slot whose voxels it actually reaches.
    int aimBody(const World &w, const Vec3 &eye, const Vec3 &dir) const {
        int best = -1;
        float bestD = 1e30f;
        const Vec3 tip{eye.x + dir.x * kLifeReach3dM, eye.y + dir.y * kLifeReach3dM,
                       eye.z + dir.z * kLifeReach3dM};
        for (int i = 0; i < kFlyerInstances; ++i) {
            if (!lifeAtSlot(i).alive()) continue;
            Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
            if (!w.flyerBox(i, &mid, &half)) continue;
            const float t0 = hitBox(eye, tip, mid, half);
            if (t0 < 0.0f) continue;
            const float d0 = t0 * kLifeReach3dM;
            if (d0 >= bestD) continue;
            // the exact voxel walk -- see World::flyerRayBody
            float th = 0.0f;
            if (!w.flyerRayBody(i, eye, tip, &th)) continue;
            const float d = th * kLifeReach3dM;
            if (d < bestD && inReach(eye, dir, d)) bestD = d, best = i;
        }
        return best;
    }

    // -----------------------------------------------------------------------
    // ...AND WHAT A SHAFT PASSED THROUGH BETWEEN TWO STEPS.
    //
    // aim() above is a ray from an eye; an arrow is a segment between where it
    // was and where it is about to be. Same band, same box, no reach -- a bow's
    // range is however far the arrow flies, which is the arrow's business and
    // not this file's.
    //
    // THE SEGMENT IS THE WHOLE POINT. arrows.h steps at 5 ms, which is 0.24 m
    // at a full draw, and a firefly is 0.3 m across: asked only at the sample
    // points, a shaft dead through one could miss on both sides of it. Asked
    // along the step, it cannot.
    // -----------------------------------------------------------------------
    int along(const World &w, const Vec3 &from, const Vec3 &to) const {
        int best = -1;
        float bestT = 1e30f;
        const bool still = (to.x - from.x) * (to.x - from.x) + (to.y - from.y) * (to.y - from.y) +
                               (to.z - from.z) * (to.z - from.z) < 1e-8f;
        // -- FIRST, EXACTLY: THE NEAREST ANIMAL WHOSE OWN VOXELS IT CROSSES ----
        //
        // (user 2026-09-30: "make sure all of the lifes hitboxes are accurate".)
        // The forgiving box below is what makes a fly or an ant hittable at all,
        // but where two creatures stand together it steals shots: V2_HITBOX_AUDIT
        // found a gecko whose every voxel answered as its neighbour, whose grown
        // box was nearer the eye. So a real hit on a body wins first, whatever
        // box is in front of it; the forgiveness is only for a shot that touched
        // no body at all.
        for (int i = 0; i < kFlyerInstances; ++i) {
            if (!lifeAtSlot(i).alive()) continue;
            Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
            if (!w.flyerBox(i, &mid, &half)) continue;
            const float t0 = hitBox(from, to, mid, half);
            if (t0 < 0.0f || t0 >= bestT) continue;
            float t = 0.0f;
            if (still ? w.flyerSolidAt(i, from) : w.flyerRayBody(i, from, to, &t))
                if (t < bestT) bestT = t, best = i;
        }
        if (best >= 0) return best;
        for (int i = 0; i < kFlyerInstances; ++i) {
            if (!lifeAtSlot(i).alive()) continue;
            Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
            if (!w.flyerBox(i, &mid, &half)) continue;
            // A BIG ANIMAL IS HIT BY ITS BODY, NOT ITS BOX (user 2026-09-28:
            // "the arrows still seem to just bounce off the bear"). A baked
            // animal's box is every frame of every clip laid over each other --
            // metres of air round the body -- and a shaft that crossed only the
            // air was counted a hit, found no body to stand in, and dropped
            // there: a bounce. So when the box is big, the step must reach one
            // of its voxels; a miss flies on past. The small ones keep the box
            // and its forgiveness, which is what makes a fly hittable at all.
            if (bigBox(half)) {
                const float t0 = hitBox(from, to, mid, half);
                if (t0 < 0.0f || t0 >= bestT) continue;
                float t = 0.0f;
                if (still ? w.flyerSolidAt(i, from) : w.flyerRayBody(i, from, to, &t))
                    if (t < bestT) bestT = t, best = i;
                continue;
            }
            const Vec3 grown{half.x + kAimForgiveM, half.y + kAimForgiveM,
                             half.z + kAimForgiveM};
            const float t = hitBox(from, to, mid, grown);
            if (t < 0.0f || t >= bestT) continue;   // the first thing it reaches
            bestT = t;
            best = i;
        }
        if (best >= 0) return best;
        // ...AND A SHAFT THAT GRAZED ONE -- the crosshair's second pass, at a
        // fixed slack: an arrow is its own line and has no distance to scale by.
        const float sx = to.x - from.x, sy = to.y - from.y, sz = to.z - from.z;
        const float len = std::sqrt(sx * sx + sy * sy + sz * sz);
        if (len < 1e-4f) return -1;
        const Vec3 dir{sx / len, sy / len, sz / len};
        float bestM = kNearMissM;
        for (int i = 0; i < kFlyerInstances; ++i) {
            if (!lifeAtSlot(i).alive()) continue;
            Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
            if (!w.flyerBox(i, &mid, &half)) continue;
            if (bigBox(half)) continue;   // by its body -- see above
            const float miss = missBox(from, dir, len, mid, half, nullptr);
            if (miss < bestM) bestM = miss, best = i;
        }
        return best;
    }

    // A shaft that is simply AT a point -- the same question with no travel in
    // it, kept because --kill-test and the level's own probes ask it that way.
    int at(const World &w, const Vec3 &p) const { return along(w, p, p); }

    // -----------------------------------------------------------------------
    // A BLOW LANDS.
    //
    // Returns what happened, so the caller can throw the sparks, the smoke and
    // the meat without this file having to know about any of them. v1 puts the
    // sparks, the sound and the spook ABOVE its own wound/kill split for
    // exactly that reason -- every blow that lands does those, whatever it does
    // to the animal.
    // -----------------------------------------------------------------------
    struct Blow {
        int slot = -1;
        bool landed = false;
        bool killed = false;
        Vec3 at{0.0f, 0.0f, 0.0f};
        LifeKind kind{};
        int hits = 0;
        int needed = 0;
    };

    // HOW MANY RIFLE ROUNDS a kind takes -- one for everything but the big game.
    static int roundsToKill(const char *name) {
        if (!name) return 1;
        auto is = [name](const char *n) { return std::strcmp(name, n) == 0; };
        if (is("moose") || is("bear") || is("polar bear")) return 3;
        if (is("deer") || is("buck") || is("camel") || is("elk")) return 2;   // (the camel: user 2026-09-30, "2 shots to kill")
        // the tropics' fighters (user 2026-10-04: "make the wild boars, make the
        // panther and jaguar all 2 shot")
        if (is("wild boar") || is("jaguar") || is("panther")) return 2;
        // ...and the gorillas (user 2026-10-04: "make the gorillas take 2 shots to kill")
        if (is("gorilla") || is("silverback")) return 2;
        return 1;
    }

    Blow strike(const World &w, int slot, const LifeKind &kind, bool oneBlow, double nowMs, bool arrow = false,
                bool certain = false) {
        Blow b;
        b.slot = slot;
        b.kind = kind;
        if (slot < 0 || !kind.alive()) return b;
        Vec3 at{0.0f, 0.0f, 0.0f};
        float r = 0.0f;
        if (!w.flyerAt(slot, &at, &r)) return b;
        Wound &q = wound(slot);
        if (q.dying) return b;   // already flashing its way out -- v1's own guard
        b.landed = true;
        b.at = at;
        q.lastAt = at;
        // THE FLASH IS ON EVERY HIT, not just the first. v1: "gating this to
        // the first one made hits two and three look like misses."
        q.flashT0 = nowMs;
        // (oneBlow without `arrow` is the axe -- see App::strikeLife)
        // A RIFLE ROUND KILLS IN ONE -- see App::arrowKill -- EXCEPT THE BIG GAME
        // (user 2026-09-30: "make the moose 3 shot to kill. not 1. make a bear 3
        // shot to kill. make a deer 2 shot to kill"; the bear was 2 since
        // 2026-09-29). A buck is a deer; the cub is still one. See roundsToKill.
        const int need = certain ? roundsToKill(kind.name)
                         : (arrow && kind.arrows > 0)   ? kind.arrows
                         : (oneBlow && !arrow && kind.axe > 0) ? kind.axe
                         : kind.tough > 0 ? (oneBlow ? (kind.tough + 1) / 2 : kind.tough)
                         : (oneBlow || kind.frail) ? 1 : kHitsToKill;
        q.hits += 1;
        b.hits = q.hits;
        b.needed = need;
        if (q.hits < need) return b;   // wounded, not dead
        q.dying = true;
        b.killed = true;
        return b;
    }

    // The flash is over and the slot is free again. Called once the kill has
    // been carried out, so a recycled slot starts clean.
    void clear(int slot) {
        if (slot < 0 || slot >= kFlyerInstances) return;
        w_[size_t(slot)] = Wound{};
    }

    // -----------------------------------------------------------------------
    // ...AND THE RED, PUBLISHED EVERY FRAME.
    //
    // v1's own fade: twelve phases over HURT_MS, stepped rather than smooth.
    // The write is one float per wounded slot and nothing at all for the rest,
    // so a world where nothing has been hit costs one compare per slot.
    // -----------------------------------------------------------------------
    void publish(World &world, double nowMs) {
        for (int i = 0; i < kFlyerInstances; ++i) {
            Wound &q = w_[size_t(i)];
            if (q.flashT0 < -1e8) continue;
            const double e = (nowMs - q.flashT0) / kHurtMs;
            if (e < 0.0 || e >= 1.0) {
                world.setFlyerHurt(i, 0.0f);
                q.flashT0 = -1e9;
                continue;
            }
            const int phase = int(e * double(kHurtPhases));
            world.setFlyerHurt(i, 1.0f - float(phase) / float(kHurtPhases));
        }
    }

    bool flashing(int slot) const {
        return slot >= 0 && slot < kFlyerInstances && w_[size_t(slot)].flashT0 > -1e8;
    }
    bool dying(int slot) const {
        return slot >= 0 && slot < kFlyerInstances && w_[size_t(slot)].dying;
    }
    int hitsOn(int slot) const {
        return (slot >= 0 && slot < kFlyerInstances) ? w_[size_t(slot)].hits : 0;
    }

  private:
    Wound &wound(int slot) { return w_[size_t(slot)]; }
    std::vector<Wound> w_ = std::vector<Wound>(size_t(kFlyerInstances));
};

}  // namespace v2
