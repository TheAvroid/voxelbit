#pragma once
// ---------------------------------------------------------------------------
// particles.h -- v1'S SPARKS AND ITS DEATH SMOKE, ported.
//
// "when life is killing 4 spark voxels play. (emissive)" / "also on death the
// life plays smoke that rises" / "everytime a tool hits something, play 4
// sparks just like in v1. you can import the v1 spark settings."
// (user 2026-09-14.)
//
// THE SETTINGS ARE v1'S, TO THE NUMBER, at ten centimetres to the voxel -- that
// engine's world and this one share a voxel size, so every speed below is its
// own figure divided by ten and every time is unchanged:
//
//                       v1 (vox)            here (metres)
//     spark out         12 + rand*22        1.2 + rand*2.2 m/s
//     spark up          12..16 + rand*22    see kSparkUp0 -- v1 uses three
//                                           slightly different lifts at its
//                                           three call sites and they are kept
//     spark life        0.4 + rand*0.3 s    unchanged
//     spark gravity     85                  8.5 m/s^2
//     spark spin        7 rad/s             unchanged
//     smoke out         1 + rand*2          0.1 + rand*0.2 m/s
//     smoke up          12 + rand*6         1.2 + rand*0.6 m/s
//     smoke life        1.0 + rand*0.5 s    unchanged
//     smoke gravity     1.5                 0.15 m/s^2  -- it keeps rising
//     smoke spin        2 + rand*2.5 rad/s  unchanged
//     smoke wander      sin(t*1.6)*1.4      0.14 m, and cos(t*1.9)*1.4 on z
//     smoke column      (i-4)*0.55 vox      the sixteen are born stacked
//
// AND THE ART IS v1'S TOO -- three one-voxel models, its own RGB:
//
//     spark   (255, 208, 112)   the amber ember every blow throws
//     hit     (222, 38, 30)     ...and the RED one, when the thing struck is
//                               alive. v1: "striking a life form throws RED
//                               voxels rather than the rocks' amber embers.
//                               Identical particle in every other way."
//     smoke   (255, 255, 255)   white, and drawn at 20% alpha
//
// WHY A BURST IS FOUR AND NOT A COUNT. v1 stamps `sparks3d[0..3]` outright on
// every burst, so a second blow inside half a second replaces the first blow's
// embers rather than adding to them. That is not a budget, it is the effect:
// four bright specks at the point of impact, and at the rate a player can swing
// the replacement is never visible. The SMOKE is the other way round -- it
// takes free slots only, because a death mid-plume must not delete a column
// that is still rising.
//
// EMISSIVE IS A MATERIAL HERE. See V6Params::emitters: a spark is one voxel
// wearing a material that renders at its own radiance, lights nothing and costs
// no shadow ray -- the firefly's trick, which is what v1 does too. That means
// the two spark colours must be PRIVATE materials, and getting one is not a
// matter of registering the colour: see Critters::privateTint and the note over
// it. The smoke is not emissive; it is translucent, which is V6Material::alpha.
// ---------------------------------------------------------------------------
#include <cmath>
#include <cstdio>
#include <vector>

#include "world/world.h"
#include "voxel/vox.h"

namespace v2 {

// v1's three particle colours, as authored.
inline constexpr uint8_t kSparkRgb[3] = {255, 208, 112};
inline constexpr uint8_t kSparkRedRgb[3] = {222, 38, 30};
inline constexpr uint8_t kSmokeRgb[3] = {255, 255, 255};

// ...AND THE CANDIDATES EACH MAY MOVE TO. A private material is one with
// nothing else within Palette::kModelMatch of it, and whether the authored
// colour has that is a property of everything else already loaded -- so each
// one carries alternatives a shade or two off, walked until one is free. Same
// machinery, same reason, as the firefly's kGlowCand.
inline constexpr uint8_t kSparkCand[][3] = {
    {255, 208, 112}, {252, 205, 118}, {255, 214, 104}, {248, 200, 120}, {255, 202, 96}};
inline constexpr uint8_t kSparkRedCand[][3] = {
    {222, 38, 30}, {228, 34, 24}, {216, 44, 36}, {232, 30, 38}, {210, 40, 22}};
// WHITE (user 2026-09-15: "make the smoke voxels white, not blue"), which is
// v1's own authored colour and which this had moved off on the way through grey.
inline constexpr uint8_t kSmokeCand[][3] = {
    {236, 238, 240}, {228, 232, 236}, {242, 240, 232}, {224, 228, 230}, {246, 242, 248}};

// -- WHAT A SPARK EMITS, AND WHY IT IS NOT SIMPLY "BRIGHT" ------------------
//
// (user 2026-09-15: "the sparks seem white. make them a yellowish/orange. make
// sure they are emmissive as well".)
//
// THE FIRST CUT WAS 42 WORKING UNITS AND IT CAME OUT WHITE. Not nearly white --
// (255,255,255), measured. The reason is that acesFilmic is applied PER CHANNEL
// (see Tonemap.cs.slang): at 42 the red, the green AND the blue are all far
// past the curve's shoulder, so all three saturate to 1 and the hue the
// radiance carried is gone. Brightness and colour are not separate dials here;
// past the knee there is only brightness.
//
// v1 LEARNED THIS ON ITS METEOR and wrote it down: "9.0 was too hot to BE
// orange: aces() desaturates highlights, so the head clipped to near-white
// (measured ~255/250/195) and only the dim tail kept any hue -- the opposite of
// the ask. 3.1 sits under that knee, so the whole streak stays orange." Its
// meteor emits (1.00, 0.26, 0.030) x 3.1, which is a far more saturated ratio
// than a glance at the art would suggest -- and that is the point: the ratio
// has to be extreme BECAUSE the curve will flatten it.
//
// So these are chosen so the channels land on DIFFERENT parts of the curve --
// red at the shoulder, green halfway up, blue near the toe -- which is what
// makes a bright thing orange instead of a white thing.
//
// STILL AN EMITTER, and nothing about that changed: a voxel wearing this
// material returns this radiance, is not lit, is not shadowed, and its own
// albedo is never asked for. See V6Params::emitters.
//
// -- AND THE NUMBERS ARE MEASURED OFF THE SCREEN, NOT CHOSEN ---------------
//
// Rendered with --spark-emit and read back out of the .png, because the curve
// between what is emitted and what is seen is steep and not worth predicting:
//
//     emitted (R, G, B)      rendered sRGB      reads as
//     5.20  1.75  0.16       (243, 219, 108)    pale gold
//     3.20  0.62  0.04       (250, 207,  64)    amber
//     3.40  0.38  0.03       (251, 172,  52)    THIS -- yellow-orange
//     3.40  0.20  0.02       (251, 142,  44)    orange, nearly red
//
// The GREEN CHANNEL IS THE WHOLE DIAL and it is brutally compressed: dropping
// it from 1.75 to 0.62 -- nearly a third -- moved the rendered green by ten
// values, and the last stretch from 0.38 to 0.20 moved it thirty. Anything
// above about 0.8 is a yellow whatever else is done to it.
//
// FOR SCALE, v1's own spark art is sRGB (255, 208, 112). This is a shade
// deeper, which is what "yellowish/orange" asks for over its plain amber.
//
// AND BRIGHTER IS NOT MORE EMISSIVE HERE, which is worth knowing before
// reaching for the magnitude again. Measured as the lift in a ring of pixels
// just outside the spark, against the same frame with no burst in it:
//
//     3.4  ->  halo +8.8 / 765        10.0  ->  halo +8.1 / 765
//
// Flat, and if anything it falls. So there is nothing to buy by going hotter --
// only hue to lose. What makes these read as emissive is not the bloom, it is
// that they are EMITTERS: unlit, unshadowed, and the same colour at midnight
// under a canopy as at noon in the open, which no surface in this world is.
//
// -- AND THEN YELLOW, NOT ORANGE (user 2026-09-15) ------------------------
//
// The first calibrated value was (3.4, 0.38, 0.03) -> sRGB (251, 181, 55),
// which is what "yellowish/orange" was read as and came back as plain orange.
// Yellow is the same dial the other way -- green UP, blue held down -- and the
// sweep continues cleanly past the point the earlier table stops:
//
//     5.00  2.60  0.06       (251, 243,  75)    a clean yellow
//     5.50  3.60  0.08       (250, 245,  83)    the same, a shade paler
//     6.00  5.00  0.10       (246, 244,  85)    starting toward white
//
// G/R IS THE WHOLE STORY: 0.72 at the orange, 0.97 there.
//
// -- ...AND THEN HALF AGAIN LIGHTER (user 2026-09-15) --------------------
//
// Once red and green are both at the ceiling there is only one dial left, and
// it is BLUE: it is what a colour has left to give before it is white, so it is
// what "lighter" means for a yellow that is already this bright. Measured with
// the sparks ALONE in frame (--spark-only, below):
//
//     0.06   (250, 244, 104)    where this started
//     0.45   (254, 248, 192)    THIS -- blue half way to white, still yellow
//     1.00   (254, 250, 228)    nearly cream, the yellow going
//     2.20   (255, 252, 246)    white
//
// 104 to 192 is as near half way to 255 as the curve puts a step, which is the
// most literal reading of the ask that still leaves a yellow spark.
inline constexpr float kSparkEmit[3] = {5.0f, 2.60f, 0.45f};      // a hot ember
// ...AND THE RED ONE IS RED, which took the same lesson: at 0.34 of green it
// rendered as an ORANGE barely distinguishable from the ember beside it, which
// defeats the only thing this second material is for -- v1 throws red when the
// thing struck is alive. A tenth is what puts it the other side of orange.
inline constexpr float kSparkRedEmit[3] = {4.6f, 0.10f, 0.06f};   // ...and blood
// -- ...AND IT IS SEE-THROUGH THE WAY THE WATER IS -----------------------
//
// (user 2026-09-15: "make them transparent like the water. they look scratchy
// with alot of noise".)
//
// THE NOISE WAS THE ALPHA. V6Material::alpha is a stochastic pass-through --
// with probability 1 - alpha the ray carries straight on -- so at v1's 20% four
// pixels in five missed the smoke entirely and the plume came out as speckle.
// The number was right and the mechanism was wrong: v1 composites its
// translucency, and this engine samples it.
//
// -- ...AND IT IS OPAQUE, WHICH IS THE THIRD ANSWER TO THE SAME QUESTION ---
//
// (user 2026-09-15: "make the smoke voxels white, not blue".)
//
// THE THREE WAYS A VOXEL CAN BE SEE-THROUGH HERE, AND WHAT EACH COST:
//
//   alpha        stochastic -- a coin flip per pixel. SPECKLE, which was the
//                first complaint.
//   dielectric   deterministic and smooth, and what you see is WHAT IS BEHIND
//                IT. Measured mean (104,143,169) against a bright sky: blue,
//                because the sky is blue, exactly as the lake is. That was the
//                second complaint and it is not a bug in the material -- it is
//                what transparency means.
//   opaque       it is its own colour, always, and there is no noise because
//                there is no coin and nothing behind it to read.
//
// Smoke is white because it SCATTERS light, and a path tracer with no
// participating media has no way to say that: the nearest true statement is a
// surface that is white. So the plume is sixteen small white cubes now, and
// what it loses is being able to see the trees through it.
//
// 0 MEANS ORDINARY, so the dielectric machinery added for the last attempt is
// still there and still costs one compare -- see V6Material::ior. It is the
// right way to make something water-like and the smoke simply is not that.
inline constexpr float kSmokeIor = 0.0f;

// -- ...AND IT IS WHITE BECAUSE IT EMITS, NOT BECAUSE IT IS PAINTED WHITE ---
//
// (user 2026-09-15, twice: "make the smoke voxels white, not blue" / "just have
// solid white voxels".)
//
// A WHITE SURFACE IS NOT A WHITE THING. The material is (236,238,240) and fully
// opaque, and it still rendered at sRGB (127,134,150) -- measured -- because an
// opaque surface shows the light that falls on it, and the light falling on a
// voxel under an open sky is blue. Painting it whiter only makes it a brighter
// blue-grey; there is no albedo that is white in shade.
//
// So the smoke joins the sparks in the emitter table: a voxel wearing this
// material RETURNS this radiance and is not lit, not shadowed and not tinted by
// anything. That is what "solid white voxels" actually asks for, and it is the
// same mechanism v1 gets for free by compositing its smoke rather than shading
// it.
//
// LOW, AND FLAT. A third of the spark's, which is enough to read as white
// against a sunlit wood and far too little to bloom -- a puff of smoke must not
// look like a flare going off.
inline constexpr float kSmokeEmit[3] = {1.7f, 1.7f, 1.75f};

// -- HOW SIXTEEN SOLID CUBES SHARE ONE PLUME WITHOUT SHARING A SPACE --------
//
// (user 2026-09-15, twice: "the smoke voxels seems to have multiple voxels
// inside of eachother??? ... it still looks scratchy".)
//
// SPACING THEM AT BIRTH WAS NOT ENOUGH, and that is the whole of why the first
// attempt failed. The golden-angle spiral put the closest pair 0.274 m apart on
// the frame they were born and then let them MIX: each had its own rise speed
// (1.2 to 1.8 m/s), so a fast voxel caught the one 0.105 m above it in a fifth
// of a second, and each had a 0.14 m wander on a random phase, which is wider
// than a voxel. Simulated over their whole life, the closest approach was
// 0.067 m -- two 0.1 m cubes almost entirely inside each other.
//
// AND THEY SPIN, so the clearance is not 0.100 m but 0.173 -- a turning cube
// sweeps its diagonal. Coplanar faces inside that distance are what z-fights,
// and z-fighting is the "scratchy".
//
// So the motion is made DIVERGENT rather than random. Measured over four seeds,
// closest approach across the full 1.6 s:
//
//     as shipped (mixed rise, 0.14 wander)     0.061 m   inside each other
//     same rise for all                        0.113 m   still touching
//     ...plus a 0.35 m/s radial spread         0.169 m   marginal
//     ...plus the wander cut to 0.03 m         0.242 m   CLEAR
//
// All three are needed and this is all three. One rise speed keeps the column's
// vertical order exactly; a radius that grows with time makes the plume open
// out, which is also what smoke does; and the wander is now small enough to be
// texture rather than travel.
inline constexpr float kSmokeRise = 1.35f;     // m/s, THE SAME for every voxel
inline constexpr float kSmokeSpread = 0.35f;   // m/s outward -- the plume opens
//
// ...AND THERE IS NO WANDER, because v1 has none. Its smoke is p + v*t - g*t*t
// and nothing else -- checked in index.html's particle update, which is a
// straight line with a twirl on top. A sin/cos drift had been added here on the
// idea that it would keep sixteen voxels from reading as machinery; what it
// actually did was steer them into each other, since neighbours on a random
// phase converge about a third of the time and its amplitude was wider than a
// voxel. Cut to 0.03 m it measured no better than not having it at all (1.35x
// clearance against 1.36x), so it is gone: the spiral is what separates them
// and the spin is what keeps them from looking stamped.

// v1's ballistics, in metres. See the table at the top of this file.
// -- A DUCKLING'S TEAR -- v1's spawnTear ----------------------------------
//
// (user 2026-09-15: "the babies should cry".)
//
// v1's own arc, converted out of voxels: it wells sideways at 1.6 vox/s and up
// at 1.5-2.5, "a gentle well-up, then gravity takes it straight down the
// cheek", under the ordinary 85 vox/s^2 -- so the rise is about a centimetre
// and the whole of the effect is the fall. Life is FIXED at 0.7 s and v1 says
// why: "a tear that lasted a random 0.75-1.0 read as flickering".
inline constexpr float kTearOut = 0.16f;                    // v1's 1.6 vox/s
inline constexpr float kTearUpLo = 0.15f, kTearUpHi = 0.40f;   // 1.5 + rand*2.5
inline constexpr float kTearLife = 0.70f;                   // TEAR_LIFE, fixed
// a leaping fish's spray -- see Particles::splash
inline constexpr float kSplashOut = 1.1f, kSplashUpLo = 1.6f, kSplashUpHi = 2.6f;
// ...AND IT STAYS (user 2026-09-30: "make the spray last longer, it dissapears
// too quickly"): a droplet that falls back to the water line lies there as
// foam for this long, spread over the drops, before it goes. The flight is
// unchanged -- the one gravity -- it simply is not deleted on landing.
inline constexpr float kSplashFoamLo = 0.9f, kSplashFoamHi = 1.8f;
// PALE, NOT BLUE. A tear read against a lake has to be lighter than the water
// or it is a hole in the duckling's head; these are the candidates, lightest
// first, and one of them gets an entry nothing else wears -- see one().
inline constexpr uint8_t kTearCand[][3] = {
    {214, 234, 246}, {206, 230, 244}, {222, 238, 248}, {198, 226, 242}, {230, 242, 250}};
// ...AND IT IS THE FOURTH EMITTER. kEmitSlots is 4 and the spark, the red spark
// and the smoke are the other three, so this is the last one there is. It is
// spent here for the same reason the smoke spends one: a single voxel lit by
// path-traced GI at one sample a pixel is a speckle, and a tear is the smallest
// thing in the game. Low, because a tear catches light -- it does not cast it.
inline constexpr float kTearEmit[3] = {1.15f, 1.35f, 1.5f};

inline constexpr float kSparkG = kGravity;   // the one rule (was 8.5) -- core/physrules.h
inline constexpr float kSmokeG = 0.15f;
inline constexpr float kSparkSpin = 7.0f;
// The three lifts v1 uses, kept apart because they are what its three call
// sites actually say: the rock clash throws hardest, a blow on flesh a little
// less, a death between the two.
inline constexpr float kSparkUpClash = 1.6f, kSparkUpHit = 1.4f, kSparkUpDeath = 1.2f;

// ---------------------------------------------------------------------------
class Particles {
  public:
    bool ready() const { return spark_ >= 0; }
    // THE SPARK'S OWN ONE-VOXEL MODEL, lent to whatever else wants exactly it.
    // The rifle's rounds are drawn with this -- "have it share the same
    // properties as the spark voxel" -- so a tracer costs no model, no material
    // and none of the 255-entry palette. See render/bullets.h.
    int sparkModel() const { return spark_; }
    // ...and the pale spray voxel (the splash and the tear's) -- the PhysX fluid's drops wear it (player/pxfluid.h)
    int tearModel() const { return tear_; }
    // WHAT THE EMBER ACTUALLY IS, for anything that wants to BE one -- see
    // Critters::load, where the firefly repaints itself onto this exact voxel.
    uint8_t sparkMtl() const { return sparkMtl_; }
    const uint8_t *sparkRgb() const { return sparkRgb_; }

    // -----------------------------------------------------------------------
    // THREE ONE-VOXEL MODELS, BUILT IN CODE.
    //
    // v1 builds them in code too (`items.push({w:1,d:1,h:1,cells:[[255,208,112]]})`)
    // and for the same reason: a single voxel of a named colour is a fact about
    // this file, not an asset somebody could re-author without knowing what it
    // is for. The .vox route would also snap the colour onto whatever the
    // palette already holds, which is exactly what a private material must not
    // do.
    // -----------------------------------------------------------------------
    bool load(World &world, Tracer *tracer);

    // The smoke's index of refraction, before load(). For --smoke-ior: the
    // same argument as --spark-emit, for the same reason -- what a translucent
    // grey looks like against a wood is not a thing to predict.
    void setSmokeIor(float ior) { smokeIor_ = ior; }

    // Re-point the ember's emission at run time. For --spark-emit: see the
    // note over kSparkEmit for why this is a sweep and not a decision.
    void setSparkEmit(Tracer &tracer, const Vec3 &radiance) {
        if (spark_ < 0) return;
        tracer.addEmitter(sparkMtl_, radiance);
        std::printf("  sparks   emission overridden to (%.2f, %.2f, %.2f)\n", radiance.x,
                    radiance.y, radiance.z);
    }

    // -----------------------------------------------------------------------
    // FOUR EMBERS WHERE A BLOW LANDED.
    //
    // `red` is the whole of what v1 changes when the thing struck is alive.
    // -----------------------------------------------------------------------
    void hitSparks(const Vec3 &at, double nowMs, bool red) {
        burst(at, nowMs, red, kSparkUpHit);
    }

    // ...and the one the rock clash throws, which lifts hardest.
    void toolSparks(const Vec3 &at, double nowMs) { burst(at, nowMs, false, kSparkUpClash); }

    // -----------------------------------------------------------------------
    // THE MUZZLE FLASH (user 2026-09-30: "add muzzleflash to the guns").
    //
    // kParticleFlash embers thrown forward out of the barrel in a tight cone,
    // alive for a few frames -- the spark voxel is already an emitter, and
    // App::publishSparkLights lights the air round the nearest, so the flash
    // throws light on the gun, the hand and whatever is in front. The hunting
    // rifle's is bigger and lasts longer than the assault rifle's.
    // -----------------------------------------------------------------------
    void muzzleFlash(const Vec3 &at, const Vec3 &dir, double nowMs, bool big);

    // -----------------------------------------------------------------------
    // A FISH BROKE THE SURFACE (user 2026-09-30, point 5: "signs of life --
    // ripples"): a ring of kParticleSplash droplets thrown out and up from
    // the water line, the tear's white voxel (v1's foam voxel -- see the note
    // over tear_), falling back under the one gravity.
    // -----------------------------------------------------------------------
    void splash(const Vec3 &at, double nowMs);

    // -----------------------------------------------------------------------
    // ONE TEAR, AT A DUCKLING'S EYE -- v1's spawnTear.
    //
    // SKIPPED RATHER THAN STOLEN when the four are busy, which is the smoke's
    // rule and the splash's before it: "same rule as the splash: skip this tear
    // rather than cut a live one short".
    // -----------------------------------------------------------------------
    void tear(const Vec3 &at, double nowMs) {
        if (tear_ < 0) return;
        int slot = -1;
        for (int i = kParticleSparks + kParticleSmoke; i < kParticleSparks + kParticleSmoke + kParticleTears; ++i)
            if (!p_[size_t(i)].live) { slot = i; break; }
        if (slot < 0) return;
        const float a = rnd() * 2.0f * PI;
        P &q = p_[size_t(slot)];
        q = P{};
        q.live = true;
        q.tear = true;
        q.p0 = at;
        q.v = Vec3(cosf(a) * kTearOut, kTearUpLo + rnd() * (kTearUpHi - kTearUpLo),
                   sinf(a) * kTearOut);
        q.born = nowMs;
        q.life = kTearLife;
        q.ph = rnd() * 2.0f * PI;
        q.spin = kSparkSpin;
    }

    // -----------------------------------------------------------------------
    // THE DEATH POOF: four sparks and sixteen smoke voxels, together.
    //
    // v1 aims it at the body centre (`cy = wy + 2` voxels) rather than at the
    // animal's feet, so the plume comes off the middle of the thing that died.
    // -----------------------------------------------------------------------
    void deathBurst(const Vec3 &at, double nowMs);
    // ...AND THE GROUND BREAKING OPEN (user 2026-11-13: "can you have the zombies spawn by crawling out of the ground"):
    // the death poof's smoke alone, `n` voxels in a ring `ringR` round `at` (the ground), thrown out low and rising slow
    // -- the dust off the hole a zombie climbs out of. Skipped, not stolen, when the smoke is all in use.
    void groundDust(const Vec3 &at, double nowMs, int n, float ringR);

    // -----------------------------------------------------------------------
    // ONE FLINT SPARK, FALLING (user 2026-10-26: "observe where the spark is on the flint and steel... detect it, then
    // create your own using the same positings except have the spark continue downwards onto the terrain"): the ember
    // from `at` (where the strike's own spark voxel is) at `v`, under the one gravity, down to the ground -- `groundY(x,
    // z)`, metres -- where it stops and lies glowing kEmberRestS before it goes out. Its own band (kParticleEmbers): a
    // free slot, else the one that landed longest ago; never one still falling.
    // -----------------------------------------------------------------------
    static constexpr float kEmberRestS = 1.4f;
    // -----------------------------------------------------------------------
    // BLOOD OFF A STRUCK ANIMAL (user 2026-11-21 -- see kParticleBlood): `n` dark red voxels from `at` (the wound), thrown
    // out a little and down under the one gravity to the ground -- `groundY(x, z)`, metres -- where each lies still for
    // kBloodRestS and then goes. Its own band: a free slot, else the one that landed longest ago, else the oldest.
    // -----------------------------------------------------------------------
    static constexpr float kBloodRestS = 30.0f;
    template <class G>
    void bleed(const Vec3 &at, const G &groundY, double nowMs, int n) {
        if (blood_ < 0) return;
        const int base = kParticleTrailFirst + kParticleTrail;
        for (int k = 0; k < n; ++k) {
            int slot = -1;
            double oldest = 1e300;
            for (int i = base; i < base + kParticleBlood; ++i) {
                const P &q = p_[size_t(i)];
                if (!q.live) { slot = i; break; }
                if (q.born < oldest) oldest = q.born, slot = i;
            }
            if (slot < 0) return;
            const float a = rnd() * 2.0f * PI, sp = 0.3f + rnd() * 0.9f;
            const Vec3 v(cosf(a) * sp, 0.4f + rnd() * 1.2f, sinf(a) * sp);
            P &q = p_[size_t(slot)];
            q = P{};
            q.live = true;
            q.blood = true;
            q.p0 = at + Vec3((rnd() - 0.5f) * 0.15f, (rnd() - 0.5f) * 0.15f, (rnd() - 0.5f) * 0.15f);
            q.v = v;
            q.born = nowMs;
            q.ph = rnd() * 2.0f * PI;
            q.spin = 0.0f;   // (lies still where it falls)
            // WHEN IT REACHES THE GROUND -- fallingEmber's own: the ground asked where it comes down, twice
            const float g2 = 0.5f * kSparkG;
            float t = 0.0f, gx = q.p0.x, gz = q.p0.z;
            for (int it = 0; it < 3; ++it) {
                const float drop = q.p0.y - (groundY(gx, gz) + 0.5f * VOXEL_M);
                if (drop <= 0.0f) { t = 0.0f; break; }
                t = (v.y + std::sqrt(v.y * v.y + 4.0f * g2 * drop)) / (2.0f * g2);
                gx = q.p0.x + v.x * t, gz = q.p0.z + v.z * t;
            }
            q.stopT = t;
            q.life = t + kBloodRestS;
        }
    }
    template <class G>
    void fallingEmber(const Vec3 &at, const Vec3 &v, const G &groundY, double nowMs) {
        if (spark_ < 0) return;
        const int base = kParticleSparks + kParticleSmoke + kParticleTears + kParticleFlash + kParticleSplash;
        int slot = -1;
        double oldest = 1e300;
        for (int i = base; i < base + kParticleEmbers; ++i) {
            const P &q = p_[size_t(i)];
            if (!q.live) { slot = i; break; }
            const double landed = q.born + double(q.stopT) * 1000.0;
            if (nowMs >= landed && landed < oldest) oldest = landed, slot = i;
        }
        if (slot < 0) {   // (every one still in the air: the oldest goes -- a strike always throws, user 2026-10-27)
            double first = 1e300;
            for (int i = base; i < base + kParticleEmbers; ++i)
                if (p_[size_t(i)].born < first) first = p_[size_t(i)].born, slot = i;
        }
        if (slot < 0) return;
        P &q = p_[size_t(slot)];
        q = P{};
        q.live = true;
        q.p0 = at;
        q.v = v;
        q.born = nowMs;
        q.ph = rnd() * 2.0f * PI;
        q.spin = kSparkSpin;
        // WHEN IT REACHES THE GROUND: y0 + vy t - (g/2) t^2 = the ground (its middle half a voxel over it) -- asked
        // where it comes down, twice, so a slope under the arc is met where the spark is and not where it started
        const float a = 0.5f * kSparkG;
        float t = 0.0f, gx = at.x, gz = at.z;
        for (int it = 0; it < 3; ++it) {
            const float drop = at.y - (groundY(gx, gz) + 0.5f * VOXEL_M);
            if (drop <= 0.0f) { t = 0.0f; break; }
            t = (v.y + std::sqrt(v.y * v.y + 4.0f * a * drop)) / (2.0f * a);
            gx = at.x + v.x * t, gz = at.z + v.z * t;
        }
        q.stopT = t;
        q.life = t + kEmberRestS;
    }

    // -----------------------------------------------------------------------
    // THE PLANE'S SMOKE TRAIL (user 2026-11-12: "create smoke behind the plane. the same smoke when life dies. but more
    // voxels"): `n` of the death poof's white smoke voxels laid evenly along this frame's path from `from` to `to` (the tail
    // last frame and now -- at 70 m/s that is a metre and more a frame, so one point a frame would be a dotted line), each a
    // little off the line, drifting out and up slowly and spinning as the poof's do, gone after kTrailLife.. s. Its own band
    // (kParticleTrail): a free slot, else the oldest.
    // -----------------------------------------------------------------------
    static constexpr float kTrailLifeLo = 2.0f, kTrailLifeHi = 3.0f;
    // (`spread`: how wide the plume starts and opens -- 1 the plane's, ~0.3 a car's tail pipe)
    // (`blue`: the car's BOOST -- light blue voxels out of the tail pipe in place of the white, the same smoke otherwise;
    //  user 2026-11-18: "when the car does boost... spit out light blue voxels out the exaust pipe... just like the smoke
    //  voxels" -- blue_, made in load)
    void trail(const Vec3 &from, const Vec3 &to, int n, double nowMs, float spread = 1.0f, bool blue = false) {
        if (smoke_ < 0 || n <= 0) return;
        const int base = kParticleSparks + kParticleSmoke + kParticleTears + kParticleFlash + kParticleSplash + kParticleEmbers;
        for (int k = 0; k < n; ++k) {
            int slot = -1;
            double oldest = 1e300;
            for (int i = trailNext_, c = 0; c < kParticleTrail; ++c, i = (i + 1) % kParticleTrail) {
                const P &q = p_[size_t(base + i)];
                if (!q.live) { slot = i; break; }
                if (q.born < oldest) oldest = q.born, slot = i;
            }
            if (slot < 0) return;
            trailNext_ = (slot + 1) % kParticleTrail;
            const float f = (float(k) + rnd()) / float(n);
            const Vec3 at = from + (to - from) * f;
            const float a = rnd() * 2.0f * PI, r = (0.1f + 0.45f * std::sqrt(rnd())) * spread;   // (a puffy plume, not a thread)
            P &q = p_[size_t(base + slot)];
            q = P{};
            q.live = true;
            q.smoke = true;
            q.blue = blue;
            q.p0 = Vec3(at.x + cosf(a) * r, at.y + (rnd() - 0.5f) * 0.3f, at.z + sinf(a) * r);
            q.v = Vec3(cosf(a) * kSmokeSpread * 0.6f * spread, 0.25f + 0.25f * rnd(), sinf(a) * kSmokeSpread * 0.6f * spread);
            q.born = nowMs - double(f) * 16.0;   // (spread over the frame, so the oldest of a frame's go first)
            q.life = kTrailLifeLo + rnd() * (kTrailLifeHi - kTrailLifeLo);
            q.ph = rnd() * 2.0f * PI;
            q.spin = 2.0f + rnd() * 2.5f;
        }
    }

    // Retire whatever has run out. Kept apart from publish() so the count is
    // true whether or not anything drew this frame.
    void update(double nowMs) {
        for (P &q : p_) {
            if (!q.live) continue;
            if (float((nowMs - q.born) * 0.001) > q.life) q.live = false;
        }
    }

    int live() const {
        int n = 0;
        for (const P &q : p_)
            if (q.live) ++n;
        return n;
    }

    // Where a particle is right now, for the headless tests. Ballistics only --
    // the same arithmetic publish() draws with.
    bool at(int i, Vec3 *out, bool *smoke, double nowMs) const {
        if (i < 0 || i >= kParticleSlots || !p_[size_t(i)].live) return false;
        const P &q = p_[size_t(i)];
        if (out) *out = pos(q, float((nowMs - q.born) * 0.001));
        // (a tear or spray wears the smoke's white voxel: no light -- AND THE BLOOD, user 2026-11-23 "the blood voxels are
        //  still emmitting light... remove that from the blood": its material was made unlit on 11-21, but every live
        //  particle not smoke was offered to the spark lights' list (ForestApp's ember lights), so each drop lying on the
        //  ground lit a glowing pool round itself for its 30 s)
        if (smoke) *smoke = q.smoke || q.tear || q.blood;
        return true;
    }

    // -----------------------------------------------------------------------
    // ...AND ONTO THE BAND.
    //
    // The same shape drops.h publishes with: a spin about the vertical, and the
    // mesh's own corner backed out of the centre so the turn is about the
    // voxel's middle rather than about one of its corners. v1 does that
    // subtraction by hand and says why; here the matrix carries VOXEL_M, so the
    // half-box is in MODEL units -- see the note in Drops::publish, which is the
    // same trap.
    // -----------------------------------------------------------------------
    void publish(World &world, double nowMs);

  private:
    struct P {
        bool live = false;
        bool smoke = false;
        bool red = false;
        bool tear = false;
        bool blue = false;   // (smoke in the boost's light blue -- trail)
        bool blood = false;  // (a drop of blood -- bleed: blood_'s dark red, lit as any surface)
        Vec3 p0{0.0f, 0.0f, 0.0f};
        Vec3 v{0.0f, 0.0f, 0.0f};
        double born = 0.0;
        float life = 0.0f;
        float ph = 0.0f;
        float spin = 0.0f;
        float stopT = 1.0e9f;   // it comes to rest here (seconds) -- see kSplashFoamLo
    };

    // v1's own integration, written the way v1 writes it: a closed form off the
    // birth point rather than a step. A particle that lives 0.7 s never needs
    // its state advanced, and this way a missed frame cannot change its arc.
    static Vec3 pos(const P &q, float t) {
        // A TEAR FALLS LIKE A SPARK, which is v1's own table: `grav = smoke ?
        // 1.5 : (petal ? 0 : 85)` and a tear is neither smoke nor petal.
        // THE HALF IS NEWTON'S: y = v t - g t^2 / 2. Without it every spark and
        // tear fell at twice kGravity (the one rule -- core/physrules.h).
        const float g = q.smoke ? kSmokeG : 0.5f * kSparkG;
        t = t < q.stopT ? t : q.stopT;   // landed spray lies where it fell
        // A STRAIGHT LINE AND A TWIRL, which is the whole of v1's -- see the
        // note where kSmokeWob used to be.
        const Vec3 w(q.p0.x + q.v.x * t, q.p0.y + q.v.y * t - g * t * t,
                     q.p0.z + q.v.z * t);
        return w;
    }

    // THE FOUR ARE STAMPED, NOT ALLOCATED. See the note at the top.
    void burst(const Vec3 &at, double nowMs, bool red, float up) {
        for (int i = 0; i < kParticleSparks; ++i) {
            const float a = rnd() * 2.0f * PI;
            const float sp = 1.2f + rnd() * 2.2f;
            P &q = p_[size_t(i)];
            q.live = true;
            q.smoke = false;
            q.red = red && red_ >= 0;
            q.p0 = at;
            q.v = Vec3(cosf(a) * sp, up + rnd() * 2.2f, sinf(a) * sp);
            q.born = nowMs;
            q.life = 0.4f + rnd() * 0.3f;
            q.ph = rnd() * 2.0f * PI;
            q.spin = kSparkSpin;
        }
    }

    // THE SMOKE STOPS WHERE THE TEARS BEGIN. This used to run to
    // kParticleSlots, which was the end of the pool when the pool was sparks
    // and smoke; with a tear band on the end of it a death poof would have
    // eaten the tears, and the one death that matters here -- a mother duck's
    // -- is the one that needs both at once.
    int freeSmoke() {
        for (int i = kParticleSparks; i < kParticleSparks + kParticleSmoke; ++i)
            if (!p_[size_t(i)].live) return i;
        return -1;
    }

    // -----------------------------------------------------------------------
    // ONE 1x1x1 MODEL IN A COLOUR NOTHING ELSE IS NEAR, AND THE ID IT GOT.
    //
    // THE LISTED CANDIDATES ARE NOT ENOUGH ON THEIR OWN, and the smoke is what
    // proved it: five near-whites and all five had neighbours, because a wood
    // full of birch bark, cloud and bone has a great many light greys in it.
    // Measured: material 142 with FOUR entries inside tolerance -- and alpha is
    // a property of the ENTRY, so setting it there would have made three other
    // things in the world see-through. The failure is silent and it is not
    // subtle to look at.
    //
    // SO THE SEARCH CARRIES ON PAST THE LIST. Tolerance is a Euclidean sphere
    // of radius kModelMatch in sRGB bytes (see Palette::resolveModelColor), so
    // this walks the authored colour's own value downward in steps wider than
    // that sphere and tries five tints at each -- neutral first, so a colour
    // that IS free is taken unchanged, and the tints only to get out of a
    // crowded grey. A particle is one voxel of one colour; being a shade off
    // what was authored costs nothing and being see-through does not.
    // -----------------------------------------------------------------------
    // `chosen`, when given, comes back with the RGB this actually took --
    // which is NOT any of the candidates in general (see the sweep below).
    // The firefly needs it to repaint itself onto the same voxel; see
    // Critters::load.
    // `reservedSlot` indexes World::behaviourMtl -- see the branch below. -1
    // is "nothing was reserved", which is every call under the old tolerance.
    static int one(World &world, const uint8_t (*cand)[3], int n, uint8_t *mtl, int *shared,
                   uint8_t *chosen = nullptr, int reservedSlot = -1);

    static uint8_t clamp8(int v) { return uint8_t(v < 0 ? 0 : (v > 255 ? 255 : v)); }

    // Is this colour's own neighbourhood empty? Answered WITHOUT registering
    // anything -- resolveModelColor is a question, forModelColor is the write.
    static bool freeColour(const World &world, const uint8_t *c, uint8_t *out) {
        int near9 = 0;
        world.palette.resolveModelColor({c[0], c[1], c[2], 255}, Palette::kModelMatch, &near9);
        if (near9 != 0) return false;
        out[0] = c[0];
        out[1] = c[1];
        out[2] = c[2];
        return true;
    }

    static float rnd() { return float(std::rand()) / float(RAND_MAX); }

    std::vector<P> p_ = std::vector<P>(size_t(kParticleSlots));
    int spark_ = -1, red_ = -1, smoke_ = -1, tear_ = -1, blood_ = -1;
    int blue_ = -1;   // the boost's light blue smoke voxel (load; a plain colour, no behaviour -- folded onto the nearest)
    int trailNext_ = 0;   // (where Particles::trail looks for a slot first: a ring)
    // When publish() last ran, so the spin channel can be a delta. See there.
    double lastPub_ = 0.0;
    uint8_t sparkMtl_ = 0, redMtl_ = 0, smokeMtl_ = 0, tearMtl_ = 0;
    uint8_t sparkRgb_[3] = {kSparkRgb[0], kSparkRgb[1], kSparkRgb[2]};
    int sparkShared_ = 0, redShared_ = 0, smokeShared_ = 0, tearShared_ = 0;
    float smokeIor_ = kSmokeIor;
};

}  // namespace v2
