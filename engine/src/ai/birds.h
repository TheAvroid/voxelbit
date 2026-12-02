// ---------------------------------------------------------------------------
// birds.h -- the songbirds perched in the wood.
//
// Ported from the JS engine's sim/life/stamped.js, which calls this population
// "the sole grid-stamped life": a bird that sits in a crown is not an animal
// that walks there, it is a thing the world places and then animates in one
// spot. That is the whole design over there and it is the whole design here.
//
// ---------------------------------------------------------------------------
// THE ELEVEN FRAMES ARE A QUARTER TURN, AND THAT IS THE ANIMATION.
//
// This is the part that is easy to get wrong, and that engine got it wrong
// twice before it got it right -- the notes it left are worth repeating,
// because both wrong answers look reasonable:
//
//   * It is NOT a spin bolted onto a perched bird. rotate/00..10 is a quarter
//     turn of the body, authored. Playing them is the rotation.
//   * At each cycle boundary the whole model is turned one further quarter, so
//     frame 00 re-seats at the orientation frame 10 finished in. Back to back
//     that is ONE CONTINUOUS ROTATION with no seam -- "thus creating an endless
//     rotation", in the user's own words over there.
//
// Taking the quarter turn for a once-a-second snap and replacing it with a
// fixed facing broke exactly the thing it was doing. So `q` below advances with
// the cycle and is not a facing.
//
// THE REST GOES ON EVERY FRAME, NOT AT THE BOUNDARY. A hold at the hand-off
// froze the bird on frame 10 before each cycle, which is what "the song birds
// are not playing correctly" was. Each pose is held frameMs + kRestMs equally,
// so the rotation steps rather than sweeps and never stalls. 24 fps + 25 ms
// makes a pose 1/15 s and a full revolution 2.93 s.
//
// ---------------------------------------------------------------------------
// ON THE OUTER EDGE, WHICH IS ASKED RATHER THAN ASSUMED.
//
// A perch is found by walking OUTWARD from the trunk along a ray until the
// crown stops answering -- solidColumnTop is false off the footprint or over an
// empty column -- and taking the last column that did. That is the silhouette
// of the tree, by construction, at whatever radius the crown happens to have at
// that height, and it needs no per-species number. A bird on the inside of a
// crown is a bird you cannot see.
//
// ---------------------------------------------------------------------------
// RENDERED LIKE EVERYTHING ELSE.
//
// Same flyer band as the butterflies, so a bird is an instance in the same
// acceleration structure as the terrain, lit by the same path trace, in one
// pass. See kBirdSlots in gpu/world.h for how the band is divided.
// ---------------------------------------------------------------------------
#pragma once

#include <functional>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <future>
#include <vector>

#include "core/vecmath.h"
#include "world/world.h"
#include "player/collide.h"
#include "world/voxelworld.h"
#include "ai/songgen.h"
#include "voxel/vox.h"

namespace v2 {

// The three that go in the pine and birch woods. The fourth the JS engine has,
// the pink bird, is deliberately not here -- it is being kept for the cherry
// forest (user 2026-09-07).
// FOUR SINCE 2026-09-19, and the fourth belongs to one wood.
//
// (user: "create a cherry forest biome ... the difference is the life".)
//
// v1 calls it "the cherry forest's own perched songbird" and gives it the
// cardinal's own eleven-frame rotate strip, so it costs no new geometry rule
// here either -- assets/life/pink_bird/rotate/00-10.vox is the same layout the
// other three ship. What is new is that the species draw is no longer uniform:
// see kBirdWoodSpecies.
// ...AND THE TROPICS' KEEL-BILLED TOUCAN (user 2026-10-01: "also procedurally
// generate a toucan"), LAST: songgen's kToucan, always grown (it has no hand-made
// strip), dealt in the tropics and nowhere else -- the cherry's rule for its pink bird.
// ...AND ITS PARROTS (user 2026-10-02: "procedurally generate me parrots. a red
// macaw, a blue macaw, and a green macaw, and a cockatoo"), after it: songgen's
// kScarletMacaw, kBlueMacaw, kGreenMacaw and kCockatoo, grown like the toucan and
// dealt only in the tropics -- the toucan in half the perched slots, a parrot in
// the other half (see tryPerch).
// ...AND THE RUFOUS-TAILED HUMMINGBIRD (user 2026-10-02: "add a hummingbird"),
// songgen's kHummingbird: a fifth of the parrots' odd slots, a beat too fast to see
// and never a glide (see the beat in step).
// ...AND THE GREAT HORNED OWL (user 2026-10-12: "add a procedurally generated owl ... at night"), songgen's
// kGreatHornedOwl: dealt only at night, in a fifth of the slots (owlSlot), on the streamed map's list.
// ...AND THE WREN (user 2026-11-23: "make a yellow version of the song birds.... and play the yellow version with this
// sound" -- wren.mp3 -- then "call the yellow bird wren. I updated the vox file"): the user's hand-made blue bird turned
// yellow (tools/recolor_songbird.py), then repainted a wren's browns by the user and carried onto every frame
// (tools/paint_frames.py -> life/wren), species 11, last so no index above moves; on the streamed map's list with the
// other songbirds
inline constexpr int kBirdSpecies = 12;
inline constexpr int kBirdWren = 11;
inline constexpr int kBirdToucan = 4;
inline constexpr int kBirdScarletMacaw = 5, kBirdBlueMacaw = 6, kBirdGreenMacaw = 7, kBirdCockatoo = 8;
inline constexpr int kBirdHummingbird = 9;
inline constexpr int kBirdOwl = 10;
inline constexpr bool tropicalBird(int s) { return s >= kBirdToucan && s <= kBirdHummingbird; }
// the name a perched bird answers to -- /locate, the calls, the census
inline const char *birdCensusName(int s) {
    return s == kBirdToucan ? "toucan" : s == kBirdCockatoo ? "cockatoo" : s == kBirdHummingbird ? "hummingbird"
         : s == kBirdOwl ? "owl"
         : tropicalBird(s) ? "macaw"
         // (EACH SONGBIRD ITS OWN SONG -- user 2026-11-20: "the red bird is the cardinal... the black bird is the robin... and
         //  the blue bird is... a blue bird": species 0-2 answer to their own names -- LifeSound's blue bird, robin and
         //  cardinal voices; the pink bird keeps the shared songbird calls)
         : s == 0 ? "blue bird" : s == 1 ? "robin" : s == 2 ? "cardinal" : s == kBirdWren ? "wren" : "songbird";
}
// ...AND HOW MANY OF THEM THE ORDINARY WOODS DEAL. The pink bird is the last
// entry, so a roll over [0, kBirdWoodSpecies) is every bird EXCEPT it, and the
// cherry band asks for it by name. One constant rather than a literal 3, so
// adding a fifth ordinary species is one number.
inline constexpr int kBirdWoodSpecies = 3;
// HOW CLOSE TWO PERCHED BIRDS MAY SIT -- see tryPerch. A crown is a couple of
// metres across at the trunk and the perch walk pushes a bird out along a
// branch, so this is measured from the TRUNK and has to cover the reach: 3 m
// puts one bird in a tree without refusing the tree beside it.
inline constexpr float kBirdOneTreeM = 3.0f;
inline constexpr int kBirdPink = 3;
// rotate/00..10. Eleven, and they are a QUARTER turn -- see the header.
inline constexpr int kBirdFrames = 11;
// ...THE MOST A SPECIES MAY HAVE (user 2026-10-04: "theres 14 total frames on
// the toucan rotating and you only playing 11"): a baked bird plays as many
// rotate/NN.vox as it has (Species::frames, at least kBirdFrames); the eleven
// stay every other bird's.
inline constexpr int kBirdMaxFrames = 22;
// ...AND THE TURNED SONGBIRDS' (songgen::turnFrame), at half the turning speed (user 2026-10-11:
// "halve the rotation speed of the song birds"): twice the eleven, the same 24 fps
inline constexpr int kBirdSlowFrames = 2 * kBirdFrames;
static_assert(kBirdSlowFrames <= kBirdMaxFrames, "the slowed turn fits the species' frame arrays");

// 24 fps as authored, plus a rest on every frame. Both numbers are the JS
// engine's, and the rest is the difference between a bird that steps round and
// one that sweeps like a turntable.
inline constexpr float kBirdFrameMs = 1000.0f / 24.0f;
// NO REST since 2026-10-11 (user: "are the song birds moving at 24 fps? if not, make it so"): the
// 25 ms rest made every pose 1/15 s -- the perched turn ran at 15 fps. Now 24 fps, a full turn 1.83 s.
inline constexpr float kBirdRestMs = 0.0f;
inline constexpr float kBirdStepMs = kBirdFrameMs + kBirdRestMs;

// -----------------------------------------------------------------------
// THREE RADII, AND ONE USED TO DO ALL THREE JOBS.
//
// Reported 2026-09-13: "the birds are disappearing when out of distance, then
// reappearing in a different spot ... the song birds are also flickering".
// Both symptoms are this one number, which was 42 m and meant, at once:
//
//   * how far out trees are GATHERED,
//   * how far a bird may be before it is given up,
//   * and therefore how far a new perch may be taken.
//
// A bird forty-two metres away is perfectly visible -- that is inside the
// nearest half-dozen trees -- so the recycle happened in plain sight. Worse,
// the gather runs twice a second while `stillPerched` was consulted every
// frame, so a tree that had merely dropped out of a STALE list read as a tree
// that had been felled, and the bird let go of a branch that was still there.
//
// Split, they can each be right:
//
//   PLACE   where a NEW perch may be taken. Near you, or the flock spreads
//           itself over the whole gather and the wood next to you is empty.
//   DROP    how far a bird may get before it is recycled. Far enough that it
//           is a couple of pixels when it happens.
//   GATHER  wider than DROP, so a live bird's own tree is ALWAYS in the list
//           and "is my branch still there" is a question we have the data to
//           answer. This is the one that was really broken.
// -----------------------------------------------------------------------
// -- WIDENED 42 -> 66, BECAUSE ONE BIRD TO A TREE NEEDS TREES ----------
//
// (user 2026-09-19: "even and spread them out among the trees".)
//
// A candidate has to be inside this AND outside the 30 m birth floor, so what
// tryPerch actually draws from is an ANNULUS -- and at 42 that annulus holds
// about seventeen tall crowns. Ninety-six slots over seventeen trees is how
// the flock ended up five to a crown, and the occupancy test alone would have
// turned that into seventeen birds and eighty empty slots.
//
// 66 m roughly triples the annulus (66^2 - 30^2 against 42^2 - 30^2), so the
// slots have somewhere to go. Still well inside kBirdKeepM, so nothing is
// placed that is about to be recycled.
inline constexpr float kBirdPlaceM = 66.0f;
inline constexpr float kBirdDropM = 100.0f;
inline constexpr float kBirdKeepM = 115.0f;   // the GATHER -- see above
// ...and no two closer than this, or two models intersect on one branch.
inline constexpr float kBirdSepM = 1.2f;
// A tree has to be at least this tall to be worth perching in -- below it we
// are talking about a bush, and a bird standing in undergrowth does not read as
// perched. That engine refuses its own bush tier for the same reason.
inline constexpr float kBirdMinTreeM = 4.0f;
// The band of the tree a perch may be taken from, as a fraction of its height.
// Not the very top: a bird on the spire of a pine looks stuck on rather than
// sitting in it.
inline constexpr float kBirdLoFrac = 0.45f, kBirdHiFrac = 0.86f;

// -- WHICH FRAMES LEAVE THE BRANCH ------------------------------------------
//
// The JS engine's CARD_OFF, verbatim:
//
//     const CARD_OFF = { '04.vox': [0, 1, 0], '05.vox': [0, 1, 0] };
//     // baked per-frame alignment (user's copy-changes) -- same table the
//     // editor uses
//
// Two frames of the eleven sit one voxel higher; the other nine stand on the
// perch. That is the whole of the hop, and it is DATA rather than something to
// be inferred -- which matters, because it cannot be inferred: MagicaVoxel
// crops each frame to its own content, so the .vox files carry no shared origin
// and no nTRN offsets at all. I went looking for the lift in the art and it is
// not there; it is here, in a table someone typed while watching it play.
//
// buildBirdPoses applies it as `((p >> 16) & 255) + o[1]` -- model height plus
// the offset -- and takes only o[1], with its own note that "ox/oz are 0".
inline constexpr int kBirdLift[kBirdFrames] = {0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0};

// ---------------------------------------------------------------------------
class Birds {
  public:
    bool ready() const { return ready_; }
    // THE ASSET EDITOR'S LOOK AT A SPECIES (asseteditor.bat, user 2026-11-18: "put all the song birds in one slot"): the
    // models the field wears -- the perched cycle (the hummingbird's body repainted for the blue bird, robin and cardinal
    // by default) and the first heading's flight poses -- and the draw scale. Read only; the models stay the field's.
    int deckPerched(int s) const { return (s >= 0 && s < kBirdSpecies && species_[s].ok) ? species_[s].frames : 0; }
    int deckPerchedModel(int s, int f, int *bx, int *by, int *bz) const {
        const Species &sp = species_[s];
        *bx = sp.bx[f], *by = sp.by[f], *bz = sp.bz[f];
        return sp.model[f];
    }
    int deckAir(int s) const { return (s >= 0 && s < kBirdSpecies && species_[s].ok && species_[s].airYaws > 0) ? songgen::kAirFrames : 0; }
    int deckAirModel(int s, int f, int *bx, int *by, int *bz) const {
        const Species &sp = species_[s];
        *bx = sp.abx[0], *by = sp.aby[0], *bz = sp.abz[0];
        return sp.air[0][f];
    }
    float deckScale(int s) const { return (s <= 3 || s == kBirdWren) ? drawScale_ : 1.0f; }
    static const char *deckName(int s) {
        static const char *kN[kBirdSpecies] = {"blue bird", "robin", "cardinal", "pink bird", "toucan", "scarlet macaw",
                                               "blue macaw", "green macaw", "cockatoo", "hummingbird", "owl", "wren"};
        return (s >= 0 && s < kBirdSpecies) ? kN[s] : "?";
    }
    float drawScale_ = 1.0f;   // see init: the songbirds' voxel over VOXEL_M
    int count() const {
        int n = 0;
        for (const Bird &b : birds_)
            if (b.live) ++n;
        return n;
    }

    // -----------------------------------------------------------------------
    // Three species, eleven frames each, all registered as flyer models.
    //
    // A species that fails to load is SKIPPED rather than fatal, exactly as a
    // butterfly colour is: two songbirds in the wood is a smaller loss than no
    // wood at all.
    // -----------------------------------------------------------------------
    bool init(World &world, const std::string &dir);

    // -- THE TOUCAN ON THE ASSET EDITOR'S DECK (user 2026-10-04) -------------
    // Its eleven perched frames, for Bunnies::setToucanStrip -- the deck draws
    // the very models the wild ones play.
    struct PerchFrame { int model, sx, sy, sz; };
    std::vector<PerchFrame> toucanPerchFrames() const {
        std::vector<PerchFrame> out;
        const Species &sp = species_[kBirdToucan];
        if (!sp.ok) return out;
        for (int f = 0; f < sp.frames; ++f) out.push_back({sp.model[f], sp.bx[f], sp.by[f], sp.bz[f]});
        return out;
    }
    // ...and the bake the deck exports (bunnies.h kToucanPerchBake), read back
    // by every perched toucan: rows {src, ox, oy, oz, yaw, pitch}, as BunnyBake
    void setToucanBake(const int (*rows)[6], int n) {
        toucanBakeN_ = mini(n, kBirdMaxFrames);
        for (int i = 0; i < toucanBakeN_; ++i)
            for (int j = 0; j < 6; ++j) toucanBake_[i][j] = rows[i][j];
    }

    // -----------------------------------------------------------------------
    // Retire what is out of range, fill what is empty, and step the clock.
    //
    // `trees` is whatever the caller had to gather anyway for collision -- this
    // deliberately does not reach for the world itself, so the perch search
    // reads the same solids the player is walking into and the two cannot
    // disagree about which trees exist.
    // -----------------------------------------------------------------------
    std::vector<uint8_t> youngTree_;   // per tree model: young -- see tryPerch
    // A LOUD THING HAPPENED AT `at` (user 2026-09-30, point 4: "chain
    // reactions" -- a gunshot, a tree coming down): every perched bird inside
    // `radiusM` takes off away from it on the next update, as it would from you.
    // -- ON THE GROUND AS WELL AS IN THE CROWNS (user 2026-09-30, point 2:
    //    "life at eye level -- ground-foraging birds") -----------------------
    // Set by the app: the floor the animals walk on and its one test for
    // water. Left empty (the offline census, the tests) no bird goes down.
    std::function<float(float, float)> ground;
    std::function<bool(float, float)> wet;
    // ...AND NONE IN THE DESERT (user 2026-10-24: "remove the song birds and butterflies from the desert in the east"):
    // set by the app on the streamed map -- true where the ground is the Sonoran desert (ForestApp::lifeWood). Empty: none.
    std::function<bool(float, float)> barren;

    // WHERE A BIRD WAS FLUSHED since the last ask (a scared take-off) -- the app plays its wings there (LifeVoices::wingsAt)
    std::vector<Vec3> takeFlushes() {
        std::vector<Vec3> r;
        r.swap(flushes_);
        return r;
    }
    void startle(const Vec3 &at, float radiusM) {
        startleAt_ = at;
        startleR_ = radiusM;
        startleT_ = 0.4f;
    }

    // EVERY ANIMATION AT 24 FPS (user 2026-10-11: "I want all animations running at 24 fps for the
    // song birds"): update banks the frame's time and runs step() in whole 1/24 s ticks, so a bird's
    // flight, its turns, its hops and its poses all move together 24 times a second and hold still
    // between -- publish shows the last tick's state every rendered frame.
    void update(float dt, const std::vector<Solid> &trees, const Vec3 &player);
    void step(float dt, const std::vector<Solid> &trees, const Vec3 &player);
    static constexpr float kBirdTickS = 1.0f / 24.0f;
    float tickAcc_ = 0.0f;


    // -----------------------------------------------------------------------

    // -----------------------------------------------------------------------
    // EVERY LIVE MEMBER, FOR --clip-test. See LifeAt in scene/collide.h.
    //
    // Appends rather than assigns: the check wants every population in one
    // list, and a population that clears the vector is a population that hides
    // the eight before it.
    // -----------------------------------------------------------------------
    void livePoints(std::vector<LifeAt> *out) const {
        // FLAGGED inTree, and that flag is the whole reason this population is
        // in the check at all rather than left out of it. A perched songbird is
        // sitting on a branch inside a crown, so it reads as clipping and is
        // not -- leaving it out would be the same answer with nothing checking
        // that it is still the reason.
        for (const Bird &b : birds_)
            if (b.live && !b.staged)
                out->push_back({b.p, birdCensusName(b.species), 0.12f, b.mode == kPerched, false});
    }

    void publish(World &world) const;

    // -----------------------------------------------------------------------
    // ONE CARDINAL ON THE EDITOR'S DECK.
    //
    // Everything else is cleared, because the stage is not the wood -- there
    // are no trees on it and nothing should be left perched in mid air from
    // wherever you pressed U. The bird is placed rather than perched: tryPerch
    // looks for a crown to sit on and there is not one, which is correct
    // behaviour in a place with no trees and exactly why the editor has to put
    // its own subject down by hand.
    //
    // It keeps its clock, so it turns on the deck the same way it turns on a
    // branch -- which is the point of looking at it here.
    // -----------------------------------------------------------------------
    void stageOne(const Vec3 &at) {
        if (!ready_) return;
        for (Bird &b : birds_) b = Bird{};
        // The cardinal is species 2 -- see kNames in init. Falls back to
        // whichever loaded, so a missing asset shows a bird rather than none.
        int sp = 2;
        for (int k = 0; k < kBirdSpecies && !species_[size_t(sp)].ok; ++k)
            sp = (sp + 1) % kBirdSpecies;
        if (!species_[size_t(sp)].ok) return;
        Bird &b = birds_[0];
        b.live = true;
        b.species = sp;
        b.p = Vec3(roundf(at.x / VOXEL_M) * VOXEL_M, roundf(at.y / VOXEL_M) * VOXEL_M,
                   roundf(at.z / VOXEL_M) * VOXEL_M);
        b.phase = 0.0f;
        b.started = false;
        b.staged = true;
    }

    // BACK TO THE WOOD. The flag has to go or the bird keeps its exemption
    // among real trees, where the branch test is the thing that stops it
    // hanging in the air over a stump.
    void unstage() {
        for (Bird &b : birds_) {
            b.staged = false;
            b.live = false;   // ...and it re-perches on the first tree it finds
        }
    }

    // Where one is, for a scripted shot to aim at. A perched bird is a small
    // thing high in a crown and finding one by eye in a 3820-wide frame is not
    // a verification method.
    bool nth(int n, Vec3 *out) const {
        for (const Bird &b : birds_) {
            if (!b.live) continue;
            if (n-- > 0) continue;
            *out = b.p;
            return true;
        }
        return false;
    }

    // ...AND THE NEAREST ONE, which is what /locate needs and nth(0) is not:
    // nth walks the slots in index order, and a slot's index says nothing
    // about where its bird ended up perching.
    //
    // XZ ONLY, and here that is a decision rather than a shortcut. A perched
    // songbird sits ten metres up a trunk, so counting the height in would
    // rank the bird directly overhead behind one twice as far off across the
    // clearing -- and the question /locate asks is which one you walk to.
    bool nearest(const Vec3 &p, Vec3 *at, float *dist) const { return nearestOf(-1, p, at, dist); }
    // ONE SPECIES FOR EVERY PERCH (Lake Tahoe, 2026-10-10, user: "import the humming bird
    // as well"): the streamed world deals only this bird, wherever it perches; -1 = the
    // wood's own rules
    // ...AND A SECOND (2026-10-10, user: "put the cardinal on the field"): its own
    // quarter of the slots beside the first's -- see tryPerch
    // ...AND UP TO FOUR (2026-10-11, user: "import the hand crafted song birds from v1.6. the
    // cardinal, the robin, and the blue bird"): a quarter of the slots each, by slot
    // ...AND A FIFTH (2026-11-23, the wren): with it the slots go by fifths
    void setOnlySpecies(int s, int s2 = -1, int s3 = -1, int s4 = -1, int s5 = -1) {
        onlySpecies_ = s, onlySpecies2_ = s2, onlySpecies3_ = s3, onlySpecies4_ = s4, onlySpecies5_ = s5;
    }
    // THE OWLS (user 2026-10-12): on the streamed map's list, a fifth of the perched slots (owlSlot) are an
    // owl's AT NIGHT and their songbird's by day. A slot holding the wrong one for the hour is recycled once
    // it is out past kOwlSwapM, so nothing changes under the player's eyes. `night` is set by the app.
    bool owls = false, night = false;
    static constexpr float kOwlSwapM = 30.0f;
    // ...A TENTH since 2026-10-17 (user: "make the owls 50% more rare") -- was a fifth
    static bool owlSlot(uint32_t i) { return hashU32(i * 2654435761u, 0x0771u) % 10u == 0u; }
    int onlySpecies_ = -1, onlySpecies2_ = -1, onlySpecies3_ = -1, onlySpecies4_ = -1, onlySpecies5_ = -1;
    // the species in slot i (0 if none) -- see App::lifeKindAt
    int speciesAt(int i) const { return (i >= 0 && size_t(i) < birds_.size()) ? birds_[size_t(i)].species : 0; }
    // ...of any of [lo, hi] -- /locate macaw (all three)
    bool nearestIn(int lo, int hi, const Vec3 &p, Vec3 *at, float *dist) const {
        float best = 1e30f;
        bool got = false;
        for (int sp = lo; sp <= hi; ++sp) {
            Vec3 a;
            float d = 0.0f;
            if (nearestOf(sp, p, &a, &d) && d < best) best = d, *at = a, got = true;
        }
        if (got) *dist = best;
        return got;
    }
    // ...of one species only (-1: any) -- /locate toucan
    bool nearestOf(int species, const Vec3 &p, Vec3 *at, float *dist) const {
        float best = 1e30f;
        for (const Bird &b : birds_) {
            if (!b.live || (species >= 0 && b.species != species)) continue;
            const float dx = b.p.x - p.x, dz = b.p.z - p.z;
            const float d = dx * dx + dz * dz;
            if (d >= best) continue;
            best = d;
            if (at) *at = b.p;
        }
        if (best > 1e29f) return false;
        if (dist) *dist = sqrtf(best);
        return true;
    }

    // -----------------------------------------------------------------------
    // THAT ONE IS DEAD -- the population's half of a kill.
    //
    // (user 2026-09-14: "when killing life, the life breaks apart into multiple
    // pieces".) render/lifehit.h owns the blow, the flash and the carcass; this
    // is the one thing it cannot do, because whether a member is alive is this
    // file's own business. `i` is the index within THIS population's run of the
    // instance band -- App::killLifeAt does the arithmetic.
    //
    // THE SLOT IS FREED, NOT BLANKED. Retiring it is what every other escape in
    // this file does, and the spawner refills it wherever it likes next -- v1
    // goes further and marks the slot slain for the session, which needs a
    // notion of a population roster this engine does not have.
    // -----------------------------------------------------------------------
    // HELD WHERE IT DIED -- see KillHold in core/noise.h. The empty slot used
    // to be re-perched on the very next update.
    bool killSlot(int i) {
        if (i < 0 || size_t(i) >= birds_.size() || !birds_[size_t(i)].live) return false;
        hold_.hold(i, birds_[size_t(i)].p.x, birds_[size_t(i)].p.z);
        birds_[size_t(i)] = Bird{};
        return true;
    }

  private:
    BirthGate birth_;
    KillHold hold_;

    struct Species {
        bool ok = false;
        int model[kBirdMaxFrames] = {-1};
        int frames = kBirdFrames;   // the perched cycle's length -- see kBirdMaxFrames
        // the flight poses, [heading][pose] -- see songgen::airFrame: four
        // re-sampled headings in the 1 cm build, one otherwise
        int air[songgen::kGridYaws][songgen::kAirFrames] = {};
        int abx[songgen::kGridYaws] = {}, aby[songgen::kGridYaws] = {}, abz[songgen::kGridYaws] = {};
        int airYaws = 0;
        // PER FRAME, because a quarter turn turns the footprint with it.
        int bx[kBirdMaxFrames] = {0}, by[kBirdMaxFrames] = {0}, bz[kBirdMaxFrames] = {0};
        // how far below its feet the perched grid begins, metres (songgen::perchDrop)
        float drop = 0.0f;
        // THE HOP IS IN THE ART: its frames share one grid and rise in it (the
        // user's toucan, tools/import_toucan.py) -- kBirdLift is not added
        bool ownHop = false;
        int liftDiv = 1;   // frames a kBirdLift entry spans (2 for the slowed turn -- kBirdSlowFrames)
    };
    struct Bird {
        bool live = false;
        int species = 0;
        Vec3 p{0, 0, 0};
        // WHICH TRUNK IT IS SITTING IN, not where it ended up sitting -- see
        // the occupancy test in tryPerch. The perch walk pushes a bird out
        // along a branch by up to the model's own diagonal, so its position is
        // not a reliable way to say which tree it is in: the first version of
        // that test compared p against the candidate trunk and let a second
        // bird into a tree whose occupant had simply walked a few metres out.
        float tx = 0.0f, tz = 0.0f;
        float phase = 0.0f;    // ...and where in the cycle it is, so a wood does not pulse as one
        // The animation clock.s output -- see tick().
        // Placed on the editor's deck rather than perched in a wood -- see the
        // exemption in update(). Cleared by unstage() on the way back out.
        bool staged = false;
        int fi = 0, q = 0, fiWas = 0;
        float dth = 0.0f;      // radians turned since the last rendered frame
        bool started = false;  // ...so the first frame does not report a step
        // -- IN THE AIR (see flyTick) -------------------------------------
        int mode = 0;          // kPerched, kTakeoff, kCruise, kLanding
        Vec3 v{0, 0, 0};       // velocity, m/s
        float th = 0.0f;       // heading: forward is (sin th, cos th), the flock's convention
        float modeT = 0.0f, clk = 0.0f;
        // MOMENTUM (user 2026-10-02): the speed it is flying at, which changes at an
        // acceleration rather than at once -- see flyTick; and the clock of its
        // search for somewhere to land when it took off with none
        float spd = 0.0f, seekT = 0.0f;
        float leaveT = -1.0f;  // seconds until it thinks about leaving on its own (<0: not yet dealt)
        bool hasDest = false;  // a perch to land on; false: flying away for good
        bool onGround = false, destGround = false;   // foraging under the crown -- see kBirdGroundP
        Vec3 dest{0, 0, 0};
        float dtx = 0.0f, dtz = 0.0f;
        Vec3 away{0, 0, 0};
        int airFrame = 0;
    };
    enum : int { kPerched = 0, kTakeoff, kCruise, kLanding };
    std::vector<Vec3> flushes_;   // see takeFlushes

    // -----------------------------------------------------------------------
    // WHERE IT IS IN ITS TURN, and HOW FAR IT TURNED TO GET THERE.
    //
    // The frame index and the quarter both come off one clock so they cannot
    // drift apart -- that is what makes the hand-off seamless, since the instant
    // the frame wraps to 0 the quarter has advanced and put the model where
    // frame 10 left it.
    //
    // THE STEP IS MEASURED, NOT ASSUMED, and it is what the motion vector needs.
    // The total turn is continuous by construction: a quarter per cycle, and the
    // eleven frames divide it, so one frame step is 90/11 = 8.2 degrees. It is
    // reported only on the frames where the index actually CHANGED -- ten of
    // every eleven rendered frames the bird is holding a pose and has moved by
    // nothing at all, and saying otherwise would smear a stationary bird.
    //
    // The sign follows from continuity. At the wrap the quarter steps by -90 and
    // the frame index drops by ten, so 11 * step = -90: the bird turns the
    // negative way, 8.2 degrees at a time.
    // -----------------------------------------------------------------------
    // THE FLIGHT, all of it procedural (user 2026-09-29: "program the song
    // birds to be able to land on trees and perch, and perched birds can leave
    // the trees and fly away ... all procedurally generated animations").
    //
    //   TAKE-OFF  half a second of fast beats, up and AWAY -- from you if you
    //             startled it, else any way it pleases.
    //   CRUISE    a songbird's BOUNDING flight: a burst of beats, then the wings
    //             folded for a dip (songgen's glide pose), toward a perch in
    //             another tree found for it at take-off; flying a little high and
    //             coming down to it.
    //   LANDING   the last few metres: slowing, the beats slower, then the FLARE
    //             (wings high, feet down) and it settles onto the branch -- where
    //             the perched strip takes over.
    // No perch to go to: it flies away for good and its slot is dealt again out
    // of sight, as every recycle is.
    // -----------------------------------------------------------------------
    static constexpr float kScareM = 7.0f;       // a bird you walk up to goes
    // OFF (user 2026-09-30: "get the song birds off the ground and keep them in
    // the trees"): no perch is taken on the ground any more, so every bird sits
    // and lands in a crown. The foraging code stays, at 0 -- it was 0.3.
    static constexpr float kBirdGroundP = 0.0f;  // of perches taken on the ground -- see `ground`
    static constexpr float kCruiseMps = 7.0f;
    // MOMENTUM (2026-10-02): how fast a bird in the air gains and sheds speed, m/s^2
    static constexpr float kBirdAccel = 4.5f, kBirdDecel = 5.0f, kGlideBleed = 0.8f;
    // THE BOUND: a glide of kGlideShare of every kGlideCycle seconds (user 2026-10-02:
    // "75% of the time it should be flapping wings. 25% should be gliding" -- it was
    // 0.45 s of every 1.1, 41%)
    static constexpr float kGlideCycle = 1.6f, kGlideShare = 0.25f;
    static constexpr float kLandM = 4.0f;        // where the landing begins
    void takeOff(Bird *b, const std::vector<Solid> &trees, const Vec3 &player, uint32_t salt, bool scared);

    // A PERCH TO FLY TO, looked for round `centre`: eight tries (one tryPerch rolls
    // twenty trees out of the whole gather and keeps only those near the centre),
    // never its own tree, never close to you, and in its own kind of wood.
    bool seekPerch(Bird *b, const std::vector<Solid> &trees, const Vec3 &centre, const Vec3 &player, uint32_t salt);

    void flyTick(Bird *b, float dt, const std::vector<Solid> &trees, const Vec3 &player, uint32_t salt);

    // A BIRD IN THE AIR, DRAWN -- the flock's placement, feet (the pose's own
    // origin) on the bird's point. In the 1 cm build it never leaves the grid:
    // heading quantised to 16, the sub-quarter part baked into the model, the
    // rest an exact quarter turn, translation snapped (see songgen::gridLock).
    void putAir(World &world, int slot, const Bird &b) const;

    void tick(Bird *b) {
        const int nf = maxi(1, species_[size_t(b->species)].frames);
        const double cyc = double(nf) * double(kBirdStepMs);
        const double t = fmod(nowMs_ + b->phase, cyc);
        const int fi = mini(nf - 1, int(t / double(kBirdStepMs)));
        const int q = (-(int(floor((nowMs_ + b->phase) / cyc)) % 4)) & 3;
        int steps = fi - b->fiWas;
        if (steps < 0) steps += nf;   // it wrapped
        b->dth = (b->started && steps > 0)
                     ? -float(steps) * 1.5707963f / float(nf)
                     : 0.0f;
        b->fi = fi;
        b->q = q;
        b->fiWas = fi;
        b->started = true;
    }

    // Is there still a branch under this bird?
    //
    // Half a metre of tolerance, because the perch was taken from a column top
    // and a crown re-meshed by an axe can lose a voxel without ceasing to be a
    // branch. A dropped tree has no columns at all -- dropSolid clears col --
    // so a bird on a felled tree finds nothing anywhere and lets go.
    bool stillPerched(const Bird &b, const std::vector<Solid> &trees) const {
        // a forager is perched while the ground it stands on is where it was
        if (b.onGround) return ground && fabsf(ground(b.p.x, b.p.z) - b.p.y) < 0.35f;
        for (const Solid &s : trees) {
            if (!s.col || s.standable) continue;
            float y = 0.0f;
            if (!solidColumnTop(s, b.p.x, b.p.z, VOXEL_M, &y)) continue;
            if (fabsf(y - b.p.y) < 0.5f) return true;
        }
        return false;
    }

    // -----------------------------------------------------------------------
    // Find one perch on the OUTER EDGE of a crown.
    //
    // Walk outward along a ray from the trunk until the crown stops answering,
    // and take the last column that did. `solidColumnTop` is false off the
    // footprint or over an empty column, so the last true IS the silhouette --
    // no per-species radius, and it follows whatever shape the crown has at
    // that height.
    // -----------------------------------------------------------------------
  public:
    // -- HOW SPREAD OUT THE PERCHED FLOCK IS -----------------------------
    //
    // (user 2026-09-19: "they are all in one tree and not in any others".)
    //
    // THE CLOSEST PAIR IS THE MEASUREMENT, because "all in one tree" is a pair
    // statement: a wood with two birds in one crown has a closest pair under a
    // metre whatever the other six are doing, and an average would hide it.
    // Reported beside the count so the offline census can show both.
    int census(float *closestM, float *meanM) const;

  private:
    void tryPerch(Bird *b, const std::vector<Solid> &trees, const Vec3 &player, uint32_t salt,
                  bool displaced = false);

    std::vector<Bird> birds_;
    Species species_[kBirdSpecies];
    int toucanBake_[kBirdMaxFrames][6] = {};   // see setToucanBake
    int toucanBakeN_ = 0;
    World *world_ = nullptr;   // World outlives every population in it -- see init
    std::string birdDir_;

    // A baked bird: rotate/00..10, flight/00..08, bird.json -- registered as the
    // hand-made strips are (each perched frame on its own box), the flight at
    // one heading. False, and nothing kept, if any piece is missing.
    // `matchTol` 1 keeps the art's colours EXACT (the user's toucan: at the
    // default 28 its black eye snapped onto the plumage's dark grey 23,23,23).
    static bool loadBakedBird(World &world, const std::string &base, const char *name, Species *out,
                              int matchTol = 1);   // (exact colours, user 2026-11-30)
    const VoxelTerrain *terrain_ = nullptr;   // see init -- which wood a perch is in
    double nowMs_ = 0.0;
    int landed_ = 0;   // see V2_BIRD_STATS
    int scared_ = 0;   // ditto: take-offs because you came within kScareM (or a startle)
    Vec3 startleAt_;   // see startle
    float startleR_ = 0.0f, startleT_ = 0.0f;
    int loaded_ = 0;
    bool ready_ = false;
};

}  // namespace v2
