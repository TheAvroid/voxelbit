#pragma once
// ---------------------------------------------------------------------------
// WHAT THE ASSAULT RIFLE THROWS.
//
// (user 2026-09-17: "currently the gun hits when left clicking. instead of that
// happening, have it shoot bullets then give the gun recoil when it shoots.
// create a 1 voxel bullet when it shoots. have it share the same properties as
// the spark voxel. so the bullet should appear at the tip of the gun and travel
// straight." / "also have the guns bullets take out a small chunk of the
// environment much like the arrow does.")
//
// -- WHY THIS IS NOT Arrows, WHICH IT OTHERWISE LOOKS LIKE ------------------
//
// An arrow is a SHAFT: it has a model with an orientation, it rolls about its
// own axis in flight, it arcs under gravity, and when it stops it STAYS, stuck
// in whatever it hit, as something you can walk up to and look at. Every one of
// those is state this file would have to carry and then ignore.
//
// A bullet is a point that goes in a straight line and stops existing. It has
// no gravity (see kBulletDrop), no roll, no pointing direction worth storing
// and nothing to leave behind. Sharing Arrows would mean a second set of
// branches through every one of those behaviours, in the file that already
// carries the bow's.
//
// WHAT IT DOES SHARE is the shape of the update: a substepped march so a round
// travelling 120 m/s cannot tunnel through a wall between two frames, the same
// question asked of the world on each substep, and impacts reported as a list
// rather than a flag because two can land on one tick.
//
// -- IT IS THE SPARK'S VOXEL, AND THAT IS THE USER'S ASK --------------------
//
// "have it share the same properties as the spark voxel." So this owns no
// model and no material: Particles::sparkModel() is handed in and published
// into this band's slots. The spark is one voxel of a PRIVATE emissive
// material (see V6Params::emitters and the long note in particles.h about what
// it cost to get one), which is exactly what a tracer round should look like --
// and it costs the 255-entry palette nothing, which nothing else in this engine
// can currently say.
// ---------------------------------------------------------------------------
#include <functional>
#include <vector>

#include "core/vecmath.h"
#include "world/world.h"
#include "player/player.h"

namespace v2 {

// kBulletSlots and kBulletSlot0 are declared in gpu/world.h with the rest of
// the flyer band -- see the note there for why the count lives beside the
// array's length and not beside the population.

// 120 m/s. Not a real muzzle velocity -- a real one crosses this whole map in
// under a second and would never be seen. This is fast enough to read as a
// bullet and slow enough to watch, which is the same trade v1 made for its
// arrow at 40.
inline constexpr float kBulletSpeed = 120.0f;   // (the old game speed -- see kMuzzleHunt)
// THE GAME SPEED AGAIN (user 2026-09-30, later: "restore the bullet
// velocity"). Real muzzle speeds (853 / 940 m/s) were tried the same day and
// taken back. Both guns fire at kBulletSpeed; the names stay so fireGun reads
// one per gun.
// REAL MUZZLE SPEEDS, AND NO WAIT AT THE MUZZLE (user 2026-11-09, fps.bat: "make the bullet impact hit scan" -> "and make
// the bullet speed to match real life"): an M4-class 5.56 mm's ~910 m/s, a .308 hunting rifle's ~850, a .357 revolver's
// ~440 -- a round crosses fps.bat's 64 m in under a tenth of a second (it lands as a hitscan would), and a long shot
// still has its real flight and drop. kBulletSpeed (120) stays the name of the old game speed.
inline constexpr float kMuzzleHunt = 850.0f;
inline constexpr float kMuzzleRifle = 910.0f;
inline constexpr float kMuzzlePistol = 440.0f;
// how far a round is followed -- the solids gather does not reach further
inline constexpr float kBulletRangeM = 150.0f;
inline constexpr float kTracerGapM = 0.6f;   // the streak's spacing -- kTracerVox of them, 3 m

// A ROUND DOES NOT DROP. "travel straight", and at this range it is also true:
// 50 m at 120 m/s is 0.4 s, which is 80 cm of real drop -- but the ask is a
// straight line and a straight line is cheaper to be sure of. Kept as a named
// zero rather than deleted so the day somebody wants ballistics there is one
// place to put them.
// ...AND NOW IT HAS SOME (user 2026-09-30: every object under one gravity).
// The gun ZEROES on what is under the crosshair instead -- see fireGun -- so
// the arc still lands where you point.
inline constexpr float kBulletDrop = kGravity;

// Long enough to cross the map, short enough that a shot into the sky does not
// sit in a slot for ever. 120 m/s for 1.2 s is 144 m; nuketown is 98 m on its
// long axis.
inline constexpr float kBulletLifeS = 1.2f;

// The march step, in metres. A round covers 2 m in a 60 Hz frame, so the frame
// itself is far too coarse a step to ask the world anything on -- at one test
// per frame a bullet passes clean through any wall thinner than two metres.
// 10 cm is the voxel, which is the finest answer the world can give.
inline constexpr float kBulletStepM = 0.10f;

// How far out the solids gather reaches while a round is up. Arrows use 90 m
// for the same reason; a bullet is faster but does not live as long.
inline constexpr float kBulletSolidsM = 90.0f;

// -- THE CYCLIC RATE, AND THE CLIMB THAT GOES WITH IT ----------------------
//
// 200 ms is 300 rounds a minute (user 2026-09-17: "slow down the firerate in
// half"). It shipped at 100 -- a real assault rifle's 600 -- and that is a lot
// of remeshing when every round takes a chip out of the map, as well as being
// faster than the eye can follow a tracer.
//
// IT NOW MATCHES THE RECOIL CURVE, which is a happy accident worth keeping: the
// kick is 40 ms out and 200 ms back, so at 200 ms between rounds the gun very
// nearly settles between shots and then is thrown again. At 100 it never came
// home at all.
inline constexpr double kBulletIntervalMs = 200.0;
// -- ...AND THE PISTOL'S, WHICH IS SLOWER ---------------------------------
//
// (user 2026-09-18: "left clicking the pistol is not fireing bullets. fix
// that. there should only be 6 bullets fired until the pistol has to
// reload.")
//
// 350 ms is 170 rounds a minute. It is a CHOICE and the ask did not make it:
// what was asked for is that the trigger works and that the magazine holds
// six. But the same button behaves the same way on both guns -- held, it
// repeats -- and a pistol repeating at the rifle's 300 rpm is a pistol firing
// like a rifle, which is the one thing about it anybody would notice. At 350
// a held trigger empties six rounds in two seconds.
//
// THE RECOIL CURVE IS STILL THE RIFLE'S (kRecoilOutS and the four terms under
// it). It is a viewmodel kick and a pistol's is not obviously different at
// this size; give it its own when it is worth a second set of numbers.
inline constexpr double kPistolIntervalMs = 350.0;
// ...and how far the VIEW climbs per round, in degrees. A third of a degree:
// a ten-round burst walks the aim up three and a half, which is felt and not
// fought. Not decayed -- see App::fireRifle.
inline constexpr float kRifleClimbDeg = 0.34f;

// HOW FAR OUT THE BARREL AND THE CROSSHAIR MEET, in metres. The round starts at
// the muzzle and is aimed at a point this far along the view axis, so the two
// lines converge there and are within a few centimetres of each other over the
// whole of this map -- which is 98 m on its long axis. See App::fireRifle.
inline constexpr float kBulletConvergeM = 60.0f;

// ---------------------------------------------------------------------------
class Bullets {
  public:
    struct Round {
        Vec3 pos{0, 0, 0};
        Vec3 vel{0, 0, 0};
        float age = 0.0f;
        bool live = false;
        int chip = 1;   // the crater's radius, voxels -- the gun's; see launch
        float muzzle = 0.0f;   // its muzzle speed at launch -- which gun fired it (kMuzzleHunt: the hunting rifle)
        float dist = 0.0f;   // metres flown -- the arming distance and the range
        // -- HAS IT BEEN DRAWN WHERE IT WAS BORN ---------------------------
        //
        // (user 2026-09-17, twice: "the bullet doesnt seem to be coming from
        // the tip of the assault rifle".)
        //
        // THE MUZZLE WAS ALWAYS RIGHT AND NOBODY COULD EVER SEE IT. launch()
        // and update() run in the same frame, so a round was moved before it
        // was ever published -- and at 120 m/s a 60 Hz frame is TWO METRES. Its
        // first appearance was two metres downrange, well past the barrel and
        // past the player's own shoulder, which reads exactly like a tracer
        // coming from somewhere else.
        //
        // So the frame it is fired on, it does not move. One frame at the
        // barrel is 16 ms, which is a muzzle flash -- and the flash is at the
        // muzzle because that is literally where it is.
        bool born = true;
        int from = 0;   // who fired it: 0 the player, 1 the bot (fps.bat's fight, 2026-11-09) -- see hitActor
        // HIT-SCAN (user 2026-11-18: "make sure that guns are hit scans just like the zombies mode was"): the whole
        // flight is marched the frame the round is fired (resolve) -- what it strikes is struck then, wherever it
        // is. After that it is only the tracer, flying straight to `endDist` along its line with no more tests.
        bool spent = false;
        float endDist = 0.0f;
    };

    // WHERE ONE STOPPED AND WHICH WAY IT WAS GOING. The direction is what the
    // chip needs -- App::arrowChip backs off along it and re-probes, so that a
    // bullet and an arrow classify what they hit through the one function that
    // decides rock-or-trunk-or-ground for every blow in the game.
    // THE ROUND THE ACTOR TEST IS ASKING ABOUT -- its crater, which says the gun (the hunting rifle's is twice the others':
    // user 2026-11-19, "have the zombies take 2 shots to kill with the hunting rifle. one shot to the head")
    int resolvingChip = 1;
    float resolvingMuzzle = 0.0f;   // (since 2026-11-19 the hunting rifle's crater is the others' size -- this tells the gun)
    struct Impact {
        Vec3 at{0, 0, 0};
        Vec3 dir{0, 0, 1};
        int chip = 1;   // the round's own crater -- see Round::chip
        int from = 0;   // who fired it (launch's `shooter`)
    };

    // The spark's one-voxel model, borrowed rather than loaded. -1 until
    // Particles has been through its own load, which is why this is a call and
    // not a constructor argument.
    void useModel(int model) { model_ = model; }
    bool ready() const { return model_ >= 0; }

    // `chip` IS THE GUN'S CRATER, carried by the round to wherever it lands
    // (user 2026-09-29: "double the size of the sphere of the chunk the hunting
    // rifle bullet takes out of the terrain").
    // Which round it is, or -1 -- see steer.
    int launch(const Vec3 &from, const Vec3 &dir, int chip = 1, float speed = kMuzzleRifle, int shooter = 0) {
        if (!ready()) return -1;
        int slot = -1;
        float oldest = -1.0f;
        for (int i = 0; i < kBulletRounds; ++i) {
            if (!r_[size_t(i)].live) {
                slot = i;
                break;
            }
            if (r_[size_t(i)].age > oldest) {
                oldest = r_[size_t(i)].age;
                slot = i;
            }
        }
        if (slot < 0) return -1;
        const float l = sqrtf(maxf(1e-8f, lengthSq(dir)));
        Round &b = r_[size_t(slot)];
        b = Round{};
        b.pos = from;
        b.vel = dir * (speed / l);
        b.live = true;
        b.chip = chip;
        b.muzzle = speed;
        b.from = shooter;
        b.born = true;   // drawn at the barrel before it is allowed to travel
        return slot;
    }

    // -- A ROUND FOLLOWS WHAT IT WAS FIRED AT (user 2026-09-30: "im clearly
    //    hitting the camel with my bullet but its not registering") ----------
    // At 120 m/s a round takes a third of a second to cross 40 m, and a running
    // camel is 1.5 m on by then: the round arrived where the crosshair had been.
    // The app keeps the point of the animal the crosshair was on and calls this
    // each frame; the round turns onto it at its own speed, so the shot lands
    // where it was seen to land. False (and nothing changed) if it is gone,
    // still at the barrel, or would have to turn more than kSteerMaxRad.
    static constexpr float kSteerMaxRad = 0.6f;
    bool steer(int i, const Vec3 &to) {
        if (i < 0 || i >= kBulletRounds) return false;
        Round &b = r_[size_t(i)];
        if (!b.live || b.spent) return false;   // (a hit-scan round has already landed -- see Round::spent)
        const Vec3 d = to - b.pos;
        const float dl = sqrtf(maxf(1e-8f, lengthSq(d))), sp = sqrtf(maxf(1e-8f, lengthSq(b.vel)));
        const float cosA = (d.x * b.vel.x + d.y * b.vel.y + d.z * b.vel.z) / (dl * sp);
        if (cosA < cosf(kSteerMaxRad)) return false;
        b.vel = d * (sp / dl);
        return true;
    }

    // WHERE THE ROUND WAS AND WHERE IT IS GOING -- see Arrows::LifeF, which
    // this mirrors and which explains why a point is not enough. A bullet steps
    // at kBulletStepM and is faster than a shaft, so it is the worse case of
    // the two.
    using LifeF = std::function<bool(const Vec3 &, const Vec3 &)>;

    // -----------------------------------------------------------------------
    // MARCHED, NOT STEPPED. See kBulletStepM: the frame is far too coarse to
    // ask the world on, so each round walks its own path in voxel-sized pieces
    // and the world is asked at every one of them.
    //
    // THE FIRST STEPS ARE NOT TESTED. A round is born at the muzzle, which is a
    // metre in front of the eye and can easily be inside a wall the player is
    // standing against -- and an ungated test then detonates it in the player's
    // face. Arrows::launch has the same guard and the same reason; this one
    // arms on distance rather than on open air because a bullet is not slow
    // enough for the difference to matter.
    // -----------------------------------------------------------------------
    // `hitLife` ends a round WITHOUT an impact -- a round that killed a deer
    // must not also dig a crater in the ground behind it. `hitBody` is the
    // loose bodies (felled trees, their pieces, chips), which the WalkWorld
    // does not hold, and ends it WITH one (user 2026-09-29: "make sure the
    // bullet can damage everything").
    // ...AND THE FIGHTERS (fps.bat, 2026-11-09: "spawn a bot ... with an ar. let it shoot the player ... let the player
    // shoot the bot"): (who fired it, from, to) -> true when it struck a body that is not the shooter's own (the round
    // stops; nothing is chipped -- a hit is spent on the body, as a kill on the life is)
    using ActorF = std::function<bool(int, const Vec3 &, const Vec3 &)>;

    void update(float dt, const WalkWorld &w, const LifeF &hitLife = nullptr, const LifeF &hitBody = nullptr,
                const ActorF &hitActor = nullptr) {
        impacts_.clear();
        if (!ready() || dt <= 0.0f) return;
        for (int i = 0; i < kBulletRounds; ++i) {
            Round &b = r_[size_t(i)];
            if (!b.live) continue;
            // (NO FRAME AT THE MUZZLE ANY MORE -- user 2026-11-09: "make the bullet impact hit scan": the round flies
            //  from the frame it is fired, so the hit lands at once. Round::born is still set by launch and cleared here.)
            b.born = false;
            b.age += dt;
            if (b.age >= kBulletLifeS || b.dist >= kBulletRangeM) {
                b.live = false;
                continue;
            }
            if (!b.spent) resolve(i, b, w, hitLife, hitBody, hitActor);
            // ...THE TRACER: straight down its line from the muzzle to where it landed, at the gun's speed
            const float sp = sqrtf(maxf(1e-8f, lengthSq(b.vel)));
            b.dist += sp * dt;
            if (b.dist >= b.endDist) {
                b.live = false;
                continue;
            }
            b.pos = b.pos + b.vel * dt;
        }
    }

    // THE WHOLE FLIGHT, AT ONCE (see Round::spent): marched as before -- voxel steps, the same drop, the same tests in
    // the same order -- to the first thing it meets or kBulletRangeM. The fine step asks only the cheap point tests
    // (the fighters, the world); the life and the loose bodies are asked once per kResolveBlock steps over the segment
    // walked, because LifeHits::along walks every flyer slot and 1,500 of those in one frame was a hitch. A body met
    // in a block is found again step by step there, so its crater lands on it.
    static constexpr int kResolveBlock = 20;   // 2 m at kBulletStepM
    void resolve(int i, Round &b, const WalkWorld &w, const LifeF &hitLife, const LifeF &hitBody, const ActorF &hitActor) {
        const Vec3 start = b.pos;
        const float speed = sqrtf(maxf(1e-8f, lengthSq(b.vel)));
        const float h = kBulletStepM / speed;
        Vec3 path[kResolveBlock + 1];
        int n = 0;   // the armed positions walked this block (path[0] is where it began)
        Vec3 end = b.pos;
        bool impact = false;
        Vec3 impactDir = b.vel * (1.0f / speed);
        int stop = 0;   // 0 flying, 1 a fighter, 2 the world, 3 out of range
        while (stop == 0) {
            b.vel.y -= kBulletDrop * h;
            const Vec3 next = b.pos + b.vel * h;
            b.dist += sqrtf(lengthSq(next - b.pos));
            const Vec3 dir = b.vel * (1.0f / sqrtf(maxf(1e-8f, lengthSq(b.vel))));
            if (b.dist > kBulletArmM) {
                if (n == 0) path[0] = b.pos;
                path[++n] = next;
                resolvingChip = b.chip;   // (the round being asked about -- its crater...)
                resolvingMuzzle = b.muzzle;   // (...and the gun it came from, by its muzzle speed)
                if (hitActor && hitActor(b.from, b.pos, next)) stop = 1;
                else if (insideWorld(w, next)) stop = 2;
            }
            if (stop == 0 && b.dist >= kBulletRangeM) stop = 3;
            if (n > 0 && (stop != 0 || n >= kResolveBlock)) {
                // the life on this block's segment, nearer than whatever stopped it (a kill digs nothing)
                if (hitLife && hitLife(path[0], path[n])) {
                    end = path[n];
                    stop = 4;
                    break;
                }
                if (hitBody && hitBody(path[0], path[n])) {
                    int k = 1;
                    while (k < n && !hitBody(path[k - 1], path[k])) ++k;
                    end = path[k];
                    impact = true, impactDir = dir;
                    stop = 5;
                    break;
                }
                path[0] = path[n];
                n = 0;
            }
            b.pos = next;
            end = next;
            if (stop == 2) impact = true, impactDir = dir;
        }
        if (impact) impacts_.push_back({end, impactDir, b.chip, b.from});
        static const bool kSay = std::getenv("V2_HUNT_TEST") != nullptr;   // where a miss went
        if (kSay && stop == 2)
            std::printf("v2: round %d stopped in the world after %.1f m at (%.1f %.1f %.1f)\n", i, double(b.dist),
                        double(end.x), double(end.y), double(end.z));
        // ...and from here the round is its tracer: back at the muzzle, aimed straight at where it landed
        const Vec3 line = end - start;
        const float len = sqrtf(maxf(1e-8f, lengthSq(line)));
        b.spent = true;
        b.pos = start;
        b.dist = 0.0f;
        b.endDist = len;
        b.vel = line * (speed / len);
    }

    // One flyer slot per round, exactly as the sparks are drawn -- see
    // Particles::publish, whose note on the scale is the one that matters: a
    // flyer's object space is ALREADY metres, so the transform is a turn and a
    // translation and nothing else. A bullet does not turn, so it is the
    // identity and a translation.
    void publish(World &world) const {
        for (int i = 0; i < kBulletRounds; ++i) {
            const Round &b = r_[size_t(i)];
            if (!b.live || model_ < 0) {
                for (int j = 0; j < kTracerVox; ++j)
                    world.setFlyerInstance(kBulletSlot0 + i * kTracerVox + j, -1, nullptr, 0.0f, 0.0f,
                                           0.0f, nullptr, false);
                continue;
            }
            const float m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            const float h = 0.5f * VOXEL_M;
            // -- THE LAST ARGUMENT IS `show` AND IT WAS FALSE ---------------
            //
            // Every round was launched, marched, tested and reported an impact
            // exactly as it should -- and was then published INVISIBLE. See
            // World::setFlyerInstance: `ok = show && m && model >= 0`, so a
            // false there is a slot that carries a model and draws nothing.
            //
            // It reads like the `false` two lines up in the dead branch, which
            // is what made it easy to write and impossible to see: that one is
            // correct, because a slot with no round in it must NOT draw. This
            // one is the live path. The user's report was "I dont see the spark
            // voxel coming out of the gun", and the log said the rounds were
            // there -- both were true at once.
            // THE STREAK: the round and kTracerVox - 1 voxels back along its
            // line, kTracerGapM apart, never further back than the barrel.
            const float sp = sqrtf(maxf(1e-8f, lengthSq(b.vel)));
            const Vec3 back = b.vel * (-1.0f / sp);
            for (int j = 0; j < kTracerVox; ++j) {
                const float d = float(j) * kTracerGapM;
                const int slot = kBulletSlot0 + i * kTracerVox + j;
                if (j > 0 && d > b.dist) {
                    world.setFlyerInstance(slot, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
                    continue;
                }
                const Vec3 p = b.pos + back * d;
                world.setFlyerInstance(slot, model_, m, p.x - h, p.y - h, p.z - h, nullptr, true);
            }
        }
    }

    const std::vector<Impact> &impactsThisTick() const { return impacts_; }

    // -- AND THE LIST HAS TO BE EMPTIED BY SOMEONE WHEN NOTHING IS FLYING ----
    //
    // `impacts_` is cleared at the top of update(), and App only calls update()
    // while inFlight() > 0. The round that has just landed is the round that
    // takes inFlight() to zero -- so from the frame after an impact, update()
    // stops being called, the list is never cleared, and App's drain loop
    // replays the SAME impact for ever. Measured at 18 replays of one shot
    // before the capture, each one a fresh 90 m collider gather and a fresh
    // carve attempt at a hole that is already there.
    //
    // It cannot be fixed by calling update() unconditionally: the gather is
    // what the gate exists to avoid. So the caller clears it instead.
    void clearImpacts() { impacts_.clear(); }
    // Where a round in flight is right now. For the light publish (a tracer is
    // an ember and lights the air around it -- see App::publishSparkLights)
    // and for the headless tests.
    bool at(int i, Vec3 *out) const {
        if (i < 0 || i >= kBulletRounds || !r_[size_t(i)].live) return false;
        if (out) *out = r_[size_t(i)].pos;
        return true;
    }

    int inFlight() const {
        int n = 0;
        for (int i = 0; i < kBulletRounds; ++i)
            if (r_[size_t(i)].live) ++n;
        return n;
    }

  private:
    // -- HOW FAR A ROUND FLIES BEFORE IT IS ALLOWED TO HIT ANYTHING -------
    //
    // (user 2026-09-17: "the chunking mechanic from the bullet doesnt work
    //  point blank. fix this.")
    //
    // IT WAS A METRE AND A HALF, AND THAT IS THE WHOLE BUG. A round is born at
    // the MUZZLE (see HeldItem::muzzle), which is already out past the body --
    // so the metre and a half was not clearing the player, it was deleting the
    // first fifteen substeps of every shot. Anything closer than that could
    // not be hit at all: the round flew through the wall and armed on the far
    // side of it.
    //
    // ONE SUBSTEP IS WHAT IS ACTUALLY NEEDED. The arming exists so a round
    // cannot register against whatever the muzzle is momentarily inside of on
    // the frame it is created -- the held model's own grid, or a wall the
    // player is leaning on as the pose swings. A single kBulletStepM covers
    // that and nothing more.
    //
    // AND PRESSING THE MUZZLE INTO A WALL AND FIRING SHOULD CUT THE WALL.
    // That is the case being asked for, and it is also the correct one: there
    // is no reading of a gun in which the round goes somewhere else.
    static constexpr float kBulletArmM = kBulletStepM;

    int model_ = -1;
    Round r_[kBulletRounds];
    std::vector<Impact> impacts_;
};

}  // namespace v2
