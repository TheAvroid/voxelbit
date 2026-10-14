// ---------------------------------------------------------------------------
// critters.cpp -- the BODIES of Critters's longer methods.
//
// Declared in ai/critters.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "ai/critters.h"

namespace v2 {

bool Critters::load(World &world, const std::string &lifeDir, const uint8_t *sparkRgb,
              uint8_t sparkMtl) {
    // THE GLOW IS CLAIMED BEFORE THE MODEL THAT WEARS IT. Registered
    // exactly, so the snap below finds this entry rather than minting a
    // near-miss -- and so nothing else in the world can be handed it.
    // THE LAMP PICKS A COLOUR NOBODY IS NEAR, then the model is repainted
    // to it on the way in -- see privateTint.
    // THE SPARK'S OWN VOXEL WHEN THERE IS ONE, and a lamp of its own only
    // if the particles never loaded -- so a world with no embers still has
    // fireflies rather than invisible ones.
    const uint8_t fallback[3] = {kGlowCand[0][0], kGlowCand[0][1], kGlowCand[0][2]};
    const uint8_t *glow = sparkRgb
                              ? sparkRgb
                              : privateTint(world, kGlowCand,
                                            int(sizeof(kGlowCand) / sizeof(kGlowCand[0])));
    if (!glow) glow = fallback;
    sharesSpark_ = sparkRgb != nullptr;
    sparkMtl_ = sparkMtl;
    const uint8_t glowPaint[6] = {kGlowRgb[0], kGlowRgb[1], kGlowRgb[2],
                                  glow[0],     glow[1],     glow[2]};
    glowWant_[0] = glow[0];
    glowWant_[1] = glow[1];
    glowWant_[2] = glow[2];
    // THE ONE STRIP THAT MAY NOT FOLD. Its yellow must come back out of
    // the table as an id of its own -- if it snapped onto the butterflies'
    // yellow, every butterfly in the wood would light up after dark, which
    // is the failure the resolve below was written for. See loadStrip's
    // matchTol.
    loadStrip(world, lifeDir + "/firefly", kFireflyFrames, "firefly", &ffly_, glowPaint,
              /*matchTol=*/0);
    // ...AND THE SAME INSECT WITH ITS LAMP OUT (user 2026-09-28: "when the
    // firefly blinks off, it dissapears. fix this"). The lamp's material is
    // shared and emissive, so the off phase used to HIDE THE WHOLE SLOT --
    // the insect went with its light. This copy has the lamp repainted the
    // dull olive of an unlit abdomen, snapped like any other colour, and the
    // dark phase draws it: the firefly stays, only the light goes out. The
    // point light still reads the blink, see publishSparkLights.
    {
        const uint8_t darkPaint[6] = {kGlowRgb[0], kGlowRgb[1], kGlowRgb[2], 104, 98, 56};
        loadStrip(world, lifeDir + "/firefly", kFireflyFrames, "firefly (dark)", &fflyDark_, darkPaint);
    }

    loadStrip(world, lifeDir + "/ant", 1, "ant", &ant_);
    // NO REPAINT AND NO PRIVATE MATERIAL. The wing is the white the file
    // was authored in, snapped onto whichever entry already holds it -- see
    // the note over kHouseflyWingAlpha's grave.
    loadStrip(world, lifeDir + "/fly", kHouseflyFrames, "fly", &fly_);
    // BY SHAPE ORDER, NOT BY MODEL ORDER -- see loadShape. -1 is "every
    // piece": the file has one shape and six frames of it, and what was
    // wanted from it was never a filter, only the right order.
    loadShape(world, lifeDir + "/ladybug.vox", -1, "ladybug", &lbug_);
    loadShape(world, lifeDir + "/frog.vox", kFrogHopShape, "frog hop", &frogHop_);
    loadShape(world, lifeDir + "/frog.vox", kFrogRibbetShape, "frog ribbet", &frogRib_);
    loadShape(world, lifeDir + "/frog.vox", kFrogTongueShape, "frog tongue", &frogTon_);
    // THE RED-EYED TREE FROG IS GROWN, NOT LOADED -- see ai/froggen.h
    {
        std::vector<VoxModel> mo[3];
        for (int c = 0; c < 3; ++c)
            for (int k = 0; k < froggen::fgFrames(c); ++k) mo[c].push_back(froggen::frogFrame(c, k));
        adopt(world, mo[froggen::kFgCycHop], "red-eyed tree frog hop", &genHop_);
        adopt(world, mo[froggen::kFgCycRibbet], "red-eyed tree frog ribbet", &genRib_);
        adopt(world, mo[froggen::kFgCycTongue], "red-eyed tree frog tongue", &genTon_);
    }

    fireflies_.assign(size_t(kFireflyCount), Firefly{});
    ants_.assign(size_t(kAntCount), Ant{});
    flies_.assign(size_t(kHouseflyCount), Fly{});
    bugs_.assign(size_t(kLbugCount), Lbug{});
    frogs_.assign(size_t(kFrogCount + kSwampFrogCount), Frog{});
    clearHolds();

    ready_ = !ant_.empty() || !fly_.empty() || !lbug_.empty() || !frogHop_.empty() ||
             !genHop_.empty() || !ffly_.empty();
    // ...AND THE GLOW IS ASKED THE SAME QUESTION. It was registered exactly
    // and the id kept, which is the assumption the wing disproved -- if the
    // firefly's yellow had snapped onto the butterflies' instead, every
    // butterfly in the wood would light up after dark.
    if (!ffly_.empty()) {
        // RESERVED FIRST, ASKED SECOND. Under exact-per-model the wood is
        // full by the time this runs, so the glow colour was refused into
        // the firefly's own private table -- which a lookup that must
        // return a GLOBAL id cannot see. Measured `firefly material 0`:
        // nothing glowed. World::reserveBehaviourMaterials mints it before
        // the band instead, and slot 3 is the glow.
        //
        // 0 there means nothing was reserved -- the old tolerance -- and
        // the search below is still the right answer.
        const uint8_t glowRes = world.behaviourMtl(3);
        if (glowRes != mat::AIR) {
            glowMtl_ = glowRes;
            glowShared_ = 1;
        } else {
            glowMtl_ = world.palette.resolveModelColor(
                {glowWant_[0], glowWant_[1], glowWant_[2], 255}, Palette::kModelMatch,
                &glowShared_);
        }
        // AN ID THAT MEANS "THIS GLOWS" MUST MEAN IT IN ONE PLACE ONLY --
        // it reaches the shader as V6Params::glowMtl and is tested against
        // the raw material id, which cannot know the arcade has a table of
        // its own. Reserved out of that table exactly as the emitters are;
        // see Particles::load, where the same collision lit up a cliff.
        world.noteHeldMtl(glowMtl_);
        std::printf("  firefly  %zu frames, %d slots, after dark only, material %u "
                    "(%d entr%s within tolerance -- 1 is private)\n",
                    ffly_.size(), kFireflyCount, unsigned(glowMtl_), glowShared_,
                    glowShared_ == 1 ? "y" : "ies");
    }
    if (!ant_.empty())
        std::printf("  ant      1 frame, %d in a column, %.2f m apart, all forests\n",
                    kAntCount, double(kAntGap));
    if (!fly_.empty()) {
        std::printf("  fly      %zu frames, %d slots, bunches of %d, wings solid white, "
                    "pine and oak\n",
                    fly_.size(), kHouseflyCount, kHouseflyPerBunch);
        // THE WING SWEEP, MEASURED OFF THE ART. Four poses that read
        // 2 / 1 / 0 / 1 are the housefly's wings going back, through, and
        // forward again; all-equal numbers mean the strip does not sweep
        // and the motion vector below costs nothing. See Frame::wingZ.
        std::printf("           wing z per pose:");
        for (const Frame &fr : fly_) std::printf(" %.2f", double(fr.wingZ));
        std::printf("  (voxels)\n");
    }
    if (!lbug_.empty())
        std::printf("  ladybug  %zu frames, %d slots, lands from %.1f m, all forests\n",
                    lbug_.size(), kLbugCount, double(kLbugDropMax));
    if (!frogHop_.empty())
        std::printf("  frog     %zu hop + %zu ribbet + %zu tongue frames, %d slots, "
                    "%.1f m of bank, birch and oak\n",
                    frogHop_.size(), frogRib_.size(), frogTon_.size(), kFrogCount,
                    double(kFrogShoreM));
    if (!genHop_.empty())
        std::printf("  red-eyed tree frog %zu hop + %zu ribbet + %zu tongue frames (grown), %d slots, the swamp and the tropics\n",
                    genHop_.size(), genRib_.size(), genTon_.size(), kSwampFrogCount);
    return ready_;
}

void Critters::update(float dt, const Vec3 &player, const GroundF &ground, const WetF &wet,
                const BirchF &birch, const std::vector<Vec3> &banks,
                const std::vector<Solid> &solids, bool night,
                const Vec3 &look, const GroundF &water,
                WetF sand) {
    if (!ready_) return;
    ground_ = ground;
    water_ = water;
    wet_ = wet;
    sand_ = std::move(sand);
    birch_ = birch;
    // BORROWED, NOT COPIED, and only for this call -- the same list the
    // perched birds and the marchers are handed. See Bunnies::update.
    solids_ = &solids;
    clock_ += dt;
    birth_.tick(dt, player.x, player.z, look.x, look.z);
    // A KILL IS GIVEN BACK ON THE RADIUS ITS SPECIES RECYCLES AT -- see
    // KillHold. The frog's is the lake's; everything else is kCritDropM.
    fireflyHold_.release(player.x, player.z, kCritDropM);
    antHold_.release(player.x, player.z, kCritDropM);
    flyHold_.release(player.x, player.z, kCritDropM);
    bugHold_.release(player.x, player.z, kCritDropM);
    frogHold_.release(player.x, player.z, kFrogDropM);

    night_ = night;
    // (frogsOnly: the frogs and the ants, and nothing else -- see frogsOnly)
    if (frogsOnly) {
        if (!ant_.empty()) { recycleAnts(player, dt); fillAnts(player); stepAnts(dt); }
        if (!frogHop_.empty() || !genHop_.empty()) { recycleFrogs(player, dt); fillFrogs(player, banks); stepFrogs(dt); }
        return;
    }
    // BY NIGHT EVERYWHERE, AND BY DAY IN THE SWAMP (user 2026-09-28: "add
    // a firely during the night and day ... in the swamp").
    if (!ffly_.empty()) {
        recycleFlies2(player, dt);
        fillFireflies(player, night ? uint8_t(kWoodGreen) : uint8_t(kWoodSwamp));
        stepFireflies(dt);
    }
    if (!ant_.empty()) { recycleAnts(player, dt); fillAnts(player); stepAnts(dt); }
    if (!fly_.empty()) { recycleFlies(player, dt); fillFlies(player); stepFlies(dt); }
    if (!lbug_.empty()) { recycleBugs(player, dt); fillBugs(player); stepBugs(dt, player); }
    if (!frogHop_.empty() || !genHop_.empty()) { recycleFrogs(player, dt); fillFrogs(player, banks); stepFrogs(dt); }
}

void Critters::publish(World &world, int slot0) {
    if (!ready_) return;
    int s = slot0;
    // DARK FOR PART OF ITS CYCLE -- see kFireflyOnS.
    //
    // HIDDEN, NOT SKIPPED (user 2026-09-17: "when the firefly blinks, the
    // blinked spark voxel freezes in place"). Leaving the slot alone does
    // not turn it off -- an instance keeps whatever transform it last had,
    // so a firefly that stopped being placed stayed exactly where it was
    // and stopped moving, which is the report. The slot has to be told.
    //
    // THE SAME CALL place() MAKES FOR A DEAD BODY, so there is one way to
    // switch a flyer slot off rather than two.
    for (const Firefly &f : fireflies_) {
        if (f.live && f.blink >= kFireflyOnS) {
            if (!fflyDark_.empty())
                place(world, s++, fflyDark_, f, int(f.frame), 0.0f);   // lamp out, insect still there
            else
                world.setFlyerInstance(s++, 0, nullptr, 0, 0, 0, nullptr, false);
        } else {
            place(world, s++, ffly_, f, int(f.frame), 0.0f);
        }
    }
    for (const Ant &a : ants_) putAnt(world, s++, a);
    for (const Fly &f : flies_) putFly(world, s++, f);
    for (const Lbug &b : bugs_) putBug(world, s++, b);
    for (const Frog &g : frogs_) putFrog(world, s++, g);
    // The sixth system in this engine to need this line. Forget it and
    // nothing is drawn and nothing complains -- see birds.h.
    world.flushFlyerInstances();
}

bool Critters::killSlot(int i) {
    if (i < 0) return false;
    if (size_t(i) < fireflies_.size()) {
        if (!fireflies_[size_t(i)].live) return false;
        fireflyHold_.hold(i, fireflies_[size_t(i)].x, fireflies_[size_t(i)].z);
        fireflies_[size_t(i)] = Firefly{};
        return true;
    }
    i -= int(fireflies_.size());
    if (size_t(i) < ants_.size()) {
        if (!ants_[size_t(i)].live) return false;
        antHold_.hold(i, ants_[size_t(i)].x, ants_[size_t(i)].z);
        ants_[size_t(i)] = Ant{};
        return true;
    }
    i -= int(ants_.size());
    if (size_t(i) < flies_.size()) {
        if (!flies_[size_t(i)].live) return false;
        flyHold_.hold(i, flies_[size_t(i)].x, flies_[size_t(i)].z);
        flies_[size_t(i)] = Fly{};
        return true;
    }
    i -= int(flies_.size());
    if (size_t(i) < bugs_.size()) {
        if (!bugs_[size_t(i)].live) return false;
        bugHold_.hold(i, bugs_[size_t(i)].x, bugs_[size_t(i)].z);
        bugs_[size_t(i)] = Lbug{};
        return true;
    }
    i -= int(bugs_.size());
    if (size_t(i) < frogs_.size()) {
        if (!frogs_[size_t(i)].live) return false;
        frogHold_.hold(i, frogs_[size_t(i)].x, frogs_[size_t(i)].z);
        frogs_[size_t(i)] = Frog{};
        return true;
    }
    return false;
}

void Critters::fillFireflies(const Vec3 &player, uint8_t woods) {
    for (size_t i = 0; i < fireflies_.size(); ++i) {
        Firefly &f = fireflies_[i];
        if (f.live || fireflyHold_.held(int(i))) continue;   // see KillHold
        float sx = 0, sz = 0;
        int cx = 0, cz = 0;
        if (!claim(fireflies_, fireflyHold_, kFireflyCellM, kFireflySalt, player, woods, 0.0f,
                   &sx, &sz, &cx, &cz))
            break;
        f = Firefly{};
        f.live = true;
        f.cx = cx;
        f.cz = cz;
        f.x = sx;
        f.z = sz;
        f.y = flyFloor(sx, sz) + kFireflyCruiseM;
        const float a = hashUnit(kFireflySalt, hashU32(uint32_t(cx), uint32_t(cz))) * 6.2831853f;
        f.vx = sinf(a);
        f.vz = cosf(a);
        f.bob = hashUnit(0x2Fu, uint32_t(i) * 31u) * 6.2831853f;
        // -- ...AND NOT ALL AT ONCE ----------------------------------
        //
        // (user 2026-09-17: "fireflies seem to appear all at the same
        //  time. make it random across fireflies".)
        //
        // THE PHASE HAS TO BE SEEDED, NOT LEFT TO DRIFT. The first cut
        // started every insect at zero and relied on them being born at
        // different moments to spread out -- but nightfall fills the whole
        // population in ONE pass of this loop, so they are all born in the
        // same frame and then walked by the same dt for ever. Six lamps on
        // one switch. Seeded here they never agree in the first place.
        //
        // OFF ITS CELL, not off `i`: the slot index is recycled and would
        // hand the next tenant of a slot the same phase, while the cell is
        // the site this insect actually belongs to.
        f.blink = hashUnit(0x6Bu, hashU32(uint32_t(cx), uint32_t(cz)) + uint32_t(i)) *
                  (kFireflyOnS + kFireflyOffS);
    }
}

void Critters::stepFireflies(float dt) {
    for (size_t i = 0; i < fireflies_.size(); ++i) {
        Firefly &f = fireflies_[i];
        if (!f.live) continue;
        f.age += dt;
        // DAYBREAK RETIRES THEM, on the same fade every other critter uses
        // rather than by vanishing: a light that switches off mid-air is
        // the pop this engine keeps finding and fixing.
        // ...EXCEPT IN THE SWAMP, where they stay lit all day.
        if (!night_ && f.dying < 0.0f && !(birch_ && (birch_(f.x, f.z) & kWoodSwamp))) f.dying = 0.0f;
        f.vx += (hashUnit(0xE1u, uint32_t(f.age * 37.0f) + uint32_t(i)) - 0.5f) *
                kFireflyTurn * dt * 2.0f;
        f.vz += (hashUnit(0xE2u, uint32_t(f.age * 41.0f) + uint32_t(i)) - 0.5f) *
                kFireflyTurn * dt * 2.0f;
        const float n = sqrtf(f.vx * f.vx + f.vz * f.vz);
        if (n > 1e-4f) { f.vx /= n; f.vz /= n; }
        f.bob += dt * 6.2831853f / kFireflyBobSec;
        // THE HEIGHT IS TAKEN AT THE DESTINATION, not at where it has got
        // to -- so the step and the line it lands on are one decision and
        // flySlide can refuse both together. Sampling the floor afterwards
        // is how a refused step still ends up at a refused height.
        const float fnx = f.x + f.vx * kFireflySpeed * dt;
        const float fnz = f.z + f.vz * kFireflySpeed * dt;
        // EASED FOR THE FLY'S OWN REASON -- see kHouseflyRiseRate. A
        // firefly drifts at 2.6 m/s over the same ten-centimetre staircase,
        // so it was juddering harder than the swarm was and only got away
        // with it by being a speck in the dark.
        const float fwant = flyFloor(fnx, fnz) + kFireflyCruiseM + sinf(f.bob) * kFireflyBobM;
        const float fny = f.y + (fwant - f.y) * (1.0f - expf(-kHouseflyRiseRate * dt));
        // A refused step is a TURN, or it pushes at the same face for ever.
        if (!flyTo(&f.x, &f.y, &f.z, fnx, fny, fnz, kCritBodyR)) {
            const float a = f.vx;
            f.vx = f.vz;
            f.vz = -a;
        }
        f.th = atan2f(f.vx, f.vz) + 3.14159265f;
        f.frame = fmodf(f.frame + kFireflyFps * dt, float(maxi(1, int(ffly_.size()))));
        f.blink = fmodf(f.blink + dt, kFireflyOnS + kFireflyOffS);
    }
}

void Critters::fillAnts(const Vec3 &player) {
    int leader = -1;
    for (size_t i = 0; i < ants_.size(); ++i)
        if (ants_[i].live && ants_[i].lead < 0) { leader = int(i); break; }

    for (size_t i = 0; i < ants_.size(); ++i) {
        Ant &a = ants_[i];
        if (a.live || antHold_.held(int(i))) continue;   // see KillHold
        if (leader >= 0) {
            // Joins the column that exists, at the back of the trail.
            const Ant &L = ants_[size_t(leader)];
            // -- ...AND A JOIN IS A BIRTH, WHICH HAS A FLOOR -------------
            //
            // (user 2026-09-17: "when attacking the ant, it does not die".)
            //
            // IT DID DIE. --kill-test has always killed an ant in one blow
            // and still does. What the player was watching was the
            // REPLACEMENT: this branch was the one spawn in the file that
            // never asked the birth gate, so a squashed follower was reborn
            // AT THE LEADER on the very next tick and stepAnts put it
            // straight back on the crumb trail at its rank -- a few
            // centimetres from the body, a sixtieth of a second later.
            // There is no way to read that except as a blow that did
            // nothing, and no amount of looking at the kill path would have
            // found it, because the kill path is right.
            //
            // THE GATE IS ASKED AT THE LEADER, because that is where this
            // ant appears -- not at the player, who is only the reference
            // point. Column formation is untouched: the leader's own claim
            // has already passed this same gate, so every follower it
            // gathers in that moment passes it too.
            if (!birth_.mayAt(L.x - player.x, L.z - player.z)) continue;
            // ...AND A COLUMN THAT LOST ANTS TO YOU STAYS SHORT while you
            // are there. The floor alone gave the dead ant back the moment
            // the column had walked thirty metres off. See KillHold.
            if (antHold_.within(L.x, L.z, kKillQuietM)) continue;
            // ...and not on a beach. Asked at the LEADER for the reason the
            // note above gives: that is where this ant appears, and every
            // follower it gathers has passed the same gate.
            if (sand_ && sand_(L.x, L.z)) continue;
            a = Ant{};
            a.live = true;
            a.lead = leader;
            a.head = L.head;
            a.x = L.x;
            a.y = L.y;
            a.z = L.z;
            // THE LEADER'S CELL, DELIBERATELY SHARED. It is what ties the
            // column to one lattice site so the whole of it recycles
            // together -- and `held` above only ever matters to a LEADER's
            // claim, which no follower makes.
            a.cx = L.cx;
            a.cz = L.cz;
            continue;
        }
        float sx = 0, sz = 0;
        int cx = 0, cz = 0;
        if (!claim(ants_, antHold_, kAntCellM, kAntSalt, player, uint8_t(kWoodGreen & ~kWoodSwamp), 0.0f, &sx, &sz, &cx,
                   &cz))
            break;
        a = Ant{};
        a.live = true;
        a.lead = -1;
        a.cx = cx;
        a.cz = cz;
        a.x = sx;
        a.z = sz;
        a.y = groundAt(sx, sz);
        a.head = int(hashUnit(kAntSalt, hashU32(uint32_t(cx), uint32_t(cz))) * 4.0f) & 3;
        a.whim = kAntWhim;
        trail_.assign(size_t(kAntTrail) * 2, 0.0f);
        trailN_ = 0;
        trailLast_[0] = sx;
        trailLast_[1] = sz;
        leader = int(i);
    }
}

// THE ANT, SMOOTHED (user 2026-10-13: "can you smooth out the movement of the ants, its very jerky"): it still walks
// the compass (v1's 90-degree corners, kAntDir) and its column still walks the leader's crumbs -- but what is DRAWN
// turns round a corner in ~0.1 s instead of in one frame (kAntTurnRate, the short way round), and its height comes to
// the ground's rather than being written onto it: 10 cm voxel ground is a staircase under a 0.2 m ant, and the
// flies' note says the same of theirs (kHouseflyRiseRate). A drop of more than kAntSnapM is taken at once (a ledge).
static constexpr float kAntTurnRate = 20.0f;   // 1/s, the drawn heading's ease
static constexpr float kAntRiseRate = 25.0f;   // 1/s, the height's
static constexpr float kAntSnapM = 0.35f;
template <class A>
static void antSettle(A &a, float ground, float want, float dt) {
    float d = want - a.th;
    while (d > 3.14159265f) d -= 6.2831853f;
    while (d < -3.14159265f) d += 6.2831853f;
    a.th += d * (1.0f - expf(-kAntTurnRate * dt));
    if (a.age < 0.05f || fabsf(ground - a.y) > kAntSnapM) a.y = ground;
    else a.y += (ground - a.y) * (1.0f - expf(-kAntRiseRate * dt));
}

void Critters::stepAnts(float dt) {
    // -- THE LEADER WALKS, AND ONLY THE LEADER DECIDES ------------------
    for (size_t i = 0; i < ants_.size(); ++i) {
        Ant &a = ants_[i];
        if (!a.live || a.lead >= 0) continue;
        a.age += dt;
        a.turnLock = maxf(0.0f, a.turnLock - dt);
        a.whim -= dt;

        const float fx = float(kAntDir[a.head][0]), fz = float(kAntDir[a.head][1]);
        const bool ahead = antOK(a.x + fx * kAntLookM, a.z + fz * kAntLookM, a.y);
        bool turn = false;
        if (!ahead && a.turnLock <= 0.0f) {
            turn = true;
        } else if (a.whim <= 0.0f) {
            // An unblocked ant rolls for a corner every kAntWhim..2x, and
            // takes it on 35% of those rolls -- roughly a corner every
            // 6.4 s, which is about a hundred voxels of straight march.
            a.whim = kAntWhim * (1.0f + hashUnit(0x31u, uint32_t(a.age * 97.0f)));
            turn = hashUnit(0x77u, uint32_t(a.age * 131.0f) + 9u) < kAntWhimP;
        }
        if (turn && a.turnLock <= 0.0f) {
            const int side = (hashUnit(0x5Du, uint32_t(a.age * 211.0f)) < 0.5f) ? 1 : 3;
            const int want = (a.head + side) & 3;
            const float wx = float(kAntDir[want][0]), wz = float(kAntDir[want][1]);
            if (antOK(a.x + wx * kAntLookM, a.z + wz * kAntLookM, a.y)) a.head = want;
            else a.head = (a.head + (side == 1 ? 3 : 1)) & 3;   // the other way, then
            a.turnLock = kAntTurnHold;
        }
        const float hx = float(kAntDir[a.head][0]), hz = float(kAntDir[a.head][1]);
        if (antOK(a.x + hx * kAntLookM, a.z + hz * kAntLookM, a.y)) {
            a.x += hx * kAntSpeed * dt;
            a.z += hz * kAntSpeed * dt;
        }
        antSettle(a, groundAt(a.x, a.z), atan2f(hx, hz) + 3.14159265f, dt);   // atan2(dx, dz): the engine's yaw -- see LakeLife
        dropCrumb(a.x, a.z);
    }
    // -- ...AND THE REST WALK HIS PATH ----------------------------------
    for (size_t i = 0; i < ants_.size(); ++i) {
        Ant &a = ants_[i];
        if (!a.live || a.lead < 0) continue;
        a.age += dt;
        int rank = 0;
        for (size_t j = 0; j < i; ++j)
            if (ants_[j].live && ants_[j].lead >= 0) ++rank;
        float px = 0, pz = 0;
        if (!crumbAt(kAntGap * float(rank + 1), &px, &pz)) continue;
        const float dx = px - a.x, dz = pz - a.z;
        const float want = (dx * dx + dz * dz > 1e-6f) ? atan2f(dx, dz) + 3.14159265f : a.th;
        a.x = px;
        a.z = pz;
        antSettle(a, groundAt(px, pz), want, dt);
    }
}

void Critters::fillFlies(const Vec3 &player) {
    for (size_t i = 0; i < flies_.size(); ++i) {
        Fly &f = flies_[i];
        if (f.live || flyHold_.held(int(i))) continue;   // see KillHold
        // Join the emptiest bunch that has room before opening a new one --
        // v1's rule, and it is what stops a lone fly ever existing.
        int host = -1, hostN = kHouseflyPerBunch;
        for (size_t j = 0; j < flies_.size(); ++j) {
            if (!flies_[j].live || flies_[j].leadr >= 0 || flies_[j].dying >= 0.0f) continue;   // not a fading bunch
            // -- NOT A BUNCH YOU HAVE JUST SWATTED ONE OUT OF -----------
            //
            // THIS JOIN HAD NO GATE AT ALL, not even the floor the ant's
            // has: the dead fly's slot joined the emptiest bunch, which was
            // the one it had died in, on the very next tick, at a seat
            // beside the body. See KillHold.
            if (flyHold_.within(flies_[j].x, flies_[j].z, kKillQuietM)) continue;
            int n = 1;
            for (size_t k = 0; k < flies_.size(); ++k)
                if (flies_[k].live && flies_[k].leadr == int(j)) ++n;
            if (n < hostN) { hostN = n; host = int(j); }
        }
        if (host >= 0) {
            const Fly &H = flies_[size_t(host)];
            f = Fly{};
            f.live = true;
            f.leadr = host;
            // THE LEADER'S CELL, DELIBERATELY SHARED -- see the ant's own
            // note. `held` only ever matters to the anchor's claim.
            f.cx = H.cx;
            f.cz = H.cz;
            ringSeat(&f, hostN, uint32_t(i));
            continue;
        }
        float sx = 0, sz = 0;
        int cx = 0, cz = 0;
        // PINE ONLY, as asked. v1 has the fly in its broadleaf wood; this
        // is the one species of the seven whose home the user MOVED.
        if (!claim(flies_, flyHold_, kHouseflyCellM, kHouseflySalt, player,
                   uint8_t(kWoodPine | kWoodOak | kWoodSwamp), 0.0f, &sx, &sz, &cx, &cz))
            break;
        f = Fly{};
        f.live = true;
        f.leadr = -1;
        f.cx = cx;
        f.cz = cz;
        f.hx = f.ax = f.x = sx;
        f.hz = f.az = f.z = sz;
        f.ay = f.y = flyFloor(sx, sz) + kHouseflyCruiseM;
        f.ath = hashUnit(kHouseflySalt, hashU32(uint32_t(cx), uint32_t(cz))) * 6.2831853f;
        ringSeat(&f, 0, uint32_t(i));   // the anchor's owner takes seat zero
    }
}

void Critters::stepFlies(float dt) {
    for (size_t i = 0; i < flies_.size(); ++i) {
        Fly &f = flies_[i];
        if (!f.live || f.leadr >= 0) continue;
        f.age += dt;
        // The DRIFT owns its own heading. Integrating the wander on the
        // per-fly heading just re-draws the circle -- v1 measured exactly
        // that and the anchor never moved.
        f.ath += (hashUnit(0xB3u, uint32_t(f.age * 53.0f)) - 0.5f) * 2.0f * kHouseflyBunchTurn * dt;
        float dx = sinf(f.ath), dz = cosf(f.ath);
        const float lx = f.ax - f.hx, lz = f.az - f.hz;
        if (lx * lx + lz * lz > kHouseflyBunchRoamM * kHouseflyBunchRoamM) {
            const float il = 1.0f / sqrtf(lx * lx + lz * lz);
            dx -= lx * il;
            dz -= lz * il;
            const float n = sqrtf(dx * dx + dz * dz);
            if (n > 1e-4f) { dx /= n; dz /= n; }
        }
        // THE ANCHOR IS GUARDED AT THE RING'S OWN RADIUS, which is what
        // makes the whole bunch clear instead of five flies tested one at a
        // time: a swarm whose post is 65 cm from any stone has no member
        // inside it. This anchor is what the report was about -- it wandered
        // on pure noise, and groundAt put it a metre inside whatever was
        // standing on the terrain it sampled.
        const float anx = f.ax + dx * kHouseflyBunchSpeed * dt;
        const float anz = f.az + dz * kHouseflyBunchSpeed * dt;
        // ...AND THE HEIGHT IS APPROACHED, NEVER SNAPPED TO. See
        // kHouseflyRiseRate: the floor under a drifting post is a staircase
        // and writing it straight in is what made the swarm judder.
        const float want = flyFloor(anx, anz) + kHouseflyCruiseM;
        const float any = f.ay + (want - f.ay) * (1.0f - expf(-kHouseflyRiseRate * dt));
        if (!flyTo(&f.ax, &f.ay, &f.az, anx, any, anz, kHouseflyOrbitM))
            f.ath += 2.4f * dt;   // blocked: turn, the way the dragonfly does
        else
            f.ay = any;
    }
    for (size_t i = 0; i < flies_.size(); ++i) {
        Fly &f = flies_[i];
        if (!f.live) continue;
        const Fly &A = (f.leadr >= 0) ? flies_[size_t(f.leadr)] : f;
        if (f.leadr >= 0) f.age += dt;
        // ITS OWN ORBIT round the shared anchor -- see Fly::w.
        f.ph += f.w * dt;
        const float rNow = f.rad * (0.7f + 0.5f * (0.5f + 0.5f * sinf(f.age * 0.9f + f.node * 3.0f)));
        const float ox = cosf(f.ph) * rNow, oz = sinf(f.ph) * rNow;
        const float oy = sinf(f.ph - f.node) * rNow * sinf(f.incl);   // the tilted plane
        // THE ZIG-ZAG: two incommensurate wobbles, so it never repeats
        // (softened 2026-09-30: 7 cm at 3-4 Hz read as the fly vibrating)
        const float zx = 0.035f * sinf(f.age * 11.0f + f.node), zz = 0.035f * cosf(f.age * 9.0f + f.incl * 9.0f);
        // THE DART: out from the cluster and back, on its own clock
        f.dartCool -= dt;
        if (f.dartT > 0.0f) {
            f.dartT -= dt;
        } else if (f.dartCool <= 0.0f) {
            const uint32_t hs = hashU32(uint32_t(i) * 131u, uint32_t(f.age * 1000.0f));
            const float a = hashUnit(0xD1u, hs) * 6.2831853f, len = 0.8f + 1.4f * hashUnit(0xD2u, hs);
            f.dox = cosf(a) * len;
            f.doz = sinf(a) * len;
            f.doy = (hashUnit(0xD3u, hs) - 0.4f) * 0.8f;
            f.dartT = 0.35f + 0.4f * hashUnit(0xD4u, hs);
            f.dartDur = f.dartT;
            f.dartCool = 1.5f + 3.5f * hashUnit(0xD5u, hs);
        }
        // THE DART EASES OUT AND BACK -- half a sine over its length, so the
        // target never jumps (it was a 0/1 switch: 0.8-2.2 m in one frame).
        const float dk = (f.dartT > 0.0f && f.dartDur > 1e-3f)
                             ? sinf(3.14159265f * (1.0f - f.dartT / f.dartDur)) : 0.0f;
        const float px = A.ax + ox + zx + f.dox * dk;
        const float pz = A.az + oz + zz + f.doz * dk;
        const float py = A.ay + oy + sinf(f.age * f.bobW + f.node) * f.bobA + f.doy * dk;
        // -- THE RING IS A TARGET IT FLIES AT, NOT A SEAT IT IS PUT IN ---
        //
        // The ring point moves at omega * rad = 1.2 m/s and the cap is
        // 3.2, so in the ordinary case the fly is exactly on it and this
        // changes nothing at all. What it changes is every case where it is
        // NOT on it -- a step the guard refused, a bunch whose post has
        // just been turned away from a trunk, a fly that has only just been
        // given its slot -- each of which used to be closed in one frame,
        // which is a teleport.
        const float ex = px - f.x, ey = py - f.y, ez = pz - f.z;
        const float e = sqrtf(ex * ex + ey * ey + ez * ez);
        // -- A JUMP THIS BIG IS A PLACEMENT, NOT A STEP -----------------
        //
        // AND LEAVING IT OUT PUT THE WHOLE SWARM UNDERGROUND. A follower is
        // created with its ring seat (its radius and its phase) and NOT
        // with a position -- the old code assigned it one on its first
        // frame, so it simply appeared on the ring. Tracking at 3.2 m/s
        // instead means it has to FLY there from wherever the zeroed struct
        // left it, which is y = 0: sixty metres below the pine floor, taking
        // twenty seconds, for every fly, every time one is recycled.
        //
        // --clip-test measured it at -21.70 m above ground and ten thousand
        // frames under the lake, one build after the smoothing went in.
        //
        // kHouseflyOrbitM is 0.65 and the ring point moves at 1.2 m/s, so
        // two metres is far outside anything the orbit can do in a frame
        // and safely inside "this fly is not on its ring at all yet".
        if (!f.placed && e > kHouseflySnapM) {
            f.placed = true;
            f.x = px;
            f.y = py;
            f.z = pz;
            f.th = atan2f(-sinf(f.ph), cosf(f.ph)) + 3.14159265f;
            f.vx = f.vy = f.vz = 0.0f;
            f.frame = fmodf(f.frame + kHouseflyFps * dt, float(maxi(1, int(fly_.size()))));
            // -- AND THE WING SWEEP IS CLEARED WITH IT ------------------
            //
            // THIS BRANCH ADVANCED THE FRAME AND LEFT framePrev BEHIND,
            // and putFly builds the wings' MOTION VECTOR out of exactly
            // that pair: sweep = wingZ[frame] - wingZ[framePrev]. So every
            // seated fly published a delta measured against whatever frame
            // it happened to hold last -- on a recycled slot, against a
            // DIFFERENT FLY's wings.
            //
            // A wrong motion vector is not a wrong pixel, it is a smear:
            // Ray Reconstruction is told the wings travelled somewhere
            // they did not and drags them there. It is the same fault the
            // flyers' turn vector had, and it looks the same.
            //
            // framePrev = frame AFTER the advance, not before: this fly
            // was just TELEPORTED onto its ring, so the honest report for
            // the frame is that nothing moved. One still frame of wing is
            // invisible at 24 fps; a smear is not.
            f.framePrev = f.frame;
            continue;   // seated this frame; nothing to track toward
        }
        // A DART IS FAST: twice the tracking speed out and back
        f.placed = true;   // tracking from here on -- see Fly::placed
        // -- A DAMPED SPRING ON ITS OWN VELOCITY, critically damped, its
        //    speed still capped at the tracking speed (twice it in a dart).
        //    Acceleration is continuous, so it swings into and out of a
        //    dart and round a refused step instead of lurching.
        {
            const float w = kHouseflySpringW;
            const float ax = w * w * ex - 2.0f * w * f.vx;
            const float ay = w * w * ey - 2.0f * w * f.vy;
            const float az = w * w * ez - 2.0f * w * f.vz;
            f.vx += ax * dt, f.vy += ay * dt, f.vz += az * dt;
            const float vmax = kHouseflyTrackM * (f.dartT > 0.0f ? 2.0f : 1.0f);
            const float v = sqrtf(f.vx * f.vx + f.vy * f.vy + f.vz * f.vz);
            if (v > vmax) { const float s = vmax / v; f.vx *= s, f.vy *= s, f.vz *= s; }
        }
        // ...AND THE HEADING IS THE ORBIT'S TANGENT, EASED. It used to be
        // atan2 of the frame's own position delta, so anything that moved
        // the fly by an unusual amount -- including the two smoothings
        // above -- span the model as well. The tangent is what the fly is
        // actually doing and is continuous by construction.
        // FACING WHERE IT IS ACTUALLY GOING -- its own orbit runs either way
        // round and it darts, so the ring's tangent is no longer the answer.
        // (2026-09-30: from its VELOCITY, not the direction to a target
        //  that the zig-zag swings about -- that twitched the model round)
        const float hv = sqrtf(f.vx * f.vx + f.vz * f.vz);
        const float tth = (hv > 0.15f) ? atan2f(f.vx, f.vz) + 3.14159265f : f.th;
        float dth = tth - f.th;
        while (dth > 3.14159265f) dth -= 6.2831853f;
        while (dth < -3.14159265f) dth += 6.2831853f;
        f.th += dth * (1.0f - expf(-kHouseflyYawRate * dt));
        if (!flyTo(&f.x, &f.y, &f.z, f.x + f.vx * dt, f.y + f.vy * dt, f.z + f.vz * dt, kCritBodyR))
            f.vx *= 0.5f, f.vy *= 0.5f, f.vz *= 0.5f;   // refused: it loses its way, it does not bounce
        f.framePrev = f.frame;
        f.frame = fmodf(f.frame + kHouseflyFps * dt, float(maxi(1, int(fly_.size()))));
    }
}

void Critters::fillBugs(const Vec3 &player) {
    for (size_t i = 0; i < bugs_.size(); ++i) {
        Lbug &b = bugs_[i];
        if (b.live || bugHold_.held(int(i))) continue;   // see KillHold
        float sx = 0, sz = 0;
        int cx = 0, cz = 0;
        if (!claim(bugs_, bugHold_, kLbugCellM, kLbugSalt, player, uint8_t(kWoodGreen & ~kWoodSwamp), 0.0f, &sx, &sz, &cx,
                   &cz))
            break;
        b = Lbug{};
        b.live = true;
        b.cx = cx;
        b.cz = cz;
        b.x = sx;
        b.z = sz;
        b.y = flyFloor(sx, sz) + kLbugCruiseM;
        const float a = hashUnit(kLbugSalt, hashU32(uint32_t(cx), uint32_t(cz))) * 6.2831853f;
        b.vx = sinf(a);
        b.vz = cosf(a);
        b.ph = kCruise;
        b.t = kLbugTrySec;
    }
}

void Critters::stepBugs(float dt, const Vec3 &player) {
    for (size_t i = 0; i < bugs_.size(); ++i) {
        Lbug &b = bugs_[i];
        if (!b.live) continue;
        // -- HOW FAST THIS ONE IS LIVING -- see kLbugRateMul ------------
        //
        // HORIZONTAL, because the player's eye is over a metre above the
        // cruise lane and a 3D distance would hold a ladybug at your feet
        // outside its own near band.
        const float ldx = b.x - player.x, ldz = b.z - player.z;
        const float ld = sqrtf(ldx * ldx + ldz * ldz);
        const float u = (ld <= kLbugNearM)  ? 0.0f
                        : (ld >= kLbugFarM) ? 1.0f
                                            : (ld - kLbugNearM) / (kLbugFarM - kLbugNearM);
        const float ease = u * u * (3.0f - 2.0f * u);   // smoothstep, no step in the speed
        const float rate = kLbugRateMul + (1.0f - kLbugRateMul) * ease;
        // THE MOTION'S OWN dt. Everything below that MOVES the insect --
        // the flight, the drop, the wingbeat -- reads this one; the phase
        // clock below keeps the real dt, for the reason in the note.
        const float mdt = dt * rate;
        b.age += dt;
        b.t -= dt;
        ++lbugTicks_[b.ph];
        // THE ROCK'S TOP IS THE GROUND HERE, and saying that once at the
        // top of the tick settles both halves at once: the cruise line
        // rises over a boulder, and a descent aims at the boulder's top
        // instead of at terrain that is under three metres of stone. A
        // ladybug now lands ON the rock, which is also the right answer.
        const float g = flyFloor(b.x, b.z);
        if (b.ph == kCruise) {
            b.vx += (hashUnit(0xC1u, uint32_t(b.age * 41.0f) + uint32_t(i)) - 0.5f) * dt * 2.0f;
            b.vz += (hashUnit(0xC2u, uint32_t(b.age * 43.0f) + uint32_t(i)) - 0.5f) * dt * 2.0f;
            const float n = sqrtf(b.vx * b.vx + b.vz * b.vz);
            if (n > 1e-4f) { b.vx /= n; b.vz /= n; }
            const float bnx = b.x + b.vx * kLbugSpeed * mdt;
            const float bnz = b.z + b.vz * kLbugSpeed * mdt;
            // The altitude servo: it flies the butterfly's lane.
            const float bny = b.y + ((flyFloor(bnx, bnz) + kLbugCruiseM) - b.y) *
                                        mineF(1.0f, dt * 2.0f);
            if (!flyTo(&b.x, &b.y, &b.z, bnx, bny, bnz, kCritBodyR)) {
                const float a = b.vx;
                b.vx = b.vz;
                b.vz = -a;
            }
            if (b.t <= 0.0f) {
                b.t = kLbugTrySec;
                // ONLY DOWN A COLUMN PROVEN CLEAR, and from no higher than
                // kLbugDropMax. Anything else and it keeps flying.
                if ((b.y - g) < kLbugDropMax && !(wet_ && wet_(b.x, b.z)) &&
                    columnClear(b.x, b.z, g, b.y)) {
                    b.ph = kDown;
                    b.gy = g;
                    b.t = kLbugDropSec;   // ...and it gives up if it has not arrived
                }
            }
        } else if (b.ph == kDown) {
            b.y -= kLbugSpeed * 0.7f * mdt;
            if (b.y <= b.gy + 0.05f) {
                b.y = b.gy + 0.05f;
                b.ph = kSit;
                b.t = kLbugSitSec + hashUnit(0xD4u, uint32_t(i) * 17u) * kLbugSitJit;
            } else if (b.t <= 0.0f) {
                // Gave up on the way down -- back to the lane, and it may
                // try again on the short clock rather than the long one.
                b.ph = kCruise;
                b.t = kLbugTrySec;
            }
        } else {
            // Off again, and it owes the air kLbugFlySec before it may
            // start looking for the next landing.
            if (b.t <= 0.0f) { b.ph = kCruise; b.t = kLbugFlySec; }
        }
        // -- ...AND IT DOES NOT WAIT FOR THAT CLOCK IF YOU ARE ON TOP OF IT
        //
        // See kLbugScareM. Anything not already cruising drops what it is
        // doing and goes, heading straight away from the player -- a bug
        // that took off on its old bearing would half the time fly at you,
        // which does not read as being scared off.
        //
        // IT OWES THE AIR THE FULL kLbugFlySec, the same debt an ordinary
        // take-off carries, so it cannot bounce: land, flee, re-land beside
        // your other foot. Reusing that constant rather than inventing a
        // flee time is deliberate -- there is one answer in this file to
        // "how long before it may look for the ground again".
        if (b.ph != kCruise) {
            if (ld < kLbugScareM && !gLifeIgnoresPlayer) {
                // ldx/ldz are BUG MINUS PLAYER, so away from the player
                // is straight down them and no sign flip is wanted here.
                const float n = maxf(1e-4f, ld);
                b.vx = ldx / n;
                b.vz = ldz / n;
                b.ph = kCruise;
                b.t = kLbugFlySec;
            }
        }
        if (b.vx * b.vx + b.vz * b.vz > 1e-6f) b.th = atan2f(b.vx, b.vz) + 3.14159265f;
        // -- FRAME 0 IS THE ONE THAT LANDS (user 2026-09-14) -----------
        //
        // "frame 0 of the ladybug.vox file is the frame that lands on the
        // ground." It is the wings-SHUT pose, and it was already held while
        // the insect SAT -- v1 holds it there for the same reason ("or the
        // body twitches on the spot"). What it was not held through was the
        // DESCENT, which is the part you actually watch: the ladybug came
        // down mid-flap and snapped its wings closed on touchdown.
        //
        // So the rule is the simpler one, and it reads better than the one
        // it replaces: it flaps in the AIR. Everything else -- committing
        // to a column, falling down it, sitting on it -- is frame 0.
        b.frame = (b.ph == kCruise)
                      ? fmodf(b.frame + kLbugFps * mdt, float(maxi(1, int(lbug_.size()))))
                      : 0.0f;
    }
}

void Critters::fillFrogs(const Vec3 &player, const std::vector<Vec3> &banks) {
    if (banks.empty()) return;
    // HALF THE FROGS on the streamed map (user 2026-10-11: "decrease the frog count in half"): its
    // frogs fill the first half of the slots only (17 -> 8); the slot layout itself is unchanged
    const size_t slots = frogsOnly ? frogs_.size() / 2 : frogs_.size();
    for (size_t i = 0; i < slots; ++i) {
        Frog &f = frogs_[i];
        if (f.live || frogHold_.held(int(i))) continue;   // see KillHold
        const bool swampSlot = i >= size_t(kFrogCount);   // a swamp slot -- see kSwampFrogCount
        // EVERY FROG IS THE GROWN ONE (user 2026-09-30: "replace all frogs in
        // the world with the procedurally generated frog found in the
        // swamp") -- the birch and oak slots keep their own banks, and wear
        // froggen's frog and its hop, ribbet and tongue. The hand-made frog
        // only if the grown one failed to load.
        const bool gen = !genHop_.empty();
        if (gen ? genHop_.empty() : frogHop_.empty()) continue;
        // V2_FROG_LOG: why a bank was refused (far, birth, wet, wood, solid, crowd) -- a TEST knob
        static const bool kWhy = std::getenv("V2_FROG_LOG") != nullptr;
        static int why[6] = {}, whyTick = 0;
        if (kWhy && i == 0 && ++whyTick % 240 == 0) {
            std::printf("[frogs] refused: far %d birth %d wet %d wood %d solid %d crowd %d\n", why[0], why[1], why[2], why[3],
                        why[4], why[5]);
            for (int &w : why) w = 0;
        }
        for (const Vec3 &b : banks) {
            const float ex = b.x - player.x, ez = b.z - player.z;
            const float d2 = ex * ex + ez * ez;
            if (d2 > kFrogSpawnM * kFrogSpawnM) { ++why[0]; continue; }
            if (!birth_.mayAt(ex, ez)) { ++why[1]; continue; }
            if (frogHold_.within(b.x, b.z, kKillQuietM)) continue;
            if (wet_ && wet_(b.x, b.z)) { ++why[2]; continue; }   // ON the bank, never in it
            // BIRCH AND OAK (user 2026-09-17: "add the grass snake, frog, and
            // mouse to the oak forest"). This read `birchMix < 0.5`, which is
            // true everywhere in the oak band, so the frog was refused there --
            // see VoxelTerrain::woodBit. v1 agrees: its frog is BIO_OAKF, and
            // BIO_OAKF means EITHER broadleaf band.
            // BIRCH AND OAK, AND NOT THE BLOSSOM. kWoodBroad includes the
            // cherry band -- see kWoodBroadGreen -- so the frog was in it
            // by inclusion, on a shore under trees it has no business
            // under. "only the worm, pink bird, flamingos and pink
            // butterflies should be in the cherry forest."
            // ...AND THE SWAMP IS THE GROWN FROG'S ALONE (user 2026-09-30:
            // "the frog should only be in the swamp"): its slots take swamp
            // banks and nothing else, and this frog no longer takes those.
            if (birch_ && !frogsOnly) {   // (frogsOnly: any bank -- see frogsOnly)
                const uint8_t w = birch_(b.x, b.z);
                // ...AND THE TROPICS (user 2026-10-01: "add the green frog to the tropics
                // from the swamp") -- the red-eyed tree frog is a rainforest frog: its
                // slots take the tropics' banks (streams, the fishpond) as well
                if (swampSlot ? !(w & (kWoodSwamp | kWoodTropics)) : !(w & (kWoodBirch | kWoodOak))) { ++why[3]; continue; }
            }
            // ...AND NOT UP AGAINST A TRUNK. A bank spot is chosen from
            // the shoreline and the shoreline runs right past the trees on
            // it. The hop guard cannot help here -- it refuses a leap INTO
            // a trunk and a frog that was put in one has not leapt.
            if (inSolidBox(b.x, b.z, groundAt(b.x, b.z) + 0.02f,
                           groundAt(b.x, b.z) + kFrogTallM, kFrogBodyR))
                continue;
            // ...AND NOT ON TOP OF THE OTHER ONE. DES_WATER_APART: a bank
            // is a narrow thing and two frogs will find the same metre of it.
            bool crowd = false;
            for (const Frog &o : frogs_)
                if (o.live) {
                    const float dx = o.x - b.x, dz = o.z - b.z;
                    if (dx * dx + dz * dz < kFrogApartM * kFrogApartM) crowd = true;
                }
            if (crowd) continue;
            f = Frog{};
            f.live = true;
            f.gen = gen;
            f.x = f.bx = b.x;
            f.z = f.bz = b.z;
            f.y = groundAt(b.x, b.z);
            f.head = int(hashUnit(kFrogSalt, hashU32(uint32_t(b.x * 4.0f),
                                                    uint32_t(b.z * 4.0f))) * 4.0f) & 3;
            pickCycle(&f, uint32_t(i));
            break;
        }
    }
}

void Critters::stepFrogs(float dt) {
    for (size_t i = 0; i < frogs_.size(); ++i) {
        Frog &f = frogs_[i];
        if (!f.live) continue;
        f.age += dt;
        ++frogTicks_[f.cyc];
        const int n = cycleLen(f.cyc, f.gen);
        f.frame += kFrogFps * dt;
        const int fi = int(f.frame);

        // THE 90 DEGREES GOES IN AT THE TOP OF THE LEAP. The frog is
        // airborne on frame 8, so the pivot has nothing to scrape against
        // and it reads as the animal turning in the air.
        if (f.cyc == kRotate && !f.turned && fi >= kFrogTurnFrame) {
            f.head = (f.head + (f.turn > 0 ? 1 : 3)) & 3;
            f.turned = true;
        }
        if (fi >= n) {
            // The cycle is over: the travel it carried is now where the
            // frog stands, and the next one starts from there.
            f.bx = f.x;
            f.bz = f.z;
            pickCycle(&f, uint32_t(i));
            continue;
        }
        // ...AND THE TRAVEL IS THE TABLE. Only the hop carries the frog
        // forward; the rotate keeps its rise and lands on its own square.
        float up = 0.0f, fwd = 0.0f;
        // THE ASSET EDITOR'S BAKE, not a private table (2026-09-28): see
        // kFrogHopBake -- oy is the rise, oz the leap in the bake's "back".
        if (f.cyc == kHop || f.cyc == kRotate) {
            const int k = mini(kFrogHopFrames - 1, fi);
            up = float(kFrogHopBake[k].oy) * VOXEL_M;
            fwd = (f.cyc == kHop) ? -float(kFrogHopBake[k].oz) * VOXEL_M : 0.0f;
        }
        const float hx = float(kAntDir[f.head][0]), hz = float(kAntDir[f.head][1]);
        const float nx = f.bx + hx * fwd, nz = f.bz + hz * fwd;
        // A leap that would land in the lake is simply not taken: the frog
        // sits on the bank, which is the whole of what DES_WATER means.
        // A leap INTO A ROCK is refused by the same line and for the same
        // reason -- a hop is a whole cycle's travel replayed from f.bx, so
        // refusing it leaves the frog on its own square rather than part
        // way into the stone.
        const bool wetAt = wet_ && wet_(nx, nz);
        const float ng = groundAt(nx, nz);
        if (!wetAt && !inSolidBox(nx, nz, ng + 0.02f, ng + kFrogTallM, kFrogBodyR)) {
            f.x = nx;
            f.z = nz;
        }
        f.y = groundAt(f.x, f.z) + up;
        f.th = atan2f(hx, hz) + 3.14159265f;
    }
}

void Critters::recycleAnts(const Vec3 &p, float dt) {
    recycleRun(ants_, p, dt);
    // -- A KILLED LEADER IS SUCCEEDED (user 2026-09-29: "when killing the
    //    leader ant, all the other ants dissapear ... the ant second in
    //    line should take the lead") ------------------------------------
    //
    // killSlot empties the leader's slot outright, so no leader is LIVE.
    // The first follower in line takes over where it stands. A leader that
    // is merely FADING (its column left range) still takes the column with
    // it below -- that is recycling, not a death.
    bool anyLead = false;
    for (const Ant &a : ants_)
        if (a.live && a.lead < 0) anyLead = true;
    if (!anyLead) promoteAnt();
    // A column whose leader is fading out is a column walking a trail
    // nobody is extending, so the followers go with him.
    bool haveLead = false;
    for (const Ant &a : ants_)
        if (a.live && a.lead < 0 && a.dying < 0.0f) haveLead = true;
    if (!haveLead)
        for (Ant &a : ants_)
            if (a.live && a.lead >= 0 && a.dying < 0.0f) a.dying = 0.0f;
}

void Critters::promoteAnt() {
    int nl = -1;
    for (size_t i = 0; i < ants_.size(); ++i)
        if (ants_[i].live && ants_[i].lead >= 0 && ants_[i].dying < 0.0f) { nl = int(i); break; }
    if (nl < 0) return;
    Ant &a = ants_[size_t(nl)];
    // Its heading: the way the trail runs from its crumb to the next one
    // on, snapped to the four directions a leader walks.
    float dx = sinf(a.th - 3.14159265f), dz = cosf(a.th - 3.14159265f);
    float x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    if (crumbAt(kAntGap, &x0, &z0) && crumbAt(0.5f * kAntGap, &x1, &z1) &&
        (x1 - x0) * (x1 - x0) + (z1 - z0) * (z1 - z0) > 1e-6f) {
        dx = x1 - x0;
        dz = z1 - z0;
    }
    int best = 0;
    float bestDot = -1e30f;
    for (int h = 0; h < 4; ++h) {
        const float d = dx * float(kAntDir[h][0]) + dz * float(kAntDir[h][1]);
        if (d > bestDot) { bestDot = d; best = h; }
    }
    a.lead = -1;
    a.head = best;
    a.turnLock = 0.0f;
    a.whim = kAntWhim;
    a.th = atan2f(float(kAntDir[best][0]), float(kAntDir[best][1])) + 3.14159265f;
    const int cut = int(kAntGap / kAntCrumb + 0.5f);
    trailN_ = trailN_ > cut ? trailN_ - cut : 0;
    if (trailN_ > 0) {
        const int idx = ((trailN_ - 1) % kAntTrail + kAntTrail) % kAntTrail;
        trailLast_[0] = trail_[size_t(idx) * 2];
        trailLast_[1] = trail_[size_t(idx) * 2 + 1];
    } else {
        trailLast_[0] = a.x;
        trailLast_[1] = a.z;
    }
    for (Ant &f : ants_)
        if (f.live && f.lead >= 0) f.lead = nl;
}

void Critters::recycleFlies(const Vec3 &p, float dt) {
    recycleRun(flies_, p, dt);
    for (Fly &f : flies_)
        if (f.live && f.leadr >= 0 && f.dying < 0.0f &&
            (!flies_[size_t(f.leadr)].live || flies_[size_t(f.leadr)].dying >= 0.0f)) {
            f.dying = 0.0f;
            // ...AND IT TAKES THE ANCHOR WITH IT. The leader's slot is
            // zeroed when its fade ends, and a follower still fading would
            // then orbit the world origin -- a teleport under the old snap,
            // a dash across the map without it. It carries on as its own
            // leader, from where the bunch was, until its own fade is done.
            const Fly &L = flies_[size_t(f.leadr)];
            if (L.live) {
                f.ax = L.ax, f.ay = L.ay, f.az = L.az, f.ath = L.ath, f.hx = L.hx, f.hz = L.hz;
            } else {
                f.ax = f.x, f.ay = f.y, f.az = f.z, f.hx = f.x, f.hz = f.z;
            }
            f.leadr = -1;
        }
}

float Critters::flyFloor(float x, float z) const {
    float g = groundAt(x, z);
    // -- AND A LAKE HAS A TOP (user 2026-09-14: "a lady bug was caught
    //    swimming in water") -------------------------------------------
    //
    // `ground_` is the top of the SOLID column, which over a lake is the
    // BED. A ladybug holding its 1.4 m lane over that is 1.4 m above the
    // bottom of the lake -- under the surface of anything deeper than that,
    // which is most of one. It was not swimming; it was flying, at the
    // height it was told to.
    //
    // THE LANDING TEST WAS ALREADY RIGHT and that is what hid this: the
    // descent refuses a wet column (see kCruise below), so nothing ever
    // landed in water and the only way in was the cruise line itself.
    if (water_) {
        const float t = water_(x, z);
        if (t > g) g = t;
    }
    if (!solids_ || solids_->empty()) return g;
    return solidsFloor(solids_->data(), int(solids_->size()), x, z, VOXEL_M, g, kCritRiseM);
}

void Critters::place(World &world, int slot, const std::vector<Frame> &strip, const Body &b, int fi,
               float extraYaw, bool onGround, float zSweep) const {
    if (!b.live || strip.empty()) {
        world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
        return;
    }
    const Frame &fr = strip[size_t(maxi(0, mini(int(strip.size()) - 1, fi)))];
    const float k = fadeOf(b.dying);
    const float th = b.th + extraYaw;
    const float c = cosf(th) * k, s = sinf(th) * k;
    const float m[9] = {c, 0.0f, s, 0.0f, k, 0.0f, -s, 0.0f, c};
    const float hx = 0.5f * float(fr.sx) * VOXEL_M;
    const float hy = 0.5f * float(fr.sy) * VOXEL_M;
    const float hz = 0.5f * float(fr.sz) * VOXEL_M;
    const float ox = m[0] * hx + m[1] * hy + m[2] * hz;
    const float oy = m[3] * hx + m[4] * hy + m[5] * hz;
    const float oz = m[6] * hx + m[7] * hy + m[8] * hz;
    // THE ANIMAL, NOT ITS BOX -- the motion vector is anchored to the body,
    // never to the corner of the pose it happens to be wearing. See
    // World::place, and the third bird flicker that taught it.
    const float anchor[3] = {b.x, b.y, b.z};
    // THE WING'S OWN STEP, which no transform describes: the pose changed
    // underneath one that did not. flap.x is the step for the voxels one
    // bucket out from the middle -- the wings -- and flap.z is the model's
    // centre along its own X, which is what the tracer buckets against.
    // Times the fade, because the instance is drawn at that scale.
    const float sweep[3] = {zSweep * k, 0.0f, 0.5f * float(fr.sx) * VOXEL_M};
    const bool sweeping = zSweep != 0.0f;
    world.setFlyerInstance(slot, fr.model, m, b.x - ox, onGround ? b.y : (b.y - oy),
                           b.z - oz, sweeping ? sweep : nullptr, true, nullptr, anchor,
                           sweeping);
}

void Critters::loadStrip(World &world, const std::string &dir, int frames, const char *what,
                   std::vector<Frame> *out, const uint8_t *repaint,
                   int matchTol) {
    std::vector<VoxModel> mo;
    if (!voxLoadStrip(dir, frames, what, &mo)) return;   // says which frame, and why
    if (repaint)
        for (VoxModel &m : mo)
            for (auto &e : m.pal)
                if (e[0] == repaint[0] && e[1] == repaint[1] && e[2] == repaint[2]) {
                    e[0] = repaint[3];
                    e[1] = repaint[4];
                    e[2] = repaint[5];
                }
    adopt(world, mo, what, out, matchTol);
}

void Critters::loadShape(World &world, const std::string &path, int shape, const char *what,
                   std::vector<Frame> *out) {
    std::vector<uint8_t> raw;
    VoxScene sc;
    std::string err;
    if (!voxLoadScene(path, &raw, &sc, &err)) {
        std::fprintf(stderr, "v2: %s %s: %s -- skipped\n", what, path.c_str(), err.c_str());
        return;
    }
    std::vector<VoxModel> mo;
    for (const VoxScene::Piece &p : sc.pieces) {
        if (shape >= 0 && p.shape != shape) continue;
        VoxModel m;
        m.sx = p.sx;
        m.sy = p.sy;
        m.sz = p.sz;
        m.pal = sc.pal;
        m.m.assign(size_t(p.sx) * size_t(p.sy) * size_t(p.sz), 0);
        for (size_t q = 0; q + 4 <= p.voxelBytes; q += 4) {
            const int x = p.voxels[q], y = p.voxels[q + 1], z = p.voxels[q + 2];
            if (x < 0 || y < 0 || z < 0 || x >= p.sx || y >= p.sy || z >= p.sz) continue;
            m.m[size_t(x) + size_t(y) * size_t(p.sx) +
                size_t(z) * size_t(p.sx) * size_t(p.sy)] = p.voxels[q + 3];
        }
        mo.push_back(m);
    }
    if (mo.empty()) {
        std::fprintf(stderr, "v2: %s: no shape %d in %s -- skipped\n", what, shape,
                     path.c_str());
        return;
    }
    adopt(world, mo, what, out);
}

void Critters::adopt(World &world, const std::vector<VoxModel> &mo, const char *what,
               std::vector<Frame> *out, int matchTol) {
    for (const VoxModel &m : mo) {
        int sx = 0, sy = 0, sz = 0;
        const int id = world.addFlyerModel(m, what, &sx, &sy, &sz, true, matchTol);
        if (id < 0) { out->clear(); return; }
        Frame fr;
        fr.model = id;
        fr.sx = sx;
        fr.sy = sy;
        fr.sz = sz;
        // The mean Z of everything outside the middle column -- see
        // Frame::wingZ. Measured on the SOURCE model, which is the only
        // place the voxels are still readable.
        {
            double zs = 0.0;
            int n = 0;
            for (int z = 0; z < m.sz; ++z)
                for (int y = 0; y < m.sy; ++y)
                    for (int x = 0; x < m.sx; ++x) {
                        if (m.at(x, y, z) == 0) continue;
                        if (m.sx >= 3 && x == m.sx / 2) continue;   // the body
                        zs += double(z);
                        ++n;
                    }
            fr.wingZ = n > 0 ? float(zs / double(n)) : 0.0f;
        }
        out->push_back(fr);
    }
}

}  // namespace v2
