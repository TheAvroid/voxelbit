// ---------------------------------------------------------------------------
// particles.cpp -- the BODIES of Particles's longer methods.
//
// Declared in render/particles.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"

namespace v2 {

bool Particles::load(World &world, Tracer *tracer) {
    // Slots 0/1/2 are the spark, the ember and the smoke, in the order
    // app_load reserves them. -1 everywhere would be the old behaviour.
    spark_ = one(world, kSparkCand, 5, &sparkMtl_, &sparkShared_, sparkRgb_, 0);
    red_ = one(world, kSparkRedCand, 5, &redMtl_, &redShared_, nullptr, 1);
    smoke_ = one(world, kSmokeCand, 5, &smokeMtl_, &smokeShared_, nullptr, 2);
    {   // THE BOOST'S LIGHT BLUE (see trail's `blue`): one voxel, a colour and nothing more -- so not one of the reserved
        // behaviour ids above; it takes the palette's nearest light blue (the ice's, the water's) at the life's tolerance
        VoxModel mo;
        mo.sx = mo.sy = mo.sz = 1;
        mo.m.assign(1, 1);
        mo.pal[0] = {150, 212, 250, 255};
        int bx = 0, by = 0, bz = 0;
        blue_ = world.addFlyerModel(mo, "boost smoke", &bx, &by, &bz, /*keepVoxels=*/false);
    }
    {   // THE BLOOD'S DARK RED (see bleed): one voxel, a colour -- NOT the ember's red, which glows; a drop lying on the
        // ground 30 s must be lit as the ground is
        VoxModel mo;
        mo.sx = mo.sy = mo.sz = 1;
        mo.m.assign(1, 1);
        mo.pal[0] = {kBloodRgb[0], kBloodRgb[1], kBloodRgb[2], 255};
        // ...ON ITS RESERVED SHARED ID (behaviourMtl(9) -- see kBloodRgb): in the model's own table it lit up as the
        // emitter that shares its raw id (user 2026-11-21: "the blood voxels seem to be emitted light")
        const size_t forcedWas = world.forcedColour_.size();
        if (const uint8_t bl = world.behaviourMtl(9)) world.forceModelColour(kBloodRgb[0], kBloodRgb[1], kBloodRgb[2], bl);
        int bx = 0, by = 0, bz = 0;
        blood_ = world.addFlyerModel(mo, "blood drop", &bx, &by, &bz, /*keepVoxels=*/false);
        world.forcedColour_.resize(forcedWas);
        std::printf("  blood    material %u (shared, lit)%c", unsigned(world.behaviourMtl(9)), 10);
    }
    // -- ...AND THE TEAR IS THE SMOKE'S OWN VOXEL ----------------------
    //
    // (user 2026-09-15: "the wheat is missing all of its voxel besides the
    // red one".)
    //
    // A PRIVATE ENTRY FOR THE TEAR COST THE WHEAT ITS COLOURS. The palette
    // is 255 entries and there is no 256th -- a voxel's material is a uint8
    // -- and it was sitting at 252 with everything else already folded to
    // make room. The tear took 253, the held kit ran the table out during
    // its load, and forModelColor started answering AIR: the stalk lost all
    // but one shade and drew as a single voxel. It is silent by
    // construction, and this is the fourth time the table has taken
    // something away like that (the buttons, the seeds, the wheat, and now
    // the wheat again).
    //
    // SO THE TEAR SHARES, AND v1 SAYS IT SHOULD. v1's tear is not its own
    // asset at all: spawnTear sets `foam: true` and draws the SAME white
    // voxel its splash droplets and its pollen grains use. A droplet off a
    // duckling's cheek and a fleck of spray off the lake are the same thing
    // over there, and the one white voxel this pool already owns is that
    // voxel. Nothing is lost but an entry nobody could spare.
    tear_ = smoke_;
    tearMtl_ = smokeMtl_;
    tearShared_ = smokeShared_;
    // -- AND THESE THREE IDS CARRY BEHAVIOUR, SO THEY ARE RESERVED ------
    //
    // (user 2026-09-18: "cant you give me seperate tables? one palete
    // table for the sandbox world and one for the arcade with the fps
    // maps".) The arcade has its OWN 255 entries now, allocated top-down
    // from 254 -- which is exactly where a late loader like this one sits
    // in the wood's table. That is fine for a COLOUR and fatal for a
    // MATERIAL THAT MEANS SOMETHING.
    //
    // WHAT IT LOOKED LIKE: `Trace.cs.slang` tests emissiveness by material
    // ID against V6Params::emitters, and that test is not table-aware --
    // it cannot be, because `h.mtl` is the raw id. So the first canyon map
    // in the arcade minted a sandstone shade onto the same id as the
    // EMBER RED, and a few thousand rock voxels across the cliff faces
    // glowed. Nothing was wrong with the asset -- measured, zero saturated
    // red voxels in the .vox -- and nothing was wrong with the palette;
    // the rock was simply being asked "are you an ember?" and answering
    // yes.
    //
    // v1's own warning, quoted in Palette::nearestFoliage, is the same
    // one: an id is a MATERIAL. Over there a pink bird landed 5/255 from
    // the cactus flower and stung the player.
    world.noteHeldMtl(sparkMtl_);
    world.noteHeldMtl(redMtl_);
    world.noteHeldMtl(smokeMtl_);
    // lights: no model's colour may land on them (Palette::setNoShare)
    world.palette.setNoShare(sparkMtl_), world.palette.setNoShare(redMtl_), world.palette.setNoShare(smokeMtl_);
    if (spark_ < 0) {
        std::fprintf(stderr, "v2: the spark model would not load -- no sparks\n");
        return false;
    }
    // THE TWO EMBERS ARE LIGHTS AND THE SMOKE IS NOT. A translucent grey
    // cube that also glowed would be a lamp in a puff of steam.
    if (tracer) {
        tracer->addEmitter(sparkMtl_,
                           Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]));
        if (red_ >= 0)
            tracer->addEmitter(redMtl_,
                               Vec3(kSparkRedEmit[0], kSparkRedEmit[1], kSparkRedEmit[2]));
        // ...AND THE SMOKE, for the reason over kSmokeEmit -- it is the
        // only way a voxel is the colour it was given rather than the
        // colour of the sky above it.
        if (smoke_ >= 0 && smokeShared_ == 1)
            tracer->addEmitter(smokeMtl_,
                               Vec3(kSmokeEmit[0], kSmokeEmit[1], kSmokeEmit[2]));
        // NO EMITTER FOR THE TEAR. It wears the smoke's material now --
        // see the note in load() -- so the smoke's own entry above is
        // already its emitter, and asking for a second one on the same
        // material would simply overwrite the first with a dimmer value and
        // take the death plume down with it.
    }
    // ON AN ENTRY THAT IS OURS ALONE. Being a dielectric belongs to the
    // ENTRY, so setting it on a shared one turns whatever else wears it to
    // glass. Solid smoke is a worse-looking plume; a glass tree is a broken
    // world.
    // ...AND ONLY IF IT IS ASKED FOR. kSmokeIor is 0 now -- see the note
    // over it -- so this does nothing unless --smoke-ior puts it back,
    // which is how the two were compared in the first place.
    if (smokeIor_ > 1.0f && smoke_ >= 0 && smokeShared_ == 1)
        world.palette.setDielectric(smokeMtl_, smokeIor_);
    std::printf("  sparks   4 + %d smoke, materials %u/%u/%u "
                "(%d/%d/%d within tolerance -- 1 is private)\n",
                kParticleSmoke, unsigned(sparkMtl_), unsigned(redMtl_), unsigned(smokeMtl_),
                sparkShared_, redShared_, smokeShared_);
    std::printf("  tears    %d slots, sharing the smoke's material %u -- no entry of its own\n",
                kParticleTears, unsigned(tearMtl_));
    return true;
}

void Particles::muzzleFlash(const Vec3 &at, const Vec3 &dir, double nowMs, bool big) {
    const int f0 = kParticleSparks + kParticleSmoke + kParticleTears;
    // a basis round the barrel
    const Vec3 up = fabsf(dir.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(1, 0, 0);
    Vec3 sx = cross(dir, up);
    sx = sx * (1.0f / sqrtf(maxf(1e-8f, lengthSq(sx))));
    const Vec3 sy = cross(sx, dir);
    for (int k = 0; k < kParticleFlash; ++k) {
        P &q = p_[size_t(f0 + k)];
        const float a = rnd() * 2.0f * PI, r = rnd() * (big ? 0.45f : 0.3f);
        const float fwd = (big ? 7.0f : 5.0f) + rnd() * 5.0f;
        q.live = true;
        q.smoke = false;
        q.tear = false;
        q.red = false;
        q.p0 = at + dir * 0.05f;
        q.v = dir * fwd + sx * (cosf(a) * r * fwd) + sy * (sinf(a) * r * fwd);
        q.born = nowMs;
        q.life = (big ? 0.07f : 0.045f) + rnd() * 0.03f;
        q.ph = rnd() * 2.0f * PI;
        q.spin = kSparkSpin;
    }
}

void Particles::splash(const Vec3 &at, double nowMs) {
    if (tear_ < 0) return;
    const int base = kParticleSparks + kParticleSmoke + kParticleTears + kParticleFlash;
    // -- A RING NOBODY IS STILL WATCHING FALL ---------------------------
    // A free ring first; else the one whose droplets all landed longest
    // ago (floating foam, the least missed); and a ring with a droplet
    // still in the air is never taken -- the new splash is skipped
    // instead, the tear's own rule.
    int ring = -1;
    double oldest = 1e300;
    for (int r = 0; r < kParticleSplash / kSplashRing; ++r) {
        bool airborne = false, any = false;
        double landed = -1e300;
        for (int k = 0; k < kSplashRing; ++k) {
            const P &q = p_[size_t(base + r * kSplashRing + k)];
            if (!q.live) continue;
            any = true;
            const double tl = q.born + double(q.stopT) * 1000.0;   // when it reached the water
            if (nowMs < tl) airborne = true;
            landed = std::max(landed, tl);
        }
        if (!any) { ring = r; break; }
        if (!airborne && landed < oldest) oldest = landed, ring = r;
    }
    if (ring < 0) return;
    const int s0 = base + ring * kSplashRing;
    const float a0 = rnd() * 2.0f * PI;
    for (int k = 0; k < kSplashRing; ++k) {
        P &q = p_[size_t(s0 + k)];
        const float a = a0 + float(k) * (2.0f * PI / float(kSplashRing)) + (rnd() - 0.5f) * 0.4f;
        const float out = kSplashOut * (0.7f + 0.6f * rnd());
        q = P{};
        q.live = true;
        q.tear = true;
        q.p0 = Vec3(at.x + cosf(a) * 0.15f, at.y, at.z + sinf(a) * 0.15f);
        q.v = Vec3(cosf(a) * out, kSplashUpLo + rnd() * (kSplashUpHi - kSplashUpLo), sinf(a) * out);
        q.born = nowMs;
        // back to the water line: v / (g/2), a little short so it never shows
        // under it -- and there it stops and floats (see kSplashFoamLo)
        // ...ALL THE WAY DOWN: 0.9 of the flight left it hanging ~10 cm
        // over the water, where it sat and then vanished
        q.stopT = 0.98f * q.v.y / (0.5f * kSparkG);
        q.life = q.stopT + kSplashFoamLo + rnd() * (kSplashFoamHi - kSplashFoamLo);
        q.ph = rnd() * 2.0f * PI;
        q.spin = kSparkSpin;
    }
}

void Particles::deathBurst(const Vec3 &at, double nowMs) {
    const Vec3 c(at.x, at.y + 0.2f, at.z);
    burst(c, nowMs, false, kSparkUpDeath);
    for (int i = 0; i < kParticleSmoke; ++i) {
        const int slot = freeSmoke();
        if (slot < 0) break;   // the column is one voxel shorter; nothing is deleted
        // -- NO TWO OF THEM IN THE SAME PLACE ----------------------
        //
        // (user 2026-09-15: "the smoke voxels seems to have multiple voxels
        // inside of eachother??? ... they should be smooth and opac".)
        //
        // v1 SPACES ITS SIXTEEN 0.55 OF A VOXEL APART and they overlap
        // there too -- but v1 draws them at 20% and sixteen translucent
        // cubes piled into each other read as one soft column. Ours are
        // SOLID now, so the same spacing puts opaque cube inside opaque
        // cube: their shared faces are coplanar, which is z-fighting, and
        // z-fighting is exactly the "scratchy" that was reported.
        //
        // A GOLDEN-ANGLE SPIRAL is what separates them, and it does the
        // whole job on its own: consecutive voxels are 137 degrees apart,
        // so no two of them ever share an arm and the closest pair starts
        // 22 cm apart HORIZONTALLY -- see the note at kSmokeRise for what
        // that has to beat.
        //
        // NO JITTER ON THE ANGLE. It was rnd()*0.30, and that is a third of
        // the gap between two arms -- enough for two of them to start
        // closer than they were laid out to. The spiral is exact now, and
        // what varies between voxels is the spin, which moves nothing.
        const float a = float(i) * 2.39996323f;
        const float r = 0.13f + 0.012f * float(i);
        P &q = p_[size_t(slot)];
        q.live = true;
        q.smoke = true;
        // ...and V1'S OWN STACKING, 0.55 of a voxel, which is what makes
        // it a column rather than a puff. It had been pushed out to 0.105
        // to hold the voxels apart vertically as well, and that was a
        // 1.57 m tower of smoke off a dead rabbit. With the spiral exact
        // the height is not carrying any of the separation -- measured, the
        // tightest pair still clears by 1.35x at this spacing -- so it goes
        // back to the shape v1 has.
        q.p0 = Vec3(c.x + cosf(a) * r, c.y + float(i) * 0.055f, c.z + sinf(a) * r);
        // OUTWARD AT ONE RATE AND UP AT ONE RATE -- see kSmokeRise. The
        // only thing that differs between two smoke voxels now is WHERE on
        // the spiral they sit, which is the one difference that cannot
        // bring them together.
        q.v = Vec3(cosf(a) * kSmokeSpread, kSmokeRise, sinf(a) * kSmokeSpread);
        q.born = nowMs;
        q.life = 1.0f + rnd() * 0.5f;
        // THE SPIN'S STARTING ANGLE IS THE INDEX rather than a roll: with
        // the drift gone this only orients the cube, and off the index no
        // two of them start in the same attitude.
        q.ph = float(i);
        q.spin = 2.0f + rnd() * 2.5f;
    }
}

void Particles::groundDust(const Vec3 &at, double nowMs, int n, float ringR) {
    const float a0 = rnd() * 6.2831853f;
    for (int i = 0; i < n; ++i) {
        const int slot = freeSmoke();
        if (slot < 0) break;
        // (the death poof's golden-angle spiral: no two of them start inside each other)
        const float a = a0 + float(i) * 2.39996323f;
        const float r = ringR * (0.55f + 0.45f * rnd());
        P &q = p_[size_t(slot)];
        q = P{};
        q.live = true;
        q.smoke = true;
        q.p0 = Vec3(at.x + cosf(a) * r, at.y + 0.05f + 0.06f * float(i % 3), at.z + sinf(a) * r);
        q.v = Vec3(cosf(a) * kSmokeSpread * 2.2f, kSmokeRise * (0.5f + 0.6f * rnd()), sinf(a) * kSmokeSpread * 2.2f);
        q.born = nowMs;
        q.life = 0.8f + rnd() * 0.6f;
        q.ph = float(i);
        q.spin = 2.0f + rnd() * 2.5f;
    }
}

void Particles::publish(World &world, double nowMs) {
    // -- HOW FAR EVERYTHING TURNED SINCE THE LAST FRAME THAT DREW --------
    //
    // See the spin channel below. This is a DELTA and it has to be measured
    // here, because publish() is the only thing that knows when the last
    // one was: a frame that took 33 ms turned twice as far as one that took
    // 16, and a particle that is drawn after a hitch turned further still.
    //
    // CLAMPED, because the first publish after a load has no previous frame
    // and the subtraction is the whole session; a quarter of a second is
    // already a bad hitch, and past that the reprojection is worthless
    // anyway and zero is the honest answer.
    const float dt = (lastPub_ > 0.0 && nowMs > lastPub_)
                         ? float((nowMs - lastPub_) * 0.001)
                         : 0.0f;
    lastPub_ = nowMs;
    const float turnDt = dt > 0.25f ? 0.0f : dt;
    for (int i = 0; i < kParticleSlots; ++i) {
        const P &q = p_[size_t(i)];
        const int model = q.blood && blood_ >= 0 ? blood_ : q.blue && blue_ >= 0 ? blue_ : q.smoke ? smoke_ : (q.tear ? tear_ : (q.red ? red_ : spark_));
        if (!q.live || model < 0) {
            world.setFlyerInstance(kParticleSlot0 + i, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr,
                                   false);
            continue;
        }
        const float t = float((nowMs - q.born) * 0.001);
        const Vec3 w = pos(q, t);
        const bool rest = t >= q.stopT;   // landed spray: no more turning either
        const float a = q.ph + (rest ? q.stopT : t) * (q.smoke ? q.spin : kSparkSpin);
        // -- A PURE ROTATION, AND THE SCALE IS NOT THIS MATRIX'S JOB ----
        //
        // (user 2026-09-15: "make the sparks 10cm voxels, not very tiny".)
        //
        // THE SCALE WAS BEING APPLIED TWICE. A flyer is meshed AT VOXEL_M
        // -- see addFlyerModel, and the half-box setFlyerInstance passes
        // place(), which is in metres -- so the model's object space is
        // ALREADY metres and its transform is a turn and a translation and
        // nothing else. Every other publisher in this band knows that: the
        // bee's matrix is cos/sin with no scale in it at all.
        //
        // Multiplying by VOXEL_M here on top made every spark and every
        // smoke voxel a TENTH of its size -- one centimetre rather than
        // ten, which is a speck at arm's length and invisible at five
        // metres. Drops::publish DOES carry VOXEL_M, which is where this
        // came from; a held model is meshed at unit scale and a flyer is
        // not, and the two publishes are not interchangeable.
        const float c = cosf(a), s = sinf(a);
        const float m[9] = {c, 0.0f, s, 0.0f, 1.0f, 0.0f, -s, 0.0f, c};
        // One voxel, so the centre is half a voxel out along each axis --
        // in METRES, because that is what the model's object space is.
        const float h = 0.5f * VOXEL_M;
        const float ox = (m[0] + m[1] + m[2]) * h;
        const float oy = (m[3] + m[4] + m[5]) * h;
        const float oz = (m[6] + m[7] + m[8]) * h;
        // -- THE SPIN CHANNEL CARRIES A DELTA, NOT A RATE --------------
        //
        // (user 2026-09-15, three times: "the smoke voxels still seem
        // noise/scratchy ... it still looks scratchy".)
        //
        // THIS IS THE SCRATCHY, AND IT WAS NEVER THE GEOMETRY. flapPad is
        // "radians turned SINCE THE LAST RENDERED FRAME" -- birds.h says so
        // over `dth`, and drops.h builds its own by subtraction -- and the
        // tracer rotates a hit point back by exactly that much to find out
        // where the surface was, which is the motion vector DLSS-RR
        // reprojects on. This passed the ANGULAR RATE: 2 to 4.5 radians a
        // second, where the truth at 60 fps is a fortieth of that. Every
        // pixel on a smoke voxel was reported to have swung most of a turn
        // in one frame, so RR went looking for its history most of a
        // rotation away, found leaves and sky, and blended them into a face
        // that should have been flat white.
        //
        // Rendered with --no-dlss the same burst has not a mark on it. That
        // is the proof it was never the lighting, the material or the
        // spacing: a cube that lies to the reprojector gets someone else's
        // pixels back, and no amount of separating them fixes that.
        const float rate = rest ? 0.0f : (q.smoke ? q.spin : kSparkSpin);
        const float spin[4] = {w.x, w.y, w.z, rate * turnDt};
        world.setFlyerInstance(kParticleSlot0 + i, model, m, w.x - ox, w.y - oy, w.z - oz,
                               nullptr, true, spin);
    }
}

int Particles::one(World &world, const uint8_t (*cand)[3], int n, uint8_t *mtl, int *shared,
                   uint8_t *chosen, int reservedSlot) {
    const uint8_t *rgb = cand[n - 1];
    uint8_t found[3] = {rgb[0], rgb[1], rgb[2]};
    // -- A RESERVED COLOUR SKIPS THE SEARCH, AND HAS TO -----------------
    //
    // The model below is built from `found`, and `*mtl` is what the shader
    // is told the emitter id is. Those must be THE SAME COLOUR. With a
    // reservation in hand the id is fixed (World::reserveBehaviourMaterials
    // minted cand[n-1] before the band), so letting the search wander to
    // some other candidate would build the voxel out of a colour that
    // resolves to a DIFFERENT id -- and the spark would quietly stop being
    // an emitter. cand[0] and cand[n-1] are about 17 apart here, outside
    // kModelMatch, so that is not a hypothetical.
    //
    // `got` starts true: cand[n-1] is already in `found` and is exactly
    // what was reserved.
    bool got = world.behaviourMtl(reservedSlot) != mat::AIR;
    for (int k = 0; k < n && !got; ++k)
        if (freeColour(world, cand[k], found)) got = true;
    if (!got) {
        // ...AND THE SWEEP. 20 steps of 12 is the whole 8-bit range from
        // the authored value down, and 12 is under the 16-byte sphere so no
        // gap in the walk can hide a free colour.
        static const int kTint[5][3] = {
            {0, 0, 0}, {-14, -6, 10}, {10, -8, -12}, {-10, 12, -8}, {12, 8, -14}};
        for (int step = 0; step < 20 && !got; ++step)
            for (int t = 0; t < 5 && !got; ++t) {
                const int v = int(cand[0][0]) - step * 12;
                const int g = int(cand[0][1]) - step * 12;
                const int b = int(cand[0][2]) - step * 12;
                const uint8_t try9[3] = {clamp8(v + kTint[t][0]), clamp8(g + kTint[t][1]),
                                         clamp8(b + kTint[t][2])};
                if (freeColour(world, try9, found)) got = true;
            }
    }
    rgb = found;
    VoxModel mo;
    mo.sx = mo.sy = mo.sz = 1;
    mo.m.assign(1, 1);
    mo.pal[0] = {rgb[0], rgb[1], rgb[2], 255};
    int sx = 0, sy = 0, sz = 0;
    // -- MINTED EXACTLY, NEVER SHARED -----------------------------
    //
    // These are one-voxel models whose whole purpose is to OWN an id: the
    // spark's reaches the shader as an emitter and the smoke's as its own
    // surface, and the report below states the contract -- "1 is private".
    //
    // addFlyerModel folds at kLifeMatch by default, which is right for an
    // animal and catastrophic here, in the quietest possible way. When that
    // default arrived these three colours folded onto entries 28 away; the
    // resolve below then looked for them at tolerance 16, found nothing,
    // and every particle in the engine came back material 0 -- AIR. The
    // console said `materials 0/0/0` and nothing else went wrong.
    const int id = world.addFlyerModel(mo, "particle", &sx, &sy, &sz,
                                       /*keepVoxels=*/false, /*matchTol=*/0);
    if (id < 0) return -1;
    // ASKED AFTERWARDS WHAT IT ACTUALLY GOT, which is the half of the
    // private-material recipe that the firefly's wing cost a session to
    // learn: registering a colour is not the same as wearing it.
    // -- ...UNLESS THE COLOUR WAS RESERVED, IN WHICH CASE ASK NOBODY ---
    //
    // Under exact-per-model the wood is FULL by the time particles load,
    // so this colour is refused into the particle model's own private
    // table -- and a lookup that must return a GLOBAL id cannot see a
    // private one. Measured `materials 0/0/0`, the same reading the note
    // above records from the folding bug, by a different route.
    //
    // World::reserveBehaviourMaterials mints it before the band instead,
    // and the id it got is the answer. No search, so nothing about how
    // full the table has become can change it.
    //
    // `shared` is 1 because under exact minting an id is worn only by a
    // BYTE-IDENTICAL colour, which is what private has to mean here.
    const uint8_t res = world.behaviourMtl(reservedSlot);
    if (res != mat::AIR) {
        *mtl = res;
        if (shared) *shared = 1;
    } else {
        *mtl = world.palette.resolveModelColor({rgb[0], rgb[1], rgb[2], 255},
                                               Palette::kModelMatch, shared);
    }
    if (chosen) {
        chosen[0] = rgb[0];
        chosen[1] = rgb[1];
        chosen[2] = rgb[2];
    }
    return id;
}

}  // namespace v2
