// ---------------------------------------------------------------------------
// player.h -- a person standing on the ground, rather than a camera in space.
//
// The constants are ported from the JS engine's sim/player.js rather than
// invented, because that feel was already tuned and there is no reason for the
// two engines to walk differently. They convert exactly: that engine measures
// in VOXELS and v2 measures in METRES, and a voxel is 10 cm. The head bob is
// the exception, and knowingly so -- see kBobRate.
//
//     WALK 46 vox/s   -> 4.6 m/s        JUMP 66 vox/s -> 6.6 m/s
//     (jump since raised -- see jumpVel; the walk went up to 9.2 and has
//      since come back to 4.97, which is within a rounding error of the
//      original 4.6 -- see the note on walk)
//     SPRINT x1.85                      GRAVITY 200   -> 20 m/s^2
//     EYE 20 vox      -> 2.00 m         (was 18; see below)
//
// THE EYE IS THE ONLY HEIGHT THIS ENGINE HAS. The table above used to carry
// both an eye at 18 voxels and a height at 20, which is the right relationship
// for a body -- the top of a head is a couple of voxels above the eyes in it.
// But nothing ever read the second number: collision is a vertical cylinder
// tested in x and z, there is no head to bump on anything, and the camera is
// the whole of the figure as far as the engine is concerned. So a "height" of
// 20 that put the viewpoint at 18 was a figure that measured 20 on paper and
// stood 1.8 m in the world, which is what it looked like. The eye is 20 voxels
// now and the number means what it says.
//
// Gravity is 20 m/s^2, not 9.81. Real gravity makes a jump feel like a moon
// landing -- the arc is right but it takes twice as long, and the hang time
// reads as floating. Doubling it keeps the same jump height at twice the
// cadence, which is what every first-person game does and why they all feel
// crisper than reality.
//
// THE GROUND IS QUERIED, NOT TRACED. The terrain is a height field and a pure
// function of position, so the surface under the player is a direct evaluation
// -- no ray, no acceleration structure, no dependence on which chunks happen to
// be resident. That also means the player can walk into terrain the renderer
// has not built yet without falling through the world.
//
// THE TREES AND ROCKS ARE SOLID, and they are solid without a ray either. Each
// one is placed with a measured collider beside its instance transform (see
// collide.h), and the player is handed the handful of them that are nearby. So
// both halves of the world are queried the same way -- the ground by evaluating
// it, the decor by looking in a short list -- and neither of them has to ask
// the GPU where anything is.
//
// They are NOT solid in the same way as each other, because they are not the
// same kind of obstacle:
//
//   A TRUNK is a wall at every height and never a floor. Its top is a canopy
//   twenty metres up, and a body put on top of that would be standing in the
//   air over a tree.
//
//   A ROCK is a floor with a top, which is all it takes to be a wall as well:
//   the step logic already refuses a surface more than stepUp above the feet.
//   That one rule gives a small stone you step onto, a boulder you are stopped
//   by, and a rock you can land on from a jump, without any of the three being
//   written down separately.
// ---------------------------------------------------------------------------
#pragma once

#include "player/collide.h"
#include "world/voxelworld.h"

namespace v2 {

// The ground, plus whatever decor is close enough to matter. The solids are
// borrowed for the call and not kept: the viewer regathers them every tick,
// because which chunks are resident changes underfoot.
struct WalkWorld {
    const VoxelTerrain *terrain = nullptr;
    // WHERE THE HOLES ARE. Null until something has dug one, and null is a
    // legal answer meaning "the generator's world is the whole world" -- see
    // TerrainProbe, which is what reads this. It is here beside the terrain
    // rather than passed alongside it because the two together ARE the ground:
    // anything holding one and not the other is looking at a world that has
    // not been dug in.
    const EditStore *edits = nullptr;
    const Solid *solids = nullptr;
    int solidCount = 0;
    // 256 bytes, nonzero where a voxel id is a LEAF (Palette::isFoliage). An
    // airborne body flies through these -- see Player::blockedAt. Null: every
    // voxel is a wall, which is what every caller that does not fill it gets.
    const uint8_t *foliage = nullptr;
    // THE LIFE, TO THE PLAYER'S STEP ONLY (user 2026-10-19: "also give the life hitboxes too, again make them voxel
    // accurate ... the boxes were too big/ were not huggin the life"): HOW MANY voxels of the animals, as drawn now,
    // the upright box -- half-width w about (x, z), feetY to headY -- holds. A count and not a yes, so a step may be
    // judged by whether it goes deeper (see moveAxis). Null (every other caller): no animals.
    // See ForestApp::walkWorldWithLife and World::flyerBoxCount.
    int (*lifeIn)(const void *ctx, float x, float z, float feetY, float headY, float w) = nullptr;
    const void *lifeCtx = nullptr;
};

// ---------------------------------------------------------------------------
// THE TOP OF THE GROUND AT A WORLD POINT -- WITH THE HOLES IN IT.
//
// EVERY QUERY IN THIS FILE USED heightVox, which is the GENERATOR's top and
// cannot see an edit. The result was reported plainly: "I created a hole, then
// when I try to go inside the hole the player still floats above it. its like
// the missing terrain is missing from the renderer but still there in memory."
// It is the other way round -- the terrain really is gone, and the BODY was
// the only thing still reading a world nobody had dug in. The mesher, the
// physics ground patch, the swing ray and World::terrainSolidAt had all been
// moved onto the edit layer one at a time; the walk never was.
//
// WalkWorld has carried `edits` all along for exactly this. TerrainProbe is the
// one implementation of "generated, then edited", so routing through it means
// the floor you stand on is the floor that is drawn, by construction.
//
// A COLUMN WITH NOTHING DUG IN ITS CHUNK COSTS WHAT IT ALWAYS DID -- probe
// topVox returns heightVox the moment EditStore::get comes back empty, which
// is every column in the world bar the handful anyone has hit.
// ---------------------------------------------------------------------------
inline int walkTopVox(const WalkWorld &w, int i, int j) {
    if (!w.terrain) return 0;
    TerrainProbe probe(w.terrain, w.edits);
    return probe.topVox(i, j);
}

// ...and the same answer in metres, as the top SURFACE -- which is what every
// caller here actually wanted. +1 because a column of height h fills voxel h,
// so its surface is the top of that voxel.
inline float walkGroundM(const WalkWorld &w, float x, float z) {
    return float(walkTopVox(w, int(floorf(x / VOXEL_M)), int(floorf(z / VOXEL_M))) + 1) * VOXEL_M;
}

// ---------------------------------------------------------------------------
// Is this point inside the world?
//
// The same two tests the swing uses, asked of a point rather than of a ray: the
// terrain is a height field, so one comparison; a trunk or a boulder is the
// upright ellipse the body already walks into.
//
// HERE RATHER THAN WITH EITHER OF ITS CALLERS, because both of them ask exactly
// this and a second copy would be two answers to one question. An arrow buries
// itself in whatever it meets first (render/arrows.h) and a butterfly turns
// away from it (render/butterflies.h) -- different verbs, one predicate, and
// the JS engine's rule under both: ground, trunk or branch alike.
//
// THE MODEL HALF IS THE MODEL'S VOXELS. It used to be the collider ellipse,
// which is a cylinder the width of the widest two metres above a model's base:
// an arrow stopped in mid-air a metre off the side of a boulder, and a flier
// turned away from a column of nothing above a rock. See solidAtWorld.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// THE LAKE OVER ONE COLUMN: its surface, its bed, and whether there is one.
//
// v1 asks `waterAt(x, z, y, z)` once per probe height. On a heightfield that is
// the same two numbers compared twice, so this answers once and the probes are
// comparisons -- and it goes through VoxelTerrain's own depth rule, so the
// body cannot believe in water the mesher did not draw. That mattered: before
// the depth rule there were columns every predicate called wet that held no
// water at all, and a swimmer would have floated in them.
// ---------------------------------------------------------------------------
struct Lake {
    bool any = false;
    float bedM = 0.0f;   // bottom of the first water voxel
    float topM = 0.0f;   // top of the last one -- the surface you float at
};

// ...A LEVEL'S OWN WATER (fps.bat's Tallac, user 2026-11-10): a level paints its lake as a sheet of mat::WATER voxels over
// its bed (tools/lodge_gen.py; World::loadLevel maps the sentinel colour to it), which collide.h's volAt reads as air --
// so the body walks the bed, and this tells it the water is there: the highest water voxel in the column under the level
// solid's column top, and the first thing under the water that is not water or air
static_assert(kLevelWaterId == mat::WATER, "collide.h's level water id must be mat::WATER");
inline Lake levelLakeAt(const WalkWorld &w, float x, float z) {
    Lake l;
    for (int q = 0; q < w.solidCount; ++q) {
        const Solid &s = w.solids[q];
        if (!s.svol || !s.col) continue;
        float px = 0.0f, pz = 0.0f;
        solidModelSpace(s, x, z, &px, &pz);
        const int mx = int(floorf(px / VOXEL_M)), mz = int(floorf(pz / VOXEL_M));
        if (mx < 0 || mz < 0 || mx >= int(s.msx) || mz >= int(s.msz)) continue;
        int y = std::min(int(s.col[size_t(mx) + size_t(mz) * size_t(s.msx)]), int(s.vsy) - 1);
        while (y >= 0 && s.svol->get(mx, y, mz) == mat::AIR) --y;
        if (y < 0 || s.svol->get(mx, y, mz) != mat::WATER) return l;   // (the column's top is not water: dry)
        const int top = y;
        while (y >= 0 && (s.svol->get(mx, y, mz) == mat::WATER || s.svol->get(mx, y, mz) == mat::AIR)) --y;
        l.any = true;
        l.bedM = s.baseY + float(y + 1) * VOXEL_M;
        l.topM = s.baseY + float(top + 1) * VOXEL_M;
        return l;
    }
    return l;
}

inline Lake lakeAt(const WalkWorld &w, float x, float z) {
    Lake l;
    if (!w.terrain) return levelLakeAt(w, x, z);
    const VoxelTerrain &t = *w.terrain;
    TerrainMemo memo;
    const int i = int(floorf(x / VOXEL_M)), j = int(floorf(z / VOXEL_M));
    const int line = t.lakeLineAt(t.wx(i), t.wx(j), memo);
    if (line == VoxelTerrain::kNoWaterVox) return l;
    // THE DUG TOP, not the generated one: a pit cut into a lake bed is deeper
    // water, and a swimmer has to be told so or they stand on a bed that has
    // been taken away.
    const int hc = walkTopVox(w, i, j);
    if (!t.wetColumn(i, j, hc, line, memo)) return l;
    l.any = true;
    l.bedM = float(hc + 1) * VOXEL_M;
    l.topM = float(line + 1) * VOXEL_M;
    return l;
}

// Is this height inside that water?
inline bool inLake(const Lake &l, float y) { return l.any && y >= l.bedM && y < l.topM; }

inline bool insideWorld(const WalkWorld &w, const Vec3 &p) {
    // NO TERRAIN IS NOT NOTHING TO HIT (user 2026-09-29: "in the arcade mode,
    // the bullets dont cause an impact anymore"). The arcade's walk world drops
    // the wood's ground (it stood over Nuketown's floor -- see App::walkWorld),
    // and this returned false before it ever asked the solids -- the level is
    // one of them -- so every round flew through every wall.
    const int i = int(floorf(p.x / VOXEL_M)), j = int(floorf(p.z / VOXEL_M));
    const int y = int(floorf(p.y / VOXEL_M));
    if (!w.terrain) return solidsContain(w.solids, w.solidCount, p.x, p.y, p.z, VOXEL_M);
    // ...AND A PIT IS NOT GROUND. An arrow used to bury itself in a phantom
    // surface over a hole and a flier used to turn away from ground that was
    // no longer there -- the same fault as the walk, in two more verbs.
    if (y <= walkTopVox(w, i, j)) return true;
    // THE MODELS ARE ONE LINE NOW, and that is the point rather than the
    // tidiness: this loop used to be written out here, again in Bunnies, and
    // again nowhere at all in the four populations that needed it. See
    // solidsContain in scene/collide.h.
    return solidsContain(w.solids, w.solidCount, p.x, p.y, p.z, VOXEL_M);
}

class Player {
  public:
    // Feet, in world metres. The camera sits `eye` above this.
    Vec3 pos{0.0f, 0.0f, 0.0f};
    float vy = 0.0f;
    bool onGround = false;
    bool onTree_ = false;   // the floor under you is a tree's (its leaves walk on -- see moveAxis)
    bool fly = false;
    // THE WHEEL SETS THE FLIGHT SPEED (user 2026-09-29: "when I am flying, let
    // the scroll wheel adjust the speed of flight"). A multiplier on the x12
    // below, a quarter to eight, stepped by a fixed ratio per notch so every
    // notch feels like the same change. It survives landing: the next take-off
    // is at the speed you chose.
    float flySpeedMul = 1.0f;
    // THE CINEMA'S CLIMB (user 2026-12-01: "implement a new mechanic on cinema mode. t..."): -1..1 of the flight speed up or down, set each frame by
    // the cinema's steering (W flies along the look, its rise included) -- 0 everywhere else
    float flyClimb = 0.0f;
    // DOWN TO A STOP (user 2026-09-30: "let me scroll down the flight speed
    // untill it stops. then I can scroll up again"): the notches run down to
    // kFlySpeedMin and the next one is ZERO -- hovering, not moving -- and the
    // first notch up from zero lands back on kFlySpeedMin.
    // (the top x12, was x8 -- user 2026-10-24: "increase the max fly speed by 50%")
    static constexpr float kFlySpeedMin = 0.05f, kFlySpeedMax = 12.0f, kFlySpeedStep = 1.25f;
    // x10 of the walk (user 2026-10-18: "make the flight 10x walking" -- was x12; x16 for an hour that day while the
    // walk was a quarter slower)
    static constexpr float kFlyWalkMul = 10.0f;
    void nudgeFlySpeed(float notches) {
        if (notches < 0.0f && flySpeedMul <= kFlySpeedMin * 1.001f) { flySpeedMul = 0.0f; return; }   // the stop
        if (notches > 0.0f && flySpeedMul <= 0.0f) { flySpeedMul = kFlySpeedMin; return; }          // and off it
        if (flySpeedMul <= 0.0f) return;
        flySpeedMul = clampf(flySpeedMul * powf(kFlySpeedStep, notches), kFlySpeedMin, kFlySpeedMax);
        if (fabsf(flySpeedMul - 1.0f) < 0.03f) flySpeedMul = 1.0f;   // the default is reachable again
    }
    // IS THE BODY IN A LAKE. Swimming costs a tenth of what walking does (see
    // kExhSwim), and the drain has no other way to tell water from ground.
    bool swimming() const { return swimming_; }
    // The EYE is under the surface -- see the note where it is set. Not the
    // same question as swimming().
    bool submerged() const { return submerged_; }
    // MUSHROOM BOUNCES (user 2026-09-30: "a high quality mushroom bounce sound").
    // A count rather than a flag, so the app cannot miss one between frames or
    // hear one twice; and how far up the compounding chain this one is, 0 on
    // the first mushroom to 1 at kBounceMax -- the sound climbs with it.
    int bounceCount() const { return bounces_; }
    // The decor instance the last bounce was off (slot -1: not one).
    long long bounceChunk() const { return bounceChunk_; }
    int bounceSlot() const { return bounceSlot_; }
    float bounceChain() const { return (bounceMul_ - kBounceGain) / (kBounceMax - kBounceGain); }
    // HARD LANDINGS (user 2026-10-18: "add realistic fall damage"). A count, like bounceCount, so the app cannot
    // miss one or charge one twice; lastFallM is how far that one dropped. Only drops over kFallSafeM are counted,
    // never the end of an arc a mushroom started, never into water. The damage itself is Vitals::fall.
    int fallCount() const { return falls_; }
    float slideSpeed() const { return slideV_; }   // sliding down terrain too steep to stand on, m/s (0: not)
    float lastFallM() const { return lastFallM_; }
    // SEATED IN A VEHICLE, NO FALL (user 2026-11-20: "when I slowly dropped the helicopter on the terrain... it still
    // crashed" -- the log: "helicopter -- down at 3.8 m/s", then "you died -- you hit the ground too hard"): carried
    // with the helicopter, the body counted the whole flight as one arc from its highest point, and the touchdown as the
    // landing at its foot. Called every frame you are in one, the fall starts where you are -- so a landing costs
    // nothing, and a jump out high up is a fall from there
    void seated() { fallTopY_ = fallLastY_ = pos.y; }
    static constexpr float kFallSafeM = 3.75f;       // a drop up to this is free (== kVitFallSafeM; Minecraft's 3, +25% -- user 2026-10-30)
    static constexpr float kFallTeleportM = 2.0f;    // a jump between two updates bigger than this is a teleport

    // THE WHOLE GAIT MOVED DOWN ONE STEP: what used to be a walk is now a run.
    //
    // 9.2 m/s on foot was a sprinter's pace held indefinitely, and sprinting
    // from it reached 17 -- fast enough that the chunk streamer, not the
    // terrain, was setting how far you could see. The anchor for the new
    // numbers is that OLD WALK, kept exactly, as the new top speed:
    //
    //     run  = walk * sprintMul = 4.97 * 1.85 = 9.19  (the old 9.2 walk)
    //     walk = 4.97                                    (a brisk walk)
    //
    // So this is 9.2 / 1.85 rather than a round number, and it is written that
    // way round on purpose: the thing being preserved is the sprint, and the
    // walk is whatever falls out of it. Change sprintMul and this has to move
    // with it or the old walk stops being the new run.
    //
    // Nothing else needed touching. The head bob is expressed as a fraction of
    // `walk` (see updateBob), so the gait rescales itself, and fly mode is
    // walk * 3 and comes down with it.
    // (a quarter slower for an hour on 2026-10-18, then back -- user: "return the running/walking speed of the player
    // back to what it was. along with the flying")
    float walk = 4.97f;       // m/s -- old walk / sprintMul, so sprint == old walk
    float sprintMul = 1.85f;
    // -- AND A QUARTER AGAIN FOR A SPRINTING JUMP ---------------------------
    //
    // "If the player is jumping and sprinting at the same time, have there be a
    // 25% boost to movement speed." A bunny hop, and the rule is both halves at
    // once: sprinting alone is 1.85, jumping alone is 1.0, and the two together
    // are 1.85 x 1.25 = 2.31.
    //
    // IT APPLIES WHILE AIRBORNE, not on the frame the jump is pressed. A boost
    // spent at the moment of takeoff would be one frame of extra speed that the
    // air's own ease (3.2/s against the ground's 14) would then spend the whole
    // arc bleeding off -- which is a jump that feels slightly wrong rather than
    // a jump that goes further. Holding it for the flight is what makes the
    // distance land where a player expects it.
    float sprintJumpMul = 1.25f;
    // The port's was 6.6 (JUMP 66 vox/s), which apexes at 1.09 m. Raised 50%
    // in HEIGHT on the user's ask -- and height goes as v^2/2g, so that is
    // sqrt(1.5) on the velocity, not 1.5. 1.09 m -> 1.63 m, while the hang
    // time only lengthens by 22%, which is the point of taking it this way:
    // 1.5x the velocity would have been a 2.45 m moon jump.
    // RESTORED (user 2026-09-30: "restore the jumping velocity/gravity to how
    // it was"): the player's own 20 m/s^2 and the 8.08 jump, and the fall that
    // winds up exponentially -- the user's named exception to the one-gravity
    // rule (core/physrules.h), which everything else still follows.
    float jumpVel = 8.08f;    // m/s up at the moment of the jump; apex 1.63 m
    float gravity = 20.0f;    // m/s^2

    // -- THE BODY LETS GO AND GOES UP -----------------------------------
    //
    // (user 2026-09-21: "when the player dies, have the player start floating
    //  upwards ... the player can still control the player with the wasd keys.
    //  only the wasds should work breifly before being respawned".)
    //
    // Set by the app on the frame the bar empties and cleared at the respawn.
    // While it is on the body does not fall, does not land and cannot be
    // jumped or crouched: the vertical is this rise and nothing else, and the
    // horizontal is whatever WASD asks for. It is deliberately NOT `fly`, which
    // is a debug mode with its own speeds, its own hazard exemptions and a
    // descent on the same key.
    bool dead = false;
    float deadRiseV = 1.6f;   // m/s -- a drift, not a launch
    // -----------------------------------------------------------------------
    // FALLING GAINS MOMENTUM, PORTED FROM v1 (user 2026-09-13: "when the player
    // falls, apply momentum as they fall. it increases the falling speed the
    // longer the player is falling. v1 did this as well").
    //
    // v1's own note is the argument for it:
    //
    //     "a flat GRAVITY into a -160 terminal hit its cap in 0.8 s, so
    //      anything past a short drop fell at a CONSTANT speed and read as
    //      floating. Gravity now ramps with time spent falling and the terminal
    //      is higher, so a long drop keeps visibly winding up until it lands."
    //
    //     P.fallT = P.vy < 0 ? P.fallT + dt : 0;
    //     const gK = 1 + Math.min(1.125, P.fallT * 0.41);
    //     P.vy = Math.max(-345, P.vy - GRAVITY * gK * dt);
    //
    // THE RAMP STARTS AT 1, which is the load-bearing detail: a jump arc is
    // unchanged, because the clock only runs while vy is NEGATIVE and a jump
    // spends its first half rising. Only the descent winds up.
    //
    // v1's numbers are voxels per second and both engines are 10 cm voxels, so
    // -345 is -34.5 m/s and the coefficients carry over as they are.
    // -----------------------------------------------------------------------
    float fallRamp = 0.41f;    // per second of falling      (v1)
    float fallRampMax = 1.125f;  // so gravity tops out at 2.125x (v1)
    // -- THE TERMINAL IS 75, NOT v1's 34.5, AND THAT IS THE WHOLE FIX ------
    //
    // (user 2026-09-18: "falling still doesnt have proper momentum. look to v1,
    // it did it properly. the fall needs to speed up the longer the player is
    // falling.")
    //
    // EVERY OTHER FALL CONSTANT HERE IS ALREADY v1'S, character for character,
    // and tests/fall_curve_test.cpp runs both rules side by side and gets the
    // same curve to zero. So the arithmetic was never the problem -- the WORLD
    // was. v1's was 384 voxels tall, 38 metres, and a fall in it reached maybe
    // 24 m/s before it landed: still winding up the whole way down, which is
    // what "v1 did it properly" is remembering. v2 has 399 m of relief, so the
    // cap is reachable now -- hit at 1.4 s, after which the speed is CONSTANT
    // and the rest of a long drop reads as floating.
    //
    // That is precisely the failure v1's own note says the ramp was added to
    // cure: "a flat GRAVITY into a -160 terminal hit its cap in 0.8 s, so
    // anything past a short drop fell at a CONSTANT speed and read as
    // floating". v1 fixed it by raising the terminal until it was out of reach
    // of its own world. Ours has to go further because our world is ten times
    // taller.
    //
    // 75 m/s IS REACHED AT ABOUT 2.8 s, roughly 130 m down -- past any cliff in
    // this window, so in practice a fall now accelerates until it lands. It is
    // also still a survivable number to model: terminal for a human is about
    // 55 m/s, and this is a voxel game with a 2.4 km mountain in it.
    float fallTermV = 75.0f;   // m/s (v1 used 34.5, for a world 38 m tall)
    // How fast horizontal velocity chases the input. The ground/air split is
    // v1's; airGripFallT is what turns a fall into momentum.
    float groundGrip = 14.0f;      // 1/s
    float airGrip = 3.2f;          // 1/s at the instant the fall starts
    float airGripFallT = 0.85f;    // s -- the air grip's decay constant
    float airGripMin = 0.45f;      // 1/s floor, so you are never stranded
    float eye = 2.00f;        // 20 voxels -- and the whole of the figure,
                              // since nothing is modelled above the eye

    // -----------------------------------------------------------------------
    // SWIMMING, PORTED FROM v1. Its numbers are in VOXELS PER SECOND; these
    // are the same numbers in metres, since both engines are 10 cm voxels.
    //
    // THE ONE THING THAT MUST NOT BE "IMPROVED": THERE IS NO BUOYANCY. v1 had
    // a damped spring on the eye against a float line, which pulls UP from
    // below and so floats the body automatically -- and its note is explicit
    // that this was removed on request ("if the player is not pressing
    // spacebar, just have the player sink all the way to the bottom"), and
    // that no gain above zero can be a compromise because the spring IS the
    // mechanism. Space is the only upward force. Release it and you sink.
    //
    // GRAVITY IS NOT USED IN WATER. v1: it "winds up to -345 and would drop
    // the player through 4-5 voxels of lake like a stone through air". The
    // sink is a plain terminal velocity instead, eased onto.
    // -----------------------------------------------------------------------
    float swimUp = 1.8f;      // m/s, the rise ceiling      (v1 SWIM_UP 18)
    float swimSink = 1.3f;    // m/s, terminal sink         (v1 SWIM_SINK 13)
    float swimEase = 6.5f;    // 1/s onto either            (v1 SWIM_EASE)
    // HOW DEEP THE WATER MUST BE OVER THE FEET before the body swims rather
    // than wades. v1 tried waist height and measured that its lakes are only
    // 4-5 voxels deep, so a waist test almost never fired; 5 voxels is knee
    // deep and engages in an ordinary lake. v2's lakes are deeper (median 2.1
    // m) so this fires readily, and a shallow wade is still walking.
    float swimDeep = 0.50f;   // m over the feet            (v1 SWIM_DEEP 5)
    float wadeDeep = 0.30f;   // m -- ankle, gates the drag (v1's inWater probe)
    // HOW FAR A SWIMMER MAY CLIMB, against stepUp on land. A bank is a step a
    // treading body should get over without having to find a beach.
    float swimStepM = 1.20f;  // m                          (v1 SWIM_STEP 12)
    // The spring, and it only runs while Space is held.
    float swimK = 2.0f;       // 1/s gain on eye-vs-line    (v1 SWIM_K)
    float swimRise = 1.10f;   // m the line lifts to        (v1 SWIM_RISE 11)
    // THE STROKE. It rides on the Space lift only, never idle. v1 doubled this
    // and SLOWED it together, because a first-order lag tracks a sine at only
    // K/sqrt(K^2+w^2) of its amplitude -- at K=2 against 9 rad/s that is 0.22,
    // so a big number on a fast rock came out as a twitch. At 6 rad/s it is
    // 0.32, and a slower deeper swell reads as water besides.
    float swimBob = 0.65f;    // m                          (v1 SWIM_BOB 6.5)
    float swimBobW = 6.0f;    // rad/s            (v1 SWIM_BOBW 0.006 per ms)
    // Horizontal speed kept while any part of the body is in water. Wading and
    // swimming share it: v1 scales the moment the body is wet.
    float waterSpeed = 0.43f;  //                           (v1 WATER_SPD)
    float halfWidth = 0.26f;  // 2.6 voxels, as in the JS engine

    // How far up a step can be climbed without jumping, and how far down the
    // feet will follow the ground before the player is considered to have
    // walked off an edge. Both matter on voxel terrain: without a step-up the
    // player is stopped by every 10 cm lip, and without the step-down a stride
    // downhill is a series of tiny falls.
    float stepUp = 0.62f;
    float stepDown = 0.62f;

    // How much faster each successive mushroom throws you, and the ceiling on
    // it. 3x the jump speed is 9x the jump height.
    static constexpr float kBounceGain = 1.35f;
    static constexpr float kBounceMax = 3.0f;

    // EVERY mushroom, HALF AS HIGH AGAIN -- and half again is not half again
    // as fast.
    //
    // Height goes as v^2/2g, so this is sqrt on the launch speed every time,
    // exactly as the 50% jump raise above took sqrt(1.5). This factor has been
    // raised twice now and the two compound in HEIGHT, not in speed: it was
    // sqrt(1.25) for a quarter more, and a further half again over that is
    // 1.25 * 1.5 = 1.875, so sqrt(1.875). Taking the naive 1.5 would have been
    // a 125% raise instead of 50%, and a cap worth twenty-five jumps.
    //
    // Applied to the LAUNCH SPEED rather than folded into kBounceGain, because
    // the gain compounds: a factor in there would be 50% on the first bounce,
    // 125% on the second and away. This lifts the whole ladder by the same
    // half, capped rung included -- every rung below is 1.500x what it was:
    //
    //     first mushroom    3.72 m -> 5.58 m
    //     second           6.78 m -> 10.16 m
    //     third           12.35 m -> 18.53 m
    //     capped          18.36 m -> 27.54 m
    //
    // The ceiling is still 3x the jump SPEED in the chain, now landing at
    // 4.108x and 16.875 jump heights. Worth knowing what that reaches: the
    // trees are 30.5 m, so a capped bounce now arrives just under the canopy
    // rather than at half its height.
    static constexpr float kBounceBoost = 1.3693064f;  // sqrt(1.875)

    // How fast the eye catches up after a step, per second. 18 is about a
    // 55 ms tail: long enough to remove the jolt, short enough that the view
    // never feels like it is trailing the body.
    float stepSmooth = 18.0f;

    // The head bob. camBobY is added to the eye, never to `pos` -- physics and
    // ground contact must not see it.
    float bobAmp = 0.0f, bobPhase = 0.0f, camBobY = 0.0f;

    // THE ONE PLACE THAT DELIBERATELY LEAVES THE PORT BEHIND. The JS engine
    // bobs at 0.225 of phase per voxel travelled -- 2.25 per metre -- with a
    // 0.55 voxel swing. Those numbers were tuned against ITS walk speed, and v2
    // doubled that speed, which turned the same bob into a fast shallow tremor:
    // the right total movement, delivered too quickly to read as anything but
    // vibration.
    //
    // Half the rate and twice the swing spreads the same motion over twice the
    // distance -- a slow deep roll that reads as weight rather than jitter. The
    // two go together: halving the rate alone flattens the walk into a drift,
    // and doubling the swing alone is seasickness at this cadence.
    static constexpr float kBobRate = 1.125f;   // radians of phase per metre
    static constexpr float kCamBob = 0.11f;     // 1.1 voxels, twice the port's
    static constexpr float kCamBobRun = 0.65f;  // extra swing once past a walk

    // -- THE CROUCH, from the JS engine's tick-body.js and sim/player.js -----
    //
    // Held, not toggled, and on CAPS LOCK -- which is where that engine put it
    // on 2026-08-05, off Alt, off C before that. DEFBINDS names it
    // `crouch: 'CapsLock'` and BINDNAMES calls the row "crouch / fly down", so
    // the same key descends in flight, and v2 does both.
    //
    // THE DROP IS SEVEN VOXELS, and it is taken off the HEIGHT rather than off
    // the eye. That engine carries both -- EYE 18.5 with HEIGHT 20, CR_EYE 11.5
    // with CR_HEIGHT 13 -- and v2 deliberately carries one number that is both
    // (see the note at the top of this file: nothing is modelled above the
    // eye). 20 -> 13 is the pair that matches what v2's number MEANS, and it
    // is the same seven voxels either way.
    //
    // A FRACTION AND NOT A HEIGHT, so it survives the eye slider: crouching is
    // 65% of however tall you are, not a hardcoded 1.3 m that would put a
    // shortened player's head underground and a raised one's barely lower.
    static constexpr float kCrouchEyeMul = 13.0f / 20.0f;  // CR_HEIGHT / HEIGHT
    static constexpr float kCrouchSpeed = 0.45f;           // CROUCHM
    // 13 per second -- the ~150 ms ease that engine's tick-body.js uses, so the
    // eye sinks rather than snapping. There is nothing to hurry for: v2 has no
    // overhead clearance test to beat (see blocked(), which is a wall at every
    // height), so unlike the port there is no instant collision height that the
    // smoothing has to be kept away from.
    static constexpr float kCrouchRate = 13.0f;

    // -- AND A THIRD ONE: PRONE, which the JS engine does not have ----------
    //
    // KEEP HOLDING THE CROUCH AND YOU LIE DOWN. Not a second key and not a
    // toggle: the crouch is already a held key, so the only thing a held
    // crouch can escalate into is the next stance down. kProneHold is measured
    // from the moment the key goes down, and it is long enough that the crouch
    // has visibly SETTLED first -- at kCrouchRate the eye is within a few
    // centimetres of the crouch by 150 ms, so 350 ms reads as "crouched, then
    // decided to go flat" rather than one long slide past a height nobody saw.
    //
    // FIVE VOXELS, in the same vocabulary as the 20 and the 13 above: a head
    // lifted off the ground looking forward, not a camera buried in the dirt.
    // It is a fraction for the same reason kCrouchEyeMul is -- it has to
    // survive the eye slider.
    static constexpr float kProneEyeMul = 5.0f / 20.0f;  // PR_HEIGHT / HEIGHT
    static constexpr float kProneSpeed = 0.18f;          // a crawl, not a creep
    // FIVE PER SECOND against the crouch's THIRTEEN, because going flat is a
    // move you commit to: roughly half a second to lie down and half a second
    // to get back up, where the crouch is 150 ms of dipping your head. It
    // belongs to the crouch<->prone SEGMENT and applies in both directions --
    // see the ease in update(), where a segment also owns a SPEED CAP for a
    // reason that is not obvious.
    static constexpr float kProneRate = 5.0f;
    static constexpr float kProneHold = 0.35f;  // seconds held before lying down

    // How high the eye is standing right now -- `eye` full up, kCrouchEyeMul of
    // it fully down, and interpolated between while the crouch eases. The JS
    // engine's eyeH, and the reason the crouch is a smooth sink rather than a
    // cut. NOT written back into `eye`, which is a TUNING value the menu edits
    // and a bake writes: folding a crouch into it would bake a crouched player
    // as the height everyone spawns at.
    //
    // ONE NUMBER FOR THREE STANCES: stanceT_ runs 0..2, standing to crouched to
    // prone, and the height is the piecewise walk down that line. A single
    // scalar is what makes the release work -- easing it from 2 to 0 passes
    // THROUGH the crouch height on the way up without ever latching there, so
    // there is no second stance to release and no state that can be left
    // half-standing.
    float eyeHeight() const { return heightAt(stanceT_); }
    // ...at any point on that line. The eye IS the top of the figure, so this is
    // also how tall the body is to a branch (see blockedAt) -- a crouch ducks.
    float heightAt(float t) const {
        const float mul = (t <= 1.0f)
                              ? 1.0f - t * (1.0f - kCrouchEyeMul)
                              : kCrouchEyeMul - (t - 1.0f) * (kCrouchEyeMul - kProneEyeMul);
        return eye * mul;
    }
    // How far into the crouch the eye is, 0..1 -- for anything that wants to
    // show it. The movement itself does not go through here.
    float crouchAmount() const { return stanceT_ < 1.0f ? stanceT_ : 1.0f; }
    // ...and how far past it, 0..1 again, so a caller that only knows about the
    // crouch keeps the answer it always got.
    float proneAmount() const { return stanceT_ > 1.0f ? stanceT_ - 1.0f : 0.0f; }

    // stepLag_ is carried here and NOT in pos, so the physics still sees the
    // feet exactly on the ground while the eye is still catching up.
    Vec3 eyePosition() const {
        return Vec3(pos.x, pos.y + eyeHeight() + camBobY + stepLag_ + rideLift, pos.z);
    }
    float speed() const { return sqrtf(hvx_ * hvx_ + hvz_ * hvz_); }
    // the eye's ease over the ground's steps (stepLag_) -- feet + this is where the eye's smooth ride says the feet are
    float stepLag() const { return stepLag_; }
    // ON A HORSE (ForestApp::rideClick): the eye sits this much higher -- a rider's, over the saddle. The feet, and the
    // walk's collisions with them, stay on the ground where the horse's hooves are.
    float rideLift = 0.0f;

    // Put the body on the ground at (x, z), stepping aside first if that spot
    // is inside a trunk. The start position is a fixed point on a procedural
    // map, so it can perfectly well be a tree; being welded into one before the
    // first frame is drawn is a poor introduction to a wood.
    void placeOnGround(const WalkWorld &w, float x, float z) {
        findClear(w, &x, &z);
        pos = Vec3(x, groundHeight(w, x, z), z);
        vy = 0.0f;
        onGround = true;
        stepLag_ = 0.0f;
    }

    // -----------------------------------------------------------------------
    // One tick. `move` is the desired horizontal direction, already normalised.
    // -----------------------------------------------------------------------
    // -- THE SLIDE (user 2026-11-14, fps.bat: "have sprinting be the default... and shift is to slide") ----------------
    // slideKey is the key's state this frame (the caller's; only a level passes it): PRESSED while moving on the ground,
    // a burst along the way you were going -- kSlideBoost x the sprint, or what you had if more -- shed over kSlideS
    // (eased: quick at first, a coast at the end), at the crouch's height, steering only kSlideSteer a second. A jump
    // out of it keeps the speed (the air's own grip takes it from there); a wall stops it; kSlideGapS before the next
    bool slideKey = false;
    bool sliding() const { return slideRunT_ > 0.0f; }
    void update(const WalkWorld &w, Vec3 move, bool sprint, bool jump, bool down, bool crouch,
                float dt) {
        // (the slide: started on the key's press, run down here -- see slideKey)
        {
            const bool press = slideKey && !slideKeyWas_;
            slideKeyWas_ = slideKey;
            slideGapT_ = maxf(0.0f, slideGapT_ - dt);
            const float hs = sqrtf(hvx_ * hvx_ + hvz_ * hvz_);
            if (press && slideRunT_ <= 0.0f && slideGapT_ <= 0.0f && onGround && !fly && !swimming_ && !dead &&
                lengthSq(move) > 0.25f && hs > 0.5f * walk) {
                const float m = sqrtf(lengthSq(move));
                // (the way you are pushing, not the way the eye looks: a slide to the side is a slide to the side)
                slideDirX_ = move.x / m, slideDirZ_ = move.z / m;
                slideV0_ = maxf(hs, walk * sprintMul) * kSlideBoost;
                slideRunT_ = kSlideS;
            }
            if (slideRunT_ > 0.0f) {
                slideRunT_ -= dt;
                // a jump ends it with its speed; leaving the ground (off a ledge) too
                if (jump || !onGround || fly || swimming_ || dead) slideRunT_ = 0.0f;
                if (slideRunT_ <= 0.0f) slideRunT_ = 0.0f, slideGapT_ = kSlideGapS;
            }
        }
        // -- OUT OF A ROCK THAT CAME IN ON TOP OF YOU (user 2026-11-21, a screenshot from inside a boulder: "I clipped
        //    through a rock") -- a rock region filled late (streamed in, ~100 ms) can put a boulder where you already stand.
        //    The walls are a DESTINATION rule (blockedAt): from inside, every step out overlaps the same stone, so you were
        //    held in it. A body whose box (the step-up to the head, the walls' own box) is in a boulder's voxels NOW is set
        //    on that boulder's top -- a boulder, not a cliff: at most kRockOutM up
        if (!fly && !dead) {
            constexpr float kRockOutM = 8.0f;
            // (...A ROCK TALLER THAN THAT -- user 2026-11-24, a black screen from inside a big boulder after a teleport that
            //  hit its 8 s cap: "I clipped inside of a large rock ... prevent the player from clipping". It was skipped as a
            //  cliff and held you in it. Now you are put OUT beside it: the nearest ground, in rings to kRockSideM, where the
            //  body's box meets no stone)
            constexpr float kRockSideM = 16.0f;
            auto inStone = [&](float x, float y, float z) {
                for (int i = 0; i < w.solidCount; ++i) {
                    const Solid &s = w.solids[i];
                    if (!s.standable || s.interior || s.toolOnly || !hasVol(s)) continue;
                    if (s.top <= y + stepUp) continue;
                    if (solidBoxOverlap(s, x, y + stepUp, z, y + kBodyHeightM, halfWidth, VOXEL_M)) return &s;
                }
                return static_cast<const Solid *>(nullptr);
            };
            if (const Solid *s = inStone(pos.x, pos.y, pos.z)) {
                if (s->top - pos.y <= kRockOutM) {
                    pos.y = s->top + 0.02f;
                    vy = maxf(vy, 0.0f);
                } else {
                    bool out = false;
                    for (float r = 0.5f; r <= kRockSideM && !out; r += 0.5f)
                        for (int a = 0; a < 24 && !out; ++a) {
                            const float th = float(a) * (TWO_PI / 24.0f);
                            const float cx = pos.x + cosf(th) * r, cz = pos.z + sinf(th) * r;
                            const float gy = walkGroundM(w, cx, cz);
                            if (gy < -1e8f || inStone(cx, gy, cz) || blocked(w, cx, cz)) continue;
                            pos.x = cx, pos.z = cz, pos.y = gy + 0.02f;
                            vy = 0.0f, hvx_ = hvz_ = 0.0f;
                            out = true;
                        }
                    if (!out) {   // (nothing round it: on top after all -- the tallest rock is better than inside one)
                        pos.y = s->top + 0.02f;
                        vy = maxf(vy, 0.0f);
                    }
                }
            }
        }
        // NOT WHILE FLYING, exactly as tick-body.js has it: in the air the same
        // key is a descent and there is no gait for it to shorten. The eye
        // therefore rises back to full the moment F is pressed, which is what
        // you want -- a flying crouch is a camera dropped for no reason.
        const bool crouching = (crouch || slideRunT_ > 0.0f) && !fly;
        // HELD LONG ENOUGH AND THE CROUCH BECOMES A PRONE. The clock is reset by
        // the release and by taking off, so a flight always lands you standing
        // and a tap can never accumulate its way to the floor.
        holdT_ = crouching ? holdT_ + dt : 0.0f;
        // ...NO PRONE ANY MORE (user 2026-10-13: "get rid of the prone from the player. just have crouch"): holding the
        // key stays crouched; the prone segment (stanceT_ 1..2) is never aimed at, so nothing below it is reached
        const float target = crouching ? 1.0f : 0.0f;
        // THE RATE BELONGS TO THE SEGMENT THE EYE IS IN, not to the stance it is
        // heading for: above the crouch line the eye moves at the slow prone
        // rate in both directions, below it at the crouch's.
        //
        // AND THE SEGMENT OWNS A SPEED CAP, which is the part that is not
        // obvious. An exponential ease moves at rate * DISTANCE REMAINING, and
        // on the way up from prone the distance remaining is 2 and not 1 --
        // so the body left the ground at twice the speed it lay down at, purely
        // because it was aimed further, and crossed the entire prone segment in
        // 108 ms. Capping the step at rate * dt -- exactly the speed the same
        // ease would have over ONE segment -- makes a segment take its own time
        // no matter where the body is ultimately going, and changes nothing at
        // all about a plain crouch, whose distance is 1 already.
        //
        // That is the whole of the "in one go": the release aims straight at
        // standing, spends 200 ms getting off the ground, PASSES the crouch
        // height without stopping at it, and finishes at the crouch's own
        // brisker rate. There is nothing to press in between and no stance left
        // over to release.
        const float rate = (stanceT_ > 1.0f || target > 1.0f) ? kProneRate : kCrouchRate;
        float ds = (target - stanceT_) * (1.0f - expf(-rate * dt));
        const float cap = rate * dt;
        if (ds > cap) ds = cap;
        if (ds < -cap) ds = -cap;
        // NOT UP INTO A BOUGH: rising from a crouch or a crawl waits while the
        // taller body would be in wood the present one is not -- the crawl out
        // from under a tree ends standing, not wedged in its branches
        if (ds < 0.0f && !fly && blockedAt(w, pos.x, pos.z, false, heightAt(stanceT_ + ds)) &&
            !blockedAt(w, pos.x, pos.z, false, eyeHeight()))
            ds = 0.0f;
        stanceT_ += ds;
        if (stanceT_ < 0.001f) stanceT_ = 0.0f;
        // THE CROUCH BEATS THE SPRINT rather than the two multiplying out to
        // something between them -- `sprint = keys.has(binds.sprint) &&
        // !crouching` in that engine, and holding both should not be a way to
        // creep at four fifths of a walk.
        sprint = sprint && !crouching;
        if (fly) {
            // x12, doubled from x6 (user 2026-09-27: "also double the flight
            // speed") -- the climb and the dive with it, since vt reads spd.
            const float spd = walk * kFlyWalkMul * flySpeedMul * (sprint ? sprintMul : 1.0f);
            const float k = 1.0f - expf(-10.0f * dt);
            hvx_ += (move.x * spd - hvx_) * k;
            hvz_ += (move.z * spd - hvz_) * k;

            // FLYING IS NOT NOCLIP. This used to write straight into pos, so a
            // trunk, a boulder and the ground itself were all scenery you drifted
            // through -- and moveAxis already carries a note about a body left
            // "flown into a tree and dropped out of fly mode", which is the state
            // that produced.
            //
            // So it goes through the SAME two axis moves a walk does. Not a copy
            // of them: the wall rules, the step tolerance and the stuck-escape
            // that lets a body trapped inside something walk back out are all one
            // implementation, and a second one here would be free to disagree.
            //
            // onGround is set FIRST because moveAxis branches on it, and flying
            // is the airborne case: no stepping up, and a surface above the feet
            // blocks. It stays false afterwards -- see updateBob, where the gait
            // is already guarded on !fly.
            vy = 0.0f;
            onGround = false;
            moveAxis(w, 0, hvx_ * dt);
            moveAxis(w, 2, hvz_ * dt);

            // -- THE CLIMB AND THE DIVE EASE LIKE THE HORIZONTAL DOES (user
            //    2026-09-27: "when flying it seems to stutter ... make it fluid
            //    and smooth") --------------------------------------------------
            // Space and Control used to switch the vertical between 0 and a full
            // 30 m/s in one frame, both ways -- the only unsmoothed velocity in
            // the game, and the one a camera feels most. Same 10/s ease as above.
            const float vt = (jump ? spd : 0.0f) - (down ? spd : 0.0f) + flyClimb * spd;
            flyVy_ += (vt - flyVy_) * k;   // ...and what leaveFlight carries on
            // -- A HILL LIFTS A FLIGHT INSTEAD OF WALLING IT (same report) ---
            // Low over rising ground the only way up was moveAxis's step: 0.62 m
            // at a time, and a refused move -- a dead stop -- wherever the
            // slope beat that in one tick, which at flying speed is most hills
            // (--glide-test: 7 stalled ticks in 1.5 s up a Tahoe slope). So the
            // ground a quarter of a second ahead along the flight is read now,
            // and the climb is at least what reaches it in time. It grows as
            // the slope enters the window, and the ease above lets it go again
            // past the crest.
            if (hvx_ * hvx_ + hvz_ * hvz_ > 1.0f) {
                // (...NOT A FLOOR UNDER THE CINEMA'S DIVE -- user 2026-12-01: "when the camera is pointing down, its not pulling dowards on the y position, but x/horizontal. fix this":
                //  starting at 0, any flight with way on could never sink -- the dive along the look went flat. Diving
                //  (flyClimb < 0) the lift is only what keeps the ground ahead from being flown into)
                float lift = flyClimb < 0.0f ? -1e30f : 0.0f;
                for (int i = 1; i <= 3; ++i) {
                    const float t = kFlyLookS * float(i) / 3.0f;
                    // Reach = what this climb could gain in time, so a boulder
                    // ahead lifts the flight too instead of reading as a roof.
                    const float ga = groundInfo(w, pos.x + hvx_ * t, pos.z + hvz_ * t,
                                                pos.y + upMax() + spd * t).y;
                    lift = maxf(lift, (ga - pos.y) / t);
                }
                if (flyVy_ < lift) flyVy_ = lift;
            }
            pos.y += flyVy_ * dt;
            // AND THE GROUND IS STILL A FLOOR. Descending is the one direction
            // the axis moves above cannot speak for, so it is clamped here --
            // against the same groundInfo a fall lands on, which is the terrain
            // AND the top of anything standable, so you settle onto a boulder
            // rather than into it. The lift goes through stepLag_ like any step:
            // skimming the ground was a stream of raw 10 cm jolts in the eye.
            const Ground g = groundInfo(w, pos.x, pos.z, pos.y + upMax());
            if (pos.y < g.y) {
                stepLag_ = clampf(stepLag_ + (pos.y - g.y), -stepDown, stepUp);
                pos.y = g.y;
                if (flyVy_ < 0.0f) flyVy_ = 0.0f;
            }
        } else {
            // -----------------------------------------------------------
            // AM I IN WATER, AND AM I SWIMMING? Two different questions, at
            // two different heights, exactly as v1 asks them: the ankle probe
            // gates the drag, and a knee-deep probe decides whether the body
            // swims or wades.
            //
            // ANSWERED HERE, ABOVE THE TWO HORIZONTAL MOVES, because moveAxis
            // reads swimming_ for its step-up. v1 makes the same point: set it
            // here "so it is this frame's answer and not last frame's".
            // -----------------------------------------------------------
            const Lake lake = lakeAt(w, pos.x, pos.z);
            const bool wading = inLake(lake, pos.y + wadeDeep);
            swimming_ = inLake(lake, pos.y + swimDeep);
            // -- ...AND WHETHER THE HEAD IS UNDER -----------------------
            //
            // (user 2026-09-21: "allow the player to drown and die
            //  underwater".)
            //
            // SWIMMING IS NOT DROWNING. `swimming_` asks about a point partway
            // up the body -- it is what decides the stroke and the step-up --
            // and a player standing chest-deep in a lake is swimming and
            // breathing. Drowning is a question about the EYE, which is the
            // one point that has to be above the surface, and it is asked with
            // the same lake sample so the two cannot disagree about a column.
            submerged_ = inLake(lake, pos.y + eyeHeight());

            // A SPRINTING JUMP CARRIES FURTHER. See sprintJumpMul: it is
            // multiplied onto the sprint rather than replacing it, and it is
            // gated on being off the ground so a sprint along the flat is
            // unchanged. Wading is deliberately still in the chain -- you do not
            // get to bunny hop across a lake.
            const bool bounding = sprint && !onGround && !swimming_;
            // THE CROUCH STILL SNAPS AND THE PRONE STILL EASES, which is not
            // an inconsistency: the crouch is 0.7 m of eye and 150 ms, short
            // enough that the gait can follow the KEY, while the prone is a
            // metre of eye and the best part of half a second, long enough that
            // a body still visibly on the ground sprinting at full speed is the
            // thing you would notice. So the prone segment is driven off the
            // EASE and the crouch off the input, and while stanceT_ never
            // passes 1 this is the same expression it always was.
            float stanceMul = crouching ? kCrouchSpeed : 1.0f;
            if (stanceT_ > 1.0f)
                stanceMul = kCrouchSpeed - (stanceT_ - 1.0f) * (kCrouchSpeed - kProneSpeed);
            const float spd = walk * (sprint ? sprintMul : 1.0f) *
                              (bounding ? sprintJumpMul : 1.0f) * stanceMul *
                              (wading ? waterSpeed : 1.0f);
            // Approached exponentially rather than set outright, and far more
            // slowly in the air (3.2 against 14): that difference IS the sense
            // of having weight, and of not being able to change your mind
            // mid-jump.
            // ...AND HEAVIER THE LONGER YOU HAVE BEEN FALLING (user 2026-09-18:
            // "add momentum to falling"). The flat 3.2 meant a two-second drop
            // steered exactly like the first instant of a hop: release the key
            // and horizontal speed was 96% gone inside a second, so you fell
            // straight down out of a full sprint. That is the opposite of
            // momentum.
            //
            // The rate now DECAYS with fallT_, which is already tracked for the
            // gravity ramp and is zero on the ground and during a rise. So a
            // jump is untouched -- at t=0 this is still 3.2, to the bit -- and
            // only a sustained fall commits you. By half a second it is 1.4,
            // by a second 0.6, and it floors at airGripMin so you never lose
            // steering entirely and cannot be stranded mid-air.
            if (onGround && carryT_ > 0.0f) slideT_ = kLandSlideS;   // a coast lands sliding
            if (onGround || swimming_) carryT_ = 0.0f;               // ...and a landing ends the coast
            if (slideT_ > 0.0f) slideT_ = onGround ? slideT_ - dt : 0.0f;
            // A COAST SHEDS FLYING SPEED OVER A THIRD OF A SECOND, not on the
            // frame F is pressed -- see kCarryBleed.
            if (carryT_ > 0.0f) {
                const float hs = sqrtf(hvx_ * hvx_ + hvz_ * hvz_), exitCap = walk * kFlyExitSpeedMul;
                if (hs > exitCap) {
                    const float s = (exitCap + (hs - exitCap) * expf(-kCarryBleed * dt)) / hs;
                    hvx_ *= s;
                    hvz_ *= s;
                }
            }
            const float airK =
                maxf(airGripMin, airGrip * expf(-(fallT_ + carryT_) / airGripFallT));
            const float gGrip = slideT_ > 0.0f ? kLandSlideGrip : groundGrip;
            const float k = 1.0f - expf(-(onGround ? gGrip : airK) * dt);
            // ---- TOO STEEP TO STAND ON: YOU SLIDE (user 2026-10-18: "dont let the player do an instant wall climb
            // up steep cliffs. if the terrain is too steep, they just slide back down") ----
            //
            // A BODY ON A SLOPE, NOT A WALL (user, same day, third pass: "the steep terrain seems to stop them in
            // place. they need to be able to ride up a little bit, but fall back down in a smoother motion. no
            // getting stuck"). The second pass refused every uphill step (steepUp on the ground) and cancelled every
            // uphill part of the walk, so a body met the slope like a wall and stood there. Now:
            //   * the walk's own push UP a too-steep slope is cut to kSteepPush of itself (sideways and down untouched)
            //     -- you can still lean into it and gain a little;
            //   * gravity pulls down the slope from ZERO, kGravity * (sin - mu cos), so the slide builds instead of
            //     kicking in -- on a 50 deg bank it out-pulls the push in about half a second, a 75 deg face at once;
            //   * the walk and the slide are ONE motion (one pair of moveAxis), so they never fight frame to frame;
            //   * nothing refuses the step on the ground any more (steepUp is the AIR's only -- a jump at a cliff
            //     must not ride up it a column at a time).
            // So a push up a steep bank rides up a little, stalls, and slides back down; let go and you slide.
            // (First pass: the walk out-ran a slide that kicked in at 1 m/s -- "zipping right up it".)
            //
            // THE SLOPE IS THE GROUND'S TILT OVER 1.5 M (central differences, +-kSteepProbeM), NOT ITS WORST 10 CM
            // STEP: the biggest of 8 drops over half a metre read a 39 deg hill as 50 (voxel ground is jagged). The
            // tilt must also really fall away on the downhill side (half the threshold's drop), so flat ground at a
            // cliff's foot is not "on a slope" because the cliff is beside it. Only on the TERRAIN -- a boulder's top
            // or a log is not a slope (feet more than 5 cm over the terrain under the body's corners are on something).
            steep_ = false;
            float steepTh = 0.0f;
            if (onGround && !swimming_ && !dead && w.terrain && feetOnTerrain(w)) {
                const float L = kSteepProbeM;
                const float gx = (walkGroundM(w, pos.x + L, pos.z) - walkGroundM(w, pos.x - L, pos.z)) / (2.0f * L);
                const float gz = (walkGroundM(w, pos.x, pos.z + L) - walkGroundM(w, pos.x, pos.z - L)) / (2.0f * L);
                const float grade = sqrtf(gx * gx + gz * gz);
                const float sx = grade > 1e-4f ? -gx / grade : 0.0f, sz = grade > 1e-4f ? -gz / grade : 0.0f;
                const float fallAway = walkGroundM(w, pos.x, pos.z) - walkGroundM(w, pos.x + sx * L, pos.z + sz * L);
                if (grade > kSteepTan && fallAway > 0.5f * kSteepTan * L) {
                    steep_ = true;
                    steepTh = atanf(grade);
                    slideDx_ = sx, slideDz_ = sz;
                }
            } else if (onGround && onTree_ && !swimming_ && !dead) {
                // ...AND THE SAME ON A TREE (user 2026-10-19: "it seems the player can climb right up the tree when in
                // the tree. apply the slope effect to the trees as well to prevent the player from riding up it"): its
                // boughs and needles are a floor now (groundInfo), and bough over bough a step apart was a stair to the
                // top. The tilt of the TREE'S surface round the feet -- wood and leaves, up to kTreeProbeUpM over them,
                // terrain beneath -- read as the ground's is, so a crown's flank or a climb up its boughs rides up a
                // little and slides back, and a pine's steep tip sheds you.
                const float L = kSteepProbeM, c = pos.y + kTreeProbeUpM;
                const auto surf = [&](float x, float z) { return groundHeight(w, x, z, c, c); };
                const float gx = (surf(pos.x + L, pos.z) - surf(pos.x - L, pos.z)) / (2.0f * L);
                const float gz = (surf(pos.x, pos.z + L) - surf(pos.x, pos.z - L)) / (2.0f * L);
                const float grade = sqrtf(gx * gx + gz * gz);
                const float sx = grade > 1e-4f ? -gx / grade : 0.0f, sz = grade > 1e-4f ? -gz / grade : 0.0f;
                const float fallAway = pos.y - surf(pos.x + sx * L, pos.z + sz * L);
                if (grade > kSteepTan && fallAway > 0.5f * kSteepTan * L) {
                    steep_ = true;
                    steepTh = atanf(minf(grade, 20.0f));
                    slideDx_ = sx, slideDz_ = sz;
                }
            }
            // the walk's target, its uphill part cut to kSteepPush on a too-steep slope
            float tx = move.x * spd, tz = move.z * spd;
            // SLIDING: the slide's own speed along its own way (a little steer toward the keys), held hard -- not the walk's
            if (slideRunT_ > 0.0f) {
                if (lengthSq(move) > 0.01f) {
                    const float m = sqrtf(lengthSq(move));
                    const float s = 1.0f - expf(-kSlideSteer * dt);
                    slideDirX_ += (move.x / m - slideDirX_) * s, slideDirZ_ += (move.z / m - slideDirZ_) * s;
                    const float l = sqrtf(slideDirX_ * slideDirX_ + slideDirZ_ * slideDirZ_);
                    if (l > 1e-4f) slideDirX_ /= l, slideDirZ_ /= l;
                }
                const float u = 1.0f - slideRunT_ / kSlideS;   // 0 .. 1 through it
                const float v = slideV0_ * (1.0f - u * u * (3.0f - 2.0f * u) * (1.0f - kSlideEndMul));
                tx = slideDirX_ * v, tz = slideDirZ_ * v;
                // ...A WALL STOPS IT: the speed it actually made last frame far under what it asked
                if (slideRunT_ < kSlideS - 0.1f && sqrtf(hvx_ * hvx_ + hvz_ * hvz_) < 0.35f * v) slideRunT_ = 0.0f, slideGapT_ = kSlideGapS;
            }
            if (steep_) {
                const float along = tx * slideDx_ + tz * slideDz_;   // < 0: pointing uphill
                // the push kept FADES with the steepness: kSteepPush at kSteepDeg, nothing by kSteepNoPushDeg -- a bank
                // can be leaned up a little, a near-cliff barely at all
                const float keep = kSteepPush * clampf((kSteepNoPushDeg - steepTh * 57.29578f) / (kSteepNoPushDeg - kSteepDeg), 0.0f, 1.0f);
                if (along < 0.0f) tx -= (1.0f - keep) * along * slideDx_, tz -= (1.0f - keep) * along * slideDz_;
            }
            // ...AND THE FOOTING IS LOOSE: on a too-steep slope the walk's speed changes at kSteepGrip, not the
            // ground's grip, so a run at the bank carries its momentum up it, slows, and the slide brings it back --
            // a ball thrown up a slope, not a wall met at full speed
            const float kk = steep_ ? 1.0f - expf(-kSteepGrip * dt) : slideRunT_ > 0.0f ? 1.0f - expf(-kSlideGrip * dt) : k;
            hvx_ += (tx - hvx_) * kk;
            hvz_ += (tz - hvz_) * kk;
            if (steep_) slideV_ += kGravity * (sinf(steepTh) - kSlideMu * cosf(steepTh)) * dt;
            else slideV_ *= expf(-kSlideStop * dt);
            slideV_ = clampf(slideV_, 0.0f, kSlideMaxV);
            if (slideV_ < 0.02f) slideV_ = 0.0f;

            // One axis at a time, so sliding along a wall still works: blocked
            // in x does not have to mean blocked in z. The slide rides in the same move.
            moveAxis(w, 0, (hvx_ + slideDx_ * slideV_) * dt);
            moveAxis(w, 2, (hvz_ + slideDz_ * slideV_) * dt);

            // A SWIMMER NEVER GETS A STANDING JUMP. v1 found that with the
            // shallower probe a held Space re-fired a full jump every time the
            // body came back down to the surface, which pogos.
            // ...NOR A SLIDING ONE (2026-10-18): a jump off a too-steep slope was a hop up it, a little at a time
            if (onGround && jump && !swimming_ && !steep_) {
                vy = jumpVel;
                onGround = false;
            }

            // ---- HOW LONG THIS BODY HAS BEEN DESCENDING --------------
            //
            // v1: `P.fallT = P.vy < 0 ? P.fallT + dt : 0`. Kept HERE, ahead of
            // the three branches, rather than inside the falling one -- landing
            // sets onGround and stops entering it, so a clock updated in there
            // would still be reading five seconds the next time you stepped off
            // a kerb, and the first frame of a two-voxel drop would be ramped.
            // Standing, swimming and rising all read as "not falling" and zero
            // it, which is what onGround and `vy < 0` say between them.
            fallT_ = (!onGround && !swimming_ && vy < 0.0f) ? fallT_ + dt : 0.0f;

            // ---- HOW FAR THIS FALL HAS BEEN (user 2026-10-18: "add realistic fall damage to the player") ----
            //
            // The highest the feet have been since they last stood on something; the landing below reads the drop
            // from it. HEIGHT, NOT SPEED: the fall's gravity winds up exponentially (fallRamp), so its impact speed
            // is not a real one, but the height is. Re-seated on the ground, in water (a lake breaks the fall), dead,
            // and whenever the body moved further between two updates than anything inside one can move it (a /tp, a
            // respawn, a hop -- kFallTeleportM), so a teleport is never a fall.
            if (onGround || swimming_ || dead) {
                fallTopY_ = pos.y;
                fromMushroom_ = false;
            } else if (fabsf(pos.y - fallLastY_) > kFallTeleportM) {
                fallTopY_ = pos.y;
            } else {
                fallTopY_ = maxf(fallTopY_, pos.y);
            }

            // DEAD COMES FIRST, ahead of the swim arm: drowning is one of the
            // ways to die, and a corpse that kept treading water would never
            // leave the lake it drowned in.
            if (dead) {
                // THE ONE VERTICAL A DEAD BODY HAS. No gravity, no ground test,
                // no landing -- it rises through whatever is above it, which is
                // the point: dying in a pit should not leave you lying in it.
                vy = deadRiseV;
                pos.y += vy * dt;
                onGround = false;
            } else if (swimming_) {
                swimClock_ += dt;
                // SPACE IS THE ONLY THING HOLDING YOU UP -- see the constants.
                // Held, the eye chases a line a little over the surface, with
                // the stroke rocking it; released, there is no upward term at
                // all and the body sinks at its terminal speed.
                const float eyeY = pos.y + eye;
                const float line =
                    lake.topM + swimRise + sinf(swimClock_ * swimBobW) * swimBob;
                const float tgt = jump ? clampf((line - eyeY) * swimK, -swimSink, swimUp)
                                       : -swimSink;
                vy += (tgt - vy) * (1.0f - expf(-swimEase * dt));
                pos.y += vy * dt;
                // The bed is still ground: sink far enough and you stand on it.
                const Ground g = groundInfo(w, pos.x, pos.z, pos.y + upMax());
                if (pos.y <= g.y && vy <= 0.0f) {
                    pos.y = g.y;
                    vy = 0.0f;
                    onGround = true;
                } else {
                    onGround = false;
                }
            } else if (!onGround) {
                // EXPONENTIAL AND UNCAPPED (user 2026-09-27: "make the momentum
                // of the fall increase exponentially and never stop"). Gravity
                // is scaled by e^(fallRamp * t): exactly 1 the instant a fall
                // begins, so a jump arc is what it was, then 1.5x at 1 s, 2.3x
                // at 2 s, 7.8x at 5 s -- about 330 m/s after five seconds --
                // with no terminal speed. The landing test below is the ground
                // height of the column, not a sweep, so no speed goes through it.
                // (The exponent is held under 40 -- e^40 is already 2e17 --
                // only so a fall through a hole in the world cannot overflow a
                // float into a NaN position.)
                // ONE RULE NOW (user 2026-09-30: "all objects in the game all
                // follow the same rules of gravity" / "all things carry
                // momentum as the object falls"): constant kGravity, no cap, so
                // the fall still winds up every second it lasts -- the way every
                // other body's does -- rather than on a curve of its own.
                // ...AND BACK TO THE EXPONENTIAL WIND-UP (user 2026-09-30: "restore
                // the jumping velocity/gravity to how it was") -- see above.
                const float gK = expf(minf(fallT_ * fallRamp, 40.0f));
                vy -= gravity * gK * dt;
                // THE WHOLE DROP OF THIS STEP, NOT WHERE IT ENDED (user 2026-10-19, falling through a tree): the floor
                // is asked from where the feet WERE, so a 10 cm bough crossed inside one step at speed is still met
                const float wasY = pos.y;
                pos.y += vy * dt;
                // THE ROCK OVERHEAD STOPS A RISE (user 2026-10-27: "when I jump on a mushroom, I can clip through the
                // cieling and walls" -- a cave's): nothing here asked about a ceiling, which in the open was the sky;
                // a mushroom's throw carried the head up into the cave's roof and on into the rock. A building's or a
                // cave's voxels (Solid::interior) over the body's corners and middle: the head stops under the lowest
                // one it would have entered this step, and the rise is spent
                if (vy > 0.0f) {
                    // (the box blockedAt holds the body to, kBodyHeightM over every column it covers -- the eye's height
                    //  and five points of it let a jump under the cabin's eave put the box 0.4 m into the roof: see
                    //  solidBoxCeiling)
                    const float tall = kBodyHeightM, hw = halfWidth;
                    float roof = 1e30f;
                    for (int i = 0; i < w.solidCount; ++i) {
                        const Solid &s = w.solids[i];
                        if (!s.interior || !hasVol(s) || !overModel(s, pos.x, pos.z, VOXEL_M, hw)) continue;
                        float cy = 0.0f;
                        if (solidBoxCeiling(s, pos.x, pos.z, wasY + tall, pos.y + tall, hw, VOXEL_M, &cy)) roof = minf(roof, cy);
                    }
                    if (roof < 1e29f) {
                        pos.y = maxf(wasY, roof - tall - 0.01f);
                        vy = 0.0f;
                    }
                }
                const float reach = maxf(pos.y, wasY) + upMax();
                const Ground g = groundInfo(w, pos.x, pos.z, reach, reach);   // (leaves and all: you land ON a tree)
                if (pos.y <= g.y && vy <= 0.0f) {
                    pos.y = g.y;
                    if (g.bouncy) {
                        // COMPOUNDING, AND CAPPED. Each landing multiplies the
                        // launch speed, so a run of mushrooms throws you higher
                        // every time -- and since height goes as the SQUARE of
                        // the speed, the cap is on the speed and is still worth
                        // nine times the jump in altitude. Uncapped this is not
                        // a trampoline, it is an escape from the atmosphere in
                        // about a dozen hops.
                        bounceMul_ = minf(bounceMul_ * kBounceGain, kBounceMax);
                        vy = jumpVel * bounceMul_ * kBounceBoost;
                        onGround = false;
                        ++bounces_;   // the sound's cue -- see bounceCount()
                        // ...AND NO FALL DAMAGE off it (user 2026-10-18: "dont apply the fall damage when jumping
                        // off a mushroom"): the landing that ends this arc, however high it went, is free
                        fromMushroom_ = true;
                        // ...and the mushroom's: which one, so it can give
                        // under you -- see World::bounceMushroom
                        if (g.solid >= 0) {
                            bounceChunk_ = w.solids[g.solid].ownerChunk;
                            bounceSlot_ = w.solids[g.solid].decorSlot;
                        } else {
                            bounceSlot_ = -1;
                        }
                    } else {
                        // FALL DAMAGE: the drop from the top of this arc -- reported, not charged; the app hands
                        // it to Vitals::fall (see fallCount)
                        const float drop = fallTopY_ - pos.y;
                        if (!fromMushroom_ && drop > kFallSafeM) {
                            lastFallM_ = drop;
                            ++falls_;
                        }
                        fromMushroom_ = false;
                        fallTopY_ = pos.y;
                        vy = 0.0f;
                        onGround = true;
                        onTree_ = g.solid >= 0 && !w.solids[g.solid].standable;
                        // The chain only survives while you keep finding
                        // mushrooms: touch real ground and it is spent.
                        bounceMul_ = 1.0f;
                    }
                }
            }
        }
        // The eye eases toward the feet rather than being nailed to them.
        // Decayed here, once, so it is frame-rate independent and so a step
        // taken during moveAxis has already been folded in.
        stepLag_ *= expf(-stepSmooth * dt);
        if (fabsf(stepLag_) < 1e-4f) stepLag_ = 0.0f;

        fallLastY_ = pos.y;   // where this update left the body -- the next one's teleport test

        updateBob(dt);
    }

    // The surface the feet rest on: the terrain, and the top of any standable
    // solid the body is over, whichever is higher.
    //
    // The terrain is sampled at the four corners of the body and taken at its
    // highest -- one sample at the centre lets half the player sink into a step
    // they are standing against. A rock is not sampled but INTERSECTED, because
    // a stone can be narrower than the gap between two corners, and a collider
    // a body can straddle is a collider that flickers.
    // What the feet are resting on: how high, and whether it throws you back.
    struct Ground {
        float y = -1e9f;
        bool bouncy = false;
        int solid = -1;   // which of w.solids it is, when it is one
    };

    // THE COLUMN, NOT THE CYLINDER. The old version took a standable solid's
    // single `top` -- the model's highest voxel -- for every point inside its
    // footprint ellipse, which turns a domed boulder into a flat drum. You
    // could stand on air a metre out from the stone, and the surface you landed
    // on was nowhere near the one you could see.
    //
    // Now each candidate is asked for the height of the actual voxel column
    // under the body, and a body that is off the model or over an empty column
    // gets no answer at all rather than the top of the whole rock.
    //
    // SAMPLED AT FIVE POINTS, the four corners and the centre, and the HIGHEST
    // wins -- the same rule the terrain already used and for the same reason:
    // one sample at the centre lets half the body sink into the step it is
    // standing against.
    // -- ...AND WHO IS ASKING, WHICH IS NOT ALWAYS THE PLAYER ----------------
    //
    // `ceilY` is the height of the thing asking, plus its one step of reach.
    // Above it, stone is a CEILING and not a floor -- that is what lets a body
    // stand under an overhang instead of on top of it.
    //
    // kNoCeil IS THE DEFAULT AND IT IS NOT LAZINESS. surfaceAt and
    // groundHeight are public and are asked by things that are nowhere near
    // the player: loose debris bodies (see World::updateDebris, which the
    // comment on surfaceAt points at), the life-clipping tests, the collide
    // probe. Those callers hand over an (x, z) and no height at all, and
    // answering them with the PLAYER's height would be a different kind of
    // wrong -- a chip falling on the far side of the wood measured against the
    // player's knees. With no ceiling the answer is the old one, the top of
    // the column, which is what "what is the surface at this spot" means when
    // nobody is standing there.
    static constexpr float kNoCeil = 1e30f;

    // leafCeilY: a tree's LEAVES are a floor too, up to this height (user 2026-10-19: "the player should be able to
    // jump on trees instead of falling through them") -- the fall passes its whole reach, a step on a tree one voxel
    // over the feet, a step anywhere else none (so a pine's skirt is never a stair). Default: never.
    Ground groundInfo(const WalkWorld &w, float x, float z, float ceilY = kNoCeil, float leafCeilY = -1e30f) const {
        const float hw = halfWidth;
        Ground g;
        for (int c = 0; c < 4; ++c) {
            const float cx = x + ((c & 1) ? hw : -hw);
            const float cz = z + ((c & 2) ? hw : -hw);
            g.y = maxf(g.y, walkGroundM(w, cx, cz));
        }
        for (int i = 0; i < w.solidCount; ++i) {
            const Solid &s = w.solids[i];
            if (s.toolOnly) continue;   // a bush: hit by tools, never a wall -- see Solid::toolOnly
            // -- A MODEL WITH ROOMS IS ASKED A DIFFERENT QUESTION -----------
            //
            // The floor under the FEET, not the top of the column: see
            // solidColumnTopBelow, and Solid::interior for why a building is
            // the one thing in this engine that needs it. The ceiling of the
            // search is how far this body could have climbed since last frame,
            // which is the same reach moveAxis allows a step -- so the tread
            // of a stair is found and the storey above it is not.
            //
            // `top` is not a rejection here. A building's highest voxel is its
            // mast, thirty metres over every floor in it.
            if (s.interior) {
                if (!overModel(s, x, z, VOXEL_M, hw)) continue;
                float hit = -1e9f;
                bool any = false;
                // ...A GRID A VOXEL APART, NOT FIVE POINTS (user 2026-11-19, on the lookout's rail: "I cant stand on the
                // railing that well. fix it"): the rail's cap is ONE voxel wide, and the four corners (hw out) and the
                // middle left it between them whenever the body was off its line by more than 5 cm -- he fell off a rail
                // still under his feet. Every voxel's worth of the body's square is asked now: anything of the building
                // under him holds him
                const int gn = std::max(2, int(std::ceil(2.0f * hw / (0.9f * VOXEL_M)))) + 1;
                for (int c = 0; c < gn * gn; ++c) {
                    const float sx = x - hw + 2.0f * hw * float(c % gn) / float(gn - 1);
                    const float sz = z - hw + 2.0f * hw * float(c / gn) / float(gn - 1);
                    float y = 0.0f;
                    // ...A FLOOR HAS ROOM OVER IT (user 2026-10-28: "Im still getting stuck on the terrain within the
                    // caves" -- a walk in one rose 125 m up through the rock): a corner of the body over a WALL found the
                    // wall's own voxels a step up as its floor, lifted the body onto them, and the next ask a step higher
                    // again -- up the face and on through the rock. A top with rock again within kFloorRoomM over it is a
                    // wall's, not a stair's
                    constexpr float kFloorRoomM = 1.2f;
                    float roofY = 0.0f;
                    if (solidColumnTopBelow(s, sx, sz, pos.y + upMax(), VOXEL_M, &y) &&
                        !solidCeilingAbove(s, sx, sz, y, y + kFloorRoomM, VOXEL_M, &roofY)) {
                        hit = maxf(hit, y);
                        any = true;
                    }
                }
                if (any && hit > g.y) {
                    g.y = hit;
                    g.bouncy = false;
                }
                continue;
            }
            // -- A TREE'S WOOD IS A FLOOR TOO (user 2026-10-19: "for some reason when I fall on a tree, I fall
            //    right thought it, investigate and fix") ------------------------------------------------------------
            // "Nothing stands on a trunk" skipped every tree here, so a fall onto a bough or a broken top found no
            // floor in it and went on to the ground. Now its WOOD voxels are asked as the rock's are: the highest one
            // at or below the feet plus a step (ceilY), never the top of the column -- a bough over your head is not
            // your floor -- and the needles are fallen through to the wood under them. Only with a ceiling: a caller
            // asking with none would be put on the crown.
            if (!s.standable && hasVol(s) && ceilY < kNoCeil) {
                if (s.top <= g.y) continue;
                float hit = -1e9f;
                bool any = false;
                for (int c = 0; c < 5; ++c) {
                    const float sx = x + ((c == 4) ? 0.0f : ((c & 1) ? hw : -hw));
                    const float sz = z + ((c == 4) ? 0.0f : ((c & 2) ? hw : -hw));
                    float y = 0.0f;
                    if (solidColumnTopBelow(s, sx, sz, ceilY, VOXEL_M, &y, w.foliage)) {
                        hit = maxf(hit, y);
                        any = true;
                    }
                    if (leafCeilY > -1e29f && solidColumnTopBelow(s, sx, sz, minf(ceilY, leafCeilY), VOXEL_M, &y)) {
                        hit = maxf(hit, y);   // (the needles too, under their own ceiling)
                        any = true;
                    }
                }
                if (any && hit > g.y) {
                    g.y = hit;
                    g.bouncy = false;
                    g.solid = i;
                }
                continue;
            }
            // `top` is the model's highest voxel, so it still works as a cheap
            // rejection: nothing in this model can be above it.
            if (!s.standable || s.top <= g.y) continue;
            // THE MODEL'S FOOTPRINT, NOT THE WALL ELLIPSE -- see overModel.
            // `touches` is measured over the bottom two metres, so it rejected
            // a body standing on the wide middle of a big boulder and dropped
            // it through the stone. Anything without a column heightfield has
            // no better answer available and keeps the old test.
            if (s.col ? !overModel(s, x, z, VOXEL_M, hw) : !touches(s, x, z, hw)) continue;
            // -- A MODEL WHOLLY OVER THE ASKER IS NOT ITS FLOOR (user 2026-10-28: "I'm still hitting random hitboxes in
            //    the caves ... its on the ground somewhere") ------------------------------------------------------------
            // A heightfield-only model (a mushroom: no voxels) answers with its column's top wherever you stand -- so a
            // mushroom in the cave's passage OVER yours, or a forest one on the hill over the cave, came back as a floor
            // metres overhead, the step refused it, and the body stopped at nothing. Its base above the reach: not ours.
            if (!hasVol(s) && s.col && ceilY < kNoCeil && s.baseY > ceilY) continue;

            // -- THE STONE UNDER THE FEET, NOT THE STONE OVERHEAD -------------
            //
            // (user 2026-09-18: "I cant move the player underneath a big rock
            // for example".)
            //
            // THIS ASKED FOR THE TOP OF THE COLUMN AND THAT IS THE WRONG
            // QUESTION FOR ANYTHING YOU CAN BE UNDER. A column heightfield
            // says "the stone here reaches this high", so standing beneath an
            // overhang, an arch or the flared cap of a big boulder, the floor
            // came back as the top of the rock and the body was lifted onto
            // it. The hitbox was not a box round the rock -- it was worse than
            // that, a full-height column under every voxel of it.
            //
            // The same question the building asks, and for the same reason:
            // the highest voxel AT OR BELOW the feet plus one step. An
            // overhang is then simply not the floor, and the ground beneath it
            // is. See solidColumnTopBelow, and Solid::interior for where this
            // rule came from.
            //
            // IT NEEDS THE VOXELS, NOT THE HEIGHTFIELD -- `col` cannot answer
            // it at all, which is why the fallback below is still here for any
            // model that has no `vol`.
            float hit = -1e9f;
            bool any = false;
            for (int c = 0; c < 5; ++c) {
                const float sx = x + ((c == 4) ? 0.0f : ((c & 1) ? hw : -hw));
                const float sz = z + ((c == 4) ? 0.0f : ((c & 2) ? hw : -hw));
                float y = 0.0f;
                const bool got = (hasVol(s) && ceilY < kNoCeil)
                                     ? solidColumnTopBelow(s, sx, sz, ceilY, VOXEL_M, &y)
                                     : solidColumnTop(s, sx, sz, VOXEL_M, &y);
                if (got) {
                    hit = maxf(hit, y);
                    any = true;
                }
            }
            // NOTHING TO ASK, as against ASKED AND TOLD NO. A model with
            // neither a heightfield nor voxels has no better answer than its
            // flat top, and letting the body through it is worse. But a model
            // that WAS asked and answered "no stone at or below your feet" has
            // given the right answer -- that is a body standing under an
            // overhang -- and falling back to `top` there would put it back on
            // the roof, which is the whole bug.
            const bool hadSource = s.col || (hasVol(s) && ceilY < kNoCeil);
            if (!any && !hadSource) {
                hit = s.top;
                any = true;
            }
            if (any && hit > g.y) {
                g.y = hit;
                g.bouncy = s.bouncy;
                g.solid = i;
            }
        }
        return g;
    }

    // The same surface a fall lands on -- terrain, and the voxel column of
    // any standable model over it. Public because the loose bodies need the
    // identical answer: see World::updateDebris.
    float surfaceAt(const WalkWorld &w, float x, float z, float ceilY = kNoCeil) const {
        return groundInfo(w, x, z, ceilY).y;
    }

    float groundHeight(const WalkWorld &w, float x, float z, float ceilY = kNoCeil, float leafCeilY = -1e30f) const {
        return groundInfo(w, x, z, ceilY, leafCeilY).y;
    }

    // True if the body at (x, z) is inside something that is a wall at every
    // height -- a trunk. Rocks are deliberately not here: they are already
    // walls, by being floors that are too tall to step onto.
    //
    // THE TRUNK'S VOXELS, over the body's own height. The ellipse this used to
    // ask is a circle drawn round the widest part of the bottom two metres, so
    // it stopped a body short of a birch by the width of its bark and stopped
    // it dead where a leaning trunk's ellipse covered open air. Neither is a
    // large error; both are the kind you feel rather than see.
    // How far this body may climb right now. A swimmer gets more: v1 sizes it
    // off a measurement -- float depth plus the steepest bank on a real lake,
    // plus margin -- so that swimming into a bank does not simply stop.
    float upMax() const { return swimming_ ? swimStepM : stepUp; }

    bool blocked(const WalkWorld &w, float x, float z) const {
        // THE GROUND UNDER THE SPOT, not the body's current height. This is
        // asked of places the body is not standing yet -- the next step, and a
        // spawn point chosen before anything has a height at all -- so anchor
        // it where a body at (x, z) would actually have its feet.
        // ...EXCEPT WHEN FLYING, WHERE THE BODY REALLY IS WHERE IT IS.
        //
        // Anchoring to the ground is right for a walk and for a spawn probe. It
        // is badly wrong in the air: it asks whether someone STANDING at (x, z)
        // would be inside a tree, which has nothing to do with a flier fifty
        // metres over the canopy. Every tree in the wood was a full-height
        // column of "blocked" reaching to the sky, so flying across the forest
        // ran into invisible walls -- reported as "getting stuck in the air,
        // like running into obstacles".
        //
        // -- ...AND SO DOES A FALL (user 2026-09-27: "pushing f to glide back
        //    down ... very jittery and even stops and just falls down") --------
        // This was gated on `fly` alone, on the theory that a fall dropping
        // into a canopy should meet the tree's column. But the gather is a 6 m
        // CIRCLE with no height to it, so a body coasting down out of a flight
        // met every trunk forty metres below as the same sky-high column: the
        // move was refused and the coast stood still in the air, one axis and
        // then the other, all the way across the wood. A falling body meets a
        // trunk where the trunk IS now. moveAxis asks blockedAt with the body
        // anchor for any airborne body; this public form keeps the ground
        // anchor for placement, which is asked of spots the body is not in yet.
        return blockedAt(w, x, z, fly);
    }
    // bodyH: how tall the body is to a plant -- the stance's own height unless given
    // (the stand-up check asks the height it is rising to)
    bool blockedAt(const WalkWorld &w, float x, float z, bool atBody, float bodyH = -1.0f) const {
        float feet = atBody ? pos.y : (w.terrain ? walkGroundM(w, x, z) : pos.y);
        // ...BUT A BODY WELL UP ON SOMETHING -- a cabin's lookout, a boulder, a ledge -- IS TESTED WHERE IT IS (user
        // 2026-10-30: "im getting stuck by invisible hitboxes on the tower platform"): the walk's box sat on the GROUND
        // under (x, z), 21 m below the deck, so the trunks and boughs of the trees round the tower's foot were walls up on
        // its balcony
        // ...AND UP THERE ONLY A TRUNK IS A WALL, as in the air (user 2026-10-30: "Im also getting stuck walking around
        // the balcony of the cabin"): the pines round the tower's foot reach its deck with their boughs, and a bough is wood
        // -- solidBoxWood stopped the body on every one poking through the rail. A trunk still stops you at the bark
        const bool raised = !atBody && pos.y > feet + 1.0f;
        if (raised) feet = pos.y;
        const float tall = bodyH > 0.0f ? bodyH : eyeHeight();
        for (int i = 0; i < w.solidCount; ++i) {
            const Solid &s = w.solids[i];
            if (s.toolOnly) continue;   // a bush: hit by tools, never a wall -- see Solid::toolOnly
            // -- A WALL AND A FLOOR AT ONCE ---------------------------------
            //
            // `standable` solids fall out of this loop below, which is right
            // for a rock -- walking into one is meant to put you ON it, and
            // moveAxis's step-up is what does that. A building cannot take
            // that deal: it is standable on every storey and a wall between
            // them, and skipping it here would let you walk through the
            // masonry to whatever floor happened to be under your feet.
            //
            // ANCHORED TO THE BODY, NOT TO THE TERRAIN. `feet` above is the
            // height of the GROUND at (x, z), and the ground under this level
            // is the generator's hillside six hundred metres below it -- so
            // the box would be tested somewhere the building is not. Inside a
            // building the body's own height is the only honest anchor.
            //
            // From the step-up to the top of the head: below that a threshold,
            // a kerb or a stair tread is something you walk onto rather than
            // into, which is the whole difference between a doorway and a
            // wall.
            if (s.interior) {
                if (solidBoxOverlap(s, x, pos.y + stepUp, z, pos.y + kBodyHeightM, halfWidth,
                                    VOXEL_M))
                    return true;
                continue;
            }
            // -- A ROCK IS A WALL WHERE IT IS, AND NOWHERE ELSE ---------------
            //
            // (user 2026-09-18: "you seem to creating a boxed hitbox instead of
            // a hitbox that hugs the voxels of the shape itself".)
            //
            // THIS USED TO `continue` ON EVERY STANDABLE SOLID, on the argument
            // that walking into a rock is meant to put you ON it and moveAxis's
            // step-up is what does that. That argument only holds while the
            // FLOOR is the top of the rock's column -- and it no longer is (see
            // groundInfo). With the floor answering honestly, skipping the rock
            // here would let you walk straight into the stone.
            //
            // So a rock is tested exactly the way a building is: the body's box
            // against the model's VOXELS, from the step-up to the top of the
            // head. That is what "hugs the shape" means -- an overhang you can
            // duck under stops nothing, and the face of a boulder stops you at
            // the stone rather than at a circle drawn round it.
            //
            // THE SMALL END IS UNCHANGED AND THAT IS THE POINT. A stone shorter
            // than the step-up is entirely below the bottom of this box, so it
            // never blocks, and groundInfo still finds its top to step onto. A
            // rock taller than the step-up used to be stopped by moveAxis
            // refusing the climb; it is stopped by its own voxels now, which is
            // the same answer where the two agree and a better one everywhere
            // else.
            //
            // ANCHORED TO THE BODY, NOT THE TERRAIN. `feet` is the ground at
            // (x, z), and a body standing ON a boulder is four metres above
            // that -- testing there would report it blocked by the rock it is
            // standing on. The trunk branch below keeps `feet` because nothing
            // stands on a trunk.
            if (s.standable) {
                if (hasVol(s) && solidBoxOverlap(s, x, pos.y + stepUp, z, pos.y + kBodyHeightM,
                                             halfWidth, VOXEL_M))
                    return true;
                continue;
            }
            // -- A BODY IN THE AIR MEETS THE TRUNK, NOT THE CROWN (user
            //    2026-09-27, the same flying report) ----------------------------
            // A tree's volume is the whole model, needles, boughs and snow, so
            // a flight or a coast through a crown stopped dead on the first
            // sprig -- --glide-test named a pine's tip, its branches and a snow
            // crust as what held a coast still in the air 44 m up. In the air
            // only a standing trunk is a wall; see solidBoxTrunk. A walk is
            // unchanged: its box is anchored at the ground, under the crown.
            //
            // -- AND A ROOT IS NOT A WALL (user 2026-09-28, in the cypress swamp:
            //    "theres roots that are blocking the player from running") -----
            // The walk box started AT THE FEET, so every voxel of a tree down
            // there stopped the body: a cypress's knees standing round it, the
            // low skirt of its buttress, a pine's root flare. A rock has always
            // started its box at the step-up for exactly this reason -- a thing
            // shorter than a stride is walked over, not into. A trunk is taller
            // than any stride, so it still stops you at the bark.
            //
            // -- AND UNDER IT, A BODY GOES WHERE IT FITS (user 2026-10-07: "im
            //    trying to climb under brush and trees and plants and its blocking
            //    me when i should easily be able to go underneath") ---------------
            // Two things made every low crown a wall. The box was 2 m whatever the
            // stance, so a crouch could not duck a bough; it is the stance's own
            // height now (`tall`: 2.0 standing, 1.3 crouched, 0.5 prone), its foot
            // the step-up or 60% of that, whichever is lower, so a prone body
            // still meets a log. And ANY voxel counted, needles and leaves too;
            // foliage is pushed through now (solidBoxWood) and only wood stops you.
            if (hasVol(s)) {
                if (atBody || raised ? solidBoxTrunk(s, x, feet, z, feet + kBodyHeightM, halfWidth, VOXEL_M,
                                           w.foliage, kAirTrunkFrac)
                           : solidBoxWood(s, x, feet + minf(stepUp, 0.6f * tall), z, feet + tall, halfWidth,
                                          VOXEL_M, w.foliage))
                    return true;
                continue;
            }
            // No voxels: the ellipse has no height, so in the air it at least
            // ends at the model's top rather than at the sky.
            if (pos.y > s.top) continue;   // (on foot too: a body over a trunk's top is not walled by it -- see feet above)
            // ...nor UNDER its base (user 2026-10-28, "random hitboxes" in the caves): a tree on the hill over a cave
            // passage was a wall down there too, the ellipse reaching below its roots to any depth
            if (pos.y + kBodyHeightM < s.baseY - 0.5f) continue;
            if (touches(s, x, z, halfWidth)) return true;
        }
        return false;
    }

    // The nearest spot to (x, z) that is not inside a trunk. In rings outward,
    // so the answer is the closest one and a spawn moves as little as it must.
    // IS THIS OPEN GROUND -- which is a different question from "can I walk
    // here", and placement is the one case that has to ask it.
    //
    // blocked() refuses TRUNKS and nothing else, because a rock is standable
    // and walking into one is meant to put you on top of it. But a body PLACED
    // at a point inside a boulder is not put on top of anything: it takes
    // whatever height the column under it happens to have, and if that column
    // is a low one near the model's edge the body ends up in the stone with
    // the rest of the rock around it. That is the spawn inside a rock.
    //
    // So placement also refuses any standable model that stands proud of the
    // terrain here. Not the model's ellipse -- its actual voxel column, so a
    // spawn beside a boulder is still allowed.
    bool occupied(const WalkWorld &w, float x, float z) const {
        if (blocked(w, x, z)) return true;
        const float hw = halfWidth;
        float gy = -1e9f;
        for (int c = 0; c < 4; ++c) {
            const float cx = x + ((c & 1) ? hw : -hw);
            const float cz = z + ((c & 2) ? hw : -hw);
            gy = maxf(gy, walkGroundM(w, cx, cz));
        }
        for (int i = 0; i < w.solidCount; ++i) {
            const Solid &s = w.solids[i];
            if (s.toolOnly) continue;   // a bush: hit by tools, never a wall -- see Solid::toolOnly
            if (!s.standable) continue;
            if (s.col ? !overModel(s, x, z, VOXEL_M, hw) : !touches(s, x, z, hw)) continue;
            float y = 0.0f;
            if (s.col && solidColumnTop(s, x, z, VOXEL_M, &y)) {
                if (y > gy + upMax()) return true;
            } else if (!s.col && s.top > gy + upMax()) {
                return true;
            }
        }
        return false;
    }

    void findClear(const WalkWorld &w, float *x, float *z) const {
        if (!occupied(w, *x, *z)) return;
        for (float r = 0.4f; r <= 6.0f; r += 0.4f)
            for (int a = 0; a < 16; ++a) {
                const float th = float(a) * (TWO_PI / 16.0f);
                const float cx = *x + cosf(th) * r, cz = *z + sinf(th) * r;
                if (!occupied(w, cx, cz)) {
                    *x = cx;
                    *z = cz;
                    return;
                }
            }
    }

  private:
    float hvx_ = 0.0f, hvz_ = 0.0f;
    // THE SLIDE (slideKey): its clock, the gap after it, its way and its starting speed
    float slideRunT_ = 0.0f, slideGapT_ = 0.0f, slideDirX_ = 0.0f, slideDirZ_ = 1.0f, slideV0_ = 0.0f;
    bool slideKeyWas_ = false;
    static constexpr float kSlideS = 0.8f;        // how long one lasts
    static constexpr float kSlideBoost = 2.0f;    // its start: the sprint (or more, if you had it) times this (user 11-14: "2x faster")
    static constexpr float kSlideEndMul = 0.45f;  // ...shed to this share of it by the end
    static constexpr float kSlideSteer = 1.5f;    // its way turns toward the keys this fast (1/s): a little
    static constexpr float kSlideGrip = 30.0f;    // its speed held to the slide's this hard
    static constexpr float kSlideGapS = 0.45f;    // and this long before the next
    // -- LEAVING FLIGHT KEEPS ITS MOMENTUM (user 2026-09-27: "when flying and
    //    releasing f to fall down, the momentum stops completely") ------------
    //
    // flyVy_ is the climb or dive the flight was making on its last frame (the
    // flight moves pos.y directly, so vy never held it). carryT_ is how far
    // into a fall the air grip should believe it already is: leaving flight at
    // flying speed with the jump's fresh grip (3.2/s toward WALKING speed)
    // threw away 96% of it inside a second. It is added to fallT_ in the grip
    // only -- never the gravity ramp -- and cleared on landing or in water.
    float flyVy_ = 0.0f, carryT_ = 0.0f;
    // -- ...BUT NOT AT FULL FLYING SPEED, AND A LANDING SLIDES (user 2026-09-27:
    //    "the user seems to fall forward to fast. slow it down a bit. also the
    //    player keeps stopping") -------------------------------------------------
    // Flight is walk x 6 (x sprint): carried whole, the fall shot forward at
    // 30+ m/s. It is capped at kFlyExitSpeed, a hard run, and the air grip
    // starts at about 1/s instead of its floor, so the coast slows as it
    // falls. And the landing from a coast used the ground's 14/s grip -- the
    // body stopped dead in a fifth of a second, every time. slideT_ gives the
    // first moments on the ground a sliding grip instead.
    float slideT_ = 0.0f;
    // x walk: ~19 m/s. 2.4 (~12) was too slow (user 2026-09-27: "the momentum
    // needs to be faster when pressing f again to fall"); uncapped (30+) too fast.
    static constexpr float kFlyExitSpeedMul = 3.8f;
    static constexpr float kLandSlideS = 0.5f, kLandSlideGrip = 3.5f;
    // -- ...AND THE CAP IS APPROACHED, NOT APPLIED (user 2026-09-27: "pushing f
    //    to glide back down ... its currently very jittery and even stops") ----
    // leaveFlight cut the speed to the cap on the key press: a sprinting flight
    // went 55 -> 19 m/s in one frame, which reads as a stop. The excess over
    // the cap now decays at 3/s instead (~1/3 s), and the dive is carried whole
    // rather than cut to 15 m/s -- that was the same stop, vertically.
    static constexpr float kCarryBleed = 3.0f;
    static constexpr float kFlyLookS = 0.25f;   // how far ahead a flight reads the ground
    // How much of a box column wood must fill to be a trunk to a body in the
    // air: 6 voxels of 20. See solidBoxTrunk.
    static constexpr float kAirTrunkFrac = 0.3f;
public:
    void enterFlight() {
        fly = true;
        flyVy_ = vy;   // a fall eases to a hover through the flight's own ease, not in one frame
    }
    void leaveFlight() {
        fly = false;
        onGround = false;
        // NO TOSS UP ON THE WAY OUT (user 2026-12-07: "when I double tap space bar to release me from flying.. can you
        // make the player come down faster"): the double tap's FIRST press is flight's climb, so 0.3 s later flyVy_
        // was rising and leaving carried up to jumpVel (8 m/s) -- a jump out of the hover, ~0.8 s of rise and hang
        // before the fall began. A rise is dropped now; the fall starts the instant flight ends. A dive is carried whole.
        vy = minf(flyVy_, 0.0f);
        flyVy_ = 0.0f;
        carryT_ = 2.0f;   // the grip starts at its floor (~0.45/s): the coast keeps its speed
        // ...AND ITS LANDING IS FREE (user 2026-10-18: "when I press f to touch down back to the terrain, dont let me
        // take fall damage"): the drop out of flight is treated as a mushroom's arc -- whatever it ends on costs
        // nothing (it was a fall from wherever you stopped flying until then)
        fallTopY_ = fallLastY_ = pos.y;
        fromMushroom_ = true;
    }
private:
    // Whether the body is swimming THIS frame. Resolved at the top of update,
    // before the horizontal moves, because moveAxis reads it for the step-up.
    bool swimming_ = false;
    bool submerged_ = false;
    // The stroke's own clock. A wall clock in seconds and not the day clock:
    // the same reason VoxelTerrain::waveTime is one -- scrubbing the sun must
    // not run the swimmer's bob backwards.
    float swimClock_ = 0.0f;
    // How long this body has been DESCENDING, in seconds. Zero on the ground,
    // in water, and at every apex -- see fallRamp.
    float fallT_ = 0.0f;
    // 0 standing, 1 fully crouched, 2 flat on the ground, and every value
    // between while it eases. See eyeHeight for why it is one number.
    float stanceT_ = 0.0f;
    // How long the crouch key has been held, in seconds -- the only thing that
    // decides whether the stance stops at the crouch or carries on to prone.
    float holdT_ = 0.0f;

    // How far the eye is still behind the feet after a step, in metres. Always
    // decaying toward zero; never read by anything that decides where the body
    // is.
    float stepLag_ = 0.0f;
    // 1.0 until the first mushroom; multiplied by every one after it, and spent
    // the moment the feet find ordinary ground.
    float bounceMul_ = 1.0f;
    int bounces_ = 0;
    // The fall: its highest point, whether a mushroom launched it, the body's height at the end of the last
    // update (the teleport test), and the hard landings counted so far -- see fallCount.
    float fallTopY_ = 0.0f;
    bool fromMushroom_ = false;
    // On terrain too steep to stand on this update, and the slide down it: speed and downhill direction.
    bool steep_ = false;
    float slideV_ = 0.0f, slideDx_ = 0.0f, slideDz_ = 0.0f;
    float fallLastY_ = 0.0f;
    int falls_ = 0;
    float lastFallM_ = 0.0f;
    long long bounceChunk_ = 0;
    int bounceSlot_ = -1;

    // ---- TOO STEEP TO CLIMB (user 2026-10-18 -- see the slide in update) ----
    // 45 degrees: rise over run. Measured from the FEET to the terrain kSteepClimbM ahead along the move, so a
    // single 0.62 m lip (0.62 over a metre, 32 deg) is still a step, while a face that keeps rising is a cliff --
    // and a cliff is refused at every column of it, not just the first. IN THE AIR ONLY since the third pass (a
    // jump at a cliff must not ride up it); on the ground it stopped a body dead -- the slide in update handles
    // the ground now. Never while swimming (a bank out of a lake is swimStepM's job) or flying.
    // 40 DEG (user 2026-10-18). "make the slope steeper" was read backwards three times (45 -> 55 -> 65 -> 72,
    // each letting MORE ground be walked up); then "steeper, im still able to go right up steep terrain" -- what
    // was meant is that less of it can be climbed. tan 40 = 0.839
    static constexpr float kSteepDeg = 40.0f, kSteepTan = 0.839f;
    static constexpr float kSteepClimbM = 1.0f;
    static constexpr float kSteepProbeM = 0.75f;   // the slide reads the tilt over twice this (central differences)
    // The slide: a nudge to start (so it reads as slipping at once, not after a second of creep), friction
    // 0.7 (dry dirt and scree -- why loose slopes settle near 35 deg), a top speed, and how fast it stops once
    // the ground is walkable again.
    static constexpr float kSlideMu = 0.7f, kSlideMaxV = 12.0f, kSlideStop = 6.0f;
    // How much of the walk's push UP a too-steep slope is kept: enough to ride up a little before the slide wins.
    static constexpr float kSteepPush = 0.3f;
    // A tree's slope is read up to this far over the feet: a bough the next step up the climb is in it, the crown
    // overhead mostly not (see the tree branch of the slide)
    static constexpr float kTreeProbeUpM = 1.0f;
    static constexpr float kSteepNoPushDeg = 80.0f;   // ...and the slope at which none of it is left
    static constexpr float kSteepGrip = 3.0f;   // /s: how fast the walk's speed changes on it (ground grip is ~14)
    bool steepUp(const WalkWorld &w, int axis, float d) const {
        if (fly || swimming_ || !w.terrain) return false;
        const float s = d > 0.0f ? kSteepClimbM : -kSteepClimbM;
        const float ax = axis == 0 ? pos.x + s : pos.x, az = axis == 0 ? pos.z : pos.z + s;
        // FROM THE GROUND UNDER THE BODY'S MIDDLE when the feet are on the terrain: the feet stand at the highest
        // of the four corners, already a quarter metre up the slope, which let anything under ~53 deg through
        const float base = feetOnTerrain(w) ? walkGroundM(w, pos.x, pos.z) : pos.y;
        return walkGroundM(w, ax, az) - base > kSteepTan * kSteepClimbM;
    }
    // Standing on the terrain itself, not on a boulder, a log or a building's floor over it.
    bool feetOnTerrain(const WalkWorld &w) const {
        float tMax = -1e9f;
        for (int c = 0; c < 4; ++c)
            tMax = maxf(tMax, walkGroundM(w, pos.x + ((c & 1) ? halfWidth : -halfWidth),
                                          pos.z + ((c & 2) ? halfWidth : -halfWidth)));
        return pos.y <= tMax + 0.05f;
    }

    void moveAxis(const WalkWorld &w, int axis, float d) {
        if (d == 0.0f) return;
        Vec3 next = pos;
        if (axis == 0) next.x += d; else next.z += d;

        // A trunk stops a walk and a fall alike, and unlike the ground it is
        // never something to step up onto.
        //
        // The `stuck` half of the test is what keeps a body that is somehow
        // already inside one -- spawned there, or flown into a tree and dropped
        // out of fly mode -- from being welded in place: if standing here is
        // blocked too then moving cannot make it worse, so let it move and walk
        // out. The ground test below is let off on the same grounds.
        const bool atBody = fly || !onGround;   // see blocked()
        const bool stuck = blockedAt(w, pos.x, pos.z, atBody);
        if (!stuck && blockedAt(w, next.x, next.z, atBody)) return;
        // THE LIFE, BY DEPTH (user 2026-10-19: "I can still walk right through a bear for example, even though I get
        // blocked slightly"): the `stuck` pass above let a body already in something walk on -- and an animal steps
        // into you, or its pose swaps a leg into you, every few frames, after which the whole bear was air. So: a step
        // that ends in no animal is free, and one that ends in one is taken only if it holds FEWER of its voxels than
        // where you stand -- out of a bear, never into or through it. (ForestApp::pushOutOfLife moves you out.)
        if (w.lifeIn) {
            const float tall = eyeHeight();
            const int then = w.lifeIn(w.lifeCtx, next.x, next.z, pos.y + 0.05f, pos.y + tall, halfWidth);
            if (then > 0 && then >= w.lifeIn(w.lifeCtx, pos.x, pos.z, pos.y + 0.05f, pos.y + tall, halfWidth)) return;
        }

        // THE BODY'S OWN HEIGHT GOES IN -- see groundInfo's ceilY. Without it the
        // "a wall, not a step" test below reads an overhang three metres over the
        // head as a surface it is being asked to climb, and refuses the move.
        // (a tree's leaves: under you while you stand on one, a voxel's rise of them walked up -- see groundInfo)
        const float leafCeil = pos.y + (onTree_ ? 0.11f : 0.01f);
        const Ground gi = groundInfo(w, next.x, next.z, pos.y + upMax(), leafCeil);
        const float g = gi.y;

        if (onGround) {
            const float here = groundHeight(w, pos.x, pos.z, pos.y + upMax(), leafCeil);
            if (g > pos.y + upMax() && here <= pos.y + upMax()) return;  // a wall, not a step
            pos = next;
            if (g >= pos.y - stepDown) {
                // STEP, SMOOTHED IN THE EYE ONLY.
                //
                // The feet snap to the new surface -- they have to, or the body
                // would be standing inside the step and every later query would
                // be answered from the wrong height. What was jagged was that
                // the CAMERA snapped with them: at 10 cm voxels a walk across
                // rolling ground is a stream of instant 10 cm jolts.
                //
                // So the difference is taken out of the eye and paid back over
                // ~55 ms. The feet are exact, the view is continuous, and
                // nothing that reads pos can tell the difference.
                stepLag_ = clampf(stepLag_ + (pos.y - g), -stepDown, stepUp);
                pos.y = g;
                onTree_ = gi.solid >= 0 && !w.solids[gi.solid].standable;
            } else {
                onGround = false;  // walked off a ledge; gravity takes it
            }
        } else {
            // Airborne. A surface above the feet blocks -- but only one you
            // could not have WALKED up, which is why this carries the same
            // stepUp tolerance the grounded branch does.
            //
            // WITHOUT IT, EVERY JUMP STICKS TO THE GROUND FOR ITS FIRST FRAMES.
            // The feet leave at 8 m/s, so they are 1 cm up after a tick at
            // 700 fps -- while groundHeight is the highest of the four body
            // corners, which crosses into the next 10 cm column the moment you
            // move. So a lip you would have strolled over becomes a wall for
            // however long it takes to rise 10 cm, and the whole horizontal
            // move is thrown away for those ticks. MEASURED, holding W+SPACE
            // for six seconds over this terrain: 5-14% of all airborne ticks
            // went nowhere, and a jumping run covered 47.6 m where a walking
            // one covered 55.2 m. It reads as the jump refusing to carry you
            // forward -- you go up, and come down where you started.
            if (g > pos.y + upMax()) return;  // a wall; a step is not
            if (g > pos.y && steepUp(w, axis, d)) return;   // ...and a cliff is not either, jumping at it
            pos = next;
            if (g > pos.y) {
                // Rode up onto a step in mid-air. The feet snap to it exactly
                // as they do on the ground -- and for the same reason, since
                // every later query is answered from pos -- with the jolt
                // taken out of the eye and paid back over ~55 ms.
                stepLag_ = clampf(stepLag_ + (pos.y - g), -stepDown, stepUp);
                pos.y = g;
            }
        }
    }

    // -----------------------------------------------------------------------
    // The bob, matching the JS engine including the thing it got wrong first.
    //
    // ONE DIP PER STRIDE, not per footfall. cos(phase * 2) is what a real head
    // does -- it dips on each foot -- but at this cadence it reads as a jitter
    // rather than as walking. cos(phase) is slower and reads as a gait.
    //
    // The amplitude is eased rather than set, so starting and stopping ramp the
    // bob in and out instead of switching it. It is zero in the air and zero
    // flying, which falls out of the same easing: the target simply goes to 0.
    // -----------------------------------------------------------------------
    void updateBob(float dt) {
        const float spd2 = speed();
        // NO STRIDE IN A SLIDE (user 2026-11-14: "when sliding its still walking (bobbing) make the slide smooth"): the
        // bob eases out fast and the gait's phase holds where it was
        const bool slid = slideRunT_ > 0.0f;
        const float target = (onGround && !fly && !slid) ? minf(1.0f, spd2 / walk) : 0.0f;
        bobAmp += (target - bobAmp) * (1.0f - expf(-(slid ? 20.0f : 8.0f) * dt));

        // Per METRE TRAVELLED, not per second: the bob has to stay locked to
        // the stride, or the gait would speed up and slow down with the walk
        // instead of lengthening.
        if (!slid) bobPhase += spd2 * dt * kBobRate;
        if (bobPhase > TWO_PI * 1024.0f) bobPhase -= TWO_PI * 1024.0f;  // keep float precision

        // Sprinting is the same curve pushed further rather than a second rule:
        // bobAmp saturates at a walk, and this term takes over above it.
        const float run = clampf(spd2 / walk - 1.0f, 0.0f, 1.0f);
        camBobY = -cosf(bobPhase) * kCamBob * bobAmp * (1.0f + kCamBobRun * run);
    }
};

}  // namespace v2
