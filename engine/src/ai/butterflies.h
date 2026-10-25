// ---------------------------------------------------------------------------
// butterflies.h -- the flock that crosses the wood.
//
// Ported from the JS engine's flyers: the home grid and the leash in
// src/main/tick-nav.js (flyHome / findFlyHome / FLY_CELL / FLY_LEASH), the
// wander, the obstacle turn and the altitude servo in src/main/tick-creatures.js
// (the kind-0 branch), and the eight-frame flap and its six colours in
// src/assets/held-items.js. The numbers below are that engine's own, converted
// once: its world unit is the voxel and this one's is the metre, at ten voxels
// to it, so every length here is one tenth of the number it is named after.
//
// ---------------------------------------------------------------------------
// THE ONE BIG CHANGE: IT IS IN THE WORLD, NOT OVER IT
//
// The engine this comes from cannot put a butterfly in its scene. Its creatures
// are EMITTED -- a pose and a model id handed to the tracer, DDA-walked in
// camera space at the primary vertex, composited with a lighting model written
// for them (the ITEMN blocks in src/render/wgsl/trace.js and composite.js). A
// surface reached that way exists for exactly one ray: nothing bounces off it,
// nothing is shadowed by it, and no second ray can find it at all.
//
// Here a butterfly is a MODEL IN THE SCENE. Meshed by the same mesher as a
// pine, in a bottom-level structure like a pine's, indexing the same material
// table, placed by an instance transform in the same top-level structure. To
// the tracer it is terrain that happens to have moved since the last frame. So
// it casts a shadow on the needles under it, it picks up the green bounce off
// the canopy it is flying through, and a butterfly crossing a sunbeam is lit by
// the sunbeam -- none of which is a feature that had to be written, because all
// of it is what the wood already does to everything in it.
//
// This is the same move render/helditem.h made for the axe, and the same one
// render/arrows.h made for a shaft in the air; the difference is only that
// there are up to sixty-four of these and they never stop moving.
//
// ---------------------------------------------------------------------------
// ON THE GRID, AND OFF IT
//
// A voxel animation is a set of MODELS, not a rig: the eight flap frames are
// eight little grids, authored on the voxel lattice, and stepping the flap is
// choosing which of eight bottom-level structures the slot points at. That is
// the on-the-grid half, and it is why the wings stay crisp -- every frame is
// exactly the art, never a resampling of it.
//
// The TURN is not on the grid and must not be. Everything else placed in this
// world is rotated by a quarter turn, which is what keeps a voxel silhouette
// aligned to the world's own lattice; a butterfly quantised to four headings
// would fly in ninety-degree steps and skid between them. So its transform
// carries a free turn about Y, and its position is a continuous point rather
// than a lattice one. The tracer needs nothing for this: a free turn about Y is
// still orthonormal, which is the only property the note over the normal
// transform in Trace.cs.slang actually depends on.
//
// The model is meshed at VOXEL_M rather than at one unit per voxel (see
// World::addFlyerModel) so that transform is a turn and a translation and not a
// turn, a translation and a scale.
//
// ---------------------------------------------------------------------------
// THE HOME IS PROCEDURAL, THE BUTTERFLY IS NOT
//
// A butterfly wanders, so it cannot be pinned to a point in the world the way a
// tree is. What IS fixed is its HOME: one deterministic point per 12.8 m cell,
// about half the cells occupied. A slot takes the nearest unclaimed home, the
// insect is loosely leashed to it, and the slot is recycled when the HOME
// leaves range rather than when the insect does.
//
// That is the JS engine's design and its reasoning holds exactly: the meadow
// you walked through has the same butterflies in it when you come back, and
// how many there are is a property of the world rather than of when you
// happened to look.
//
// HOMES ARE TAKEN IN HASH ORDER, NOT NEAREST FIRST, and that engine's note is
// worth repeating because the bug is invisible until it is measured: handing
// the flock the N closest homes packs every one of them into the inner fifth of
// the disc's AREA, and since homes are never re-rolled, standing still freezes
// that fill in place. An arbitrary per-cell key picks uniformly from a
// candidate list that is itself uniform over the disc.
// ---------------------------------------------------------------------------
#pragma once

#include "core/noise.h"
#include "core/vecmath.h"
#include "world/world.h"
#include "player/collide.h"
#include "world/voxelworld.h"
#include "player/player.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace v2 {

// -- the flight, from the kind-0 branch of tick-creatures.js ----------------
// Every one of these is that engine's number over ten: it counts in voxels and
// this counts in metres. They are written as the converted value with the
// original named beside it, so a change there can still be found here.
inline constexpr float kFlyCellM = 12.8f;    // FLY_CELL 128 -- one home per cell
inline constexpr float kFlyInsetM = 1.6f;    // the 16 either side of it
inline constexpr float kFlyLeashM = 8.4f;    // FLY_LEASH 84 -- how far it may drift
inline constexpr float kFlySpeed = 5.6f;     // 56 vox/s
inline constexpr float kFlyThreatM = 3.0f;   // FLY_THREAT_R 30 -- a person this close
inline constexpr float kFlyFleeHold = 1.2f;  // FLY_FLEE_HOLD, seconds
inline constexpr float kFlyFleeMul = 2.0f;   // FLY_FLEE_MULT
inline constexpr float kFlyFloorM = 0.6f;    // gAir + 6, the hard floor under it
inline constexpr float kFlyGRefFallM = 0.9f; // 9 vox/s -- the ground memory's leak
inline constexpr float kFlyClimbM = 3.4f;    // 34 vox/s -- floors are approached, not snapped
inline constexpr float kFlyUpCapM = 3.0f;    // 30 vox/s
inline constexpr float kFlyDownCapM = 2.6f;  // 26 vox/s
// -- HOW FAR AHEAD IT LOOKS, AND WHY 1.3 WAS NOT FAR ENOUGH ----------------
//
// (user 2026-09-14: "they are ramming into trees endlessly.")
//
// 1.3 m is v1's la5, and at v1's speed it was most of a second of warning. Here
// it is 0.23 s: the butterfly flies at 5.6 m/s, decides at 15 Hz, and eases its
// turn in over about a tenth of a second on purpose -- so by the time the bank
// has any authority the trunk is already inside the look. It would refuse the
// step (see flySlide) and then press against the bark while its heading came
// round, which is exactly what "ramming into trees" looks like.
//
// A TIME, NOT A DISTANCE. What a flyer needs is a fixed number of SECONDS of
// warning, so a chase at 1.5x speed sees proportionally further -- see lookM().
// 0.55 s is a little over twice the old warning at cruise and about three turn
// time-constants, which is enough for the ease to finish rather than start.
inline constexpr float kFlyLookSec = 0.55f;
inline constexpr float kFlyLookMinM = 1.3f;  // la5 13 -- and still the floor
inline constexpr float kFlyLookM = 1.3f;     // the GATHER radius; see the update loop
// How far off its own centre a butterfly is probed -- see solidsTouch. Its
// wings are the widest part of it and they are about 40 cm across.
inline constexpr float kFlyBodyR = 0.2f;
// ...and how big a thing it goes OVER rather than round -- see solidsFloor.
// Its cruise is 2.0 m and its band is 2.4 deep, so four metres is a stone it
// would fly over and anything taller is scenery it goes round.
inline constexpr float kFlyRiseM = 4.0f;
inline constexpr float kFlyFadeSec = 0.7f;   // grow in over 0.7 s rather than pop
inline constexpr float kFlyFadeMin = 0.12f;  // ...from this much of full size

// ---------------------------------------------------------------------------
// HOW HIGH IT FLIES, AND THIS IS THE ONE PLACE THE PORT DEPARTS FROM v1.
//
// That engine flies every butterfly at gRef + 12 voxels and that is the whole
// of its altitude: one line, the same line for all of them, ankle to knee
// height. Ported straight it reads exactly as the user described it on
// 2026-09-07 -- "they seem to just fly at the same height" -- and it does,
// because they do. A flock on one contour is a flock that looks stamped.
//
// So the glide line becomes a BAND, and three numbers make it:
//
//   THE FLOOR OF THE BAND is higher than v1's line. At 1.2 m a butterfly is
//   down in the fern and the litter, behind everything; at 2.0 m it is at eye
//   height, which is where you actually see one.
//
//   ITS OWN SHARE OF THE BAND, drawn once per butterfly and never changed, so
//   no two of them cruise at the same height. This is what breaks the contour.
//
//   AND A SLOW RISE AND FALL on top of that, so a single one is not on a line
//   either. TWO swells rather than one, at rates that do not divide into each
//   other: one sine is a wave you can read the period of after ten seconds of
//   watching, and the sum of two is not.
//
// It stays SMOOTH for free, and that is why it is written as a moving target
// rather than as a write to y. The altitude servo below already eases toward
// the cruise line at 4/s under a rate cap; moving the line slowly is a change
// the servo simply follows. Worst case the two swells peak together at
// 0.60*2*pi/(5.5*0.75) + 0.21*2*pi/(2.3*0.75) = 1.7 m/s, against a 3.0 m/s cap
// -- so the target can never outrun the servo and nothing here becomes a step.
//
// The canopy still has the last word: the same roofed probe that stopped the
// old line easing up into the branches stops this one, and a pine's crown
// starts nine metres up, so a band topping out near five has room under it.
// ---------------------------------------------------------------------------
inline constexpr float kFlyCruiseM = 2.0f;    // the bottom of the band (v1: 1.2)
inline constexpr float kFlyLiftM = 2.4f;      // ...and how much of it is above that
inline constexpr float kFlyBobMinM = 0.25f;   // the swell, at its shallowest
inline constexpr float kFlyBobMaxM = 0.60f;   // ...and at its deepest
inline constexpr float kFlyBobSlowSec = 5.5f; // the long swell's period
inline constexpr float kFlyBobFastSec = 2.3f; // and the short one across it

// -- the flap ---------------------------------------------------------------
// Eight frames at the house rate of 24 fps, desynced per butterfly so a meadow
// of them does not beat as one wing.
inline constexpr int kFlyFrames = 8;
inline constexpr float kFlyFps = 24.0f;

// -- the flock --------------------------------------------------------------
// WHERE THE SLOTS ARE FILLED AND EMPTIED, which is not where the view ends. A
// butterfly is fifty centimetres of animal; past eighty metres it is a pixel,
// and the ring streams out past three hundred. So the flock lives in a disc
// around the player rather than out to the horizon, and the gap between the two
// radii is hysteresis -- without it a home sitting exactly on the line would be
// claimed and dropped on alternate frames.
inline constexpr float kFlyKeepM = 80.0f;
inline constexpr float kFlySpawnM = 76.0f;

// How often one butterfly LOOKS -- probes the ground under it, the trunks ahead
// of it and the leash on it. Its motion is integrated every frame; only the
// decisions run on this clock, and they are spread across frames by slot so the
// whole flock never thinks on the same one.
//
// Fifteen a second is the JS engine's own planning cadence to within a hair
// (NAV_HZ there is ~70 ms), and the reason to keep it slow is not this
// machine's frame budget but the same one that engine gives: a heading eased at
// 9/s cannot act on a decision faster than this anyway, and re-deciding inside
// the ease only adds jitter.
inline constexpr float kFlyThinkSec = 1.0f / 15.0f;

// ---------------------------------------------------------------------------
// AND A QUARTER OF THEM CHASE EACH OTHER, TWO AT A TIME.
//
// The same rule the songbirds got and for the same sentence -- see kSongPairM
// in birdflock.h for the argument. What differs is only what "same species"
// means: a butterfly's species is its COLOUR, so a yellow chases a yellow.
//
// THE LEASH STILL WINS. A chase sets the heading; the home leash overrides it
// and the wood overrides that. So a pair can spiral around each other for as
// long as they like and neither of them ends up in a trunk or eight cells from
// the flower it belongs to -- which is what would happen if a chase were
// allowed to be the outermost authority.
//
// THE DISTANCES ARE SHORT, BUT NOT SHORTER THAN THE FLOCK IS SPARSE. The first
// build used six metres, on the argument that a butterfly is half a metre of
// animal and should not be noticing things across a clearing. It measured ZERO
// chases in a flock of twenty-four, and the reason is arithmetic rather than
// behaviour: there is one home per kFlyCellM, which is 12.8 m, so two
// butterflies are almost never six metres apart -- and they have to be the same
// COLOUR as well, which is another one in six.
//
// Fifteen clears one home cell with room -- and measured TWO chases in
// twenty-four, which is 8% against the quarter that was asked for. Clearing the
// cell is not the bar. THE LATTICE IS ONLY A FIFTH OCCUPIED: the flock claims
// 24 homes out of the ~111 that fall inside the spawn radius, so a 15 m circle
// holds about five cells and only one of them has anybody in it -- and then the
// colour has to match, which is another one in six. About an 18% chance of
// having any eligible partner at all, and one pair is what that gives.
//
// THIRTY. Seventeen cells, three or four of them occupied, so roughly half of
// the flock can find a partner and the quarter-share is actually reachable.
// It is four seconds of flying to close, which is why the chase lasts longer
// below than the songbirds' does -- a chase that expires before it arrives is
// just two butterflies going the same way.
inline constexpr float kFlyPairM = 30.0f;
inline constexpr float kFlyPairDropM = 45.0f;
inline constexpr float kFlyChaseMin = 6.0f, kFlyChaseMax = 14.0f;
inline constexpr float kFlyChaseCool = 5.0f;
inline constexpr float kFlyChaseYaw = 4.2f;
// HOW HARD IT TURNS WHEN SOMETHING ACTUALLY STOPPED IT. Above the 5.0 the
// look-ahead uses, because that one is an anticipation and this one is a
// collision: at 5.6 m/s and 6.5 rad/s the turn radius is 0.86 m, which clears a
// birch trunk in a third of a turn.
inline constexpr float kFlyBlockedOm = 6.5f;
inline constexpr float kFlyChaseSpd = 1.22f;

// ---------------------------------------------------------------------------
// A YELLOW BUTTERFLY, BUILT RATHER THAN AUTHORED.
//
// Straight out of assets/held-items.js, including the reason. That engine has
// six authored colours and a rule the user set on 2026-08-22: pink belongs to
// the cherry blossom and nowhere else -- "make the pink butterfly a yellow one
// instead. remove the pink butterflies in the pine and oak forests." There is
// no yellow/ folder, so the yellow is the PINK SET with its saturated cells
// remapped and its four near-black body cells left alone: same geometry, same
// eight frames, same flap.
//
// v2 HAS A CHERRY WOOD SINCE 2026-09-19, so the rule is a condition again and
// it is v1's: the pink set is built AS WELL, as a seventh colour, and which of
// the two a butterfly wears is decided where it is born. v1 says it in one
// line -- the yellow "appears exactly where a pink would have, and only
// outside the cherry band" -- and that is exactly what this is: the spatial
// hash still deals six colours, and the one that comes up pink is swapped for
// the yellow unless the ground under it is in blossom.
//
// Keyed on SATURATION rather than on the two exact pinks, so a re-authored pink
// still yields a yellow: max - min > 24 is true of every wing cell in the file
// and false of every grey one. The cell's own lightness is carried through so
// the two wing shades stay distinct.
// ---------------------------------------------------------------------------
inline void yellowFromPink(VoxModel *mo) {
    for (auto &c : mo->pal) {
        const int mx = maxi(int(c[0]), maxi(int(c[1]), int(c[2])));
        const int mn = mini(int(c[0]), mini(int(c[1]), int(c[2])));
        if (mx - mn <= 24) continue;  // body grey -- untouched
        const float l = float(mx) / 255.0f;
        c[0] = uint8_t(250.0f * l + 0.5f);
        c[1] = uint8_t(214.0f * l + 0.5f);
        c[2] = uint8_t(86.0f * l + 0.5f);
    }
}

// ...AND A WHITE ONE THE SAME WAY (user 2026-09-29: "instead of a red
// butterfly, make it white"), built from the RED set: every wing cell goes to a
// warm white at its own lightness, lifted so the darkest wing shade is still a
// white and not a grey. The body stays as authored.
inline void whiteFromRed(VoxModel *mo) {
    for (auto &c : mo->pal) {
        const int mx = maxi(int(c[0]), maxi(int(c[1]), int(c[2])));
        const int mn = mini(int(c[0]), mini(int(c[1]), int(c[2])));
        if (mx - mn <= 24) continue;  // body grey -- untouched
        const float l = 0.72f + 0.28f * float(mx) / 255.0f;
        c[0] = uint8_t(246.0f * l + 0.5f);
        c[1] = uint8_t(244.0f * l + 0.5f);
        c[2] = uint8_t(236.0f * l + 0.5f);
    }
}

// ---------------------------------------------------------------------------
class Butterflies {
  public:
    // WHICH INDEX IS WHICH, and they are members because the placement needs
    // them as much as the loader does. kPink is the authored folder's position
    // in kColours; kYellow is the seventh set built out of it. See the note
    // over yellowFromPink: pink belongs to the cherry blossom and nowhere
    // else, and the yellow stands in for it everywhere else.
    static constexpr int kPink = 4;
    static constexpr int kYellow = 6;
    static constexpr int kRed = 1;     // authored; never dealt -- see kWhite
    static constexpr int kWhite = 7;   // built from the red set, see whiteFromRed
    // How many are wanted in the air. Slots past what the world can house
    // simply stay empty; see kFlyerInstances for the ceiling the structure has.
    // The app sets this from Options::butterflies at load (12, halved on
    // request 2026-09-14); this default is what a caller that never asks gets.
    int wanted = 12;
    // ...AND NONE IN THE DESERT (user 2026-10-24: "remove the song birds and butterflies from the desert in the east"):
    // set by the app on the streamed map -- true where the ground is the Sonoran desert (ForestApp::lifeWood). Empty: none.
    std::function<bool(float, float)> barren;
    // Where a butterfly may START being. See kBirthMinM in core/noise.h.
    BirthGate birth_;
    // ...and where one was KILLED. See KillHold, beside it.
    KillHold hold_;

    // -----------------------------------------------------------------------
    // Six colours of eight frames, and a colour is committed WHOLE.
    //
    // The no-orphan-half-sets rule is the JS engine's and the reason is its
    // own: the colours are addressed by index, so a set that loaded five frames
    // and gave up would shift every colour after it and hand the flock a flap
    // that reads off the end of its own strip. Every frame is read before
    // anything is built.
    // -----------------------------------------------------------------------
    bool init(World &world, const std::string &dir);

    bool ready() const { return !colours_.empty(); }

    // -----------------------------------------------------------------------
    // One tick of the flock.
    //
    // dt is the frame's own, and everything continuous -- the heading ease, the
    // travel, the altitude servo, the flap -- runs on it. The probes do not:
    // see kFlyThinkSec.
    // -----------------------------------------------------------------------
    void update(float dt, World &world, const Vec3 &player);


    // -----------------------------------------------------------------------
    // EVERY LIVE MEMBER, FOR --clip-test. See LifeAt in scene/collide.h.
    //
    // Appends rather than assigns: the check wants every population in one
    // list, and a population that clears the vector is a population that hides
    // the eight before it.
    // -----------------------------------------------------------------------
    void livePoints(std::vector<LifeAt> *out) const {
        for (const Fly &b : flies_)
            if (b.live) out->push_back({b.p, "butterfly", kFlyBodyR, false});
    }

    // How many are flying with somebody. The offline report prints it: a
    // proportion is not a thing you can check by looking at one frame.
    int chasing() const {
        int n = 0;
        for (const Fly &b : flies_) n += (b.live && b.chase >= 0) ? 2 : 0;
        return n;
    }

    // -----------------------------------------------------------------------
    // Every slot onto the pipeline, empty ones included -- the band is a fixed
    // size and a slot that has just been vacated has to be told it is empty.
    // -----------------------------------------------------------------------
    void publish(World &world) const;

    // The one nearest a point, if there is one. Written for the offline
    // summary: a still of this wood either has a butterfly in it or it does
    // not, and that is worth one line of the log rather than a hunt through
    // the picture.
    bool nearest(const Vec3 &p, Vec3 *at, float *dist) const {
        float best = 1e30f;
        const Fly *found = nullptr;
        for (const Fly &b : flies_) {
            if (!b.live) continue;
            const float d = lengthSq(b.p - p);
            if (d < best) {
                best = d;
                found = &b;
            }
        }
        if (!found) return false;
        if (at) *at = found->p;
        if (dist) *dist = sqrtf(best);
        return true;
    }

    // How high the flock actually ended up, above the ground under each of
    // them. Reported by the offline render: "they all fly at the same height"
    // is a thing you should be able to READ rather than squint at.
    bool band(float *lo, float *hi) const {
        float a = 1e30f, b = -1e30f;
        for (const Fly &f : flies_) {
            if (!f.live) continue;
            const float h = f.p.y - f.ground;
            a = minf(a, h);
            b = maxf(b, h);
        }
        if (a > b) return false;
        if (lo) *lo = a;
        if (hi) *hi = b;
        return true;
    }

    int flying() const {
        int n = 0;
        for (const Fly &b : flies_)
            if (b.live) ++n;
        return n;
    }
    int colourCount() const { return int(colours_.size()); }
    // HOW MANY OF THE LIVE ONES WEAR EACH COLOUR. For the offline report: the
    // cherry rule is invisible in a render (a butterfly is five voxels at
    // twenty metres) and trivially checkable as a count.
    void census(int *pink, int *yellow, int *other) const {
        int p2 = 0, y = 0, o = 0;
        for (const Fly &b : flies_) {
            if (!b.live) continue;
            if (b.colour == kPink) ++p2;
            else if (b.colour == kYellow) ++y;
            else ++o;
        }
        if (pink) *pink = p2;
        if (yellow) *yellow = y;
        if (other) *other = o;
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
    // HELD WHERE IT DIED -- see KillHold in core/noise.h.
    bool killSlot(int i) {
        if (i < 0 || size_t(i) >= flies_.size() || !flies_[size_t(i)].live) return false;
        hold_.hold(i, flies_[size_t(i)].p.x, flies_[size_t(i)].p.z);
        flies_[size_t(i)] = Fly{};
        return true;
    }

  private:
    // -- one insect ---------------------------------------------------------
    struct Fly {
        bool live = false;
        Vec3 p{0, 0, 0};
        float th = 0.0f;     // heading, radians, 0 = +z
        float om = 0.0f;     // turn rate now
        float omT = 0.0f;    // ...and what it is easing toward
        double tRe = 0.0;    // when the wander may pick a new one
        double think = 0.0;  // when it next probes the world
        float ground = 0.0f; // the terrain under it, from the last probe
        float gRef = 0.0f;   // ground MEMORY: up at once, down slowly
        // ITS OWN HEIGHT, and its own way of drifting through it -- see the
        // note over kFlyCruiseM. Drawn once, at the spawn, and never touched
        // again: a butterfly that re-rolled its altitude would jump.
        float lift = 0.0f;             // its share of the band above the floor
        float bobA = 0.0f, bobB = 0.0f;    // the two swells' amplitudes
        float bobRA = 0.0f, bobRB = 0.0f;  // ...their rates, radians a second
        float bobPA = 0.0f, bobPB = 0.0f;  // ...and where each one starts
        bool roofed = false; // something overhead -- do not ease up into it
        double fleeT = 0.0;  // fleeing until
        float hx = 0.0f, hz = 0.0f;  // its home
        int hcx = 0, hcz = 0;        // ...and the cell that home belongs to
        int colour = 0;
        // -- WHO IT IS AFTER, as an index into flies_, or -1. See kFlyPairM.
        int chase = -1;
        double chaseT = 0.0, pairAt = 0.0;
        float phase = 0.0f;  // frames of flap offset, so the flock is not in step
        // WHICH OF THE EIGHT IT IS WEARING, and which it wore last frame. This
        // is state and not a thing publish() can work out for itself, for the
        // same reason `prev` above is: what the motion vector needs is the
        // DIFFERENCE between two frames, and a const publish that recomputed
        // the pose from the clock would only ever have one of them. Held as a
        // pair here, stepped in fly(), exactly like the position.
        int pose = 0, poseWas = 0;
        float age = 0.0f;    // seconds since it appeared, for the fade
        float dying = -1.0f; // seconds into the fade OUT, or negative
        uint32_t rng = 1u;
    };

    bool isChased(int i) const {
        for (const Fly &b : flies_)
            if (b.live && b.chase == i) return true;
        return false;
    }

    // -----------------------------------------------------------------------
    // Break the finished chases, then start at most one. Identical in shape to
    // BirdFlock::pairUp -- deliberately, because they are answering the same
    // instruction and two different readings of "max 2 together" in one engine
    // would be a bug waiting for somebody to find it.
    // -----------------------------------------------------------------------
    void pairUp();

    // xorshift32, seeded off the home cell so a given home always flies the
    // same way. The JS engine reaches for Math.random here and its own comment
    // is that the result stopped being reproducible; this is that fixed.
    static float rnd(uint32_t *s) {
        uint32_t x = *s;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        *s = x ? x : 1u;
        return float(*s) * 2.3283064e-10f;
    }

    // -- the home grid, from tick-nav.js ------------------------------------
    // About half the cells hold one, at a deterministic point inset from the
    // cell's own edges.
    static bool homeOf(int cx, int cz, float *x, float *z) {
        if (ihash2(cx * 0x27D4 + 91, cz * 0x1656 + 37) >= 0.5f) return false;
        const float span = kFlyCellM - 2.0f * kFlyInsetM;
        *x = float(cx) * kFlyCellM + kFlyInsetM + ihash2(cx * 13 + 5, cz * 17 + 9) * span;
        *z = float(cz) * kFlyCellM + kFlyInsetM + ihash2(cx * 19 + 3, cz * 23 + 7) * span;
        return true;
    }

    // A cell's own scatter key -- see the note at the top on hash order.
    static float homeOrder(int cx, int cz) { return ihash2(cx * 421 + 17, cz * 419 + 31); }

    // WHICH OF THE COLOURS, by a spatial hash of the home cell. The JS engine's
    // exact mix, so adding a colour scatters it evenly with no other change.
    int colourOf(int cx, int cz) const {
        // OVER THE SIX AUTHORED COLOURS, not over everything loaded. The
        // seventh is the yellow, which is not a colour the world deals -- it is
        // what pink becomes outside the blossom, chosen at the BIRTH (see
        // cherryColour). Dealing it here would put yellow butterflies in the
        // cherry wood and thin the pink everywhere.
        // -- ORANGE, YELLOW, PURPLE AND WHITE, AND NOTHING ELSE (user
        //    2026-09-29: "remove the green butterfly. I only want a orange,
        //    yellow, purple, red butterflies on the field" and then "instead
        //    of a red butterfly, make it white") -- the green (lime) and the
        //    blue are no longer dealt. Dealt as the SOURCE folder -- pink and
        //    red -- and cherryColour turns those into the yellow and the white.
        static const int kDealt[] = {0 /*orange*/, kPink /*-> yellow*/, 5 /*purple*/, kRed /*-> white*/};
        const uint32_t h = (uint32_t(cx) * 374761393u) ^ (uint32_t(cz) * 668265263u);
        if (int(colours_.size()) < 6) return int(h % uint32_t(colours_.size()));
        return kDealt[h % 4u];
    }

    // ...AND PINK BELONGS TO THE CHERRY BLOSSOM AND NOWHERE ELSE (v1's rule,
    // set by the user there on 2026-08-22 and asked for again here on
    // 2026-09-19 as "the difference is the life"). Asked of the column the
    // butterfly is born over, so a cherry wood is pink and its neighbours are
    // not, with no second population and no gate on the scatter.
    int cherryColour(const World &world, int col, float x, float z) const;

    // -----------------------------------------------------------------------
    // HOW HIGH THE WING SITS IN EACH OF THE EIGHT GRIDS -- measured, not typed.
    //
    // This is the whole of what the motion vector needs to stop ghosting the
    // flock, and the reasoning is in the note over V6Instance::flap. What is
    // wanted per pose is the HEIGHT of the wing, so that the step between two
    // poses is a subtraction rather than a table somebody has to keep in step
    // with the art.
    //
    // BUCKETED BY HOW FAR OUT THE VOXEL IS, because that is the one thing the
    // height depends on. The flap is a roll about the body's long axis: the
    // column down the middle is the body and never moves, the voxels one out
    // are the inner wing, and the ones two out are the tips, which swing
    // furthest. Three buckets cover a model five voxels across, and anything
    // wider would join its outer voxels to the tips -- a blunter answer, never
    // a wrong-signed one.
    //
    // The mean is taken over whatever is in the bucket, so the body bucket
    // comes out the same number in all eight poses and subtracts to exactly
    // zero without being special-cased into doing so.
    //
    // Model coordinates, and the y-up conversion matters: MagicaVoxel is z-up
    // and toWorldWhole maps model z to the object's y, so the HEIGHT read here
    // is mo.at()'s third index and the SPAN is its first. Both without a flip,
    // which is why this can be measured on the file and used on the mesh.
    // -----------------------------------------------------------------------
    struct WingBand {
        // Mean height, in voxels, of each bucket in each pose.
        float z[kFlyFrames][3] = {};
    };

    static WingBand measureFlap(const std::vector<VoxModel> &frames);

    // Which of the eight it is wearing at this instant. The one place the flap
    // clock is read, so the pose publish() draws and the pose the motion vector
    // differences can never come from two different readings of it.
    int poseNow(const Fly &b) const {
        const int f = int(float(t_ * double(kFlyFps)) + b.phase) % kFlyFrames;
        return f < 0 ? 0 : f;
    }

    float fade(const Fly &b) const {
        const float in = sstep(saturate(b.age / kFlyFadeSec));
        const float out = b.dying >= 0.0f ? saturate(1.0f - b.dying / kFlyFadeSec) : 1.0f;
        return kFlyFadeMin + (1.0f - kFlyFadeMin) * in * out;
    }

    // -----------------------------------------------------------------------
    // A slot is given up when its HOME leaves range, never when the insect
    // does -- see the note at the top. It fades out on the way rather than
    // vanishing, which is the same 0.7 s the arrival uses.
    // -----------------------------------------------------------------------
    void recycle(const Vec3 &player) {
        for (Fly &b : flies_) {
            if (!b.live) continue;
            const float dx = b.hx - player.x, dz = b.hz - player.z;
            const bool gone = dx * dx + dz * dz > kFlyKeepM * kFlyKeepM;
            if (gone && b.dying < 0.0f) b.dying = 0.0f;
            // ...and back inside before the fade finished: it never left, so
            // let it fade back in rather than snapping to full size.
            if (!gone && b.dying >= 0.0f) b.dying = -1.0f;
            if (b.dying >= kFlyFadeSec) b.live = false;
        }
    }

    // -----------------------------------------------------------------------
    // Fill every empty slot from the unclaimed homes in range.
    //
    // The candidate list is gathered ONCE for the whole pass and popped from as
    // slots are filled, so two slots can never take the same home and the scan
    // is paid once rather than per slot. It is only gathered at all when
    // something is actually waiting, which on a still frame is nothing.
    // -----------------------------------------------------------------------
    void fill(World &world, const Vec3 &player);

    // -----------------------------------------------------------------------
    // WHAT IT LOOKS AT, on its own slow clock.
    //
    // The ground under it, the trunks in front of it, the leash on it and the
    // person near it. Everything here writes a TARGET; nothing here moves the
    // insect, which is what lets this run at a fifth of the frame rate without
    // the flight stepping.
    // -----------------------------------------------------------------------
    void decide(World &world, const Vec3 &player, Fly &b);

    // -----------------------------------------------------------------------
    // ...and what it DOES, every frame.
    // -----------------------------------------------------------------------
    void fly(float dt, Fly &b);

    // A height this butterfly may be at, given where it is now: `want` if that
    // is clear, its own y if it is not, and `want` regardless if the insect is
    // already buried -- flySlide's escape clause, in the one place that cannot
    // call flySlide because it is moving on one axis only.
    float riseTo(const Fly &b, float want) const {
        if (!solidsTouch(solids_.data(), int(solids_.size()), b.p.x, want, b.p.z, kFlyBodyR,
                         VOXEL_M))
            return want;
        if (solidsContain(solids_.data(), int(solids_.size()), b.p.x, b.p.y, b.p.z, VOXEL_M))
            return want;
        return b.p.y;
    }

    // HOW FAR AHEAD IT LOOKS: a fixed number of SECONDS at whatever speed it is
    // actually doing. See kFlyLookSec -- a chase runs 1.5x and has to see 1.5x
    // as far, or the only time a butterfly is fast is the only time it is blind.
    float lookM(const Fly &b) const {
        const float spd = kFlySpeed * (t_ < b.fleeT ? kFlyFleeMul : 1.0f) *
                          (b.chase >= 0 ? kFlyChaseSpd : 1.0f);
        return maxf(kFlyLookMinM, spd * kFlyLookSec);
    }

    static double maxd(double a, double b) { return a > b ? a : b; }

    static Vec3 dirOf(float th) { return Vec3(sinf(th), 0.0f, cosf(th)); }
    // The shortest way round to an angle, in (-PI, PI].
    static float angleTo(float d) {
        while (d > PI) d -= TWO_PI;
        while (d < -PI) d += TWO_PI;
        return d;
    }

    struct Home {
        float x = 0.0f, z = 0.0f, ground = 0.0f, ord = 0.0f;
        int cx = 0, cz = 0;
    };

    // colours_[c][f] is the world's model id for frame f of colour c.
    std::vector<std::vector<int>> colours_;
    // One per colour, in step with colours_: how high its wing sits in each
    // pose. Pushed only for a colour that loaded WHOLE, so the two vectors
    // cannot drift apart -- see the no-orphan-half-sets rule at init().
    std::vector<WingBand> wings_;
    int sx_ = 0, sy_ = 0, sz_ = 0;  // the box every frame shares
    std::vector<Fly> flies_;
    std::vector<Home> cand_;
    std::vector<Solid> solids_;  // scratch, refilled per probe
    double t_ = 0.0;
};

}  // namespace v2
