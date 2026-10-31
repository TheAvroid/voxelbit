// ---------------------------------------------------------------------------
// arrows.h -- what leaves the bow.
//
// A small fixed pool of shafts, each an instance in the same acceleration
// structure as everything else, so an arrow in the air is lit, shadowed and
// bounced exactly as the tool that loosed it is. Ported from the JS engine's
// sim/projectiles.js: the same launch profile, the same gravity, the same
// forgiveness about where a shaft comes to rest.
//
// ---------------------------------------------------------------------------
// A FIXED POOL, AND THAT IS THE WHOLE REASON IT IS AFFORDABLE
//
// The top-level structure is REFIT once a frame rather than rebuilt -- 0.05 ms
// against 1.15 -- and an update may not change how many instances there are.
// So the slots exist from the moment the world is built, every one of them,
// carrying an instance mask of zero until a shaft is actually in it. A pool
// that grew and shrank with the shooting would force a full rebuild on every
// loose and every landing, which is the most expensive possible moment to pay
// for one.
//
// TWELVE. A full draw carries about six seconds of flight and the bow will not
// loose faster than its own release animation, so twelve is several shots in
// the air at once with room to spare; past that the oldest is reused, which is
// what the JS engine does with its own pool.
//
// ---------------------------------------------------------------------------
// THE FLIGHT IS INTEGRATED AS IT GOES, NOT AT RELEASE
//
// The engine this comes from marches the WHOLE arc up front, at release, and
// keeps the impact point -- it can, because its world is a voxel array that is
// all resident. This world streams: a shaft loosed across a valley is aimed at
// chunks that are not built yet, so an arc integrated at release would be
// deciding where an arrow lands against terrain nobody has generated. Stepping
// it per frame asks the same question of the same height field, five
// milliseconds at a time, and gets an answer that is true when it matters.
//
// The step size IS that engine's: 5 ms, small enough that a shaft at full
// draw moves half a voxel a step and cannot tunnel through a trunk.
// ---------------------------------------------------------------------------
#pragma once

#include "core/vecmath.h"
#include "world/world.h"
#include "player/collide.h"
#include "world/voxelworld.h"
#include "player/player.h"

#include <cmath>
#include <functional>
#include <cstdio>
#include <string>
#include <vector>

namespace v2 {

// -- the launch profile, from sim/projectiles.js ---------------------------
//
// ARROW_V is TWICE that engine's thrown profile -- "a bow beats an arm, and the
// flatter arc is the point of it" -- and ARROW_UP is the kick that goes with
// it. Its units are voxels a second; these are metres, which is the same
// numbers over ten.
inline constexpr float kArrowSpeed = 48.0f;  // ARROW_V 480 vox/s, at a full draw
inline constexpr float kArrowUp = 1.8f;      // ARROW_UP 18 vox/s
inline constexpr float kArrowG = -kGravity;  // the one rule (was TOSS_G -17) -- core/physrules.h

// WHERE IT STARTS, and it is not the eye: the viewmodel sits a hand's breadth
// from the lens, far too close to spawn a full-size shaft, so the launch point
// is carried out along the view to where an arrow can be drawn.
inline constexpr float kArrowLaunchM = 0.6f;  // LAUNCH_D 6 voxels
// ...and it must still go WHERE YOU AIMED. Leaving the bow means leaving from a
// point to the side of the eye, so firing straight down the view sends the
// shaft along a parallel line that never crosses the crosshair. Aim at a
// distant point ON the sight line instead and the flight converges onto it
// within a few metres, the way a real bow sight does.
inline constexpr float kArrowAimM = 30.0f;  // AIM_FAR 300 voxels

// How long a landed shaft stays before its slot is free again. The JS engine
// leaves them in the world for good; here the pool is what limits it, and a
// minute is long enough that you can walk up to one you shot.
inline constexpr float kArrowRestSec = 60.0f;

// -- WHAT WATER DOES TO A SHAFT ------------------------------------------
//
// (user 2026-09-22: "the arrows should go through the water, instead they get
//  stuck on the surface".)
//
// HOW MUCH SPEED THE SURFACE TAKES, on the substep that crosses it. An arrow
// hitting water at 48 m/s does not carry on at 48 m/s, and the one time this
// file tried letting it (see the note at the crossing) the result was reported
// as a dart: the shaft crossed the whole lake in a straight line and buried
// itself in the mud, all of it visible through clear water.
//
// 0.30 of it: enough that the entry READS as an entry -- a visible change of
// pace at the surface -- without being the full stop that replaced it. At 48
// m/s a shaft enters the water at about 14, which is a dive rather than a dart.
inline constexpr float kArrowSplashKeep = 0.30f;

// V2_ARROW_LOG=1 prints what a shaft meets at the waterline -- see the call.
// An env var rather than a flag, for the reason V2_SHATTER_BURST is one: this
// is a question you ask of a RUNNING game, and the bow cannot be driven from
// the command line.
inline bool arrowLog() {
    static const bool on = [] {
        const char *e = std::getenv("V2_ARROW_LOG");
        return e && *e && *e != '0';
    }();
    return on;
}

// ...AND HOW FAST IT SHEDS THE REST, per second, as an exponential decay.
//
// AN EXPONENT AND NOT A SUBTRACTION, because the substep is 5 ms and a linear
// drag at that rate is a different curve at every frame rate. exp(-k*h) is the
// same answer however the step is diced.
//
// -- 6.0 WAS TOO MUCH AND IT LOOKED LIKE THE BUG IT FIXED -----------------
//
// (user 2026-09-22: "the arrow needs to go through the water", after the first
//  pass at this.)
//
// The first numbers here were 6.0 of drag against 12% of gravity, and together
// they are a shaft that enters the water and then HANGS: terminal speed is
// g/k, so 0.12 * 17 / 6.0 is a third of a metre a second. It does go in -- and
// from outside, an arrow drifting down at 30 cm/s a hand's width under the
// surface is indistinguishable from one stuck ON it, which is the report.
//
// THE PAIR IS WHAT MATTERS, NOT EITHER NUMBER. 3.0 against 55% of gravity puts
// terminal at about 3 m/s, so a three-metre lake is crossed in about a second
// -- fast enough to read as sinking, slow enough that you watch it happen.
// REAL NOW (2026-09-30): water drag is quadratic too, a = -k|v|v, and a
// thousand times the air's -- a shot into a lake stops within ~2 m and then
// sinks at its terminal speed.
inline constexpr float kArrowWaterDrag = 2.0f;

// AND GRAVITY IS ONLY PARTLY CANCELLED, which is buoyancy without modelling it:
// a wooden shaft is light in water but it is not neutral, and it is fletched at
// one end and pointed at the other. 55% sinks it. The 12% this replaced was
// near enough to neutral that nothing reached the bed.
// ...AND THE BUOYANCY IS ARCHIMEDES': what is left of gravity in water is
// 1 - rho_water / rho_arrow (2026-09-30).
inline constexpr float kArrowWaterG = 1.0f - kWaterDensity / kDensityArrow;

// The roll, from the JS engine's projectiles.js. Radians a second about the
// shaft's own axis -- about 1.4 turns a second.
inline constexpr float kArrowRoll = 9.0f;

inline constexpr int kArrowSlots = 12;
// -- HOW FAR THE SOLIDS HAVE TO REACH FOR A SHAFT ---------------------------
//
// (user 2026-09-15: "arrows are clipping through big rocks. dont let arrows go
// through anything.")
//
// THE ARROW WAS BEING HANDED THE PLAYER'S OWN LITTLE BUBBLE. App::walkWorld
// gathers colliders within SIX METRES of the player, because that is all a body
// walking needs -- and insideWorld tests a shaft against exactly that list. So
// past six metres there were no models in the world at all as far as an arrow
// was concerned: it flew through boulders and trunks and buried itself in the
// terrain behind them, every time, and inside six metres it behaved perfectly.
//
// 90 m is what a shaft can actually cover: 48 m/s with -17 m/s^2 on it is about
// 75 m at the best angle, and the gather is only paid while one is in the air.
// The birds already gather at 115, so the cost is precedented.
inline constexpr float kArrowSolidsM = 90.0f;

// ---------------------------------------------------------------------------
class Arrows {
  public:
    struct Shaft {
        Vec3 pos{0, 0, 0};
        Vec3 vel{0, 0, 0};
        // The direction it is POINTING, which stops being the direction it is
        // travelling the moment it lands: a shaft in the ground keeps the angle
        // it went in at.
        Vec3 dir{0, 0, 1};
        float age = 0.0f;
        // HOW FAR IT HAS ROLLED ABOUT ITS OWN SHAFT. The JS engine's
        // ARROW_ROLL: "rad/s the arrow rolls about its own shaft in flight --
        // ~1.4 turns a second: fast enough to read as a spin, slow enough not
        // to smear into a blur". It stops when the shaft does, for the same
        // reason `dir` does: an arrow standing in the ground is not turning.
        float roll = 0.0f;
        bool live = false;   // in the air
        bool stuck = false;  // landed, and still standing in whatever it hit
        // IT HAS HIT AN ANIMAL and is falling away -- it cannot hit another,
        // and it lands like any shaft. See the life test in update().
        bool spent = false;
        float checkT = 0.0f;  // seconds since its footing was last asked about
        // -- STANDING IN AN ANIMAL (user 2026-09-28: "make the arrows stick to
        //    the life, then they move with the arrow") -- see lifeStep -------
        int life = -1;        // the flyer slot it is in, or -1
        bool lifeNew = false; // just hit: find the body along the shaft first
        Vec3 lifeOff{0, 0, 0}, lifeDir{0, 0, 1};   // in the animal's own frame
        // IS IT UNDER THE WATERLINE -- see the crossing in update(). State
        // rather than a test, because the SPLASH is a transition and a shaft
        // loosed from under water has not made one.
        bool wet = false;
        // -- ON ITS WAY TO THE PLAYER'S HAND ------------------------------
        //
        // (user 2026-09-17: "when absorbing the arrow in the terrain, have to
        //  get absorbed by the player just like chunks from tools".)
        //
        // Milliseconds into the collect, or a negative sentinel for a shaft
        // that is simply standing there. `from` is where it set off, because
        // the curve is read off a start POINT and a fraction rather than
        // integrated -- the same shape World's debris absorb uses, and for the
        // reason its note gives: a curve is the same at any frame rate.
        double grabMs = -1.0;
        Vec3 from{0, 0, 0};
        // Has the arc reached open air? False while a shaft is still inside
        // whatever it was loosed from -- see the note in launch().
        bool free_ = false;

        // -- WHAT IT IS STANDING IN, WHEN THAT THING MOVES ----------------
        //
        // (user 2026-09-20: "have the arrow go with whatever it landed on.
        //  this was done in v1 ... it should fall with the chunk for example,
        //  or go with the lifes peices. currently its stays in the air when
        //  shooting a fly".)
        //
        // A shaft used to be pinned to the world point where it struck, so
        // whatever it hit fell, shattered or was carried out from under it and
        // left it hanging in clear air. `ride` is the loose body it is buried
        // in; `rideGen` is that body's birth stamp, which is what keeps a
        // RECYCLED slot from being mistaken for the same piece still carrying
        // the arrow -- v1 uses its own born stamp the same way and for the
        // same reason.
        //
        // THE OFFSET IS IN THE BODY'S OWN FRAME, taken once when it struck and
        // replayed out of it every frame after, so the shaft keeps its spot on
        // the piece and TURNS with it. A yaw-only carry would do for an animal
        // and not for a chunk: a felled trunk topples about a HORIZONTAL axis,
        // and a shaft that stayed level while the wood it is buried in lay
        // down would read as a bug. v1 makes exactly that point.
        int ride = -1;
        double rideGen = 0.0;
        Vec3 rideOff{0, 0, 0};   // where on the piece, in the piece's frame
        Vec3 rideDir{0, 0, 1};   // ...and which way it pointed, in that frame
        // ONE FRAME OF GRACE. A body that SHATTERS is spliced out and its
        // children built in the same tick, but not necessarily before this is
        // next asked -- so reaping on the first miss would delete a shaft that
        // is about to be re-attached to the piece it is really in. Two
        // consecutive misses means nothing claimed it. v1's rule and its
        // reason, in its own words.
        int rideMiss = 0;
    };

    bool init(World &world, const std::string &voxPath) {
        model_ = world.addHeldModel(voxPath, &sx_, &sy_, &sz_);
        return model_ >= 0;
    }
    // Print where each shaft lands. Off by default -- a line per arrow -- but
    // it is the only way to see the flight without waiting for one to catch
    // the light in the grass.
    bool log = false;

    bool ready() const { return model_ >= 0; }
    int model() const { return model_; }

    // -----------------------------------------------------------------------
    // Loose one. The oldest slot is taken when every one is busy, which is the
    // pool behaving as a pool rather than refusing the shot.
    // -----------------------------------------------------------------------
    // Every shaft in use, one line each (tests).
    void describe() const {
        for (const Shaft &a : shafts_)
            if (a.live || a.stuck)
                std::printf("        shaft at (%.2f %.2f %.2f) %s%s life %d%s\n", double(a.pos.x), double(a.pos.y),
                            double(a.pos.z), a.live ? "flying" : "", a.stuck ? "stuck" : "", a.life,
                            a.spent ? " spent" : "");
    }

    // The first shaft standing in an animal: its slot, and where it is (tests).
    int inLife(Vec3 *pos, int want = -1) const {
        for (const Shaft &a : shafts_)
            if (a.stuck && a.life >= 0 && (want < 0 || a.life == want)) {
                if (pos) *pos = a.pos;
                return a.life;
            }
        return -1;
    }

    // `shots`: how many of this draw it takes to kill (user 2026-10-20 -- see bowShots), handed to hitLife
    void launch(const Vec3 &from, const Vec3 &vel, int shots = 1);
    // -- ...OR A THROWN SPEAR (user 2026-10-24: "hold down the right mouse button to bring the spear back to throw, then
    //    when the players releases, the spear flies") -- a shaft like any, drawn as the SPEAR's own held model (its
    //    haft long up the model's height, the stone head at the top, which leads), killing in one, never retired
    //    while it stands, and not recycled for an arrow. Walked over, it comes to the hand: takeSpearsGot counts
    //    those, for the kit to be handed the spear back. The v1 web game's SPEAR_V / throwSpear, in this flight.
    void launchSpear(const Vec3 &from, const Vec3 &vel, int model, int sx, int sy, int sz);
    static int takeSpearsGot();
    static bool isSpear(int slot);   // the shaft in this slot is a thrown spear (the player's -- it is never lost)

    // -----------------------------------------------------------------------
    // One tick of every shaft, at the JS engine's 5 ms.
    // -----------------------------------------------------------------------
    // -- WHAT A SHAFT MEETS THAT IS ALIVE ---------------------------------
    //
    // (user 2026-09-15: "have the arrow able to kill life in one shot, just
    // like in v1".) v1's ARROW_HITS_TO_KILL is 1 and its note is the whole
    // design: "the bow is now the axe's peer: the one weapon that ends it in a
    // single hit, and the only one that does so at range."
    //
    // HANDED IN RATHER THAN REACHED FOR, which is how every other predicate in
    // this engine's creature files arrives -- an arrow has no business knowing
    // what a population is. True means "that was alive and it is dead now", and
    // the shaft is spent where it struck.
    //
    // ASKED ON THE SUBSTEP, NOT ON THE FRAME. A shaft travels about half a
    // metre per frame and a rabbit is a third of one, so a per-frame test
    // tunnels straight through the animal it was aimed at -- which is the same
    // reason the world test below is in here rather than outside.
    // THE STEP, NOT THE POINT AT THE END OF IT (user 2026-09-19: "Im shooting
    // an arrow and its hitting the life but its not registering"). A 5 ms step
    // is 0.24 m at a full draw and a firefly is 0.3 m across, so a shaft dead
    // through one could be outside it at both samples. The callback is handed
    // where the shaft WAS and where it is going, and ai/lifehit.h tests the
    // segment between them.
    // -1 missed; -2 hit, and the animal is gone (killed) -- the shaft drops;
    // otherwise the slot of the animal it is now standing in.
    using LifeF = std::function<int(const Vec3 &, const Vec3 &, int shots)>;   // (shots: launch's, for that shaft)

    void update(float dt, const WalkWorld &w, const LifeF &hitLife = nullptr);
    // the local origin moved by (dx, dz) metres (a re-base): every shaft with it -- see ForestApp::tickClip
    void shiftOrigin(float dx, float dz);
    // A STUCK SHAFT'S FOOTING, ASKED ROUND THE SHAFT (user 2026-10-24: "the spear still isnt sticking into the
    // trees/terrain. it just falling down to the ground"): update's `w` is gathered round the PLAYER -- six metres
    // once nothing is in flight -- so a spear in a trunk twenty metres off found no trunk at its first footing check
    // (0.2 s after it struck) and fell. The app sets this to a world gathered round the point; unset, `w` is asked.
    std::function<WalkWorld(const Vec3 &)> footingWorld;

    // -----------------------------------------------------------------------
    // Put every slot on the pipeline. Slots with nothing in them are written
    // with a mask of zero rather than skipped -- see the note at the top about
    // the instance count.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // TAKE A SHAFT THAT IS STANDING IN SOMETHING.
    //
    // (user 2026-09-17: "no dont have the arrow levitate above the ground
    //  after it lands. just the arrow thats actually impacted into the terrain
    //  gets absorbed by the player. do not create another arrow.")
    //
    // THE FIRST CUT SPAWNED A DROP at the impact, which is the wheat's
    // arrangement and wrong here for a reason the wheat does not have: a stalk
    // of wheat is CONSUMED when it pays out, so the drop IS the plant. An
    // arrow is still there. Paying out a drop as well made two arrows out of
    // one -- the real shaft standing in the wall and a second one hovering
    // beside it, which is the report exactly.
    //
    // So there is no drop. The shaft you can see is the thing that is taken,
    // and taking it is what removes it.
    //
    // Returns true if one was taken. The caller gives the kit slot and plays
    // the sound; this only owns the shafts.
    // -- ...AND IT FLIES IN, IT DOES NOT BLINK OUT --------------------------
    //
    // (user 2026-09-17: "when absorbing the arrow in the terrain, have to get
    //  absorbed by the player just like chunks from tools".)
    //
    // TWO CALLS, BECAUSE A COLLECT IS NOT AN INSTANT. This one only STARTS it:
    // the nearest shaft in reach is taken off the wall and put on the curve.
    // stepGrabs() below walks that curve and is the one that pays out, so the
    // kit item and the sound land when the arrow arrives rather than when you
    // walked past it.
    //
    // THE SAME CURVE AS A CHIP, deliberately and by the same constants -- see
    // World's debris absorb: kAbsorbFlyMs, the smoothstep that leaves gently
    // and arrives fast, the 0.3 m lift over the middle of the flight, and
    // kAbsorbY for where on the body it disappears. "Just like chunks from
    // tools" is a statement about what it LOOKS like, so the answer is to
    // share the numbers rather than to pick similar ones.
    bool takeStuckNear(const Vec3 &p, float reachM);

    // ONE STEP OF EVERY COLLECT IN PROGRESS. Returns how many ARRIVED this
    // frame -- the caller gives that many kit items and plays the sound.
    //
    // `eye` rather than the feet, because that is what the chip flies to: the
    // curve ends at eye.y + kAbsorbY, which is chest height on a 1.6 m eye.
    int stepGrabs(const Vec3 &eye, float dt);

    void publish(World &world) const;

    // HOW MANY SHAFTS ARE BEING CARRIED, and where the first of them is.
    // The one number that says whether a shaft went with what it hit or stayed
    // in the air where the thing used to be -- see --kill-test.
    int riding(Vec3 *at = nullptr) const {
        int n = 0;
        for (const Shaft &a : shafts_) {
            if (a.ride < 0 || !a.stuck) continue;
            if (n == 0 && at) *at = a.pos;
            ++n;
        }
        return n;
    }

    // Drained by the caller each frame -- see update().
    const std::vector<Vec3> &landedThisTick() const { return landed_; }
    // ...and WHICH shaft each of those was, so the caller can hand it the
    // thing it landed in. Same order, same length.
    const std::vector<int> &landedShafts() const { return landedIdx_; }

    // =======================================================================
    // A SHAFT GOES WITH WHAT IT STRUCK.
    // =======================================================================
    //
    // Two calls, because they happen at different moments and knowing which is
    // which is most of the bug: ATTACH once, on the tick it landed and after
    // whatever it hit has broken into pieces; REPLAY every frame after.
    //
    // Neither of them knows what a rigid body IS -- the caller answers that,
    // because Arrows has a WalkWorld and nothing else. See World::bodyNear.
    // -----------------------------------------------------------------------

    // `at` is a lookup: given a world point, which body and which generation.
    // Returns the number of shafts that found one.
    template <typename AtF>
    int attachRides(const AtF &at) {
        int n = 0;
        for (int i : landedIdx_) {
            if (i < 0 || i >= int(shafts_.size())) continue;
            Shaft &a = shafts_[size_t(i)];
            if (!a.stuck || a.ride >= 0) continue;
            double gen = 0.0;
            Vec3 pos{0, 0, 0};
            float q[4] = {0, 0, 0, 1};
            const int b = at(a.pos, &gen, &pos, q);
            if (b < 0) continue;
            a.ride = b;
            a.rideGen = gen;
            a.rideMiss = 0;
            // INTO THE BODY'S FRAME ONCE, so the replay is a single rotation
            // back out of it -- the shape v1's creature sweep uses.
            a.rideOff = qRot(qConj(q), a.pos - pos);
            a.rideDir = qRot(qConj(q), a.dir);
            ++n;
        }
        return n;
    }

    // -----------------------------------------------------------------------
    // THE SHAFTS STANDING IN ANIMALS, carried with them.
    //
    // `xform(slot, m, t)` is where that animal is drawn now (false if it is
    // not); `solid(slot, p)` whether p is inside its voxels. A shaft that has
    // just hit runs on along its own line until it meets the body -- the hit
    // was decided on the animal's BOX, and a camel's box is metres of air --
    // and is then held in the animal's own frame. If the animal goes (killed,
    // gone out of range, its slot given to another) the shaft drops.
    // -----------------------------------------------------------------------
    template <typename XF, typename SF>
    void lifeStep(const XF &xform, const SF &solid) {
        auto drop = [](Shaft &a) {
            a.life = -1;
            a.lifeNew = false;
            a.stuck = false;
            a.live = true;
            a.spent = true;
            a.vel = Vec3(0.0f, -0.5f, 0.0f);
        };
        for (Shaft &a : shafts_) {
            if (a.life < 0 || !a.stuck) continue;
            float m[9], t[3];
            if (!xform(a.life, m, t)) { drop(a); continue; }
            const float det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) +
                              m[2] * (m[3] * m[7] - m[4] * m[6]);
            if (fabsf(det) < 1e-12f) { drop(a); continue; }
            if (a.lifeNew) {
                bool found = false;
                Vec3 p = a.pos;
                for (float d = 0.0f; d <= 7.0f; d += 0.05f) {
                    p = a.pos + a.dir * d;
                    if (solid(a.life, p)) { found = true; break; }
                }
                if (!found) { drop(a); continue; }
                a.pos = p + a.dir * 0.06f;   // a hand's width in
                // into the animal's frame once: the inverse of m
                const float id = 1.0f / det;
                const float inv[9] = {
                    (m[4] * m[8] - m[5] * m[7]) * id, (m[2] * m[7] - m[1] * m[8]) * id, (m[1] * m[5] - m[2] * m[4]) * id,
                    (m[5] * m[6] - m[3] * m[8]) * id, (m[0] * m[8] - m[2] * m[6]) * id, (m[2] * m[3] - m[0] * m[5]) * id,
                    (m[3] * m[7] - m[4] * m[6]) * id, (m[1] * m[6] - m[0] * m[7]) * id, (m[0] * m[4] - m[1] * m[3]) * id};
                const Vec3 q(a.pos.x - t[0], a.pos.y - t[1], a.pos.z - t[2]);
                a.lifeOff = Vec3(inv[0] * q.x + inv[1] * q.y + inv[2] * q.z, inv[3] * q.x + inv[4] * q.y + inv[5] * q.z,
                                 inv[6] * q.x + inv[7] * q.y + inv[8] * q.z);
                a.lifeDir = Vec3(inv[0] * a.dir.x + inv[1] * a.dir.y + inv[2] * a.dir.z,
                                 inv[3] * a.dir.x + inv[4] * a.dir.y + inv[5] * a.dir.z,
                                 inv[6] * a.dir.x + inv[7] * a.dir.y + inv[8] * a.dir.z);
                a.lifeNew = false;
                continue;
            }
            const Vec3 &o = a.lifeOff;
            const Vec3 np(m[0] * o.x + m[1] * o.y + m[2] * o.z + t[0], m[3] * o.x + m[4] * o.y + m[5] * o.z + t[1],
                          m[6] * o.x + m[7] * o.y + m[8] * o.z + t[2]);
            // a slot given to another animal far away is not this one moving
            if (lengthSq(np - a.pos) > 16.0f) { drop(a); continue; }
            const Vec3 &l = a.lifeDir;
            const Vec3 nd(m[0] * l.x + m[1] * l.y + m[2] * l.z, m[3] * l.x + m[4] * l.y + m[5] * l.z,
                          m[6] * l.x + m[7] * l.y + m[8] * l.z);
            a.dir = nd * (1.0f / sqrtf(maxf(1e-8f, lengthSq(nd))));
            // ...AND IN THE BODY, WHICH MOVES INSIDE THAT FRAME: legs swing, a
            // bear rears. Slide along the shaft's own line to the nearest of
            // its voxels, up to 0.8 m either way; held where it was otherwise.
            a.pos = np;
            if (!solid(a.life, np))
                for (float k = 0.1f; k <= 0.8f; k += 0.1f) {
                    if (solid(a.life, np + a.dir * k)) { a.pos = np + a.dir * k; break; }
                    if (solid(a.life, np - a.dir * k)) { a.pos = np - a.dir * k; break; }
                }
            a.age = 0.0f;   // it stays as long as the animal carries it
        }
    }

    // `pose` answers "where is body i now", false if it has gone.
    template <typename PoseF>
    void rideStep(const PoseF &pose) {
        for (Shaft &a : shafts_) {
            if (a.ride < 0 || !a.stuck) continue;
            Vec3 pos{0, 0, 0};
            float q[4] = {0, 0, 0, 1};
            if (!pose(a.ride, a.rideGen, &pos, q)) {
                // ...AND IT GOES THE WAY AN ARROW IN A DEAD ANIMAL GOES. Two
                // misses, not one -- see Shaft::rideMiss.
                if (++a.rideMiss < 2) continue;
                // ...BUT A SPEAR FALLS (user 2026-10-25: "when I threw my spear at a camel, the spear dissapeared. dont
                // let that happen"): the camel came apart into meat, the spear rode a chunk, and the chunk's 5 s clock
                // retired it -- and the spear with it, gone from the world and never back to the hand. It drops from
                // where the body was and lands again like any loosed shaft, to be picked up.
                if (isSpear(int(&a - shafts_.data()))) {
                    a.ride = -1;
                    a.rideMiss = 0;
                    a.stuck = false;
                    a.live = true;
                    a.spent = true;
                    a.vel = Vec3(0.0f, -0.5f, 0.0f);
                    continue;
                }
                a = Shaft{};
                continue;
            }
            a.rideMiss = 0;
            a.pos = pos + qRot(q, a.rideOff);
            a.dir = qRot(q, a.rideDir);
            // THE REST TIMER IS THE PIECE'S NOW. A shaft standing in the
            // ground gives its slot up after kArrowRestSec; one riding a body
            // is retired by the body going instead, which is the whole point
            // of the ride -- otherwise a chunk lands and the arrow in it
            // vanishes while you watch.
            a.age = 0.0f;
        }
    }

    // -- the quaternion, which is all the maths this file needs --------------
    static Vec3 qRot(const float q[4], const Vec3 &v) {
        const float x = q[0], y = q[1], z = q[2], w = q[3];
        const Vec3 u(x, y, z);
        const float uv = u.x * v.x + u.y * v.y + u.z * v.z;
        const float uu = x * x + y * y + z * z;
        const Vec3 cr(u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x);
        return Vec3(2.0f * uv * u.x + (w * w - uu) * v.x + 2.0f * w * cr.x,
                    2.0f * uv * u.y + (w * w - uu) * v.y + 2.0f * w * cr.y,
                    2.0f * uv * u.z + (w * w - uu) * v.z + 2.0f * w * cr.z);
    }
    struct Quat {
        float q[4];
        operator const float *() const { return q; }
    };
    static Quat qConj(const float q[4]) { return Quat{{-q[0], -q[1], -q[2], q[3]}}; }

    // ...and where each of those went INTO something, with the heading it had.
    // Only shafts that struck the WORLD are here -- one that struck an animal
    // resolved as a kill and carved nothing, which is v1's rule too ("a creature
    // in the way cancels the chop outright").
    struct Impact {
        Vec3 at;
        Vec3 dir;
    };
    const std::vector<Impact> &impactsThisTick() const { return impacts_; }

    int inFlight() const {
        int n = 0;
        for (const Shaft &a : shafts_)
            if (a.live) ++n;
        return n;
    }

  private:
    int model_ = -1;
    int sx_ = 0, sy_ = 0, sz_ = 0;
    std::vector<Shaft> shafts_ = std::vector<Shaft>(size_t(kArrowSlots));
    std::vector<Vec3> landed_;
    std::vector<int> landedIdx_;
    std::vector<Impact> impacts_;
};

}  // namespace v2
