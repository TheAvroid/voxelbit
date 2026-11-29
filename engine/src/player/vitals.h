#pragma once
#include <cstdio>
#include <cstdlib>
// ---------------------------------------------------------------------------
// vitals.h -- v1's two bars: health and hunger.
//
// (user 2026-09-19: "import the damage/hunger mechanics from v1 into v2".)
//
// A straight port of v1's sim/vitals.js. Until this file v2 had NO mortality at
// all -- no health, no hunger, no hazard could touch you, and `swallowed` in
// app_capture.inl printed "ate one" and did nothing with it.
//
// ---- WHAT THE TWO BARS ARE ------------------------------------------------
//
// FIVE POINTS EACH, both integers. v1's own words for why five: the health bar
// is drawn as the pixelation creeping in from the edge of the screen and it has
// five states because the bar has five points, so a fractional heal would leave
// the screen between two of them. Hunger is the same subtraction in gold.
//
// HEALTH HEALS ITSELF, IN STEPS (user 2026-11-21: "can you have the player
// automatically heal just like in call of duty? the healing occurs in steps").
// Was v1's "health never regenerates -- food is the only way to pay it". Now:
// no wound for kRegenDelaySecs, then one whole point back every kRegenStepSecs
// until the bar is full -- each step clears one shade of the red pixelation.
// Any blow starts the wait over. Eating still heals on top of it. The fps maps
// keep their own 100-point shooter heal (fightHealYou); `regen` is off there.
//
// ---- WHAT A HAZARD'S `amount` MEANS ---------------------------------------
//
// Every hazard quotes damage on Minecraft's 20-point scale, where a heart is 4
// points, and the conversion happens HERE at the single door they all come
// through -- see kVitDmgPerPoint. That is v1's arrangement and it is kept for
// its reason: the numbers at the nine hazard sites are tuned, and rewriting
// them into a new unit is how a tuned curve gets quietly detuned. One health
// point per heart's worth, and never less than one, so no blow is free.
//
// ---- ONE DEVIATION FROM v1, AND IT IS A NUMBER ----------------------------
//
// v1 charges the SPRINT rate above 0.62 m/s. Its own walk is 4.6 m/s (WALK 46
// voxels), so that threshold is true of a stroll, a crouch-walk and everything
// else -- which contradicts the comment two lines above it in v1 ("Walking is
// FREE ... a stroll that starves you turns exploring into a chore"). The code
// and the comment disagree and the CODE is the mechanic the user plays, so the
// number is ported as it stands and the disagreement is written down here
// rather than resolved silently. What it works out to: walking drains a hunger
// point every ~70 s and the full bar in about six minutes of moving.
//
// ---- HOW IT REPORTS ---------------------------------------------------------
//
// v1 throws its bursts from inside the drain, at the one place a point is
// actually spent, so no route into it has to remember to. This has no way to
// reach the particle system from here, so it COUNTS them instead: `redBursts`
// and `goldBursts` are drained by the caller each frame. Same property -- the
// count is incremented at the one place the point is spent -- without this
// header knowing what a spark is.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cmath>

#include "core/vecmath.h"

namespace v2 {

// FIVE, AND BOTH BARS ARE FIVE. See the note above: the screen effect has five
// states because the bar does.
inline constexpr int kVitHpMax = 5;
inline constexpr int kVitFoodMax = 5;

// A heart's worth of damage on the 20-point scale every hazard quotes in.
inline constexpr int kVitDmgPerPoint = 4;

// ONE POINT OF A FIVE-POINT BAR, at half pace -- v1's own arithmetic,
// 4.0 x 4 x 2. ...AND TWICE THAT NOW (user 2026-10-13: "double the amount of time it takes to get hungry"): every
// charge -- a step, a jump, a swing -- buys half the hunger it did.
// ...AND HALF AGAIN (user 2026-10-18: "make the hunger speed twice as slow as it is now"): 64 -> 128
// ...AND A QUARTER BACK (user 2026-10-21: "decrease the amount of time it takes to get hungry by 25%"): 128 -> 96
inline constexpr float kExhStep = 96.0f;

// Per METRE travelled.
inline constexpr float kExhWalk = 0.0f;
inline constexpr float kExhSprint = 0.1f;
inline constexpr float kExhSwim = 0.01f;
// Per event.
inline constexpr float kExhJump = 0.05f;
inline constexpr float kExhSprintJump = 0.2f;
inline constexpr float kExhIdle = 0.02f;   // per second
inline constexpr float kExhHurt = 0.1f;
inline constexpr float kExhAttack = 0.1f;
inline constexpr float kExhMine = 0.005f;

// ABOVE THIS IS "SPRINTING" as far as the drain is concerned -- the ground
// actually covered, not the sprint KEY, so being shoved or sliding counts
// honestly. v1's number; see the deviation note at the top of the file.
inline constexpr float kExhSprintMs = 0.62f;

// STARVATION -- the only thing that moves health on a clock, and it fires ONLY
// at an empty bar, which the gold has been announcing for four whole points. It
// goes through hurt() with `bypass`, so it charges no exhaustion of its own:
// that is what stops the original feeding itself into a spiral.
inline constexpr float kStarveSecs = 4.0f;

// THE SELF-HEAL (see the note at the top): Call of Duty's ~4 s hold after the last
// wound (the fps maps' kFightHealDelayMs), then a point a second -- from one point
// left, full again 8 s after the last hit. V2_NO_REGEN=1 turns it off.
inline constexpr float kRegenDelaySecs = 4.0f;
inline constexpr float kRegenStepSecs = 1.0f;
// -- HOW LONG A BREATH LASTS, AND WHAT IT COSTS AFTER THAT ------------------
//
// (user 2026-09-21: "allow the player to drown and die underwater".)
//
// Fifteen seconds under before the first point goes, then a point a second --
// Minecraft's own shape and the one every player already expects. On the
// twenty-point bar that is fifteen seconds of grace and twenty of drowning,
// which is long enough to swim out of almost anything you swam into and short
// enough that the bottom of a lake is a place you do not linger.
//
// IT REFILLS FAST. A breath is taken in one gulp, not earned back over the
// fifteen seconds it was spent -- surfacing has to feel like surfacing.
inline constexpr float kBreathSecs = 15.0f;
inline constexpr float kDrownEverySec = 1.0f;
inline constexpr float kBreathRefillMul = 6.0f;

// A TELEPORT IS NOT A WALK. The drain is charged off the real position delta,
// so a respawn or a /locate hop would otherwise charge thousands of metres and
// empty the bar in one frame.
inline constexpr float kVitTeleportM = 3.0f;

// How long the hit kick rides down. An animation, not a mechanic.
inline constexpr float kVitHurtFall = 0.55f;

// HOW LONG A [G] HOP MAY SPEND FILLING THE RING BEFORE IT GIVES UP AND LETS
// THE STREAMER DO IT. Two frames at 60 Hz: enough for the chunks underfoot on
// a warm cache, short enough that the press still feels like a press.
inline constexpr double kHopPrimeMs = 33.0;

// -- THE GRASS UNDERFOOT ----------------------------------------------------
//
// v1's numbers, ported as they stand -- see the footstep block in
// app_capture.inl and the open in app_load.inl.
//
// 0.372 is v1's STEP_BASE: 0.496 x 0.75 after "lower the grass footsteps by
// 25%", read as amplitude. The fade is its STEP_FADE of 0.09 s, expressed here
// as the per-second constant the lag wants, because v2's Ambience::update is
// an exponential follow rather than a linear ramp -- 1/0.09 is 11.1.
// HALVED (user 2026-09-30: "lower the footstep sound by 50%"), amplitude,
// read the way v1's 25% was: 0.372 -> 0.186.
// ...AND HALVED AGAIN (user 2026-09-30: "decrease them by another 50%"): 0.186 -> 0.093.
inline constexpr float kStepGain = 0.093f;
inline constexpr float kStepFadePerSec = 11.1f;
// ABOVE THIS THE FEET ARE MOVING. Below it you are turning on the spot or
// being nudged by a collider, neither of which is a footfall.
inline constexpr float kStepMoveMs = 0.6f;

// -- THE DEATH SCREEN -------------------------------------------------------
//
// IT FADES rather than cutting: dying mid-swing and being slammed straight to
// black reads as a crash, and the fade is what leaves the last frame of the
// world legible long enough to see what killed you.
inline constexpr double kGameOverFadeMs = 900.0;
// ...AND HOW LONG IT HOLDS before the body gets up again. Long enough to read
// two lines and register that the run ended, short enough not to be a wait.
inline constexpr double kGameOverHoldMs = 4000.0;

struct Vitals {
    int hp = kVitHpMax;
    int food = kVitFoodMax;
    float exh = 0.0f;
    float starveT = 0.0f;
    float hurtT = 0.0f;   // 1 on the blow, down to 0 over kVitHurtFall
    float regenT = 0.0f;  // seconds since the last blow -- the self-heal's clock
    bool regen = true;    // the self-heal on (the app turns it off in the fps maps -- they heal their own way)
    // HUNGER POINTS THAT LAST TWICE AS LONG (user 2026-10-15: "if the player eats cooked steak, it doubles the amount
    // of time until the player recieves hunger damage ... vs the regular raw steak"): the points a cooked steak filled
    // -- while any are left, the drain runs at half speed, and each point spent uses one up (wellFed, exhaust)
    int slowFood = 0;
    void wellFed(int points) { slowFood = mini(kVitFoodMax, slowFood + maxi(0, points)); }

    // ---- events, drained by the caller each frame ----
    int redBursts = 0;             // health points lost since the last drain
    int goldBursts = 0;            // hunger points lost since the last drain
    // WHETHER THE PLAYER IS FLYING, refreshed by tick() every frame. Read by
    // hurt() so that every damage source is refused in one place.
    bool flying = false;
    const char *deathWhy = nullptr;   // set on the frame hp reaches 0

    bool alive() const { return hp > 0; }

    // 0 at full, 1..4 as the points go -- four shades, because the fifth step
    // is death rather than a colour.
    int redLevel() const { return maxi(0, mini(4, kVitHpMax - hp)); }
    int goldLevel() const { return maxi(0, mini(4, kVitFoodMax - food)); }

    // lx/lz seeded from the CURRENT position: left at zero the first tick
    // charges a walk from the world origin and empties the bar before the
    // player has moved.
    void reset(const Vec3 &p) {
        hp = kVitHpMax;
        food = kVitFoodMax;
        exh = 0.0f;
        starveT = 0.0f;
        hurtT = 0.0f;
        regenT = 0.0f;
        slowFood = 0;
        lx_ = p.x;
        lz_ = p.z;
        wasAir_ = false;
        seeded_ = true;
        redBursts = goldBursts = 0;
        deathWhy = nullptr;
    }

    // SPENDING THE BAR -- one place, so every charge goes through the same
    // clamp and the same drain.
    //
    // A `while`, NOT an `if`, and it matters at low frame rates: one tick can
    // carry more than a step's worth of exhaustion, and an `if` would discard
    // the remainder and make the drain frame-rate dependent. Capped at four
    // steps of debt so a long idle or fly stretch cannot bank a bill that
    // empties the bar the instant it lands.
    void exhaust(float e) {
        // NO DRAIN WITH HUNGER OFF -- see the flag. Refused at the door rather
        // than by holding the bar full in tick(), or the gold burst still fires
        // and the HUD flashes a point being spent that was not.
        if (!hunger || frozen) return;
        if (!(e > 0.0f) || hp <= 0) return;
        if (slowFood > 0) e *= 0.5f;   // (a cooked steak's points: half the drain -- see slowFood)
        exh = minf(exh + e, kExhStep * 4.0f);
        for (int guard = 0; exh >= kExhStep && guard < 8; ++guard) {
            exh -= kExhStep;
            if (food > 0) {
                --food;
                if (slowFood > 0) --slowFood;
                ++goldBursts;   // the burst fires HERE, where the point is spent
            }
        }
    }

    void onAttack() { exhaust(kExhAttack); }
    void onMine() { exhaust(kExhMine); }

    // `bypass` is damage that charges no exhaustion -- drowning, falling, lava,
    // starvation. It is what stops starvation feeding itself into a death
    // spiral, and at the call sites it documents which hazards are unblockable.
    void hurt(int amount, const char *why, bool bypass = false) {
        if (amount <= 0 || hp <= 0) return;
        // -- FLYING TAKES NO DAMAGE, FROM ANYTHING -------------------------
        //
        // (user 2026-09-20: "when the user presses f to fly, also remove all
        //  of the hunger/damage effects as well".)
        //
        // GATED HERE AND NOT AT EACH CALLER, because the callers are the
        // point: a cobra's strike and a scorpion's sting come in from
        // app_frame, starvation comes from tick() below, and anything added
        // later will come from somewhere else again. One gate at the place
        // damage is APPLIED covers all three without any of them knowing.
        //
        // `flying` is set by tick() every frame, so it cannot go stale while
        // the mode is held. `frozen` is cinema's -- see its note.
        if (flying || frozen) return;
        const int points = maxi(1, (amount + kVitDmgPerPoint - 1) / kVitDmgPerPoint);
        hp = maxi(0, hp - points);
        if (!bypass) exhaust(kExhHurt);
        hurtT = 1.0f;
        regenT = 0.0f;   // every blow starts the self-heal's wait over
        ++redBursts;
        // ONE DEATH, ONE THRESHOLD. v1 had three paths here (hp at zero, a
        // five-hit run, and starvation) and collapsed them to this one: a
        // player two points from dying cannot be looking at a clear screen, so
        // there is no hidden counter to reconcile against a visible bar.
        if (hp <= 0 && !deathWhy) deathWhy = why ? why : "you died";
    }

    // ---- A HARD LANDING (user 2026-10-18: "add realistic fall damage to the player ... the higher they fall, the
    // more damage they take") ----
    //
    // ...MINECRAFT'S, EXACTLY (user 2026-10-18: "can you make the fall damage the same as minecrafts height fall
    // damages?"): damage = ceil(fall distance - 3) on its 20-point scale, a block being a metre, the distance
    // measured from the top of the arc as Minecraft's fallDistance is. ROUNDED DOWN onto the five-point bar, not
    // through hurt's round-up (user, same hour: "the current fall damage is way too short"): the bar loses the
    // share of itself Minecraft's 20 hp would, in whole points -- so 7 m is the first point (4 of 20), then 11 m
    // two, 15 m three, 19 m four, and 23 m the whole bar, exactly Minecraft's lethal fall; under 7 m costs nothing
    // (Minecraft's under-two-hearts scrape). BYPASS: a landing charges no hunger (the note on hurt lists falling
    // among the unblockable ones). The drop is measured by Player (lastFallM), which already leaves out water and
    // anything a mushroom threw (Minecraft's slime block). (Was 2026-10-18 morning: free to 4 m, a point per 3 m.)
    static constexpr float kVitFallSafeM = 3.75f;   // (Minecraft's 3, +25%: user 2026-10-30 "increase the fall damage height by 25%")
    static int fallDamage(float dropM) {   // Minecraft's, on its 20-point scale
        if (!(dropM > kVitFallSafeM)) return 0;
        return int(std::ceil(dropM - kVitFallSafeM));
    }
    // ...STRETCHED HALF AGAIN (user 2026-10-18: "increase the fall damage distance by 50%"): every height above
    // reads 1.5x -- the first point at 10.5 m (was 7), then 16.5, 22.5, 28.5, and 34.5 m kills (was 23)
    // ...AND A QUARTER SHORTER (user 2026-10-21: "decrease the fall damage height by 25%. so the player has to fall 25% a
    // shorter distance to die"): 1.5 -> 1.125 -- the first point past 6.75 m, then 11.25, 15.75, 20.25, and past 24.75 m
    // kills (was past 33 m). Checked with /falltest: 7 -> 1, 9 -> 1, 20 -> 3, 24 -> 4, 27 -> dead
    static constexpr float kVitFallStretch = 1.125f;
    void fall(float dropM) {
        static const bool kNoFall = std::getenv("V2_NO_FALL") != nullptr;   // (a TEST knob: a scripted flight's bench lives)
        if (kNoFall) return;
        const int points = mini(kVitHpMax, fallDamage(dropM / kVitFallStretch) / kVitDmgPerPoint);   // whole points, rounded down
        if (points > 0) hurt(points * kVitDmgPerPoint, "you hit the ground too hard", true);
    }

    // ONE BITE, ONE POINT OF EACH. The refusal is "there is nothing to gain",
    // not "hunger is full": refusing on a full stomach alone would lock a hurt
    // player out of healing until they had run around to burn off a bar they
    // cannot spend on purpose, which is a rule the screen never explains.
    // foodGain: the hunger it fills, when that is not `gain` (a cooked steak fills two -- user 2026-10-15)
    bool eat(int gain = 1, int foodGain = -1) {
        if (foodGain < 0) foodGain = gain;
        if (gain <= 0 && foodGain <= 0) return false;
        if (hp >= kVitHpMax && food >= kVitFoodMax) return false;
        hp = mini(kVitHpMax, hp + gain);
        food = mini(kVitFoodMax, food + foodGain);
        starveT = 0.0f;   // a bite is never followed by the tick it had earned
        // ...AND THE HUNGER CLOCK STARTS OVER (user 2026-10-14: "make sure that when eating, it resets the hunger
        // timer"): the exhaustion banked towards the next point is dropped, so a bite is never followed straight
        // away by the point it had nearly paid for
        exh = 0.0f;
        return true;
    }

    // ---- THE TICK ---------------------------------------------------------
    //
    // Called unconditionally once a frame. In v1 this sat inside the movement
    // branch and silently stopped the moment fly mode engaged, which is the one
    // mistake worth not repeating.
    //
    // FLYING IS FREE, deliberately: it is a debug mode, not a way to play.
    // -- THERE IS NO HUNGER IN THE FPS MAP -----------------------------
    //
    // (user 2026-09-21: "remove the hunger mechanic from the fps mode.
    //  (nuketown) keep the damage effect though".)
    //
    // The arcade is a shooting map, not a wood you survive in: there is nothing
    // to eat in it and nothing to hunt, so a bar that only ever falls is a
    // countdown to a death the map has no answer for. HEALTH, the red flash and
    // every hazard stay exactly as they are -- this turns off the DRAIN and the
    // starvation damage and nothing else, and it is set by the app from
    // World::levelOn each frame rather than latched, so walking out of the map
    // puts hunger back.
    //
    // THE BAR IS HELD FULL WHILE IT IS OFF rather than frozen where it stood:
    // coming back to the wood on an empty bar you never had a chance to fill
    // would be the map taxing the world.
    bool hunger = true;
    // -- CINEMA: NOTHING CHANGES (user 2026-09-23: "dont let the player die in
    // cinema mode. dont let the player take damage or hunger") --
    // Not fly mode's rule, which REFILLS both bars every frame -- in cinema that
    // would make [C] a free heal. Frozen is where they stood: no blow lands, no
    // step or second costs food, no breath runs out, and both bars come back
    // out of cinema exactly as they went in. Set every frame by the app.
    bool frozen = false;

    // Seconds of air left -- see kBreathSecs. Public so the HUD can read it.
    float breath = kBreathSecs;
    float drownT = 0.0f;

    void tick(float dt, const Vec3 &p, bool onGround, bool fly, bool swimming, bool sprintJump,
              bool underwater = false) {
        if (frozen) {
            // Breath held full and the drowning clock stopped; the red flash
            // still fades; and the position is followed, so the step out of
            // cinema is not charged as one long walk.
            breath = minf(kBreathSecs, breath + dt * kBreathRefillMul);
            drownT = 0.0f;
            if (hurtT > 0.0f) hurtT = maxf(0.0f, hurtT - dt / kVitHurtFall);
            lx_ = p.x;
            lz_ = p.z;
            wasAir_ = !onGround;
            flying = fly;
            return;
        }
        // -- THE BREATH, WHICH IS ITS OWN CLOCK -------------------------
        //
        // FLYING IS EXEMPT, like every other hazard here: fly mode is how the
        // world is inspected and a debug camera that drowns is a nuisance.
        // Held at hp > 0 for the same reason the rest of the tick is -- a dead
        // player is not drowning further.
        if (underwater && !fly && hp > 0) {
            breath = maxf(0.0f, breath - dt);
            if (breath <= 0.0f) {
                drownT += dt;
                while (drownT >= kDrownEverySec) {
                    drownT -= kDrownEverySec;
                    hurt(1, "you drowned");
                }
            }
        } else {
            breath = minf(kBreathSecs, breath + dt * kBreathRefillMul);
            drownT = 0.0f;
        }
        if (!hunger) {
            food = kVitFoodMax;
            starveT = 0.0f;
        }
        // Published for hurt(), which has no other way to know -- see the note
        // there on why the gate is at the application and not at the callers.
        flying = fly;
        // -- FLYING CLEARS WHAT IS ALREADY THERE, NOT JUST WHAT COMES NEXT --
        //
        // (user 2026-09-20: "f is still not clearing effects like it should".)
        //
        // THE FIRST ATTEMPT ONLY STOPPED NEW DAMAGE, which was half the ask and
        // reads as doing nothing: the red vignette and the gold bar are driven
        // by redLevel()/goldLevel(), and those are computed from `hp` and
        // `food` THEMSELVES. A player who pressed F while hurt kept every
        // effect on screen, because nothing had taken the numbers back up.
        //
        // EVERY FRAME, NOT ON THE EDGE. An edge-triggered clear would be undone
        // by anything that lands in the same frame the mode turns on, and it
        // would leave the bars able to creep while flying if a path is ever
        // added that does not go through hurt(). Holding them at full for as
        // long as the mode is held is the state the ask describes.
        if (fly) {
            hp = kVitHpMax;
            food = kVitFoodMax;
            exh = 0.0f;
            starveT = 0.0f;
            hurtT = 0.0f;        // the red flash, cleared rather than faded
            redBursts = 0;       // ...and the burst counters the HUD drains
            goldBursts = 0;
        }
        if (!seeded_) {
            lx_ = p.x;
            lz_ = p.z;
            seeded_ = true;
        }
        if (hurtT > 0.0f) hurtT = maxf(0.0f, hurtT - dt / kVitHurtFall);
        if (hp <= 0) return;

        if (!fly) {
            const float dx = p.x - lx_, dz = p.z - lz_;
            const float dist = std::sqrt(dx * dx + dz * dz);
            if (dist > 0.0f && dist < kVitTeleportM) {
                const float speed = dist / maxf(dt, 1e-4f);
                exhaust(dist * (swimming    ? kExhSwim
                                : speed > kExhSprintMs ? kExhSprint
                                                       : kExhWalk));
            }
            // THE TAKEOFF EDGE, so one jump is charged once rather than every
            // airborne frame.
            if (!onGround && !wasAir_) exhaust(sprintJump ? kExhSprintJump : kExhJump);
            wasAir_ = !onGround;
            // ...AND NOTHING FOR STANDING STILL (user 2026-10-13: "dont let hunger deplete if the player is standing
            // still"): the idle burn runs only while the feet move (more than a millimetre this tick) or are in the air
            if (dist > 1e-3f || !onGround) exhaust(kExhIdle * dt);
        }
        lx_ = p.x;
        lz_ = p.z;

        // The clock runs only on an empty bar and any bite resets it. Real
        // seconds -- nothing else here runs on a tick counter, and one hazard
        // does not justify bringing v1's 20 Hz accumulator back.
        // STARVATION IS A HUNGER EFFECT AND STOPS WITH THE REST OF THEM.
        // This block sat OUTSIDE the `if (!fly)` above, so flying stopped you
        // BURNING food while still starving on an empty bar -- half the rule.
        if (!fly && hunger && food <= 0) {
            starveT += dt;
            if (starveT >= kStarveSecs) {
                starveT = 0.0f;
                // The GOLD burst as well as the red one hurt() fires: starving
                // is the one hunger event that costs health, so both bars are
                // being hit and both say so. Counted first, so the red lands on
                // top of it.
                ++goldBursts;
                hurt(kVitDmgPerPoint, "you starved", true);
            }
        } else {
            starveT = 0.0f;
        }

        // -- THE SELF-HEAL, A WHOLE POINT AT A TIME (see the note at the top) --
        // Not on an empty stomach while hunger is on: starvation's 4 s tick and
        // this 4 s wait would otherwise cancel out and starving could never kill.
        // A full bar holds the clock at the wait, so a point lost some way other
        // than hurt() (a console set) comes back one step later, never all at once.
        static const bool kNoRegen = std::getenv("V2_NO_REGEN") != nullptr;
        // NO SELF-HEAL ANY MORE (user 2026-11-29: "stop damage from auto healing. you have to eat to remove damage. one raw
        // steak heals one level of health"): health comes back only by eating -- a raw steak, as every food, a point (eat);
        // kSelfHeal true brings the call-of-duty heal back
        constexpr bool kSelfHeal = false;
        if (kSelfHeal && regen && !kNoRegen && !fly && !(hunger && food <= 0)) {
            regenT += dt;
            if (hp >= kVitHpMax) regenT = minf(regenT, kRegenDelaySecs);
            for (int guard = 0; hp < kVitHpMax && regenT >= kRegenDelaySecs && guard < kVitHpMax; ++guard) {
                ++hp;
                regenT -= kRegenStepSecs;
                std::printf("v2: healed a point -- hp %d/%d\n", hp, kVitHpMax);
            }
        } else {
            regenT = 0.0f;
        }
    }

  private:
    float lx_ = 0.0f, lz_ = 0.0f;
    bool wasAir_ = false;
    bool seeded_ = false;
};

}   // namespace v2
