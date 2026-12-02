// ---------------------------------------------------------------------------
// birds.cpp -- the BODIES of Birds's longer methods.
//
// Declared in ai/birds.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "ai/birds.h"

namespace v2 {
// THE BIRDS IN THEIR OWN COLOURS (user 2026-11-30: "the birds colors are wrong"): grown at World::kLifeMatch (28) a
// bird's colours snapped to whatever the full palette already held within 28 -- its blues and reds a shade of something
// else. 1, as the user's own birds have always been: their colours exact, in the model's own table where the shared one
// is full (World::privateModelEntry)
static constexpr int kBirdMatch = 1;

bool Birds::init(World &world, const std::string &dir) {
    static const char *kNames[kBirdSpecies] = {"blue_bird", "robin", "cardinal", "pink_bird", "toucan",
                                              "scarlet_macaw", "blue_macaw", "green_macaw", "cockatoo", "hummingbird", "owl",
                                              "wren"};
    // WHERE THE WOOD IS, kept so tryPerch can ask which band a perch is in
    // -- it is handed trees and a player and has never needed the terrain
    // before. World outlives every population in it.
    terrain_ = &world.terrain;
    youngTree_.clear();   // no trees since the terrain went (2026-10-09): nothing to perch in

    // THE USER'S OWN BIRDS BY DEFAULT (user 2026-09-29: "bring back my song
    // birds. Add the landing mechanic to the song birds"): life/<name>/
    // rotate/00..10 perched and /flight/00..06 in the air, at 10 cm. The
    // grown ones (ai/songgen.h: blue jay, American robin, cardinal, pink
    // robin, in the same slots) load with V2_SONGBIRD_GEN=1 -- see
    // songgen::grown. The perch/take-off/land cycle is the same for both.
    const bool grown = songgen::grown();
    drawScale_ = grown ? songgen::voxelM() / VOXEL_M : 1.0f;
    // THE CARDINAL IS GROWN TOO (user 2026-10-10: "generate the cardinal like you generated
    // the humming bird. replace the current cardinal with the new one"): songgen's
    // kCardinal, as the hummingbird is -- see songgen::bird. V2_CARDINAL_RIG=1 brings
    // back the rigged one, V2_CARDINAL_HAND=1 the user's hand-made one.
    // ...AND THE HAND-MADE ONE IS BACK (user 2026-10-11: "import the hand crafted song birds
    // from v1.6. the cardinal, the robin, and the blue bird. replace the current cardinal with
    // the new one"): v1.6's own cardinal (life/cardinal/rotate + flight) by default again;
    // V2_CARDINAL_GEN=1 the grown one, V2_CARDINAL_RIG=1 the rigged one.
    const bool cardRig = std::getenv("V2_CARDINAL_RIG") != nullptr;
    const bool cardGrown = !cardRig && std::getenv("V2_CARDINAL_GEN") != nullptr;
    // THE HAND-MADE BIRDS TURN AS THE HUMMINGBIRD DOES (user 2026-10-11: "take the base song bird
    // frame (frame 0) and rotate it like you rotate the perched hummingbird"): rotate/00 alone,
    // turned by songgen::turnFrame; V2_BIRD_HAND_TURN=1 plays the hand-made 01..10 again
    // ...AND NOW THE USER'S OWN FRAMES AGAIN (user 2026-11-22: "when the bird is rotating on the tree perched... its not
    // playing through the correct animations.... double check this"): the hand-made rotate/00..10 is a HOP-TURN -- a crouch
    // (02-03), a spring up and the quarter turn (05), a crouch and settle -- and the stiff turn of frame 0 above played none of
    // it. The files play again by default, each frame held twice so the turn keeps the 10-11 half speed; V2_BIRD_SYNTH_TURN=1
    // brings back the turned frame 0
    static const bool kHandTurn = std::getenv("V2_BIRD_SYNTH_TURN") == nullptr;
    static const bool kHandSlow = kHandTurn && std::getenv("V2_BIRD_HAND_TURN") == nullptr;   // (that old switch: full speed)
    // THE SONGBIRDS ARE THE HUMMINGBIRD, REPAINTED (user 2026-10-11: "remove the song birds on the
    // field, use the hummingbird as the base, and recolor the humming bird to resemeble a cardinal, a
    // blue bird, and a robin"): the blue bird, robin and cardinal slots wear the grown hummingbird's
    // body in their own colours (songgen::bird's paintAs) -- perched at the songbirds' half-speed
    // turn, flying the songbirds' flight. V2_SONGBIRD_HAND=1 brings back the hand-made ones.
    // ...AND THE HAND-MADE ONES BY DEFAULT AGAIN (user 2026-11-18: "update earth.bat ... update the song birds" -- the asset
    // editor's songbirds are the user's own .vox blue bird, robin, cardinal and pink bird, life/<name>/rotate + flight):
    // V2_SONGBIRD_HUM=1 brings back the repainted hummingbirds
    static const bool kHandBirds = std::getenv("V2_SONGBIRD_HUM") == nullptr;
    for (int s = 0; s < kBirdSpecies; ++s) {
        const bool humPaint = s <= 2 && !kHandBirds && !grown && !(s == 2 && (cardGrown || cardRig));
        const bool gen = grown || tropicalBird(s) || s == kBirdOwl || (s == 2 && cardGrown) || humPaint;   // (the owl: grown only)
        // ...AT HALF THE SPEED (user 2026-10-11: "halve the rotation speed of the song birds"): the
        // turned birds' cycle is twice the frames at the same 24 fps -- the quarter turn over 0..10,
        // held 11..21 -- so the turn is half as fast and as smooth as before
        const bool turned = (!gen && !kHandTurn) || humPaint;
        const bool handSlow = !gen && kHandSlow;   // (the user's frames, each twice)
        const int nf = turned || handSlow ? kBirdSlowFrames : kBirdFrames;
        std::vector<VoxModel> frames;
        bool okFiles = true;
        for (int f = 0; f < nf && okFiles; ++f) {
            if (humPaint) {
                frames.push_back(songgen::perchFrameAs(songgen::kHummingbird, songgen::Kind(s), f, kBirdSlowFrames / 2 - 1));
                continue;
            }
            if (gen) { frames.push_back(songgen::perchFrame(songgen::Kind(s), f)); continue; }
            if (f > 0 && turned) { frames.push_back(songgen::turnFrame(frames[0], f, kBirdSlowFrames / 2 - 1)); continue; }
            char path[64];
            if (handSlow && (f & 1)) { frames.push_back(frames.back()); continue; }   // (held a second frame)
            std::snprintf(path, sizeof(path), "/%s/rotate/%02d.vox", kNames[s], handSlow ? f / 2 : f);
            VoxModel mo;
            std::string err;
            if (!voxLoad(dir + path, &mo, &err)) {
                std::fprintf(stderr, "v2: bird %s -- skipped\n", err.c_str());
                okFiles = false;
                break;
            }
            frames.push_back(std::move(mo));
        }
        if (!okFiles) continue;

        Species sp;
        sp.frames = nf;
        sp.liftDiv = nf / kBirdFrames;   // (the hop on the same share of the turn -- see kBirdLift)
        for (int f = 0; f < nf; ++f) {
            int sx = 0, sy = 0, sz = 0;
            const int m = world.addFlyerModel(frames[size_t(f)], std::string(kNames[s]), &sx,
                                              &sy, &sz, true, kBirdMatch);
            if (m < 0) { sp.model[0] = -1; break; }
            sp.model[f] = m;
            // -- THE FRAMES DO NOT SHARE A BOX, AND CANNOT ----------------
            //
            // This took the MAX of the three dimensions across the strip,
            // on the assumption the butterflies' rule held here too. It
            // does not, and the reason is the thing that makes these frames
            // work at all: they ARE a quarter turn, so the bird's footprint
            // TURNS WITH THEM. Measured on all three species --
            //
            //     frame 00   3 x 7 x 6
            //     frame 05   6 x 7 x 3
            //     frame 10   6 x 7 x 3
            //
            // -- x and z swap through the cycle, and the ink fills its box
            // exactly in every one. A butterfly's frames genuinely are one
            // box (5 x 6 x 4 throughout) because a wing beat is not a turn.
            //
            // Taking the max gave every frame a 6 x 7 x 6 half-box, so the
            // centring offset was 1.5 voxels wrong in x for the narrow
            // frames and 1.5 wrong in z for the others -- and in DIFFERENT
            // directions, so the bird shuffled 15 cm around its perch as it
            // played instead of turning on the spot. Each frame carries its
            // own box now and is centred on it.
            sp.bx[f] = sx;
            sp.by[f] = sy;
            sp.bz[f] = sz;
        }
        if (sp.model[0] < 0) continue;
        sp.drop = songgen::perchDrop(humPaint ? songgen::kHummingbird : songgen::Kind(s));   // a macaw's tail hangs below its perch
        // -- AND ITS FLIGHT: nine poses (songgen::airFrame), at the four
        //    re-sampled headings in the 1 cm build (see songgen::gridLock) --
        // -- ...OR, FOR THE HAND-MADE BIRD, ITS OWN SEVEN WINGBEATS: the
        //    flight strip the flock flies, 00..06 for the flap, with 02
        //    (wings level) as the glide and 03 (wings raised) as the flare
        //    -- measured off the files: the wingtip rows sit at z 3 and 4.
        if (!gen) {
            static const int kPick[songgen::kAirFrames] = {0, 1, 2, 3, 4, 5, 6, 2, 3};
            static_assert(songgen::kAirFrames == 9, "the glide and flare are frames 7 and 8");
            int fm[songgen::kFlightFrames];
            bool okAir = true;
            for (int f = 0; f < songgen::kFlightFrames && okAir; ++f) {
                char path[64];
                std::snprintf(path, sizeof(path), "/%s/flight/%02d.vox", kNames[s], f);
                VoxModel mo;
                std::string err;
                int ax = 0, ay = 0, az = 0;
                if (!voxLoad(dir + path, &mo, &err) ||
                    (fm[f] = world.addFlyerModel(mo, std::string(kNames[s]), &ax, &ay, &az, true, kBirdMatch)) < 0) {
                    okAir = false;
                    break;
                }
                sp.abx[0] = ax, sp.aby[0] = ay, sp.abz[0] = az;
            }
            if (okAir)
                for (int f = 0; f < songgen::kAirFrames; ++f) sp.air[0][f] = fm[kPick[f]];
            sp.airYaws = okAir ? 1 : 0;
        } else {
            const int yaws = songgen::gridLock() ? songgen::kGridYaws : 1;
            std::vector<std::future<VoxModel>> jobs;
            for (int q = 0; q < yaws; ++q)
                for (int f = 0; f < songgen::kAirFrames; ++f)
                    jobs.push_back(std::async(std::launch::async, [s, q, f, humPaint] {
                        return humPaint ? songgen::airFrameAs(songgen::kHummingbird, songgen::Kind(s), f, float(q) * 0.39269908f)
                                        : songgen::airFrame(songgen::Kind(s), f, float(q) * 0.39269908f);
                    }));
            bool okAir = true;
            for (int q = 0; q < yaws; ++q)
                for (int f = 0; f < songgen::kAirFrames; ++f) {
                    VoxModel mo = jobs[size_t(q * songgen::kAirFrames + f)].get();
                    if (!okAir) continue;
                    int ax = 0, ay = 0, az = 0;
                    const int am = world.addFlyerModel(mo, std::string(kNames[s]), &ax, &ay, &az, true, kBirdMatch);
                    if (am < 0) { okAir = false; continue; }
                    sp.air[q][f] = am;
                    sp.abx[q] = ax, sp.aby[q] = ay, sp.abz[q] = az;
                }
            sp.airYaws = okAir ? yaws : 0;
        }
        sp.ok = true;
        species_[s] = sp;
        ++loaded_;
        std::printf("  bird     %-10s %dx%dx%d..%dx%dx%d voxels, models %d..%d\n", kNames[s],
                    sp.bx[0], sp.by[0], sp.bz[0], sp.bx[kBirdFrames - 1],
                    sp.by[kBirdFrames - 1], sp.bz[kBirdFrames - 1], sp.model[0],
                    sp.model[kBirdFrames - 1]);
    }

    // -- THE USER'S FOUR PARROTS (user 2026-10-04: "redo the red macaw ...
    //    just use the raw files ... there are 4 parrots, all of them have
    //    their respective flying animations. I create another red macaw
    //    thats labeled base. this is the model that is used to perch and
    //    rotate on trees. create the other 3 parrots based off the red macaw.
    //    have them all on the field"): life/<name>, from source/wip/life/
    //    birds/parrot.vox by tools/import_parrots.py -- each one's own
    //    3-model wing cycle as its flight, and perched the "base" red
    //    macaw's way (15 frames, the hop's quarter turn in the art at 06 --
    //    ownHop), colours exact. Every earlier look -- Sketchfab, the scans,
    //    WildMesh's, a drawn one, the grown one on the backslash -- is gone;
    //    the grown parrots stay only as the fallback if the files are missing.
    for (int s = kBirdScarletMacaw; s <= kBirdCockatoo; ++s) {
        if (!species_[s].ok) continue;
        static const char *kDir[] = {"scarlet_macaw", "blue_macaw", "green_macaw", "cockatoo"};
        const char *nm = kDir[s - kBirdScarletMacaw];
        Species own;
        const bool okP = loadBakedBird(world, dir + "/" + nm, nm, &own, /*matchTol=*/1);
        if (okP) own.ownHop = true, species_[s] = own;
        std::printf("  bird     %-13s the user's own: %s\n", nm, okP ? "yes" : "MISSING -- the grown one");
    }
    // -- THE RIGGED CARDINAL (user 2026-10-10: "take the yellow cardinal and recolor it
    //    red ... then put the cardinal on the field. make it perch, fly, land, take off,
    //    etc." / "look to v1.6 for bird mechanics"): life/cardinal/rig, baked by
    //    tools/bake_cardinal.py from creativedploy's animated yellow cardinal --
    //    its perched idle with the quarter turn, one wing beat, the glide and its
    //    landing flare, for the same perch / take-off / cruise / landing cycle. The
    //    user's hand-made cardinal (life/cardinal/rotate) is the fallback, and
    //    V2_CARDINAL_HAND=1 keeps it.
    // ...REPLACED by the grown one (2026-10-10, see cardGrown above): only V2_CARDINAL_RIG=1
    if (species_[2].ok && cardRig) {
        Species rig;
        const bool okR = loadBakedBird(world, dir + "/cardinal/rig", "cardinal", &rig, /*matchTol=*/1);
        if (okR) rig.ownHop = true, species_[2] = rig;
        std::printf("  bird     cardinal      rigged: %s\n", okR ? "yes" : "MISSING -- the hand-made one");
    }
    world_ = &world;
    birdDir_ = dir;
    // -- THE USER'S OWN TOUCAN, THE ONLY ONE (user 2026-10-04: "load in the
    //    toucan model located C:/voxelbit/source/wip/life/birds ... replace
    //    the current toucan model with this, remove all the toucans off the
    //    [backslash] keybind. I only want this one now."): life/toucan/hand, from
    //    toucan.vox's "jump" (perched, turned a quarter at frame 6) and "fly"
    //    by tools/import_toucan.py. Its hop is in the art (ownHop). The grown
    //    one above is only the fallback if the files are missing; WildMesh's
    //    (life/toucan/wildmesh) is no longer loaded.
    if (species_[kBirdToucan].ok) {
        Species own;
        const bool okT = loadBakedBird(world, dir + "/toucan/hand", "toucan", &own, /*matchTol=*/1);
        if (okT) own.ownHop = true, species_[kBirdToucan] = own;
        std::printf("  bird     toucan        the user's own: %s\n", okT ? "yes" : "MISSING -- the grown one");
    }
    birds_.assign(size_t(kBirdSlots), Bird{});
    hold_.clear();
    ready_ = loaded_ > 0;
    if (ready_)
        std::printf("  birds    %d species x %d frames, %d perches\n", loaded_, kBirdFrames,
                    kBirdSlots);
    return ready_;
}

void Birds::update(float dt, const std::vector<Solid> &trees, const Vec3 &player) {
    if (!ready_) return;
    // 24 TICKS A SECOND -- see step's note in birds.h. At most 6 a frame, so a hitch catches up
    // without a pile of them (the bank drops what is left past that)
    tickAcc_ += std::max(dt, 0.0f);
    int ticks = 0;
    while (tickAcc_ >= kBirdTickS && ticks < 6) {
        step(kBirdTickS, trees, player);
        tickAcc_ -= kBirdTickS;
        ++ticks;
    }
    if (ticks == 6) tickAcc_ = std::min(tickAcc_, kBirdTickS);
}

void Birds::step(float dt, const std::vector<Solid> &trees, const Vec3 &player) {
    nowMs_ += double(dt) * 1000.0;
    const bool loud = startleT_ > 0.0f;
    startleT_ -= dt;
    // BEFORE any perch is taken -- see kBirthMinM.
    birth_.tick(dt, player.x, player.z);
    hold_.release(player.x, player.z, kBirdDropM);   // see KillHold

    for (size_t i = 0; i < birds_.size(); ++i) {
        Bird &b = birds_[i];
        // -------------------------------------------------------------
        // IT LETS GO ONLY ONCE IT HAS SOMEWHERE TO GO.
        //
        // This used to clear `live` and then call tryPerch, which gets six
        // attempts and is allowed to fail -- so on any frame where all six
        // missed, the bird was simply NOT DRAWN. Walking past a thin patch
        // of wood that failed intermittently is the reported flicker, and
        // it is a one-frame hole rather than anything DLSS did.
        //
        // Now the replacement is found FIRST, into a copy, and the bird is
        // moved only if it succeeded. A bird that wants to move and cannot
        // stays exactly where it is, which is always a better picture than
        // a gap.
        // -------------------------------------------------------------
        const float dx = b.p.x - player.x, dz = b.p.z - player.z;
        const float d2 = dx * dx + dz * dz;
        // ...OR AN OWL'S SLOT HOLDING THE WRONG BIRD FOR THE HOUR, out of the player's way (see owlSlot)
        const bool wrongHour = b.live && owls && species_[size_t(kBirdOwl)].ok && owlSlot(uint32_t(i)) &&
                               (b.species == kBirdOwl) != night && d2 > kOwlSwapM * kOwlSwapM;
        const bool tooFar = b.live && (d2 > kBirdDropM * kBirdDropM || wrongHour);
        // ...AND THE BRANCH HAS TO STILL BE THERE.
        //
        // A perch is a position, taken once and then held. When the tree
        // under it is felled the position does not stop being valid on its
        // own, so the bird sits in the air where the crown used to be. This
        // asks the same question tryPerch asked -- is there a solid column
        // here, at about this height -- of whatever trees exist NOW, and
        // lets go if the answer has changed. A bird that lets go is not
        // deleted: the loop below re-perches it on the next tree it can
        // find, which is what a startled bird does anyway.
        // ...AND THE BRANCH TEST ONLY RUNS WHERE WE HAVE THE DATA.
        //
        // `trees` is gathered to kBirdKeepM and refreshed twice a second,
        // so a bird beyond that radius -- or one that has only just
        // crossed into it -- is ABSENT from the list for reasons that have
        // nothing to do with its tree. Judging it there is how a perfectly
        // good perch was condemned. The drop radius is well inside the
        // gather precisely so this question is always answerable for a
        // bird that is still live.
        const bool lost = b.live && d2 < kBirdDropM * kBirdDropM && !stillPerched(b, trees);

        // -------------------------------------------------------------
        // ...AND NONE OF THAT APPLIES TO THE ONE ON THE EDITOR'S DECK.
        //
        // IT HAD STOPPED BEING DRAWN AT ALL. stageOne PLACES a bird rather
        // than perching it -- there are no trees on the stage, which is the
        // whole point of the stage -- so the branch test above asks "is
        // there still a crown under this bird" of an empty list, gets no,
        // condemns it, fails to re-perch it and clears `live` on the FIRST
        // TICK after [I]. The deck has been empty ever since that test
        // landed, and silently: a bird that is never drawn prints nothing.
        //
        // A staged bird is exempt because the premise is different. The
        // test exists so a bird does not hang in the air where a felled
        // crown used to be (NOTHING FLOATS); this one is standing on a
        // floor, put there by hand, in a place with nothing to fell.
        // -------------------------------------------------------------
        if (b.staged) {
            if (b.live) tick(&b);
            continue;
        }
        // A KILLED ONE IS NOT RE-PERCHED until you have left -- KillHold.
        if (!b.live && hold_.held(int(i))) continue;

        // -- IN THE AIR: it flies until it lands or is gone ----------------
        if (b.live && b.mode != kPerched) {
            flyTick(&b, dt, trees, player, uint32_t(i));
            continue;
        }
        // -- ...OR IT LEAVES (user 2026-09-29: "if the player is too close
        //    to a perched song bird, it should take off and fly away") -----
        // Startled inside kScareM of you; otherwise now and then of its own
        // accord; and when its tree is felled under it.
        if (b.live && !tooFar) {
            if (b.leaveT < 0.0f) b.leaveT = 25.0f + 70.0f * hashUnit(0xB1D5u + uint32_t(i), uint32_t(nowMs_));
            b.leaveT -= dt;
            const float py = b.p.y - player.y;
            const bool scared = !gLifeIgnoresPlayer && d2 < kScareM * kScareM && py < 12.0f && py > -3.0f;
            const bool restless = b.leaveT <= 0.0f;
            // ...or a gunshot / a falling tree near it (see startle)
            const Vec3 fromLoud = b.p - startleAt_;
            const bool flushed = loud && dot(fromLoud, fromLoud) < startleR_ * startleR_;
            if (scared || restless || lost || flushed) {
                if (scared || flushed) ++scared_;
                takeOff(&b, trees, flushed && !scared ? startleAt_ : player, uint32_t(i), scared || flushed);
                continue;
            }
        }

        if (!b.live || tooFar || lost) {
            Bird cand = b;
            cand.live = false;
            // -- A BIRD BEING BORN IS FLOORED. A BIRD MOVING HOUSE IS NOT --
            //
            // `lost` means the crown it was sitting in has just been felled,
            // and that is not a spawn -- the bird is already in the world,
            // you are watching it, and you are the one who took the tree
            // down. It has to be allowed the nearest branch there is.
            //
            // Everything else here IS a birth (an empty slot) or a recycle
            // from beyond a hundred metres, and neither of those may land
            // inside the floor. See kBirthMinM.
            tryPerch(&cand, trees, player, uint32_t(i), lost && b.live);
            if (cand.live) {
                b = cand;
            } else if (lost) {
                // Its tree really has gone and there is nowhere else: a
                // bird sitting in the air where a crown used to be is the
                // one case worth a gap. NOTHING FLOATS applies to birds.
                b.live = false;
            }
        }
        if (b.live) tick(&b);
    }
    // V2_BIRD_STATS: how many are perched / taking off / cruising / landing,
    // once a second -- a TEST knob, so a headless run can watch the cycle.
    static const bool kStats = std::getenv("V2_BIRD_STATS") != nullptr;
    if (kStats && int(nowMs_ / 1000.0) != int((nowMs_ - double(dt) * 1000.0) / 1000.0)) {
        int n[4] = {0, 0, 0, 0}, withDest = 0;
        float nearest = 1e9f;
        for (const Bird &b : birds_) {
            if (b.live && b.mode >= 0 && b.mode < 4) ++n[b.mode];
            if (b.live && b.mode != kPerched && b.hasDest) {
                ++withDest;
                const Vec3 d = b.dest - b.p;
                nearest = minf(nearest, std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z));
            }
        }
        std::printf("[birds] flying with a perch to go to: %d, nearest %.1f m from it\n", withDest, nearest);
        std::printf("[birds] perched %d  take-off %d  cruise %d  landing %d  (landed so far %d)\n", n[0], n[1],
                    n[2], n[3], landed_);
        if (scared_) std::printf("[birds] startled by you so far: %d" "%c", scared_, 10);
        int c[4] = {0, 0, 0, 0};   // ...the cardinals alone (species 2)
        for (const Bird &b : birds_)
            if (b.live && b.species == 2 && b.mode >= 0 && b.mode < 4) ++c[b.mode];
        std::printf("[birds] cardinals: perched %d  take-off %d  cruise %d  landing %d\n", c[0], c[1], c[2], c[3]);
    }
}

void Birds::publish(World &world) const {
    if (!ready_) return;
    for (int i = 0; i < kBirdSlots; ++i) {
        const int slot = kButterflySlots + i;
        const Bird &b = birds_[size_t(i)];
        const Species &sp = species_[size_t(b.species)];
        if (!b.live || !sp.ok) {
            world.setFlyerInstance(slot, 0, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
            continue;
        }
        if (b.mode != kPerched && sp.airYaws) {   // in the air -- see flyTick
            putAir(world, slot, b);
            continue;
        }

        // Both are worked out in tick(), which is also where the turn
        // BETWEEN frames is measured -- see there. They moved out of this
        // function because publish is const and the step needs to remember
        // which frame was shown last.
        const int fiClock = b.fi;
        const int q = b.q;
        // THE TOUCAN READS THE DECK'S BAKE (bunnies.h kToucanPerchBake, see
        // setToucanBake): the slot's src plays, ox/oy/oz move it in the
        // bird's own frame and yaw/pitch turn it -- the deck's arithmetic
        // (Bunnies::poseOf: the heading, then yaw after pitch; the offsets
        // through the heading alone).
        const int *bk = (b.species == kBirdToucan && toucanBakeN_ == sp.frames && fiClock < toucanBakeN_)
                            ? toucanBake_[fiClock] : nullptr;
        const int fi = bk ? mini(sp.frames - 1, maxi(0, bk[0])) : mini(sp.frames - 1, fiClock);

        // -- TRIED AND REVERTED: A SWEPT TURN (2026-09-14) ---------------
        //
        // Asked for as "rotate it 90 degrees off the grid for 90 degree
        // turns, this will smooth the movement out", built, measured, and
        // taken back out the same day on sight of it.
        //
        // It worked as arithmetic: the drawn angle became a continuous
        // function of the clock and the instance carried the difference,
        //
        //     instance = th(t) + fi * (pi/2)/11
        //
        // the second term cancelling the rotation baked into the frame on
        // show. Measured at 60 fps that took the worst step from 8.18
        // degrees to 2.05 and moved the bird on every frame instead of one
        // in four, at the same rate and through the same poses.
        //
        // IT STILL LOOKED WRONG, and the likely reason is worth leaving
        // here: the eleven frames are not only a rotation. Sweeping the
        // instance underneath them turns the BODY continuously while the
        // pose it is wearing still steps, so the bird reads as an animal
        // being rotated rather than one turning itself. The stepping is
        // what makes it a bird looking about.
        //
        // If it is ever wanted again the change is four lines -- this angle,
        // the two fields on Bird and tick() -- and tests/bird_turn_test.cpp
        // in the history has the measurement.
        // -- QUARTER TURNS ONLY, SO IT SITS ON THE LATTICE ---------------
        //
        // This carried a continuous per-perch bearing, hashed anywhere in
        // the circle, and that is what put the birds off the grid: a voxel
        // model turned 37 degrees has no voxel face parallel to any world
        // voxel face, so it reads as a smooth object dropped into a blocky
        // wood -- and its shadow and its edges alias against everything
        // around it.
        //
        // The JS engine only ever turns one of these by a quarter, and says
        // so: "GRID-ALIGNED 4-way spin = the editor's edRotVox(-spin)". So
        // the perch's own facing is one of four, not one of infinity, and
        // it is ADDED to the animation's quarter -- the flock still faces
        // four different ways, and every one of them is square to the
        // world.
        // THE TURN ALONE, with no per-perch facing added to it. There was
        // one, and the JS engine has none -- its whole rotation is `q`. The
        // variety comes from the PHASE instead: two birds a random offset
        // apart in a 733 ms cycle are at different frames AND different
        // quarters at any instant, which is the same four-way spread
        // without a second source of truth about which way a bird faces.
        const float ang = float(q) * 1.5707963f;
        const float k = drawScale_;   // the generated bird's voxel over VOXEL_M -- see init
        // exact quarter turns on the grid (cosf(pi/2) is not 0 -- see songgen::gridLock)
        const bool exactQ = songgen::gridLock();
        const float c = (exactQ ? std::round(cosf(ang)) : cosf(ang)) * k,
                    s = (exactQ ? std::round(sinf(ang)) : sinf(ang)) * k;
        // NO VOXEL_M IN HERE, and that is the difference between a bird and
        // a bird a tenth of its size. A FLYER model is meshed at VOXEL_M --
        // see addFlyerModel -- so its object space is ALREADY metres and the
        // instance transform is a pure turn. That is not true of the drops
        // and the held item, whose matrices do carry the voxel scale, and
        // copying one of those is how the scale got applied twice.
        // setFlyerInstance says so over itself; the butterflies build the
        // same rotation with a fade in place of this 1.
        float m[9] = {c, 0.0f, s, 0.0f, k, 0.0f, -s, 0.0f, c};
        float bkD[3] = {0.0f, 0.0f, 0.0f};   // the bake's offset, world metres
        if (bk) {
            const float H[9] = {m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8]};
            const auto quarter = [](int qq, bool yaw, float *r) {
                const int kq = ((qq % 4) + 4) % 4;
                const float qc = kq == 0 ? 1.0f : kq == 2 ? -1.0f : 0.0f, qs = kq == 1 ? 1.0f : kq == 3 ? -1.0f : 0.0f;
                const float y[9] = {qc, 0, qs, 0, 1, 0, -qs, 0, qc}, x[9] = {1, 0, 0, 0, qc, -qs, 0, qs, qc};
                for (int i = 0; i < 9; ++i) r[i] = yaw ? y[i] : x[i];
            };
            const auto mul = [](const float *a, const float *bb, float *o) {
                for (int r = 0; r < 3; ++r)
                    for (int cc = 0; cc < 3; ++cc)
                        o[r * 3 + cc] = a[r * 3] * bb[cc] + a[r * 3 + 1] * bb[3 + cc] + a[r * 3 + 2] * bb[6 + cc];
            };
            float qy[9], qp[9], qq[9];
            quarter(bk[4], true, qy);
            quarter(bk[5], false, qp);
            mul(qy, qp, qq);   // pitch first, then yaw
            mul(H, qq, m);
            const float d[3] = {float(bk[1]) * VOXEL_M, float(bk[2]) * VOXEL_M, float(bk[3]) * VOXEL_M};
            for (int r = 0; r < 3; ++r) bkD[r] = H[r * 3] * d[0] + H[r * 3 + 1] * d[1] + H[r * 3 + 2] * d[2];
        }

        // The mesh runs from its own corner and `p` is the middle of the
        // bird, so the translation is the centre less the half-box carried
        // through the turn -- the same correction the drops and the
        // butterflies make, and for the same reason.
        // THIS FRAME'S OWN BOX, not the strip's -- see the note in init.
        //
        // HALVED AS AN INTEGER, which is the JS engine's `rv.sx >> 1` and
        // not a rounding of 0.5 * sx. It matters twice over: it is what
        // that engine centres on, so the two agree; and it keeps the corner
        // ON THE LATTICE for every frame, odd dimensions included, which
        // the float half could not -- a 3-wide box has its float centre on
        // a half voxel and put the model half a voxel off the grid.
        // ...EXCEPT A BIRD WHOSE TURN IS IN ITS OWN ART (ownHop, the user's
        // toucan, 2026-10-04: "keep the blue feet steady between the last
        // frame and the first frame"). Its frames share one ODD grid with the
        // feet in the middle voxel, and the art turns about that voxel's
        // CENTRE; each new cycle the instance turns a quarter more, and about
        // the integer half-box -- a voxel CORNER -- that put the feet a voxel
        // off at every wrap from frame 14 to frame 0. So it turns about the
        // exact centre, and its perch moves half a voxel (pc below) to keep
        // the model's corner on the lattice.
        const float pc = sp.ownHop ? 0.5f * VOXEL_M : 0.0f;
        const float cx = sp.ownHop ? 0.5f * float(sp.bx[fi]) * VOXEL_M : float(sp.bx[fi] >> 1) * VOXEL_M;
        const float cy = float(sp.by[fi] >> 1) * VOXEL_M;
        const float cz = sp.ownHop ? 0.5f * float(sp.bz[fi]) * VOXEL_M : float(sp.bz[fi] >> 1) * VOXEL_M;
        const float ox = m[0] * cx + m[1] * cy + m[2] * cz;
        const float oy = m[3] * cx + m[4] * cy + m[5] * cz;
        const float oz = m[6] * cx + m[7] * cy + m[8] * cz;

        // NO FLAP CHANNEL, and it is a judgement rather than an oversight.
        // That channel exists for a butterfly's wing, which SWAPS GRID
        // between poses and moves several voxels in one step while the
        // instance stands still. A bird's pose change is a rotation of the
        // whole body by 90/11 = 8.2 degrees, an eighth of what a wing does
        // and about its own axis, so the body's own transform already
        // describes nearly all of it. If it ever ghosts under Ray
        // Reconstruction the answer is an angular channel beside `flap`,
        // not a fudge here.
        // AND THE CORNER LANDS ON A VOXEL, not the centre. It is the
        // TRANSLATION that decides whether the model's lattice agrees with
        // the world's, and snapping the centre would not do it: a model an
        // odd number of voxels wide has its centre on a half voxel, so a
        // snapped centre puts every face half a voxel out. Snapping here,
        // after the half-box has been taken off, is the only place that
        // makes the two grids coincide -- which is the whole of what
        // "aligned to the grid" buys.
        //
        // Exact for a quarter turn: with ang a multiple of 90 degrees the
        // rotated half-box is itself a whole or half number of voxels, so
        // this moves the bird by at most half a voxel and never fights the
        // rotation.
        // EXACT, and the snap happens ONCE at the perch instead of here.
        //
        // Rounding the corner per frame looked right and cannot be: the
        // boxes alternate 3 and 6 voxels wide through the cycle, so two
        // frames whose CENTRES coincide have corners 1.5 voxels apart --
        // not a lattice offset. Snapping each would put one of them half a
        // voxel out and hand back a 5 cm wobble, which is the very thing
        // being fixed, just smaller.
        //
        // So the PERCH is snapped when it is chosen (see tryPerch) and the
        // half-box comes off exactly. The bird sits on the lattice, every
        // frame is centred on the same point, and a frame with an odd
        // dimension lands on a half voxel -- which is invisible, because
        // its faces are still square to the world.
        // -- THE FEET ON THE BRANCH, EXCEPT WHERE THE TABLE SAYS OTHERWISE
        //
        // b.p.y is the PERCH, so the y corner is it directly plus this
        // frame's lift -- nine frames stand on it and two are a voxel over
        // it. See kBirdLift.
        //
        // Deriving y from a CENTRE was the earlier bug and is worth keeping
        // written down: the frames are 6, 7 and 8 voxels tall across the
        // cycle, so a centre-based corner made a short frame rise and a
        // tall one SINK, which is neither the perch nor the hop -- it was
        // the model's own height leaking into its position.
        //
        // Only y is pinned. x and z still come off the centre, or the turn
        // would swing the bird round its corner instead of its middle.
        // -- AND THE TURN ITSELF, WHICH NO TRANSFORM OF IT DESCRIBES ------
        //
        // The rotation is in the ART: the instance stands perfectly still
        // while the surface turns 8.2 degrees under it, so a motion vector
        // derived from the transform says "did not move" about a bird that
        // did -- which is what was blurring them. The axis is the bird.s own
        // vertical through its perch. See V6Instance::flapPad.
        //
        // IT IS PUBLISHED ON EVERY FRAME AND dth IS ZERO ON MOST OF THEM,
        // which is fine and is handled where both fields are written:
        // setFlyerInstance drops the whole channel when the angle is zero.
        // It did not, once, and three frames in four of every perched bird
        // reported a vertical motion vector the size of its own altitude --
        // see the note there before changing either side of this.
        const float spin[4] = {b.p.x + pc, b.p.y, b.p.z + pc, b.dth};
        // (a bird whose hop is in its own art -- the user's toucan -- takes none)
        const int li = fi / maxi(1, sp.liftDiv);   // (a slowed turn: the hop on the same share of it)
        const float lift = (sp.ownHop || li >= kBirdFrames) ? 0.0f : float(kBirdLift[li]) * VOXEL_M;
        // -- AND THE MOTION VECTOR IS MEASURED AT THE PERCH ---------------
        //
        // THE FLICKER THAT SURVIVED ROUND 2, and it was never in this file:
        // it was in what place() measured. prevOffset is the travel of the
        // model's BOUNDING-BOX CENTRE, and these eleven frames are a
        // quarter turn, so the box turns with them -- 3 x 7 x 6 voxels on
        // frame 00 against 6 x 7 x 3 on frame 05. The translation above
        // takes the box off so the BODY stays put; place() then put half of
        // a box that had just changed size back on.
        //
        // MEASURED over one full revolution of the real art, on all three
        // species, with the real publish arithmetic and a bird that does
        // not move: the box centre reports a WORST STEP OF 0.150 m and a
        // mean of 0.044 m, on every one of the 43 pose steps. Fifteen times
        // a second, about a bird sitting still.
        //
        // That is several pixels of motion vector on a bird at twenty
        // metres, aimed at the sky behind it. Reported as "the perched song
        // birds are flickering ... when I put DLSS on with no upscale the
        // flickering goes away", and that is the shape of a bad vector
        // rather than of a bad denoiser: at DLAA every output pixel has a
        // sample of its own this frame and the wrong history is outvoted;
        // at Balanced 42% of them do not and the history IS the answer.
        //
        // The perch is a point fixed to the bird -- it is chosen once and
        // snapped to the lattice (see tryPerch) -- so anchoring here
        // reports exactly zero for a sitting bird, which is the truth. The
        // turn inside the art is already described, separately and exactly,
        // by `spin`.
        //
        // WITH THE HOP IN IT, WHICH IS THE ONE THING THE BOX CENTRE GOT
        // RIGHT. Two of the eleven frames stand a voxel higher (kBirdLift),
        // and that is a real 10 cm of the whole bird -- anchoring at the
        // bare perch would report zero for it and smear the hop instead.
        // The perch plus this frame's lift is the bird's own foot, which is
        // exactly what moves and all that moves.
        const float anchor[3] = {b.p.x + pc + bkD[0], b.p.y + lift + bkD[1], b.p.z + pc + bkD[2]};
        // THE 1 cm BIRD ON THE GRID: a quarter turn already, and the
        // translation snapped to whole cells -- see songgen::gridLock
        const bool lock = songgen::gridLock();
        const float tx = lock ? songgen::snapGrid(b.p.x - ox) : b.p.x + pc - ox + bkD[0];
        const float ty = lock ? songgen::snapGrid(b.p.y + lift - sp.drop) : b.p.y + lift - sp.drop + bkD[1];
        const float tz = lock ? songgen::snapGrid(b.p.z - oz) : b.p.z + pc - oz + bkD[2];
        world.setFlyerInstance(slot, sp.model[fi], m, tx, ty, tz, nullptr, true, spin, anchor);
    }
    // AND THE BAND IS FLUSHED AFTER THIS HALF OF IT IS WRITTEN, not before.
    // The butterflies flush at the end of their own publish, and they run
    // first -- so without this the birds wrote 48 instance records that the
    // structure was never told about, and 27 perched songbirds changed
    // exactly zero pixels. Flushing twice is free: the second call finds
    // the dirty range already covered and does nothing.
    world.flushFlyerInstances();
}

void Birds::takeOff(Bird *b, const std::vector<Solid> &trees, const Vec3 &player, uint32_t salt, bool scared) {
    if (!species_[size_t(b->species)].airYaws) {   // no flight poses: the old re-perch
        b->leaveT = 30.0f;
        return;
    }
    // which way: away from you when you startled it, else anywhere
    float ax = b->p.x - player.x, az = b->p.z - player.z;
    const float al = std::sqrt(ax * ax + az * az);
    if (!scared || al < 0.1f) {
        const float a = hashUnit(0x7A4Eu + salt, uint32_t(nowMs_)) * 6.2831853f;
        ax = std::cos(a), az = std::sin(a);
    } else {
        ax /= al, az /= al;
    }
    b->away = Vec3(ax, 0.0f, az);
    // A NEW PERCH, searched round a point 25 m out that way (tryPerch looks
    // round its `player` argument), never its own tree, never close to you
    // -- ...ASKED EIGHT TIMES. One tryPerch rolls twenty trees out of the
    //    whole 115 m gather and keeps only those near `centre`, so a single
    //    call found a perch for one bird in five and the rest flew off for
    //    good (V2_BIRD_STATS: 1-4 of ~20 flying birds had somewhere to go).
    //    A take-off is rare; eight searches cost nothing.
    const Vec3 centre(b->p.x + ax * 25.0f, player.y, b->p.z + az * 25.0f);
    seekPerch(b, trees, centre, player, salt);
    b->onGround = false;
    b->mode = kTakeoff;
    if (scared && flushes_.size() < 64) flushes_.push_back(b->p);   // (its wings -- takeFlushes)
    b->modeT = 0.0f;
    b->seekT = 1.0f;
    b->clk = hashUnit(0x3C1Au + salt, uint32_t(nowMs_)) * 3.0f;
    // MOMENTUM: it leaves the branch slowly and builds speed (see flyTick)
    b->spd = 2.0f;
    b->v = Vec3(ax * 1.2f, 1.6f, az * 1.2f);
    b->th = std::atan2(ax, az);
    b->dth = 0.0f;
}

bool Birds::seekPerch(Bird *b, const std::vector<Solid> &trees, const Vec3 &centre, const Vec3 &player, uint32_t salt) {
    b->hasDest = false;
    Bird cand = *b;
    for (int t = 0; t < 8 && !b->hasDest; ++t) {
        cand = *b;
        cand.live = false;
        tryPerch(&cand, trees, centre, salt * 8u + uint32_t(t) + 0x51u + uint32_t(b->modeT * 10.0f) * 131u, /*displaced=*/true);
        const float tdx = cand.tx - b->tx, tdz = cand.tz - b->tz;
        const float cpx = cand.p.x - player.x, cpz = cand.p.z - player.z;
        // ...AND IN ITS OWN KIND OF WOOD (user 2026-10-02: "get rid of the songbirds
        // from the tropics"): a songbird flushed at the tropics' edge landed in a
        // palm as a songbird, since a landing keeps the bird and only takes the
        // perch -- so a perch that would deal the other kind is no perch for it
        b->hasDest = cand.live && tdx * tdx + tdz * tdz > kBirdOneTreeM * kBirdOneTreeM &&
                     cpx * cpx + cpz * cpz > 12.0f * 12.0f && tropicalBird(cand.species) == tropicalBird(b->species);
    }
    if (b->hasDest) {
        b->dest = cand.p;
        b->dtx = cand.tx, b->dtz = cand.tz;
        b->destGround = cand.onGround;
    }
    return b->hasDest;
}

void Birds::flyTick(Bird *b, float dt, const std::vector<Solid> &trees, const Vec3 &player, uint32_t salt) {
    b->modeT += dt;
    b->clk += dt;
    const float pdx = b->p.x - player.x, pdz = b->p.z - player.z;
    const float pd2 = pdx * pdx + pdz * pdz;
    // -- IT NEVER VANISHES IN FRONT OF YOU (user 2026-10-02: "I see birds in the
    //    sky dissapear in the tropics. I saw the parrot and toucan dissapear") --
    // A take-off that found no perch used to fly away for 14 s and then simply
    // stop existing, wherever it was -- in the tropics, where the search turns
    // down more perches, in plain sight. Now it keeps looking for somewhere to
    // land as it flies (a second at a time, round a point ahead of it), and is
    // let go only far off: past the band's reach, or homeless for 30 s and 70 m away.
    if (pd2 > kBirdDropM * kBirdDropM || (!b->hasDest && b->modeT > 30.0f && pd2 > 70.0f * 70.0f)) {
        b->live = false;
        b->mode = kPerched;
        return;
    }
    if (!b->hasDest && b->mode == kCruise) {
        b->seekT -= dt;
        if (b->seekT <= 0.0f) {
            b->seekT = 1.0f;
            const Vec3 ahead(b->p.x + b->v.x * 3.0f, player.y, b->p.z + b->v.z * 3.0f);
            seekPerch(b, trees, ahead, player, salt);
        }
    }
    // THE TROPICS' BIRDS FLY HALF AGAIN AS FAST (user 2026-10-02: "increase the speed
    // of the parrots/toucan by 50%"); the songbirds keep their 7 m/s
    const float cruise = kCruiseMps * (tropicalBird(b->species) ? 1.5f : 1.0f);
    // where it is heading
    Vec3 aim;
    float speed = cruise;
    float dist = 1e9f;
    if (b->hasDest) {
        const Vec3 d = b->dest - b->p;
        const float hd = std::sqrt(d.x * d.x + d.z * d.z);
        dist = std::sqrt(hd * hd + d.y * d.y);
        if (b->mode == kCruise && dist < kLandM) b->mode = kLanding, b->modeT = 0.0f;
        aim = (b->mode == kLanding) ? b->dest + Vec3(0.0f, 0.15f, 0.0f)
                                    : b->dest + Vec3(0.0f, 1.0f + minf(3.0f, hd * 0.12f), 0.0f);
        // THE BRAKE: no faster than it can still stop in -- so it slows into a
        // landing over the last metres instead of arriving at full speed
        speed = minf(cruise, maxf(0.7f, std::sqrt(2.0f * kBirdDecel * maxf(0.0f, dist - 0.25f))));
    } else {
        aim = b->p + b->away * 30.0f + Vec3(0.0f, 8.0f, 0.0f);
    }
    if (b->mode == kTakeoff && b->modeT > 0.5f) b->mode = kCruise, b->modeT = 0.0f;
    // -- MOMENTUM (user 2026-10-02: "they should speed up and slow down with
    //    momentum") -- the SPEED moves toward what it wants at an acceleration
    //    (beating up to speed off the branch, braking into a landing); the
    //    HEADING turns toward the aim, harder when landing
    // (a hummingbird never glides: its wings are a blur the whole way)
    const bool hummer = b->species == kBirdHummingbird;
    const bool glide = !hummer && b->mode == kCruise && std::fmod(b->clk, kGlideCycle) > kGlideCycle * (1.0f - kGlideShare);
    // (it darts: twice the songbird's pick-up and brake)
    b->spd += clampf(speed - b->spd, -kBirdDecel * (hummer ? 2.0f : 1.0f) * dt, kBirdAccel * (hummer ? 2.0f : 1.0f) * dt);
    if (glide) b->spd = maxf(0.5f, b->spd - kGlideBleed * dt);   // a glide bleeds a little speed
    Vec3 want = aim - b->p;
    const float wl = std::sqrt(want.x * want.x + want.y * want.y + want.z * want.z);
    want = wl > 1e-4f ? want * (1.0f / wl) : Vec3(0.0f, 0.0f, 1.0f);
    const float vl = std::sqrt(b->v.x * b->v.x + b->v.y * b->v.y + b->v.z * b->v.z);
    Vec3 dir = vl > 0.05f ? b->v * (1.0f / vl) : want;
    const float k = 1.0f - std::exp(-(b->mode == kLanding ? 6.0f : b->mode == kTakeoff ? 1.5f : 2.5f) * dt);
    dir = dir + (want - dir) * k;
    // the bound: a small rise on the beats, a dip on the glide
    if (b->mode == kCruise) dir.y += (glide ? -0.20f : 0.08f) * minf(1.0f, dt * 6.0f);
    const float dl = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    b->v = dir * (b->spd / maxf(1e-4f, dl));
    b->p = b->p + b->v * dt;
    if (std::fabs(b->v.x) + std::fabs(b->v.z) > 0.2f) {
        const float want_th = std::atan2(b->v.x, b->v.z);
        float dd = want_th - b->th;
        while (dd > 3.14159265f) dd -= 6.2831853f;
        while (dd < -3.14159265f) dd += 6.2831853f;
        b->th += dd * (1.0f - std::exp(-8.0f * dt));
    }
    // the pose -- AT 24 FPS, every mode and every bird (user 2026-10-11: "are the song birds moving at
    // 24 fps? if not, make it so"): take-off was 26, the cruise 18, the landing 13, the hummingbird 60
    constexpr float kAirFps = 24.0f;
    if (b->mode == kTakeoff) b->airFrame = int(b->clk * kAirFps + 1e-3f) % songgen::kFlightFrames;
    else if (b->mode == kLanding && dist < 1.3f) b->airFrame = songgen::kAirFlare;
    else if (b->mode == kLanding) b->airFrame = int(b->clk * kAirFps + 1e-3f) % songgen::kFlightFrames;
    else b->airFrame = glide ? songgen::kAirGlide : int(b->clk * kAirFps + 1e-3f) % songgen::kFlightFrames;
    // THE HUMMINGBIRD'S BEAT through every mode, the landing's hover included (was 60 a second)
    if (hummer) b->airFrame = int(b->clk * kAirFps + 1e-3f) % songgen::kFlightFrames;
    // down on the branch
    // (0.3 m, not 0.1: at the landing's 0.8 m/s floor a 0.1 m sphere is
    //  crossed in one frame and missed, and the bird hovered 0.2 m off the
    //  branch until the 4 s clock -- the flare covers the last hop)
    // ...AND NEVER ONTO ANOTHER BIRD (2026-11-24): one already sitting within a metre of the perch -- a race the choice
    // above cannot see (both picked before either landed) -- and this one goes on looking instead
    if (b->mode == kLanding && (dist < 0.3f || b->modeT > 4.0f)) {
        for (const Bird &o : birds_)
            if (o.live && &o != b && o.mode == kPerched) {
                const Vec3 d = o.p - b->dest;
                if (d.x * d.x + d.y * d.y + d.z * d.z < 1.0f) {
                    b->mode = kCruise, b->modeT = 0.0f, b->hasDest = false, b->seekT = 0.0f;
                    return;
                }
            }
    }
    if (b->mode == kLanding && (dist < 0.3f || b->modeT > 4.0f)) {
        ++landed_;
        b->p = b->dest;
        b->onGround = b->destGround;
        b->tx = b->dtx, b->tz = b->dtz;
        b->mode = kPerched;
        b->v = Vec3(0, 0, 0);
        b->leaveT = 25.0f + 70.0f * hashUnit(0xB1D6u + salt, uint32_t(nowMs_));
        b->started = false;
    }
}

void Birds::putAir(World &world, int slot, const Bird &b) const {
    const Species &sp = species_[size_t(b.species)];
    const bool lock = songgen::gridLock();
    const float k = drawScale_;
    const float phi = 3.14159265f - b.th;   // from -z toward +x
    float m[9];
    int sub = 0;
    if (lock) {
        int idx = int(std::lround(phi / 0.39269908f));
        idx = ((idx % 16) + 16) % 16;
        sub = idx % songgen::kGridYaws;
        const int quarter = idx / songgen::kGridYaws;
        static const float kC[4] = {1.0f, 0.0f, -1.0f, 0.0f}, kS[4] = {0.0f, -1.0f, 0.0f, 1.0f};
        const float c = kC[quarter] * k, sn = kS[quarter] * k;
        const float mm[9] = {c, 0.0f, sn, 0.0f, k, 0.0f, -sn, 0.0f, c};
        for (int q = 0; q < 9; ++q) m[q] = mm[q];
    } else {
        // yaw, and a pitch off the climb
        const float a = -phi;
        const float hs = std::sqrt(b.v.x * b.v.x + b.v.z * b.v.z);
        const float pitch = clampf(std::atan2(b.v.y, maxf(0.5f, hs)), -0.45f, 0.45f);
        const float c = std::cos(a), sa = std::sin(a), cp = std::cos(pitch), spn = std::sin(pitch);
        // RotY(a) * RotX(pitch)
        const float mm[9] = {c, sa * spn, sa * cp, 0.0f, cp, -spn, -sa, c * spn, c * cp};
        for (int q = 0; q < 9; ++q) m[q] = mm[q] * k;
    }
    const int model = sp.air[sub][b.airFrame];
    // the feet of the flight grid: its centre across, 8 cm up (songgen::bird)
    // -- or the hand-made strip's bottom row, whose voxel is the game's
    const float lx = 0.5f * float(sp.abx[sub]) * VOXEL_M;
    const float ly = songgen::grown() ? (0.08f / songgen::voxelM()) * VOXEL_M : 0.5f * VOXEL_M;
    const float lz = 0.5f * float(sp.abz[sub]) * VOXEL_M;
    const float ox = m[0] * lx + m[1] * ly + m[2] * lz;
    const float oy = m[3] * lx + m[4] * ly + m[5] * lz;
    const float oz = m[6] * lx + m[7] * ly + m[8] * lz;
    float tx = b.p.x - ox, ty = b.p.y - oy, tz = b.p.z - oz;
    if (lock) tx = songgen::snapGrid(tx), ty = songgen::snapGrid(ty), tz = songgen::snapGrid(tz);
    const float anchor[3] = {b.p.x, b.p.y, b.p.z};
    world.setFlyerInstance(slot, model, m, tx, ty, tz, nullptr, true, nullptr, anchor);
}

int Birds::census(float *closestM, float *meanM) const {
    int n = 0;
    float best = 1e9f;
    double sum = 0.0;
    long pairs = 0;
    for (size_t i = 0; i < birds_.size(); ++i) {
        if (!birds_[i].live) continue;
        ++n;
        for (size_t j = i + 1; j < birds_.size(); ++j) {
            if (!birds_[j].live) continue;
            const float dx = birds_[i].p.x - birds_[j].p.x;
            const float dz = birds_[i].p.z - birds_[j].p.z;
            const float d = std::sqrt(dx * dx + dz * dz);
            if (d < best) best = d;
            sum += double(d);
            ++pairs;
        }
    }
    if (closestM) *closestM = (best > 1e8f) ? 0.0f : best;
    if (meanM) *meanM = pairs ? float(sum / double(pairs)) : 0.0f;
    return n;
}

void Birds::tryPerch(Bird *b, const std::vector<Solid> &trees, const Vec3 &player, uint32_t salt,
                  bool displaced) {
    if (trees.empty()) return;
    const uint32_t seed = hashU32(salt * 2654435761u, uint32_t(int(nowMs_ * 0.001)));

    // -- ...AND NOT INTO A TREE THAT IS ALREADY TAKEN ----------------
    //
    // (user 2026-09-19: "can you even out the perched song birds more.
    //  they are all in one tree and not in any others".)
    //
    // NOTHING HERE HAD EVER ASKED. Each bird rolled a tree out of the
    // gathered list and took the first that passed, and two birds rolling
    // the same tree was simply allowed -- so the flock piled up.
    //
    // AND THE LIST IS SHORTER THAN IT LOOKS, which is why it piles up
    // rather than merely overlapping now and then. A candidate has to be
    // inside kBirdPlaceM and OUTSIDE the birth floor, so the usable trees
    // are a thin annulus round the player -- thirty to forty-odd metres --
    // and a stand only puts a handful of tall crowns in it. Six rolls over
    // a handful of trees land on the same one often.
    //
    // TWENTY ATTEMPTS, NOT SIX, for the same reason: with most of the
    // annulus already claimed, six rolls is not enough to find the one
    // free crown, and a bird that fails simply does not perch this frame.
    for (int attempt = 0; attempt < 20; ++attempt) {
        const uint32_t h = hashU32(seed, uint32_t(attempt));
        const Solid &s = trees[size_t(h % uint32_t(trees.size()))];
        if (!s.col || s.msx <= 0 || s.msz <= 0) continue;
        if (barren && barren(s.cx, s.cz)) continue;   // (a cactus is no songbird's perch -- see barren)
        // THE TRUNK'S OWN CENTRE identifies the tree -- the same pair the
        // perch is measured from below. A bird already sitting within
        // kBirdOneTreeM of this trunk IS in this tree.
        {
            bool taken = false;
            for (const Bird &o : birds_)
                if (o.live && &o != b) {
                    const float ox = o.tx - s.cx, oz = o.tz - s.cz;
                    if (ox * ox + oz * oz < kBirdOneTreeM * kBirdOneTreeM) {
                        taken = true;
                        break;
                    }
                    // ...OR ON ITS WAY THERE (user 2026-11-24, a hummingbird and a brown songbird "in the exact same spot
                    // spinning in a tree": the check read only where birds SAT, so two in the air could both pick one
                    // crown and land in each other) -- a bird flying to a perch has that tree already
                    if (o.mode != kPerched && o.hasDest) {
                        const float dx = o.dtx - s.cx, dz = o.dtz - s.cz;
                        if (dx * dx + dz * dz < kBirdOneTreeM * kBirdOneTreeM) {
                            taken = true;
                            break;
                        }
                    }
                }
            if (taken) continue;
        }
        // NEAR THE PLAYER. The gather is 115 m wide so that a live bird's
        // own tree is always in it (see the radii note); a NEW perch must
        // not use that width, or the flock spreads itself over eight
        // hectares and the trees beside you are bare.
        {
            const float px = s.cx - player.x, pz = s.cz - player.z;
            const float pd2 = px * px + pz * pz;
            if (pd2 > kBirdPlaceM * kBirdPlaceM) continue;
            // ...AND NOT ON TOP OF YOU EITHER. 30 m against the 42 m
            // ceiling leaves a band of trees twelve metres deep, which over
            // a wood is a few dozen crowns for forty-eight birds -- and a
            // bird that misses gets six more attempts on the next frame
            // rather than being dropped, so a thin band costs a few frames
            // and never a gap. See kBirthMinM.
            if (!displaced && !birth_.may(pd2)) continue;
            // ...NOR IN THE CROWNS WHERE ONE WAS JUST SHOT. A bird moving
            // house is exempt for the floor's own reason. See KillHold.
            if (!displaced && hold_.within(s.cx, s.cz, kKillQuietM)) continue;
        }
        // A TRUNK, NOT A ROCK. `standable` is what tells them apart: a rock
        // you can climb, a trunk carries a canopy far over your head.
        if (s.standable) continue;
        // -- ...AND NOT A CACTUS ----------------------------------------
        //
        // `standable` is the only thing separating a trunk from anything
        // else tall, and a saguaro is tall and not standable -- so the
        // desert, which has no trees at all, grew a population of perched
        // songbirds sitting in cacti. --locate-test found it from the
        // other end: a songbird 40 m away, 450 m deep in the sand, in a
        // row that says forests.
        //
        // The band, not the model, for the reason the flock's gate gives
        // (see kSongDesertOut): this is v1's rule and v1 states it about
        // WHERE, not about what -- "the birds should be oak and pine
        // forests only. I only want them disabled in the desert".
        if (terrain_ && terrain_->desertMix(s.cx, s.cz) >= 0.5f) continue;
        if (terrain_ && terrain_->arcticAny(s.cx, s.cz) >= 0.5f) continue;   // ...nor the ice
        const float tall = s.top - s.baseY;
        if (tall < kBirdMinTreeM) continue;
        // -- NOT IN A GROWING TREE (user 2026-09-27: "prevent birds from
        // spawning on the baby/growing trees. only spawn perched birds on
        // the adult trees") -- pinegen's slots 0..kPgYoungCount-1 are the
        // young, and they load as pines_ 0..4. A young tree can be taller
        // than kBirdMinTreeM (a 38 % sugar pine is 14 m), so the height gate
        // above does not catch them; the model does.
        // ...and the young BIRCHES the same way (birchgen's young slots).
        if (s.modelKind == 0 && s.modelIndex >= 0 && size_t(s.modelIndex) < youngTree_.size() &&
            youngTree_[size_t(s.modelIndex)])
            continue;

        const float ang = hashUnit(h, 11u) * 6.2831853f;
        const float dx = cosf(ang), dz = sinf(ang);
        // Out to the model's own diagonal, which is as far as its footprint
        // can possibly reach; the walk stops long before that.
        //
        // NOT named 'far'. windows.h still defines near and far as empty
        // macros from the segmented memory era, so `const float far =`
        // compiles as `const float =` and the error names neither of them.
        // app.h carries the same note over its own `nearby`.
        const float reach = 0.5f * (float(s.msx) + float(s.msz)) * VOXEL_M;

        // -- FROM THE TRUNK, WHICH IS cx/cz AND NOT tx/tz ---------------
        //
        // This walked from `s.tx`, and that is the model's CORNER: it is
        // the instance translation, the point solidModelSpace subtracts to
        // get model space, so it maps to model (0, 0). A ray leaving the
        // corner is inside the footprint only when BOTH model-space
        // components are positive -- one quadrant of the circle -- so
        // three rays in four left the tree on their first step and the
        // attempt was spent on nothing. Measured on the nine pines: 24.9%
        // of rays found a perch, which is 0.75^6 = 18% of calls failing
        // all six attempts and the bird not being drawn at all that frame.
        //
        // `s.cx`/`s.cz` is the collider's centre -- measureCollider takes
        // the widest cross-section of the first two metres, which on a tree
        // is the trunk. From there every direction crosses the crown, and
        // the same measurement gives 99.8%.
        float lastX = 0.0f, lastZ = 0.0f, lastY = 0.0f;
        bool any = false;
        for (float r = 0.3f; r <= reach; r += VOXEL_M) {
            // -- AND THE WALK RUNS ON THE LATTICE -----------------------
            //
            // The perch used to be snapped to the voxel grid AFTER it was
            // chosen, which meant the column that was TESTED and the point
            // that was STORED were up to half a voxel apart -- enough to
            // land in the next cell. On the outer silhouette, which is
            // where a perch is by construction, the next cell out is empty,
            // so `stillPerched` asked about the stored point, got nothing,
            // and condemned a branch that was there. Measured: 48.8% of
            // perches failed the test on the very next frame.
            //
            // Snapping HERE makes the tested point and the stored point the
            // same point, and the two questions can no longer disagree. Same
            // measurement afterwards: 0.0% lost.
            const float wx = roundf((s.cx + dx * r) / VOXEL_M) * VOXEL_M;
            const float wz = roundf((s.cz + dz * r) / VOXEL_M) * VOXEL_M;
            float y = 0.0f;
            if (!solidColumnTop(s, wx, wz, VOXEL_M, &y)) continue;
            const float frac = (y - s.baseY) / maxf(0.01f, tall);
            if (frac < kBirdLoFrac || frac > kBirdHiFrac) continue;
            lastX = wx;
            lastZ = wz;
            lastY = y;
            any = true;
        }
        if (!any) continue;

        // Not on top of another bird -- EXCEPT ITSELF.
        //
        // update() re-perches by copying the bird, clearing `live` on the
        // COPY and searching with that; the original is still live in
        // birds_ at its old position, so the bird occupied its own 1.2 m
        // sphere and could not be offered the branch it was already on, or
        // anything beside it. A bird that only wanted to stay put was
        // therefore forced to jump or to fail -- and failing is the frame
        // it is not drawn. `salt` is the slot, at both call sites.
        bool clash = false;
        for (size_t oi = 0; oi < birds_.size(); ++oi) {
            if (oi == size_t(salt)) continue;
            const Bird &o = birds_[oi];
            if (!o.live) continue;
            const float ax = o.p.x - lastX, ay = o.p.y - lastY, az = o.p.z - lastZ;
            if (ax * ax + ay * ay + az * az < kBirdSepM * kBirdSepM) { clash = true; break; }
        }
        if (clash) continue;

        // And within sight of the player, or it is a bird nobody will meet.
        const float px = lastX - player.x, pz = lastZ - player.z;
        if (px * px + pz * pz > kBirdDropM * kBirdDropM) continue;

        // -- WHICH SONGBIRD, AND THE CHERRY WOOD HAS ITS OWN ---------
        //
        // v1's rule for its pink bird, which is the same rule it gives the
        // pink butterfly: it belongs to the blossom and nowhere else, and
        // nothing else belongs there. Asked of the PERCH rather than of the
        // player, so a bird in a cherry at the edge of the band is pink and
        // one in the oak forty metres away is not.
        const bool bloss = terrain_ && terrain_->cherryMix(lastX, lastZ) >= 0.5f;
        const bool trop = terrain_ && terrain_->tropicsAt(lastX, lastZ);
        int sp;
        if (onlySpecies_ >= 0) {   // see setOnlySpecies
            // a quarter of the perched slots each: ~24 in reach, not 96 -- the first
            // species in the slots = 0 mod 4, the second (the cardinal) in 1 mod 4
            // (and the third and fourth -- the robin and the blue bird -- in 2 and 3 mod 4)
            // (...a fifth each with a fifth species -- the wren, 2026-11-23)
            const uint32_t q = onlySpecies5_ >= 0 ? salt % 5u : salt & 3u;
            sp = q == 0u ? onlySpecies_ : q == 1u ? onlySpecies2_ : q == 2u ? onlySpecies3_ : q == 3u ? onlySpecies4_ : onlySpecies5_;
            // ...AN OWL'S SLOT AT NIGHT (see owlSlot)
            if (owls && night && !displaced && owlSlot(salt) && species_[size_t(kBirdOwl)].ok) sp = kBirdOwl;
            if (sp < 0 || !species_[size_t(sp)].ok) return;
        } else if (trop) {
            // THE TROPICS DEAL THE TOUCAN ALONE -- a blue jay in a Hawaiian
            // monkeypod is the pink bird's mistake in another wood
            if (!species_[size_t(kBirdToucan)].ok) return;
            // ...IN HALF THE SLOTS (user 2026-10-01: "decrease the amount of
            // toucans in half") -- `salt` is the slot, so a toucan keeps its
            // even slot through every re-perch.
            // ...AND THE PARROTS IN THE OTHER HALF (2026-10-02): an odd slot is a
            // macaw -- scarlet, blue-and-yellow or great green -- or a cockatoo,
            // the slot's own (a hash of it), so a bird is the same bird again
            sp = kBirdToucan;
            if (salt & 1u) {
                // (a fifth of them the hummingbird, 2026-10-02)
                sp = kBirdScarletMacaw + int(hashU32(salt * 2654435761u, 0x9A77u) % 5u);
                if (!species_[size_t(sp)].ok) return;
            }
        } else if (bloss && species_[size_t(kBirdPink)].ok) {
            sp = kBirdPink;
        } else {
            sp = int(h >> 8) % kBirdWoodSpecies;
            for (int k = 0; k < kBirdWoodSpecies && !species_[size_t(sp)].ok; ++k)
                sp = (sp + 1) % kBirdWoodSpecies;
        }
        if (!species_[size_t(sp)].ok) return;

        // -- ...OR DOWN UNDER IT, FORAGING (see `ground`): the same bird on
        //    the floor below the crown's edge, where you walk past it.
        //    Dry, not steep, on the lattice; a failed spot keeps the crown.
        b->onGround = false;
        if (ground && sp != kBirdOwl && hashUnit(h, 0x6D0u) < kBirdGroundP) {   // (an owl keeps to the trees)
            const float r = reach * (0.45f + 0.5f * hashUnit(h, 0x6D1u));
            const float gx = roundf((s.cx + dx * r) / VOXEL_M) * VOXEL_M;
            const float gz = roundf((s.cz + dz * r) / VOXEL_M) * VOXEL_M;
            const float gy = ground(gx, gz);
            const bool steep = fabsf(ground(gx + 0.5f, gz) - gy) > 0.35f ||
                               fabsf(ground(gx, gz + 0.5f) - gy) > 0.35f;
            bool clear = !steep && !(wet && wet(gx, gz));
            // ...and not on the tropics' beach (2026-10-02): no life on it but the frog
            if (terrain_ && terrain_->hasTropicsMap() && terrain_->tropicsAt(gx, gz) && terrain_->tropicsBeach(gx, gz))
                clear = false;
            for (size_t oi = 0; oi < birds_.size() && clear; ++oi) {
                const Bird &o = birds_[oi];
                if (oi == size_t(salt) || !o.live) continue;
                const float ax = o.p.x - gx, ay = o.p.y - gy, az = o.p.z - gz;
                clear = ax * ax + ay * ay + az * az >= kBirdSepM * kBirdSepM;
            }
            if (clear) lastX = gx, lastY = gy, lastZ = gz, b->onGround = true;
        }

        b->live = true;
        b->tx = s.cx;
        b->tz = s.cz;
        b->species = sp;
        // ITS FEET ON THE CROWN, so the model sits on the needle rather
        // than half inside it: the perch is the TOP of that column and the
        // bird's own half-height lifts it clear.
        // ON THE LATTICE, ONCE. Everything downstream takes exact offsets
        // from this point, so snapping it here is what puts the bird on the
        // grid -- and doing it once is what keeps every frame of the turn
        // centred on the same place.
        // THE PERCH ITSELF -- the crown surface the feet stand on. Not
        // the body centre: the publish pins y to this and takes only the
        // horizontal half-box off, so the feet cannot drift with the
        // frame.s height. Snapped once, which is what puts it on the grid.
        // x and z are ALREADY on the lattice -- the walk above snapped them
        // before it tested them, which is the whole point. Re-rounding here
        // is what used to move the perch off the column it was found on.
        b->p = Vec3(lastX, roundf(lastY / VOXEL_M) * VOXEL_M, lastZ);
        b->phase = hashUnit(h, 37u) * float(kBirdFrames) * kBirdStepMs;
        return;
    }
}

bool Birds::loadBakedBird(World &world, const std::string &base, const char *name, Species *out,
                              int matchTol) {
    Species sp;
    sp.frames = 0;
    for (int f = 0; f < kBirdMaxFrames; ++f) {
        char path[32];
        std::snprintf(path, sizeof(path), "/rotate/%02d.vox", f);
        VoxModel mo;
        std::string err;
        if (!voxLoad(base + path, &mo, &err)) {
            if (f < kBirdFrames) return false;   // fewer than the eleven: not a bird
            break;                               // ...more is the species' own length
        }
        sp.frames = f + 1;
        int sx = 0, sy = 0, sz = 0;
        const int m = world.addFlyerModel(mo, std::string(name), &sx, &sy, &sz, true, matchTol);
        if (m < 0) return false;
        sp.model[f] = m, sp.bx[f] = sx, sp.by[f] = sy, sp.bz[f] = sz;
    }
    for (int f = 0; f < songgen::kAirFrames; ++f) {
        char path[32];
        std::snprintf(path, sizeof(path), "/flight/%02d.vox", f);
        VoxModel mo;
        std::string err;
        if (!voxLoad(base + path, &mo, &err)) return false;
        int ax = 0, ay = 0, az = 0;
        const int m = world.addFlyerModel(mo, std::string(name), &ax, &ay, &az, true, matchTol);
        if (m < 0) return false;
        sp.air[0][f] = m, sp.abx[0] = ax, sp.aby[0] = ay, sp.abz[0] = az;
    }
    sp.airYaws = 1;
    // the drop: how far under the grip the grid begins (the tail hangs)
    sp.drop = 0.5f;
    if (FILE *fp = std::fopen((base + "/bird.json").c_str(), "rb")) {
        char buf[512] = {};
        const size_t n = std::fread(buf, 1, sizeof(buf) - 1, fp);
        std::fclose(fp);
        buf[n] = 0;
        if (const char *d = std::strstr(buf, "\"drop\"")) {
            if (const char *c = std::strchr(d, ':')) sp.drop = float(std::atof(c + 1));
        }
    }
    sp.ok = true;
    *out = sp;
    return true;
}

}  // namespace v2
