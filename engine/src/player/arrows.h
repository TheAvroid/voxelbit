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

    void launch(const Vec3 &from, const Vec3 &vel) {
        if (!ready()) return;
        int slot = -1;
        float oldest = -1.0f;
        for (int i = 0; i < kArrowSlots; ++i) {
            if (!shafts_[i].live && !shafts_[i].stuck) { slot = i; break; }
            if (shafts_[i].age > oldest) { oldest = shafts_[i].age; slot = i; }
        }
        if (slot < 0) return;
        Shaft &a = shafts_[size_t(slot)];
        a = Shaft{};
        a.pos = from;
        a.vel = vel;
        const float l = sqrtf(maxf(1e-8f, lengthSq(vel)));
        a.dir = vel * (1.0f / l);
        a.live = true;
        // WAS IT LOOSED FROM INSIDE SOMETHING? Point-blank into a trunk, or
        // aimed steeply down so the launch point sits under the ground the
        // player is standing on. The JS engine's note is that an ungated
        // impact test then sticks the shaft instantly at arm's length, while
        // an ungated FLIGHT falls out of the bottom of the world. It asks the
        // question directly instead, and so does this: a shaft that starts
        // buried is not tested until it has reached open air. FALSE, so the
        // first step that finds open air is what arms the impact test -- a
        // shot into thin air arms it immediately and loses nothing.
        a.free_ = false;
    }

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
    using LifeF = std::function<int(const Vec3 &, const Vec3 &)>;

    void update(float dt, const WalkWorld &w, const LifeF &hitLife = nullptr) {
        if (!ready()) return;
        // WHERE ANYTHING LANDED THIS TICK, for the impact sound. A list rather
        // than a flag because two shafts really can land on one frame -- that
        // is the same reason the JS engine pools its impact voice four deep --
        // and cleared here rather than by the reader, so a caller that forgets
        // to drain it cannot replay last frame's thud for ever.
        landed_.clear();
        landedIdx_.clear();
        impacts_.clear();
        for (Shaft &a : shafts_) {
            if (!a.live && !a.stuck) continue;
            a.age += dt;
            if (a.stuck) {
                if (a.age > kArrowRestSec) { a = Shaft{}; continue; }
                // -- NOTHING FLOATS, ARROWS INCLUDED (user 2026-09-28: "arrows
                //    should not float peroid") ------------------------------
                //
                // A shaft stands in what it hit. When that goes -- the ground
                // dug out from under it, the trunk cut away -- it FALLS, and
                // lands again on whatever is below. Asked a few times a second:
                // the tip, a hand's length along the shaft, must be inside
                // something. (One riding a felled body is the body's to move;
                // see rideStep.)
                if (a.ride < 0 && a.life < 0) {
                    a.checkT += dt;
                    if (a.checkT >= 0.2f) {
                        a.checkT = 0.0f;
                        bool held = false;
                        for (float t = 0.04f; t <= 0.32f && !held; t += 0.07f)
                            held = insideWorld(w, a.pos + a.dir * t);
                        if (!held) {
                            a.stuck = false;
                            a.live = true;
                            a.spent = true;
                            a.vel = Vec3(0.0f, -0.5f, 0.0f);
                        }
                    }
                }
                if (a.stuck) continue;
            }
            // -- ...AND WATER IS A SURFACE, NOT A HOLE IN THE WORLD ---------
            //
            // (user 2026-09-20: "when shooting an arrow in the water, it
            //  glitches, it darts in a straight line".)
            //
            // NOTHING IN THIS FILE HAD EVER HEARD OF WATER. insideWorld asks
            // TerrainProbe::topVox, which is the LAKE BED -- water is not a
            // solid to it -- so a shaft loosed at a lake passed through the
            // surface at full speed, crossed the whole body of it in a straight
            // line and buried itself in the mud. Through clear water you watch
            // the entire flight, which is the dart.
            //
            // v1 rests anything that lands on water AT THE WATERLINE (`y:
            // onWater ? WL : hmap[...]`), so that is what this does. One memo
            // for the whole flight rather than one per substep: a shaft crosses
            // a handful of columns and the memo is the terrain's own per-column
            // cache.
            TerrainMemo wmemo;
            float left = minf(dt, 0.25f);  // a stalled frame must not teleport it
            while (left > 0.0f && a.live) {
                const float h = minf(left, 0.005f);
                left -= h;
                const float nvy = a.vel.y + kArrowG * h;
                const Vec3 step(a.vel.x * h, (a.vel.y + nvy) * 0.5f * h, a.vel.z * h);
                const Vec3 next = a.pos + step;
                a.vel.y = nvy;

                // THE ANIMAL FIRST. A creature standing against a trunk is
                // nearer than the trunk, and a shaft that resolved the wood
                // first would bury itself a voxel behind the thing it hit.
                // -- ...AND IT DOES NOT STAY WHERE THE ANIMAL WAS -------------
                //
                // (user 2026-09-28: "when shooting arrows at life, and the life
                //  dies, the arrow gets stuck in the air.") It used to stop dead
                // at the point of the hit, in the animal's box -- and the
                // animal walked on, or came apart, and left the shaft hanging
                // in the air. Now the hit takes almost all its speed and the
                // shaft drops from there, to land in the ground like any other.
                // ...AND IF IT LIVES, THE SHAFT STAYS IN IT -- see lifeStep.
                const int hl = (!a.spent && hitLife) ? hitLife(a.pos, next) : -1;
                if (hl >= 0) {
                    a.live = false;
                    a.stuck = true;
                    a.age = 0.0f;
                    a.life = hl;
                    a.lifeNew = true;
                    break;
                }
                if (hl == -2) {
                    a.spent = true;
                    a.vel = Vec3(a.vel.x * 0.06f, minf(0.0f, a.vel.y * 0.1f), a.vel.z * 0.06f);
                    a.free_ = true;
                    continue;
                }
                // THE SURFACE, FOR THE COLUMN IT IS OVER. Asked per column and
                // not off a global waterline -- that number is the camera
                // band's and is wrong anywhere else (see World::waterY).
                //
                // -- IT GOES IN NOW, IT DOES NOT LAND ON IT ------------------
                //
                //    (user 2026-09-22: "the arrows should go through the water,
                //     instead they get stuck on the surface".)
                //
                //    THIS USED TO REST THE SHAFT AT THE WATERLINE, which is
                //    what v1 does with anything that lands on water and which
                //    fixed a real complaint: before it, nothing in this file
                //    had heard of water at all, so a shaft crossed the whole
                //    lake at full speed and buried itself in the mud -- and
                //    through clear water you watch every metre of that, which
                //    is why it was reported as a dart.
                //
                //    STOPPING IT WAS THE WRONG HALF OF THE ANSWER. The dart was
                //    never that the arrow went in; it was that going in cost it
                //    nothing. So the surface takes most of the speed
                //    (kArrowSplashKeep), drag takes the rest
                //    (kArrowWaterDrag), and gravity is nearly cancelled
                //    (kArrowWaterG) -- the shaft slows hard at the surface,
                //    sinks the last of the way and comes to rest in the bed,
                //    which insideWorld already stops it at because topVox is
                //    the lake BED and never the waterline.
                //
                //    THE CROSSING IS PAID FOR ONCE. `wet` is the state, and the
                //    splash only fires on the substep that carries it from dry
                //    to wet -- a shaft loosed from IN the water is already below
                //    the line and must not be charged for entering it.
                if (w.terrain) {
                    const int line = w.terrain->lakeLineAt(next.x, next.z, wmemo);
                    if (line != VoxelTerrain::kNoWaterVox) {
                        const float surf = float(line + 1) * VOXEL_M;
                        if (next.y <= surf) {
                            if (!a.wet) {
                                a.wet = true;
                                if (a.pos.y > surf) {
                                    a.vel.x *= kArrowSplashKeep;
                                    a.vel.y *= kArrowSplashKeep;
                                    a.vel.z *= kArrowSplashKeep;
                                    // -- V2_ARROW_LOG: WHAT THE WATER DID ----
                                    //
                                    // There is no headless way to loose a shaft
                                    // -- no test drives the bow -- so "it still
                                    // sticks at the surface" can only be
                                    // answered from the game. This prints the
                                    // two numbers that tell the two causes
                                    // apart: how DEEP the water is under the
                                    // entry, and how fast the shaft is going
                                    // once the surface has taken its share.
                                    //
                                    // A shallow column stops it at the bed at
                                    // once and there is nothing to tune; a deep
                                    // one that still does not sink is drag
                                    // against gravity, which is kArrowWaterDrag
                                    // and kArrowWaterG.
                                    if (arrowLog()) {
                                        // walkGroundM is the BED: walkTopVox
                                        // deliberately ignores water, which is
                                        // the whole reason a shaft can pass the
                                        // surface at all.
                                        const float bed = walkGroundM(w, next.x, next.z);
                                        std::printf("v2: arrow entered water at "
                                                    "%.1f, %.1f -- surface %.2f, bed %.2f "
                                                    "(%.2f m deep), speed %.1f m/s\n",
                                                    next.x, next.z, surf, bed,
                                                    maxf(0.0f, surf - bed),
                                                    sqrtf(a.vel.x * a.vel.x +
                                                          a.vel.y * a.vel.y +
                                                          a.vel.z * a.vel.z));
                                        std::fflush(stdout);
                                    }
                                }
                            }
                        } else {
                            a.wet = false;   // it came back out
                        }
                    } else {
                        a.wet = false;       // no water over this column
                    }
                }
                if (a.wet) {
                    // exp(-k*h) rather than (1 - k*h): see kArrowWaterDrag.
                    const float keep = 1.0f / (1.0f + kArrowWaterDrag * sqrtf(lengthSq(a.vel)) * h);   // quadratic
                    a.vel.x *= keep;
                    a.vel.y *= keep;
                    a.vel.z *= keep;
                    // ...AND PUT BACK THE GRAVITY THE STEP ABOVE APPLIED IN
                    // FULL, less the fraction water leaves it. Done here rather
                    // than by branching the step so the dry path is untouched.
                    a.vel.y -= kArrowG * h * (1.0f - kArrowWaterG);
                }
                const bool blocked = insideWorld(w, next);
                if (!blocked) a.free_ = true;  // out in the open at last
                if (blocked && a.free_) {
                    // It comes to rest at the last point that was NOT inside
                    // anything, so the shaft stands in the surface rather than
                    // vanishing into it.
                    a.live = false;
                    a.stuck = true;
                    a.age = 0.0f;
                    landed_.push_back(a.pos);
                    landedIdx_.push_back(int(&a - shafts_.data()));
                    // -- ...AND WHERE IT WENT IN, WHICH IS NOT WHERE IT STOPPED
                    //
                    // (user 2026-09-15: "have arrow take out tiny peices of
                    // material".)
                    //
                    // `a.pos` is the last point that was OUTSIDE -- that is the
                    // whole point of it, so the shaft stands proud of the
                    // surface rather than disappearing into it. A carve wants
                    // the opposite end of that step: `next` is the first point
                    // INSIDE the material, which is the voxel actually struck.
                    //
                    // At 48 m/s a 5 ms substep is 24 cm, so the two are more
                    // than two voxels apart and chipping at the resting place
                    // would carve the AIR in front of the hole.
                    impacts_.push_back(Impact{next, a.dir});
                    if (log) {
                        std::printf("v2: arrow stuck at %.1f %.1f %.1f\n", double(a.pos.x),
                                    double(a.pos.y), double(a.pos.z));
                        std::fflush(stdout);
                    }
                    break;
                }
                a.pos = next;
                a.roll += kArrowRoll * h;
                const float l = sqrtf(maxf(1e-8f, lengthSq(a.vel)));
                a.dir = a.vel * (1.0f / l);
                // Out of the world entirely -- under it, or so far up that
                // nothing can be struck on the way back down for a while.
                if (a.pos.y < -50.0f || a.age > 20.0f) {
                    a = Shaft{};
                    break;
                }
            }
        }
    }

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
    bool takeStuckNear(const Vec3 &p, float reachM) {
        int best = -1;
        float bd = reachM * reachM;
        for (int i = 0; i < kArrowSlots; ++i) {
            const Shaft &a = shafts_[size_t(i)];
            if (!a.stuck) continue;       // one in flight is not one you can pick up
            if (a.grabMs >= 0.0) continue;   // ...and one already coming to you
            const float dx = a.pos.x - p.x, dy = a.pos.y - p.y, dz = a.pos.z - p.z;
            const float q = dx * dx + dy * dy + dz * dz;
            if (q < bd) {
                bd = q;
                best = i;
            }
        }
        if (best < 0) return false;
        Shaft &a = shafts_[size_t(best)];
        a.grabMs = 0.0;
        a.from = a.pos;
        // THE REST TIMER STOPS APPLYING. update() retires a stuck shaft at
        // kArrowRestSec, and a shaft on its way to the hand that hit that limit
        // mid-flight would vanish halfway there.
        a.age = 0.0f;
        return true;
    }

    // ONE STEP OF EVERY COLLECT IN PROGRESS. Returns how many ARRIVED this
    // frame -- the caller gives that many kit items and plays the sound.
    //
    // `eye` rather than the feet, because that is what the chip flies to: the
    // curve ends at eye.y + kAbsorbY, which is chest height on a 1.6 m eye.
    int stepGrabs(const Vec3 &eye, float dt) {
        int got = 0;
        for (int i = 0; i < kArrowSlots; ++i) {
            Shaft &a = shafts_[size_t(i)];
            if (a.grabMs < 0.0 || (!a.stuck && !a.live)) continue;
            a.grabMs += double(dt) * 1000.0;
            const double kk = a.grabMs / kAbsorbFlyMs;
            const float k = kk >= 1.0 ? 1.0f : (kk <= 0.0 ? 0.0f : float(kk));
            const float e = k * k * (3.0f - 2.0f * k);   // leaves gently, arrives fast
            const Vec3 to{eye.x, eye.y + kAbsorbY, eye.z};
            a.pos.x = a.from.x + (to.x - a.from.x) * e;
            a.pos.y = a.from.y + (to.y - a.from.y) * e + sinf(e * 3.14159265f) * 0.3f;
            a.pos.z = a.from.z + (to.z - a.from.z) * e;
            // IT SPINS ON THE WAY IN, which is the one thing a chip cannot do
            // and the shaft can: publish already turns the fletching about the
            // shaft off `roll`, so this costs a line and reads as being pulled
            // rather than dragged.
            a.roll += kArrowRoll * dt;
            if (k >= 1.0f) {
                a = Shaft{};   // both flags cleared -- see publish
                ++got;
            }
        }
        return got;
    }

    void publish(World &world) const {
        if (!ready()) return;
        for (int i = 0; i < kArrowSlots; ++i) {
            const Shaft &a = shafts_[size_t(i)];
            if (!a.live && !a.stuck) {
                world.setArrowInstance(i, model_, nullptr, 0.0f, 0.0f, 0.0f, false);
                continue;
            }
            // THE SHAFT RUNS DOWN THE MODEL'S LOCAL Z, POINT AT THE LOW END.
            // arrow.vox is one voxel wide and nine long down the file's y --
            // which is this z after scene/vox.h's y-up conversion -- with the
            // head at y=0 and the two fletching voxels at y=8. So the arrow's
            // NOSE is its -z, and putting the flight direction in the third
            // column flew it tail first. It did, visibly, from the day it was
            // written; nobody saw it while a held voxel was eleven millimetres
            // and the shaft was a speck.
            //
            // A HALF TURN, NOT A NEGATED COLUMN. Flipping one column alone
            // gives a determinant of -1 -- a mirror, which reverses the winding
            // of every triangle and turns the outward normals in. Negating TWO
            // is a rotation: (-r, u, -f) is the same frame spun half a circle
            // about u, so the model's -z lands on the flight direction and the
            // matrix stays a rotation. This is the same trap render/
            // butterflies.h documents for the same reason.
            const Vec3 f = a.dir;
            Vec3 up(0.0f, 1.0f, 0.0f);
            if (fabsf(f.y) > 0.99f) up = Vec3(1.0f, 0.0f, 0.0f);
            Vec3 r = cross(up, f);
            const float rl = sqrtf(maxf(1e-8f, lengthSq(r)));
            r = r * (1.0f / rl);
            const Vec3 u = cross(f, r);

            // ...and the roll, which turns the other two axes about the shaft
            // and leaves the shaft itself alone. A round arrow would show
            // nothing; this one has fletching, which is what there is to see.
            const float cr = cosf(a.roll), sr = sinf(a.roll);
            const Vec3 rr = r * cr + u * sr;
            const Vec3 uu = u * cr - r * sr;

            const float s = VOXEL_M;
            const float m[9] = {-rr.x * s, uu.x * s, -f.x * s, -rr.y * s, uu.y * s,
                                -f.y * s, -rr.z * s, uu.z * s, -f.z * s};
            // The mesh runs from its own corner and `pos` is the middle of the
            // shaft, so the translation is the centre less the model's own
            // half-box carried down the SAME three axes the matrix uses --
            // which are now the turned ones.
            const Vec3 corner = a.pos - (rr * (-0.5f * float(sx_) * s) +
                                         uu * (0.5f * float(sy_) * s) +
                                         f * (-0.5f * float(sz_) * s));
            // NOTHING SAYS HOW FAR IT FLEW. World::place works that out from
            // the transform this hands it and the one it handed last frame,
            // which is why a shaft can no longer be launched across the screen
            // with a motion vector of zero -- see the note over place().
            world.setArrowInstance(i, model_, m, corner.x, corner.y, corner.z, true);
        }
    }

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
