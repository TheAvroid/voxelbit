// ---------------------------------------------------------------------------
// bunnies.cpp -- the BODIES of Bunnies's longer methods.
//
// Declared in ai/bunnies.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "ai/bunnies.h"
#include <filesystem>
#include "ai/roostergen.h"   // the rooster, grown from the hen

namespace v2 {

bool Bunnies::load(World &world, const std::string &dir) {
    // -- THE RABBIT IS GROWN NOW (user 2026-09-29: "procedurally generate
    //    ... the bunny. keep all of the current assets in code though") ---
    // mammalgen's kRabbit, an eleven-frame hop. The hand-made strips were
    // the same eleven frames three times over (see kBunnyHopBake), so the
    // grown hop is all three; the bake tables still lift slots 3..7. The
    // grown one is the default again (2026-10-11, tan over white); V2_BUNNY_HAND=1 the hand-made strips.
    if (oldBunny()) {
        loadStrip(world, dir + "/jump", kBunnyJumpFrames, &hop_, "bunny jump", &hx_, &hz_);
        loadStrip(world, dir + "/rotate/left", kBunnyTurnFrames, &left_, "bunny turn left", &hx_,
                  &hz_);
        loadStrip(world, dir + "/rotate/right", kBunnyTurnFrames, &right_, "bunny turn right",
                  &hx_, &hz_);
    } else {
        const size_t cut0 = dir.find_last_of("/\\");
        const std::string life0 = (cut0 == std::string::npos) ? dir : dir.substr(0, cut0);
        if (bunny1cm()) {
            // -- THE 1 cm RABBIT TEST (user 2026-09-29: "do a test and make
            //    the bunny made of 1cm voxels. the key rule is that the voxels
            //    can not rotate now. they must stay on the grid when animating
            //    the bunny and rotation. keep the 10cm in code still") ------
            // The hop grown at 1 cm FOUR times: turned 0, 22.5, 45 and 67.5
            // degrees in its voxels, on a square plan. put() only ever turns
            // the instance by EXACT quarters, snaps it to the 1 cm lattice
            // and never scales it -- so every voxel of it is on the grid in
            // every frame. See songgen::gridLock, the songbirds' same rule.
            // Off by default since the test (V2_BUNNY_1CM=1 turns it on).
            for (int q = 0; q < 4; ++q)
                loadStrip(world, life0 + "/gen_rabbit1cm_y" + char('0' + q), kBunnyJumpFrames, &hopYaw_[q],
                          "bunny (1 cm)", &hx_, &hz_, 1);
            hop_ = hopYaw_[0];
            // measured off a grid of 1 cm cells as if they were 10 cm -- see loadStrip
            hx_ *= 0.1f, hz_ *= 0.1f;
        } else {
            loadStrip(world, life0 + "/gen_rabbit", kBunnyJumpFrames, &hop_, "bunny (grown)", &hx_, &hz_, 1);
            // ...AND WHAT IT DOES SITTING (user 2026-09-29: "give all the
            // life in the list dynamic animations"): looks about, nibbles,
            // grooms -- see put(). Measured into throwaways: the hop owns hx_.
            float ix = 0.0f, iz = 0.0f;
            loadStrip(world, life0 + "/gen_rabbit_idle", 12, &sitIdle_, "bunny (sat up)", &ix, &iz, 1);
            loadStrip(world, life0 + "/gen_rabbit_graze", 12, &sitGraze_, "bunny (nibbling)", &ix, &iz, 1);
            loadStrip(world, life0 + "/gen_rabbit_groom", 12, &sitGroom_, "bunny (grooming)", &ix, &iz, 1);
        }
        left_ = hop_;
        right_ = hop_;
    }
    // ...AND THE SECOND LAND MAMMAL. Its art is a sibling of the rabbit's
    // -- assets/life/skunk/00..09 beside assets/life/bunny -- so it is
    // loaded from the same directory the caller already hands in, one level
    // up. A missing strip disables the skunk and nothing else, exactly as a
    // missing songbird species does.
    {
        const size_t cut = dir.find_last_of("/\\");
        const std::string life = (cut == std::string::npos) ? dir : dir.substr(0, cut);
        for (int k = 0; k < kMarchKinds; ++k) {
            const MarchSpec &sp = kMarchSpec[k];
            if (sp.count == 0) continue;   // not in the field -- see the swamp's reptiles
            if (skipKind(k)) continue;     // never born in this world -- see setStreamKinds
            // THE HAND-MADE SKUNK, kept (see its row): V2_SKUNK_VOX=1
            if (k == kMarchSkunk && oldSkunk()) {
                loadStrip(world, life + "/skunk", 10, &march_[k], sp.name, &marchHX_[k], &marchHZ_[k], 0);
                continue;
            }
            // ...AND THE HAND-MADE PORCUPINE AND ARMADILLO (see their rows)
            if (k == kMarchPorcupine && oldPorcupine()) {
                loadStrip(world, life + "/porcupine", 6, &march_[k], sp.name, &marchHX_[k], &marchHZ_[k], 0);
                continue;
            }
            if (k == kMarchArmadillo && oldArmadillo()) {
                loadStrip(world, life + "/armadillo/walk", 8, &march_[k], sp.name, &marchHX_[k], &marchHZ_[k], 0);
                continue;
            }
            if (k == kMarchMouse && oldMouse()) {
                loadStrip(world, life + "/desert_mouse", 9, &march_[k], sp.name, &marchHX_[k], &marchHZ_[k], 0);
                continue;
            }
            // ...AND THE GROWN RED FOX (see its row): no baked strip, so the
            // fallback below grows gen_redfox -- THE DEFAULT AGAIN (user 2026-10-12: "give me the
            // original fox that you made on a previous version": mammalgen's kRedFox of 09-29, orange
            // with black stockings). V2_REDFOX_BAKED=1 wears the baked Sketchfab fox (redfox/walk).
            // ...AND THE BAKED ONE BY DEFAULT NOW (user 2026-11-18: "the old fox is still in earth.bat.... update it with the
            // redfox"): life/redfox is the asset editor's refined WildMesh fox (its bushy tail, black stockings, white tip);
            // V2_REDFOX_GEN=1 grows the 09-29 fox again
            if (k == kMarchRedFox && grownRedFox()) continue;
            if ((k == kMarchJaguar || k == kMarchPanther) && grownCats()) continue;   // ...and the grown cats
            loadStrip(world, life + "/" + sp.dir, sp.frames, &march_[k], sp.name,
                      &marchHX_[k], &marchHZ_[k], sp.matchTol);
        }
        // -- THE SCANNED ANIMALS, OR THE GENERATED ONES --------------------
        //
        // (user 2026-09-28: "do the recommended pipeline" -- rigged,
        // animated models from Sketchfab, voxelised at 10 cm by
        // tools/bake_animals.py.) Each one's walk strip is its row's dir;
        // its other clips sit beside it, <name>/<clip>/NN.vox, with a
        // clips.json of the timing, the measured ground speed and the body.
        // A missing strip falls back to the generator it replaced -- the
        // game never loses an animal to a missing folder.
        for (int k = 0; k < kMarchKinds; ++k) {
            speed_[k] = kMarchSpec[k].speed, fleeSpeed_[k] = kMarchSpec[k].fleeSpeed;
            fps_[k] = kMarchSpec[k].fps, fleeFps_[k] = kMarchSpec[k].fleeFps;
        }
        for (int k = 0; k < kMarchKinds; ++k) {
            const char *gen = genDirOf(k);
            if (!gen) continue;
            if (skipKind(k)) continue;   // never born in this world -- see setStreamKinds
            if (k == kMarchSkunk && oldSkunk()) continue;   // the hand-made one walks its strip
            if (k == kMarchPorcupine && oldPorcupine()) continue;
            if (k == kMarchArmadillo && oldArmadillo()) continue;
            if (k == kMarchMouse && oldMouse()) continue;
            const std::string base = life + "/" + baseOf(kMarchSpec[k].dir);
            if (march_[k].empty()) {
                std::printf("  %-8s no baked strip -- the generated one\n", kMarchSpec[k].name);
                loadStrip(world, life + "/" + gen, k == kMarchAlligator ? 10 : (k == kMarchHare || k == kMarchSnowBunny || k == kMarchRabbit) ? 11 : 16,   // the generators' walks are 16 (the hare hops 11)
                          &march_[k], kMarchSpec[k].name,
                          &marchHX_[k], &marchHZ_[k], kMarchSpec[k].matchTol);
                baked_[k] = false;
            } else {
                baked_[k] = true;
            }
            if (march_[k].empty()) continue;
            const bool mammal = mammalMarcher(k);
            for (int c = 0; c < kClipCount; ++c)
                clipSpec_[k][c] = mammal ? mammalgen::clipSpec(speciesOf(k), c) : mammalgen::ClipSpec{};
            if (baked_[k]) readManifest(k, base + "/clips.json");
            for (int c = kClipRun; c < kClipCount; ++c) {
                if (baked_[k]) loadBakedClip(world, base, c, &clips_[k][c], kMarchSpec[k].name);
                if (clips_[k][c].empty() && mammal)
                    loadGenClip(world, speciesOf(k), c, &clips_[k][c], kMarchSpec[k].name, kMarchSpec[k].matchTol);
            }
            // ...AND ITS IN-BETWEENS, where it has them (trans_<a>_<b> beside its clips) -- ONCE, after the clips (2026-11-18:
            // inside the clip loop each was read seven times over, 42 frames for 6, and a bear "got stuck in a sequence")
            if (baked_[k])
                for (int a = 0; a < kClipCount; ++a)
                    for (int b = 0; b < kClipCount; ++b) {
                        if (a == b) continue;
                        const std::string sub = std::string("trans_") + clipName(a) + "_" + clipName(b);
                        std::error_code ec;
                        trans_[k][a][b].clear();
                        if (std::filesystem::exists(base + "/" + sub + "/00.vox", ec))
                            loadBakedDir(world, base, sub, &trans_[k][a][b], kMarchSpec[k].name);
                    }
        }
        // THE TURTLE AFLOAT (user 2026-11-20: "remove the legs when the turtle is on water... it should float on water... bob
        // up and down"): its legless frame (reptilegen's gen_turtle_float), kept in the turtle's spider-monkey swing slot --
        // a clip it never plays (only the arboreal monkey's step asks for kClipSwing) -- for putSkunk to draw over water
        if (!skipKind(kMarchTurtle) && !march_[kMarchTurtle].empty() && clips_[kMarchTurtle][kClipSwing].empty())
            loadStrip(world, life + "/gen_turtle_float", 1, &clips_[kMarchTurtle][kClipSwing], kMarchSpec[kMarchTurtle].name,
                      nullptr, nullptr, kMarchSpec[kMarchTurtle].matchTol);
        // -- THE BODY, NOT ITS GRID (user 2026-09-28: "the camel is getting
        //    stuck on foilage") -------------------------------------------
        // loadStrip measures the half-size off the model's box, and a
        // generated animal's box is its whole pose space: the camel's is
        // 1.3 m across for a 0.7 m barrel, the buck's is antler-wide. Every
        // sensor asked with that box found a cactus a metre off its flank
        // and called the way shut. These are the animals' own bodies.
        const auto body = [&](int k, float bx, float bz) {
            if (!march_[k].empty()) marchHX_[k] = bx, marchHZ_[k] = bz;
        };
        // (the camel, the deer and the adult bear at twice the size -- the
        // generated bodies; a baked one's manifest measured its own)
        if (!baked_[kMarchCamel]) body(kMarchCamel, 0.70f, 3.10f);
        if (!baked_[kMarchDeer]) body(kMarchDeer, 0.38f, 1.60f);
        if (!baked_[kMarchBuck]) body(kMarchBuck, 0.42f, 1.76f);
        if (!baked_[kMarchBear]) body(kMarchBear, 0.64f, 1.70f);
        if (!baked_[kMarchBearCub]) body(kMarchBearCub, 0.32f, 0.85f);
        if (!baked_[kMarchCaribou]) body(kMarchCaribou, 0.46f, 1.90f);
        if (!baked_[kMarchMuskOx]) body(kMarchMuskOx, 0.70f, 1.65f);
        if (!baked_[kMarchFox]) body(kMarchFox, 0.15f, 0.62f);
        if (!baked_[kMarchPolarBear]) body(kMarchPolarBear, 0.72f, 1.90f);
        if (!baked_[kMarchWalrus]) body(kMarchWalrus, 0.88f, 2.00f);
        if (!baked_[kMarchPenguin]) body(kMarchPenguin, 0.34f, 0.38f);
        if (!baked_[kMarchPenguinChick]) body(kMarchPenguinChick, 0.24f, 0.26f);
        if (!baked_[kMarchSkunk] && !oldSkunk()) body(kMarchSkunk, 0.19f, 0.47f);
        if (!baked_[kMarchSquirrel]) body(kMarchSquirrel, 0.11f, 0.44f);
        if (!baked_[kMarchRedFox]) body(kMarchRedFox, 0.15f, 0.62f);
        if (!baked_[kMarchMoose]) body(kMarchMoose, 0.57f, 1.85f);
        if (!baked_[kMarchPorcupine] && !oldPorcupine()) body(kMarchPorcupine, 0.22f, 0.47f);
        if (!baked_[kMarchArmadillo] && !oldArmadillo()) body(kMarchArmadillo, 0.19f, 0.47f);
        if (!baked_[kMarchMouse] && !oldMouse()) body(kMarchMouse, 0.16f, 0.45f);
        // the Boundary Waters' (2026-09-30), off their grown bodies
        if (!baked_[kMarchWhitetail]) body(kMarchWhitetail, 0.38f, 1.60f);
        if (!baked_[kMarchWhitetailBuck]) body(kMarchWhitetailBuck, 0.42f, 1.76f);
        if (!baked_[kMarchWolf]) body(kMarchWolf, 0.30f, 1.20f);
        if (!baked_[kMarchWolfPup]) body(kMarchWolfPup, 0.18f, 0.62f);
        if (!baked_[kMarchBeaver]) body(kMarchBeaver, 0.26f, 0.60f);
        if (!baked_[kMarchHare]) body(kMarchHare, 0.17f, 0.45f);
        if (!baked_[kMarchSnowBunny]) body(kMarchSnowBunny, 0.17f, 0.45f);
        if (!baked_[kMarchRabbit]) body(kMarchRabbit, 0.17f, 0.45f);
        if (!baked_[kMarchMountainGoat]) body(kMarchMountainGoat, 0.40f, 1.40f);
        if (!baked_[kMarchChipmunk]) body(kMarchChipmunk, 0.10f, 0.38f);
        if (!baked_[kMarchGrouse]) body(kMarchGrouse, 0.21f, 0.38f);
        if (!baked_[kMarchMonkey]) body(kMarchMonkey, 0.30f, 0.80f);
        // the tropics' apes and cats (2026-10-02)
        if (!baked_[kMarchSilverback]) body(kMarchSilverback, 0.48f, 1.05f);
        if (!baked_[kMarchGorilla]) body(kMarchGorilla, 0.40f, 0.90f);
        if (!baked_[kMarchOrangutan]) body(kMarchOrangutan, 0.38f, 0.80f);
        if (!baked_[kMarchJaguar]) body(kMarchJaguar, 0.30f, 1.30f);
        if (!baked_[kMarchPanther]) body(kMarchPanther, 0.30f, 1.30f);
        if (!baked_[kMarchGorillaBaby]) body(kMarchGorillaBaby, 0.22f, 0.48f);
        if (!baked_[kMarchChick]) body(kMarchChick, 0.15f, 0.27f);   // three voxels of down by six (see kChick)
        if (!baked_[kMarchCrab]) body(kMarchCrab, 0.25f, 0.30f);   // the user's crab's size (see crabFrame)
        if (!baked_[kMarchIguana]) body(kMarchIguana, 0.25f, 0.95f);
        if (!baked_[kMarchWildBoar]) body(kMarchWildBoar, 0.34f, 1.20f);
        if (!baked_[kMarchElk]) body(kMarchElk, 0.46f, 1.90f);   // (the caribou's, its fallback)
        if (!baked_[kMarchHorse]) body(kMarchHorse, 0.46f, 1.90f);   // (likewise)
        if (!baked_[kMarchTurkey]) body(kMarchTurkey, 0.22f, 0.45f);
        for (int k = 0; k < kMarchKinds; ++k)
            if (baked_[k] && manBodyHX_[k] > 0.0f) marchHX_[k] = manBodyHX_[k], marchHZ_[k] = manBodyHZ_[k];
        // ...BUT THE BAKED IGUANA'S BOX IS ITS SPRAWL: the measured half-width is
        // 0.72 m, the legs and the curled tail -- a body that wide snags on every
        // plant. Its trunk is the grown one's.
        if (baked_[kMarchIguana]) marchHX_[kMarchIguana] = 0.25f;
        // -- THE OTHER LOOK, LOADED ONLY WHEN ASKED FOR (see altLookDirOf) --
        // (user 2026-10-04: "Load a model 2 only when you press backslash" --
        // every model 2 was held in VRAM for the whole session.) Here it is
        // only looked for on disk; toggleLook loads it on the first press.
        lifeDir_ = life;
        for (int k = 0; k < kMarchKinds; ++k) {
            const char *alt = altLookDirOf(k);
            if (!alt || march_[k].empty()) continue;
            bool there = std::strncmp(alt, "gen_", 4) == 0;   // a grown one is always there
            if (!there) {
                there = voxFileExists(life + "/" + alt + "/walk/00.vox");   // the archive, or the disk
            }
            hasAlt_[k] = there;
            altPending_[k] = there;
            std::printf("  %-8s model 2 (%s): %s\n", kMarchSpec[k].name, alt,
                        there ? "on disk -- loads on the first backslash" : "missing");
        }
    }
    marchers_.assign(size_t(kMarchCount), March{});
    bunHold_.clear();
    marchHold_.clear();
    // ...AND EACH ONE KNOWS WHICH ANIMAL IT IS FROM THE START, so a slot
    // that has never been filled still reports the right species to the
    // band and to the census.
    for (int k = 0; k < kMarchKinds; ++k)
        for (int q = 0; q < kMarchSpec[k].count; ++q)
            marchers_[size_t(marchBase(k) + q)].kind = k;
    buns_.assign(size_t(kBunnyCount), Bunny{});
    ready_ = !hop_.empty();
    if (ready_)
        std::printf("  bunny    %zu hop frames, %zu + %zu turn frames, %d slots\n",
                    hop_.size(), left_.size(), right_.size(), kBunnyCount);
    for (int k = 0; k < kMarchKinds; ++k) {
        if (march_[k].empty()) continue;
        size_t extra = 0;
        for (int c = kClipRun; c < kClipCount; ++c) extra += clips_[k][c].size();
        std::printf("  %-8s %zu walk frames%s, %d slots, %.2f x %.2f m body, %s\n",
                    kMarchSpec[k].name, march_[k].size(),
                    extra ? (" + " + std::to_string(extra) + " in 5 more clips").c_str() : "",
                    kMarchSpec[k].count, double(marchHX_[k] * 2.0f), double(marchHZ_[k] * 2.0f),
                    woodsName(kMarchSpec[k].woods));
    }
    return ready_;
}

void Bunnies::statsTick(float dt, const Vec3 &player) {
    {
        float nearest[kMarchKinds];
        bool inView[kMarchKinds] = {};
        for (float &n : nearest) n = 1e9f;
        for (const March &s : marchers_) {
            if (!s.live || s.kind < 0 || s.kind >= kMarchKinds) continue;
            const float ex = s.x - player.x, ez = s.z - player.z;
            const float d = std::sqrt(ex * ex + ez * ez);
            nearest[s.kind] = minf(nearest[s.kind], d);
            if (d < 60.0f && d > 1e-3f && (ex * faceX_ + ez * faceZ_) / d > kBirthConeCos)
                inView[s.kind] = true;
        }
        for (int k = 0; k < kMarchKinds; ++k) {
            if (march_[k].empty()) continue;
            stats_[k].wall += dt;
            if (inView[k]) stats_[k].seen += dt;
            if (nearest[k] < 1e8f) stats_[k].nearSum += nearest[k] * dt, stats_[k].nearT += dt;
        }
    }
    for (size_t i = 0; i < marchers_.size(); ++i) {
        const March &s = marchers_[i];
        if (!s.live || s.kind < 0 || s.kind >= kMarchKinds) continue;
        MarchStat &st = stats_[s.kind];
        st.t += dt;
        if (s.spd > 0.2f) st.moving += dt;
        if (s.boxed) st.boxed += dt;
        if (s.ghostT > 0.0f) st.ghost += dt;
        st.clip[s.clip >= 0 && s.clip < kClipCount ? s.clip : 0] += dt;
        if (i < size_t(kMarchCount)) {
            const float dx = s.x - lastX_[i], dz = s.z - lastZ_[i];
            const float d = std::sqrt(dx * dx + dz * dz);
            if (d < 2.0f) st.dist += d;   // a respawn is not a walk
            lastX_[i] = s.x, lastZ_[i] = s.z;
        }
    }
    if (clock_ < statsAt_) return;
    statsAt_ = clock_ + 5.0f;
    std::printf("[march] player at %.0f %.0f\n", double(player.x), double(player.z));
    for (int k = 0; k < kMarchKinds; ++k) {
        MarchStat &st = stats_[k];
        int live = 0;
        for (const March &s : marchers_) live += s.live && s.kind == k;
        // the big animals' sighting line, printed even when none is alive --
        // "none all window" is the answer the rarity question wants
        if (marchHZ_[k] > kMarchBigHZ && !isColony(k) && st.wall > 0.0f)
            std::printf("[march] %-9s in view <60 m %3.0f%%  nearest %5.1f m\n", kMarchSpec[k].name,
                        100.0 * st.seen / double(st.wall),
                        st.nearT > 0.0f ? double(st.nearSum / st.nearT) : -1.0);
        if (st.t <= 0.0f && !st.stuckGone) { st = MarchStat{}; continue; }
        const float T = maxf(1e-3f, st.t);
        std::printf("[march] %-9s live %d  moving %3.0f%%  boxed %3.0f%%  wading %3.0f%%  %5.1f m  "
                    "walk %3.0f run %3.0f idle %3.0f graze %3.0f drink %3.0f alert %3.0f%%  stuck-gone %d\n",
                    kMarchSpec[k].name, live, 100.0 * st.moving / T, 100.0 * st.boxed / T,
                    100.0 * st.ghost / T, double(st.dist), 100.0 * st.clip[kClipWalk] / T,
                    100.0 * st.clip[kClipRun] / T, 100.0 * st.clip[kClipIdle] / T,
                    100.0 * st.clip[kClipGraze] / T, 100.0 * st.clip[kClipDrink] / T,
                    100.0 * st.clip[kClipAlert] / T, st.stuckGone);
        st = MarchStat{};
    }
    std::fflush(stdout);
}

auto Bunnies::poseOf(const Frame &f, const BunnyBake &bk, float heading, float fade,
                     const Vec3 &at, float tiltP, float tiltR) const -> BunnyPose {
    BunnyPose p;
    p.model = f.model;

    // The nose is at local -z, the same as every other animal in this
    // engine -- see the note over LakeLife::yawMat for why adding pi is the
    // fix and negating a column is not.
    const float c = cosf(heading + 3.14159265f), sn = sinf(heading + 3.14159265f);
    const float H[9] = {c, 0.0f, sn, 0.0f, 1.0f, 0.0f, -sn, 0.0f, c};
    float qy[9], qp[9], q[9], m[9];
    bunnyQuarter(bk.yaw, 1, qy);
    bunnyQuarter(bk.pitch, 0, qp);
    bunnyMul3(qy, qp, q);   // pitch first, then yaw -- tilt it, then spin it
    if (tiltP != 0.0f || tiltR != 0.0f) {
        // LAID ALONG THE GROUND: a pitch (nose up +, about the model's x)
        // and a roll (its +x side up +, about its z), inside the heading
        const float cp = cosf(tiltP), sp = sinf(tiltP), cr = cosf(tiltR), sr = sinf(tiltR);
        const float Rx[9] = {1, 0, 0, 0, cp, -sp, 0, sp, cp};
        const float Rz[9] = {cr, -sr, 0, sr, cr, 0, 0, 0, 1};
        float t1[9], t2[9];
        bunnyMul3(Rx, Rz, t1);
        bunnyMul3(t1, q, t2);
        for (int i = 0; i < 9; ++i) q[i] = t2[i];
    }
    bunnyMul3(H, q, m);
    for (int i = 0; i < 9; ++i) p.m[i] = m[i] * fade;

    // The rotated box. Eight corners rather than a closed form because the
    // fade puts a scale in the matrix and a pitch quarter permutes the
    // axes, and this is exact under both.
    const float ex[3] = {float(f.sx) * VOXEL_M, float(f.sy) * VOXEL_M,
                         float(f.sz) * VOXEL_M};
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (int k = 0; k < 8; ++k) {
        const float v[3] = {(k & 1) ? ex[0] : 0.0f, (k & 2) ? ex[1] : 0.0f,
                            (k & 4) ? ex[2] : 0.0f};
        for (int r = 0; r < 3; ++r) {
            const float w =
                p.m[r * 3 + 0] * v[0] + p.m[r * 3 + 1] * v[1] + p.m[r * 3 + 2] * v[2];
            lo[r] = minf(lo[r], w);
            hi[r] = maxf(hi[r], w);
        }
    }
    p.tx = at.x - 0.5f * (lo[0] + hi[0]);
    p.ty = at.y - lo[1];
    p.tz = at.z - 0.5f * (lo[2] + hi[2]);
    if (tiltP != 0.0f || tiltR != 0.0f) {
        // TILTED, THE BOX'S LOWEST CORNER IS NOT THE FEET: stand the
        // model's own bottom-middle on `at` instead
        const float bx = 0.5f * ex[0], bz = 0.5f * ex[2];
        p.tx = at.x - (p.m[0] * bx + p.m[2] * bz);
        p.ty = at.y - (p.m[3] * bx + p.m[5] * bz);
        p.tz = at.z - (p.m[6] * bx + p.m[8] * bz);
    }
    // ...and the same box in world metres, once the translation is known.
    for (int r = 0; r < 3; ++r) {
        const float t = (r == 0) ? p.tx : (r == 1) ? p.ty : p.tz;
        p.lo[r] = t + lo[r];
        p.hi[r] = t + hi[r];
    }

    // -- AND THE BAKE'S OWN NUDGE, IN THE ANIMAL'S FRAME ----------------
    //
    // H, not the pose matrix: "forward" has to mean the way the rabbit is
    // going, whatever pose it happens to be holding. A hop that travelled
    // along the tipped-over axis of frame 7 would be a bake nobody could
    // reason about. The fade is deliberately not applied either -- this is
    // where the animal is, not part of its body.
    const float d[3] = {float(bk.ox) * VOXEL_M, float(bk.oy) * VOXEL_M,
                        float(bk.oz) * VOXEL_M};
    const float sh[3] = {H[0] * d[0] + H[1] * d[1] + H[2] * d[2],
                         H[3] * d[0] + H[4] * d[1] + H[5] * d[2],
                         H[6] * d[0] + H[7] * d[1] + H[8] * d[2]};
    p.tx += sh[0];
    p.ty += sh[1];
    p.tz += sh[2];
    // -- AND THAT IS THE POINT THE MOTION VECTOR IS MEASURED AT ---------
    //
    // The animal's own position plus the bake's nudge, which is where the
    // rabbit IS this frame: the nudge is a translation of the ANIMAL (its
    // own note says so) and belongs in the vector, and everything else that
    // separates `at` from the translation does not. What place() would
    // derive instead is the middle of this frame's BOX, which rises and
    // falls with the frame's own height through strips that are not one
    // size -- and again with the fade -- on an animal that has not moved.
    p.ax = at.x + sh[0];
    p.ay = at.y + sh[1];
    p.az = at.z + sh[2];
    for (int r = 0; r < 3; ++r) {
        p.lo[r] += sh[r];
        p.hi[r] += sh[r];
    }
    return p;
}

bool Bunnies::closestTwo(int kind, float *outM) const {
    float best = -1.0f;
    if (std::getenv("V2_FLAM_PROBE"))
        for (const March &D : marchers_)
            if (D.live && D.kind == kind)
                std::printf("[pair] live %s cell %d,%d at (%.2f,%.2f)\n",
                            kMarchSpec[kind].name, D.cx, D.cz, D.x, D.z);
    for (size_t a = 0; a < marchers_.size(); ++a) {
        const March &A = marchers_[a];
        if (!A.live || A.kind != kind) continue;
        for (size_t b = a + 1; b < marchers_.size(); ++b) {
            const March &B2 = marchers_[b];
            if (!B2.live || B2.kind != kind) continue;
            const float dx = A.x - B2.x, dz = A.z - B2.z;
            const float d = std::sqrt(dx * dx + dz * dz);
            if (best < 0.0f || d < best) best = d;
        }
    }
    if (best < 0.0f) return false;
    if (outM) *outM = best;
    return true;
}

void Bunnies::orphanCubs(int momIdx) {   // an index: March is declared further down the class
    const auto &mom = marchers_[size_t(momIdx)];
    // (user 2026-10-02: "when the player kills the mom gorilla, the baby gorillas
    // should cry, like the baby ducks do") -- a gorilla's infant, by its own mother:
    // the nearest of the troop's females, so the troop's other infant does not weep
    const bool ape = mom.kind == kMarchGorilla;
    const int child = ape ? int(kMarchGorillaBaby) : int(kMarchBearCub);
    int n = 0;
    for (March &c : marchers_) {
        if (!c.live || c.kind != child || c.cx != mom.cx || c.cz != mom.cz) continue;
        const float dx = c.x - mom.x, dz = c.z - mom.z;
        if (dx * dx + dz * dz > 40.0f * 40.0f) continue;
        if (ape) {
            bool mine = true;
            for (const March &o : marchers_)
                if (&o != &mom && o.live && o.kind == kMarchGorilla && o.cx == c.cx && o.cz == c.cz &&
                    (o.x - c.x) * (o.x - c.x) + (o.z - c.z) * (o.z - c.z) < dx * dx + dz * dz)
                    mine = false;
            if (!mine) continue;
        }
        c.cryFrom = clock_ + kCubCryWaitSec;
        c.cryTo = c.cryFrom + kCubCrySec;
        c.cryNext = c.cryFrom;
        c.cryEye = n++;   // the litter does not weep in step
        c.restT = kCubCryWaitSec + kCubCrySec;   // it sits and cries
        c.seek = false, c.follow = false, c.hurry = false;
    }
}

void Bunnies::cubCryTick() {
    cubTears_.clear();
    const std::vector<Frame> &strip = march_[kMarchBearCub];
    // THE EYES, MEASURED ON THE GROWN CUB (mammalgen kCub, walk frame 0): 6.5
    // voxels over its feet, 2.5 behind the front of its model, 1.2 either side
    // of the midline. NOT a fraction of the frame's box -- every cub frame
    // shares one box tall enough for the rearing clip (21 voxels, the body
    // only 9), and 78% of that put the tears 1.6 m up, over its head
    // (user 2026-09-30: "the tears are not coming out of the cubs eyes, but
    // way above it").
    const float len = strip.empty() ? 1.9f : float(strip[0].sz) * VOXEL_M;   // engine z = its length
    // ...AND MEASURED AGAIN ON WILDMESH'S BLACK BEAR CUB (user 2026-10-04:
    // "adjust the tears on the new bear cubs"): its EyeL/EyeR bones in the
    // baked walk's first frame (tools/bake_animals.py prints them) -- 7.2
    // voxels up, 10.4 back from the grid's front, half a voxel either side.
    // The old numbers stay for the old cub, the backslash's model 2.
    const bool oldCub = altWorn_[kMarchBearCub];
    const float eyeUp0 = (oldCub ? 6.5f : 7.2f) * VOXEL_M,
                eyeFwd0 = 0.5f * len - (oldCub ? 2.5f : 10.4f) * VOXEL_M,
                eyeSide0 = (oldCub ? 1.2f : 0.5f) * VOXEL_M;
    // THE GORILLA INFANT'S EYES (2026-10-02), sat crying: the apeFrame sit pose's
    // head, 0.98 of its own metres up and 0.17 ahead of the grid's middle, x 0.74
    const float bsz = mammalgen::sizeOf(mammalgen::kGorillaBaby);
    for (March &c : marchers_) {
        if (!c.live || (c.kind != kMarchBearCub && c.kind != kMarchGorillaBaby) || c.cryTo < 0.0f) continue;
        const bool ape = c.kind == kMarchGorillaBaby;
        const float eyeUp = ape ? 0.98f * bsz : eyeUp0, eyeFwd = ape ? 0.17f * bsz : eyeFwd0, eyeSide = ape ? 0.07f * bsz : eyeSide0;
        if (clock_ > c.cryTo) { c.cryTo = -1.0f; continue; }   // wept out
        if (clock_ < c.cryNext) continue;
        c.cryNext = clock_ + kCubCryGapSec;
        // ...AND IT WELLS OUT OF THE SIDE OF AN EYE, cheeks alternating:
        // just behind the snout, near the top of the head, a hand out
        const float fx = sinf(c.th), fz = cosf(c.th);   // forward -- see stepSkunk
        const float side = ((c.cryEye & 1) ? 1.0f : -1.0f) * eyeSide;
        ++c.cryEye;
        cubTears_.push_back(Vec3(c.x + fx * eyeFwd + fz * side, c.y + eyeUp, c.z + fz * eyeFwd - fx * side));
    }
}

int Bunnies::nearestMotherBear(const Vec3 &from, bool ape) const {
    int best = -1;
    float bd = 1e30f;
    const int mk = ape ? int(kMarchGorilla) : int(kMarchBear), ck = ape ? int(kMarchGorillaBaby) : int(kMarchBearCub);
    for (size_t i = 0; i < marchers_.size(); ++i) {
        const March &m = marchers_[i];
        if (!m.live || m.kind != mk) continue;
        bool cub = false;
        for (const March &c : marchers_) {
            if (!(c.live && c.kind == ck && c.cx == m.cx && c.cz == m.cz)) continue;
            // ...an infant whose OWN mother this is -- the nearest female to it (see orphanCubs)
            bool mine = true;
            const float md = (m.x - c.x) * (m.x - c.x) + (m.z - c.z) * (m.z - c.z);
            if (ape)
                for (const March &o : marchers_)
                    if (&o != &m && o.live && o.kind == mk && o.cx == c.cx && o.cz == c.cz &&
                        (o.x - c.x) * (o.x - c.x) + (o.z - c.z) * (o.z - c.z) < md)
                        mine = false;
            cub = cub || mine;
        }
        if (!cub) continue;
        const float dx = m.x - from.x, dz = m.z - from.z, d = dx * dx + dz * dz;
        if (d < bd) bd = d, best = int(i);
    }
    return best;
}

bool Bunnies::blocked(float x, float z, float feetY, float hx, float hz) const {
    // WATER IS AN OBSTACLE LIKE ANY OTHER, and saying it here rather than in
    // each caller is what makes it apply to all of them at once: the
    // whisker fan will not point at a lake, a hop will not be taken into
    // one, and a site on one is never claimed.
    if (wet_ && !wetOk_ && wet_(x, z)) return true;   // (not to a swimmer -- see swims)
    // ...AND A HOUSE IS A WALL (user 2026-11-18: "I saw a deer go right through a house.. prevent that from happening"): the
    // OSM houses' footprints, the body's own half width round them -- at the site, in the whisker fan, every step
    if (building && building(x, z)) return true;
    // -- ...AND SO IS THE BEACH (user 2026-09-14: "avoid putting
    //    landmammals on the sand banks") -----------------------------
    //
    // IN HERE RATHER THAN IN THE SPAWN, for the reason the water is: the
    // ask is about where they are PUT, and a gate on the spawn alone would
    // let one wander onto the sand a few seconds later and stand there,
    // which is the same picture arrived at the slow way. One line covers
    // the site claim, the whisker fan and every step.
    //
    // AND IT CANNOT TRAP ONE THAT IS ALREADY THERE. This is asked of a
    // DESTINATION, never of where the animal is, so a marcher that somehow
    // finds itself on a bank has every inland heading open to it -- and
    // stepSkunk's `boxed` counter is the backstop if it does not.
    // ...THE CRAB IS THE ONE THAT KEEPS TO IT (user 2026-10-02: "put them on the
    // beach"): for it the rule is the other way round -- anything not beach is shut
    // ...AND NOTHING ELSE ON IT, PROVOKED OR NOT (user 2026-10-31: "get life off the beaches. im seeing horses on the
    // beaches. just have the crabs on the beaches"): sandOk_ -- a provoked animal following you onto the sand -- let a
    // spooked horse run its band out onto the beach; the beach is shut to all but the crab whatever their mood
    if (curKind_ == kMarchCrab) {
        if (!sand_ || !sand_(x, z)) return true;
    } else if (sand_ && sand_(x, z)) {
        return true;
    }
    // ...AND IN THE STREAMED WORLD EACH KIND KEEPS TO ITS WOODS (user 2026-10-24: "Im also seeing the pine forest life
    // in the shrub land"): the site rule only placed them -- a deer born at the forest's edge walked on into the
    // sagebrush. Now the desert is a wall to the forest's kinds, and the forest to the desert's -- a destination rule like
    // the bank's: one a step over the line still has the headings back open; one deep in it is boxed until recycled
    if (!onlyKinds_.empty() && wood_ && curKind_ >= 0 && curKind_ < kMarchKinds && siteWoods(curKind_) != kWoodAll &&
        !(wood_(x, z) & siteWoods(curKind_)))
        return true;
    // ...AND THE COWS AND CHICKENS KEEP TO OPEN PASTURE (2026-10-04) the same way:
    // the forest is shut to them -- at the site, in the whisker fan, every step
    if (grazer(curKind_) && pasture && !pasture(x, z)) return true;
    // ...AND THE ROADS, MOSTLY (user 2026-11-12: "make the life on the roads more rare"): a road is shut -- at the site,
    // in the whisker fan, every step -- but at its CROSSINGS: one 30 m cell in eight (by its hash) lets an animal over,
    // so a herd still crosses now and then and none stands about on the tarmac. A destination rule like the beach's: one
    // already on a road has every heading off it open
    if (road && road(x, z)) {
        const uint32_t h = uint32_t(int(std::floor(x / 30.0f))) * 73856093u ^ uint32_t(int(std::floor(z / 30.0f))) * 19349663u;
        // (1 in 48 since 2026-11-21 -- "theres way to much life on roads... but dont remove them completely": was 1 in 16,
        //  1 in 8 before 2026-11-19)
        if ((h % 48u) != 0u) return true;
    }
    const float probeY = feetY + 0.2f;   // knee height: what a body would meet
    const float qr = maxf(hx, hz) + 0.5f;
    const std::vector<Solid> &all = solidList();
    const std::vector<uint32_t> &nearIdx = solidsNear(x, z, qr);   // (not `near`: a Windows macro)
    for (const uint32_t si : nearIdx) {
        const Solid &s = all[si];
        if (s.top <= feetY + kBunnyStepM) continue;   // low enough to hop onto
        if (s.hx <= 0.0f || s.hz <= 0.0f) continue;
        if (s.vol) {
            // -- THE WHOLE FOOTPRINT, NOT FIVE POINTS OF IT --------------
            //
            // This was the centre and the four rim extremes, on the
            // argument that a single centre probe lets an overhang sit
            // inside the animal. True, and not enough: five points leave
            // the space BETWEEN them unasked, and a birch trunk is 40 cm
            // across while a mouse is 50 by 140. A trunk fitted neatly
            // into the gap beside the nose -- the animal walked with the
            // tree through its flank, its centre a third of a metre clear,
            // and every probe honestly reported air.
            //
            // solidBoxOverlap is the exact answer and was already in the
            // file, written for the player's own body. It costs a range
            // scan over the one or two models a body is actually near and
            // nothing at all for the rest, which is what its early
            // rejections are for.
            if (solidBoxOverlap(s, x, probeY, z, probeY + 0.1f, hx, hz, VOXEL_M)) return true;
            continue;
        }
        const float ex = s.hx + hx, ez = s.hz + hz;
        const float dx = (x - s.cx) / ex, dz = (z - s.cz) / ez;
        if (dx * dx + dz * dz < 1.0f) return true;
    }
    return false;
}

float Bunnies::marchLeash(const MarchSpec &sp) {
    // THE BIG ANIMALS RANGE. Six metres is v1's leash for a skunk; a
    // camel three metres long on it spent its life turning for home, and
    // a deer on it would pace a room.
    if (std::strcmp(sp.name, "camel") == 0) return 20.0f;
    if (std::strcmp(sp.name, "deer") == 0) return 18.0f;
    if (std::strcmp(sp.name, "buck") == 0) return 22.0f;
    if (std::strcmp(sp.name, "bear") == 0) return 30.0f;
    if (std::strcmp(sp.name, "alligator") == 0) return 15.0f;   // bank and water both -- see swims
    if (std::strcmp(sp.name, "cub") == 0) return 1e6f;   // it follows its mother, not a site
    if (std::strcmp(sp.name, "gorilla") == 0) return 1e6f;   // ...and a female her silverback
    if (std::strcmp(sp.name, "baby gorilla") == 0) return 1e6f;   // ...and an infant its mother
    // ...and a chick its hen, wherever she goes. NOT "chick": that name is the
    // penguin chick's, and the huddle's 3.5 m below would hold it at home.
    if (std::strcmp(sp.name, "baby chick") == 0) return 1e6f;
    if (std::strcmp(sp.name, "crab") == 0) return 14.0f;
    if (std::strcmp(sp.name, "iguana") == 0) return 14.0f;
    if (std::strcmp(sp.name, "wild boar") == 0) return 30.0f;
    if (std::strcmp(sp.name, "silverback") == 0) return 30.0f;
    if (std::strcmp(sp.name, "jaguar") == 0 || std::strcmp(sp.name, "panther") == 0) return 40.0f;
    if (std::strcmp(sp.name, "orangutan") == 0) return 30.0f;
    return (std::strcmp(sp.name, "penguin") == 0 || std::strcmp(sp.name, "chick") == 0)
               ? 3.5f   // 2.5 for five birds; ten need the room
               : kMarchLeashM;
}

bool Bunnies::monkeyTree(float x, float z, float r, float wantX, float wantZ, float nx, float nz, float minD,
                    float *tcx, float *tcz, float *tb, float *tt, float *tr, const float *skipX,
                    const float *skipZ, int nSkip) const {
    const std::vector<Solid> &all = solidList();
    float best = 1e30f;
    bool got = false;
    for (uint32_t si : solidsNear(x, z, r)) {
        const Solid &sd = all[si];
        if (sd.standable || sd.toolOnly || !sd.vol || sd.top - sd.baseY < 6.0f) continue;
        const float dx = sd.cx - x, dz = sd.cz - z;
        if (dx * dx + dz * dz > r * r) continue;
        if (sand_ && sand_(sd.cx, sd.cz)) continue;   // a beach palm: no life on the beach (2026-10-02)
        if (minD > 0.0f) {
            const float ex = sd.cx - nx, ez = sd.cz - nz;
            if (ex * ex + ez * ez < minD * minD) continue;
        }
        bool skip = false;
        for (int k = 0; k < nSkip; ++k) skip = skip || (fabsf(sd.cx - skipX[k]) < 0.05f && fabsf(sd.cz - skipZ[k]) < 0.05f);
        if (skip) continue;
        // UPRIGHT: the trunk's own wood over its footprint at a third and at
        // two thirds of the crown's height (a leaning palm leaves its foot)
        const float hgt = sd.top - sd.baseY;
        bool up = true;
        for (float f : {0.33f, 0.6f})
            up = up && (solidAtWorld(sd, sd.cx, sd.baseY + f * hgt, sd.cz, VOXEL_M) ||
                        solidAtWorld(sd, sd.cx + 0.1f, sd.baseY + f * hgt, sd.cz, VOXEL_M) ||
                        solidAtWorld(sd, sd.cx, sd.baseY + f * hgt, sd.cz + 0.1f, VOXEL_M));
        if (!up) continue;
        const float wx = sd.cx - wantX, wz = sd.cz - wantZ;
        const float score = wx * wx + wz * wz;
        if (score < best) {
            best = score, got = true;
            *tcx = sd.cx, *tcz = sd.cz, *tb = sd.baseY, *tt = sd.top;
            *tr = clampf(maxf(sd.hx, sd.hz), 0.12f, 0.9f);
        }
    }
    return got;
}

void Bunnies::monkeyPerch(March *s, float a) const {
    const std::vector<Solid> &all = solidList();
    const Solid *tree = nullptr;
    for (uint32_t si : solidsNear(s->tcx, s->tcz, 1.0f))
        if (fabsf(all[si].cx - s->tcx) < 0.05f && fabsf(all[si].cz - s->tcz) < 0.05f && all[si].vol) tree = &all[si];
    const float hgt = s->tTop - s->tBase;
    s->px = s->tcx + sinf(a) * (s->tR + 0.3f), s->pz = s->tcz + cosf(a) * (s->tR + 0.3f);
    s->py = s->tBase + 0.65f * hgt;
    if (!tree) return;
    for (int k = 0; k < 8; ++k) {
        const float b = a + float(k) * 0.785f * ((k & 1) ? 1.0f : -1.0f) * float((k + 1) / 2);
        for (float rr : {2.2f, 1.4f, 3.2f}) {
            const float x = s->tcx + sinf(b) * rr, z = s->tcz + cosf(b) * rr;
            float y = 0.0f;
            if (!solidColumnTopBelow(*tree, x, z, s->tTop - 0.8f, VOXEL_M, &y)) continue;
            if (y < s->tBase + 0.45f * hgt) continue;
            s->px = x, s->py = y, s->pz = z;
            return;
        }
    }
}

bool Bunnies::canopyHold(float x, float z, float lo, float hi, float want, float *hy) const {
    const std::vector<Solid> &all = solidList();
    float best = 1e30f, bestD = 1e30f;
    for (uint32_t si : solidsNear(x, z, 0.5f)) {
        const Solid &sd = all[si];
        if (sd.standable || sd.toolOnly || !sd.vol) continue;
        float px = 0.0f, pz = 0.0f;
        solidModelSpace(sd, x, z, &px, &pz);
        const int mx = int(floorf(px / VOXEL_M)), mz = int(floorf(pz / VOXEL_M));
        if (mx < 0 || mz < 0 || mx >= int(sd.msx) || mz >= int(sd.msz)) continue;
        const int y0 = maxi(1, int(floorf((lo - sd.baseY) / VOXEL_M))), y1 = mini(int(sd.vsy) - 1, int(floorf((hi - sd.baseY) / VOXEL_M)));
        for (int my = y0; my <= y1; ++my)
            if (solidVoxel(sd, mx, my, mz) && !solidVoxel(sd, mx, my - 1, mz)) {
                const float y = sd.baseY + float(my) * VOXEL_M;
                if (fabsf(y - want) < bestD) bestD = fabsf(y - want), best = y;
            }
    }
    if (best > 1e29f) return false;
    *hy = best;
    return true;
}

bool Bunnies::monkeyRoute(March *s, float ax, float ay, float az, float bx, float by, float bz) const {
    // ANY CLIMBER (2026-10-02: the orangutan too) -- its own reach, and the
    // heights below grown with it from the monkey's (k = 1 for the monkey)
    const mammalgen::Species msp = speciesOf(s->kind);
    const mammalgen::Climber cl = mammalgen::climberOf(msp);
    const float size = mammalgen::sizeOf(msp);
    const float k = cl.gripZ * size / (mammalgen::kMonkeyGripZ * mammalgen::sizeOf(mammalgen::kSpiderMonkey));
    const float step = cl.reach * size;   // the monkey's 1 m: one hand to the next
    const float dx = bx - ax, dz = bz - az, L = sqrtf(dx * dx + dz * dz);
    const int n = mini(March::kMaxHolds, maxi(3, int(L / step + 0.5f) + 1));
    if (L / float(n - 1) > step * 1.35f) return false;   // too far for the holds we can keep
    const float sx = -dz / maxf(L, 1e-3f), sz = dx / maxf(L, 1e-3f);   // across the line
    bool found[March::kMaxHolds] = {};
    int miss = 0, run = 0;
    // THE HOLDS FOLLOW ONE ANOTHER, NOT THE STRAIGHT LINE. Each is looked for
    // round the last one's height -- a reach up of at most 1.7 m, a drop of up
    // to 3.5 -- drawn toward the line between the seats, so the hand-line
    // climbs or falls through the crowns as they come instead of being
    // refused for a branch that sits 2-4 m above the line (2026-10-01: every
    // refusal was a rise).
    float lvl = ay + 1.3f * k;
    for (int q = 0; q < n; ++q) {
        const float t = float(q) / float(n - 1);
        const float x = ax + dx * t, z = az + dz * t, yb = ay + (by - ay) * t;
        const float want = lvl + clampf(yb + 1.3f * k - lvl, -1.0f * k, 0.8f * k);
        float hy = 0.0f;
        for (float off : {0.0f, 0.5f, -0.5f, 1.0f, -1.0f})
            // in the crown round the seats' line: a spider monkey travels THROUGH the canopy
            if (canopyHold(x + sx * off, z + sz * off, lvl - 3.5f * k, lvl + 1.7f * k, want, &hy)) {
                s->holdX[q] = x + sx * off, s->holdZ[q] = z + sz * off, s->holdY[q] = hy;
                found[q] = true;
                lvl = hy;
                break;
            }
        if (found[q]) run = 0;
        else if (++run > 2 || q == 0 || q == n - 1) {   // open air, or no hold at either end
            static const bool watch = std::getenv("V2_MONKEY_WATCH") != nullptr;
            if (watch) std::printf("MONKEY route refused: no hold at %d of %d (%.1f m)\n", q, n, double(L));
            return false;
        }
        miss += !found[q];
    }
    // the gaps: a reach across, at the height between their neighbours
    for (int q = 1; q < n - 1; ++q) {
        if (found[q]) continue;
        int a = q - 1, b = q + 1;
        while (!found[b]) ++b;
        const float t = float(q - a) / float(b - a);
        const float x = ax + dx * float(q) / float(n - 1), z = az + dz * float(q) / float(n - 1);
        s->holdX[q] = x, s->holdZ[q] = z, s->holdY[q] = s->holdY[a] + (s->holdY[b] - s->holdY[a]) * t;
    }
    // no hold far higher than the last: a hand reaches about 1.8 m; a drop of up to 4 m is a spider monkey's ordinary leap down
    for (int j = 1; j < n; ++j)
        if (s->holdY[j] - s->holdY[j - 1] > 1.8f * k || s->holdY[j - 1] - s->holdY[j] > 4.0f * k) {
            static const bool watchRef = std::getenv("V2_MONKEY_WATCH") != nullptr;
            if (watchRef) std::printf("MONKEY route refused: hold %d is %+.1f m from the last" "%c", j, double(s->holdY[j] - s->holdY[j - 1]), 10);
            return false;
        }
    s->nHold = uint8_t(n);
    s->prog = 0.0f;
    (void)miss;
    return true;
}

auto Bunnies::speciesOf(int kind) -> mammalgen::Species {
    return kind == kMarchBear      ? mammalgen::kBear
           : kind == kMarchBearCub ? mammalgen::kCub
           : kind == kMarchBuck    ? mammalgen::kBuck
           : kind == kMarchCaribou ? mammalgen::kCaribou
           : kind == kMarchMuskOx  ? mammalgen::kMuskOx
           : kind == kMarchFox     ? mammalgen::kFox
           : kind == kMarchPolarBear ? mammalgen::kPolarBear
           : kind == kMarchWalrus  ? mammalgen::kWalrus
           : kind == kMarchPenguin ? mammalgen::kPenguin
           : kind == kMarchPenguinChick ? mammalgen::kPenguinChick
           : kind == kMarchSkunk ? mammalgen::kSkunk
           : kind == kMarchSquirrel ? mammalgen::kSquirrel
           : kind == kMarchRedFox ? mammalgen::kRedFox
           : kind == kMarchMoose ? mammalgen::kMoose
           : kind == kMarchPorcupine ? mammalgen::kPorcupine
           : kind == kMarchArmadillo ? mammalgen::kArmadillo
           : kind == kMarchMouse ? mammalgen::kMouse
           : kind == kMarchWhitetail ? mammalgen::kWhitetail
           : kind == kMarchWhitetailBuck ? mammalgen::kWhitetailBuck
           : kind == kMarchWolf ? mammalgen::kWolf
           : kind == kMarchWolfPup ? mammalgen::kWolfPup
           : kind == kMarchBeaver ? mammalgen::kBeaver
           : kind == kMarchHare ? mammalgen::kHare
           : kind == kMarchSnowBunny ? mammalgen::kSnowRabbit
           : kind == kMarchRabbit ? mammalgen::kRabbit
           : kind == kMarchChipmunk ? mammalgen::kChipmunk
           : kind == kMarchGrouse ? mammalgen::kGrouse
           : kind == kMarchMonkey ? mammalgen::kSpiderMonkey
           : kind == kMarchGorilla ? mammalgen::kGorilla
           : kind == kMarchSilverback ? mammalgen::kSilverback
           : kind == kMarchOrangutan ? mammalgen::kOrangutan
           : kind == kMarchJaguar ? mammalgen::kJaguar
           : kind == kMarchPanther ? mammalgen::kPanther
           : kind == kMarchGorillaBaby ? mammalgen::kGorillaBaby
           : kind == kMarchChick ? mammalgen::kChick
           : kind == kMarchCrab ? mammalgen::kCrab
           : kind == kMarchIguana ? mammalgen::kIguana
           : kind == kMarchWildBoar ? mammalgen::kWildBoar
           : kind == kMarchElk ? mammalgen::kCaribou   // (no grown elk: the caribou, if the bake is missing)
           : kind == kMarchMountainGoat ? mammalgen::kCaribou   // (no grown goat: the caribou, if the bake is missing)
           : kind == kMarchChicken ? mammalgen::kGrouse   // (no grown chicken: the grouse, likewise)
           : kind == kMarchRooster ? mammalgen::kGrouse
           : kind == kMarchRaccoon ? mammalgen::kSkunk   // (no grown raccoon: the skunk, if the bake is missing)
           : kind == kMarchCow ? mammalgen::kCaribou     // (no grown cow: the caribou, likewise)
           : kind == kMarchHorse ? mammalgen::kCaribou   // (no grown horse: the caribou, likewise)
           : kind == kMarchTurkey ? mammalgen::kGrouse   // (no grown turkey: the grouse, if the bake is missing)
                                   : mammalgen::kDoe;
}

// THE MOOSE AND THE BEARS CHARGE AT ONCE (user 2026-10-06: "when you shoot
// the moose, it pauses for a second before chasing the player. remove that
// pause, it should run instantly after the player. apply the same thing to the
// bear"): struck, they skip the rear-up / stare (kBearRearSec) and come.
// ...AND THE WILD BOAR (user 2026-10-07: "make the wild boar attack instantly when
// the player hits it, just like the bear does") -- and its sounder with it.
static bool chargesAtOnce(int kind) {
    return kind == kMarchMoose || kind == kMarchBear || kind == kMarchPolarBear || kind == kMarchWildBoar ||
           kind == kMarchWolf;   // (a wolf does not rear -- 2026-10-28)
}

bool Bunnies::provoke(int i) {
    if (i < 0 || i >= int(marchers_.size())) return false;
    // (A DEAD PUP STILL ROUSES ITS PACK -- user 2026-11-21: "when I kill a wolf cub... have the wolf pack attack the
    //  player": the killing blow is the one that counts, and by then the pup is no longer live)
    const bool deadPup = !marchers_[size_t(i)].live && marchers_[size_t(i)].kind == kMarchWolfPup;
    if (!marchers_[size_t(i)].live && !deadPup) return false;
    bool roused = false;
    // A HIT MOOSE HUNTS YOU, from however far it was hit (user 2026-10-13: "the moose is running away when hit with a
    // bullet. the moose should hunt the player") -- it ran from a hit past kMooseHuntM since 10-12, which a rifle round
    // always is; now it comes as below, and chases to kMooseChaseM (stepSkunk)
    // A HIT DEER BOLTS -- at once, no freeze and stare first: it has
    // already found out what is there.
    {
        March &d = marchers_[size_t(i)];
        if (herdOf(d.kind) || d.kind == kMarchFox) {
            d.woundedUntil = clock_ + kDeerWoundSec;
            d.alertT = 0.0f;
            d.alertCool = clock_ + 15.0f;
            d.restT = 0.0f;
            d.seek = false;
        }
    }
    const March &hit = marchers_[size_t(i)];
    for (March &m : marchers_) {
        // (and a struck wolf comes for you, day or night -- the neutral wolf, 2026-10-28; not in fights(), which would
        //  have it rear like a bear on seeing you)
        if (!m.live || !(fights(m.kind) || m.kind == kMarchWolf)) continue;
        const bool self = &m == &hit;
        const bool mother = (m.kind == kMarchBear && hit.kind == kMarchBearCub && m.cx == hit.cx && m.cz == hit.cz) ||
                            // ...AND THE SILVERBACK HIS FEMALES (2026-10-02)
                            (m.kind == kMarchSilverback && (hit.kind == kMarchGorilla || hit.kind == kMarchGorillaBaby) &&
                             m.cx == hit.cx && m.cz == hit.cz);
        // THE MUSKOX HERD DEFENDS ITS OWN: every one within the alarm's
        // reach of the struck one comes too.
        const float hx = m.x - hit.x, hz = m.z - hit.z;
        // ...AND THE BOAR'S SOUNDER (2026-10-02)
        const bool herd = m.kind == hit.kind && (m.kind == kMarchMuskOx || m.kind == kMarchWildBoar) &&
                          hx * hx + hz * hz < kHerdAlarmM * kHerdAlarmM;
        // ...AND A PUP'S PACK (user 2026-11-21: "when I kill a wolf cub... have the wolf pack attack the player.. make
        // sure they have red eyes"): every grown wolf of its cell -- a pack's pups share its cell -- comes for you, day
        // or night, at once (chargesAtOnce), until you are away or dead; their eyes burn red the while (tickNightEyes)
        const bool pack = m.kind == kMarchWolf && hit.kind == kMarchWolfPup && m.cx == hit.cx && m.cz == hit.cz;
        if (!self && !mother && !herd && !pack) continue;
        if (m.angryUntil <= clock_) {
            // up on its hind legs first -- then it comes; the moose and the
            // bears come at once (see chargesAtOnce), and the flee-onset alert
            // below is held off so it cannot stop them a moment later
            const bool atOnce = chargesAtOnce(m.kind);
            m.alertT = atOnce ? 0.0f : kBearRearSec;
            if (atOnce) m.alertCool = clock_ + 15.0f;
            m.restT = 0.0f;
            m.seek = false;
            roused = true;
        }
        // -- ...AND IT DOES NOT GIVE UP ON A CLOCK (user 2026-09-30: "when I
        //    shot the bear, it started to chase me, then it stopped ... it
        //    should continously chase the player until the player is either
        //    dead or out of range") -- the 30 s anger ran out mid-chase and
        //    the bear simply stood down with you in front of it. Now it
        //    lasts until you are kBearChaseM away (stepSkunk: "you got
        //    away") or dead (calmAll, from the app's death).
        m.angryUntil = kAngerUntilCaught;
    }
    return roused;
}

auto Bunnies::altLookDirOf(int k) -> const char * {
    // NO SECOND LOOKS ANY MORE (user 2026-10-05: "bake in all of the newer animal
    // models and discard the old ones"). Model 1 was the newer one for every
    // species that had a model 2 -- WildMesh's doe, alligator, black bear and cub,
    // red fox and boar -- so those are now the only looks, and the old frames
    // (deer_doe_old, alligator_old, bear_old, bear_cub_old, redfox_old) and the
    // grown boar's model 2 are gone. The machinery stays for a future model 2;
    // the backslash is the sway's now (app_input.cpp). What was here:
    (void)k;
    return nullptr;
#if 0
    switch (k) {
        // (the buck had its Sketchfab one here -- discarded, user 2026-10-02:
        //  "keep model 1, discard model 2 buck")
        case kMarchDeer: return "deer_doe_old";    // the Sketchfab doe (user: "keep the old doe and let me switch")
        // a gen_ dir is a GROWN second model (mammalgen), not a baked strip
        case kMarchWildBoar: return "gen_wildboar";   // the grown boar (2026-10-04)
        // (the iguana's grown model 2 was here -- removed, user 2026-10-05:
        //  "remove iguana model 2. keep model 1"; satishasc's is the only look)
        // THE OLD BEAR, CUB AND ALLIGATOR (user 2026-10-04: "swap out the
        // alligator model for the new one, make sure to use \ to swap" / "do
        // the same for the bear"): WildMesh's Black Bear and American Alligator
        // are worn; the frames they replaced were kept under *_old.
        case kMarchAlligator: return "alligator_old";   // Muhammad's, painted
        case kMarchBear: return "bear_old";             // the brown-bear mesh painted black
        case kMarchBearCub: return "bear_cub_old";
        // THE OLD RED FOX (user 2026-10-04: "can you use wildmesh's realisitic
        // fox"): WildMesh's Fox_1 is worn, the Sketchfab fox kept here
        case kMarchRedFox: return "redfox_old";
        // (the wolf's grown model 2 was here -- removed, user 2026-10-04: "also
        //  remove the wolfs model 2 from the keybind"; gen_wolf stays the
        //  missing-files fallback)
        default: return nullptr;
    }
#endif
}

void Bunnies::loadAltLook(World &world, int k) {
    const char *alt = altLookDirOf(k);
    if (!alt) return;
    const std::string life = lifeDir_;
    swapLook(k);
    speed_[k] = kMarchSpec[k].speed, fleeSpeed_[k] = kMarchSpec[k].fleeSpeed;
    fps_[k] = kMarchSpec[k].fps, fleeFps_[k] = kMarchSpec[k].fleeFps;
    manBodyHX_[k] = manBodyHZ_[k] = 0.0f;
    const std::string base = life + "/" + alt;
    // A GROWN SECOND MODEL (a gen_ dir -- the boar's, 2026-10-04): the
    // generator's walk and clips, as a row with no baked strip loads them
    if (std::strncmp(alt, "gen_", 4) == 0 && mammalMarcher(k)) {
        loadStrip(world, base, 16, &march_[k], kMarchSpec[k].name, &marchHX_[k], &marchHZ_[k],
                  kMarchSpec[k].matchTol);
        baked_[k] = false;
        for (int c = 0; c < kClipCount; ++c) clipSpec_[k][c] = mammalgen::clipSpec(speciesOf(k), c);
        for (int c = kClipRun; c < kClipCount; ++c)
            loadGenClip(world, speciesOf(k), c, &clips_[k][c], kMarchSpec[k].name, kMarchSpec[k].matchTol);
        if (k == kMarchWildBoar && !march_[k].empty()) marchHX_[k] = 0.34f, marchHZ_[k] = 1.20f;   // its grown body
    } else
        loadStrip(world, base + "/walk", kMarchSpec[k].frames, &march_[k], kMarchSpec[k].name, &marchHX_[k],
                  &marchHZ_[k], kMarchSpec[k].matchTol);
    if (!march_[k].empty() && std::strncmp(alt, "gen_", 4) != 0) {
        baked_[k] = true;
        for (int c = 0; c < kClipCount; ++c)
            clipSpec_[k][c] = mammalMarcher(k) ? mammalgen::clipSpec(speciesOf(k), c) : mammalgen::ClipSpec{};
        readManifest(k, base + "/clips.json");
        for (int c = kClipRun; c < kClipCount; ++c) loadBakedClip(world, base, c, &clips_[k][c], kMarchSpec[k].name);
        if (manBodyHX_[k] > 0.0f) marchHX_[k] = manBodyHX_[k], marchHZ_[k] = manBodyHZ_[k];
    }
    swapLook(k);
    hasAlt_[k] = !alt_[k].march.empty();
    std::printf("  %-8s model 2 (%s): %s%c", kMarchSpec[k].name, alt, hasAlt_[k] ? "loaded" : "FAILED", 10);
    std::fflush(stdout);
}

int Bunnies::reloadLifeDir(World &world, const std::string &dir) {
    int done = 0;
    for (int k = 0; k < kMarchKinds; ++k) {
        const char *alt = altLookDirOf(k);
        const bool two = alt && dir == alt && hasAlt_[k] && !altPending_[k];
        if (baseOf(kMarchSpec[k].dir) != dir && !two) continue;
        const bool swapped = altWorn_[k];
        if (swapped) swapLook(k);   // model 1 back in the live arrays while both are touched
        const bool worn = baked_[k] && !march_[k].empty() && baseOf(kMarchSpec[k].dir) == dir;
        // -- ...AND A GROWN ANIMAL'S FIRST BAKE (user 2026-10-05: "can you fix this
        //    to make it live", the iguana that was grown at load and then baked
        //    from satishasc's model). Its strip is read as a worn one, every one
        //    of its animals is moved to the same fraction of its new clips (they
        //    change length -- the grown idle is many frames, the baked one is
        //    one), and a grown model 2 becomes available on the backslash.
        const bool firstBake = !baked_[k] && !march_[k].empty() && baseOf(kMarchSpec[k].dir) == dir;
        if (firstBake) {
            const float w0 = float(maxi(1, int(march_[k].size())));
            float c0[kClipCount];
            for (int c = 0; c < kClipCount; ++c) c0[c] = float(maxi(1, int(clips_[k][c].size())));
            if (reloadWornLook(world, k)) {
                ++done;
                const float w1 = float(maxi(1, int(march_[k].size())));
                for (March &m : marchers_) {
                    if (m.kind != k) continue;
                    m.frame = fmodf(m.frame / w0 * w1, w1);
                    if (m.clip >= 0 && m.clip < kClipCount) {
                        const float n1 = float(maxi(1, int(clips_[k][m.clip].size())));
                        m.cf = minf(n1 - 0.001f, m.cf / c0[m.clip] * n1);
                    }
                }
                if (alt && std::strncmp(alt, "gen_", 4) == 0 && !hasAlt_[k]) hasAlt_[k] = altPending_[k] = true;
                if (k == kMarchIguana) marchHX_[k] = 0.25f;   // its trunk, not its sprawl -- see init
            }
        }
        if (worn && reloadWornLook(world, k)) ++done;
        if (two) {
            Look keep;
            std::swap(keep, alt_[k]);
            loadAltLook(world, k);
            if (alt_[k].march.empty()) std::swap(keep, alt_[k]), hasAlt_[k] = true;
            else ++done;
        }
        if (swapped) swapLook(k);
    }
    return done;
}

bool Bunnies::reloadWornLook(World &world, int k) {
    const MarchSpec &sp = kMarchSpec[k];
    const std::string base = lifeDir_ + "/" + baseOf(sp.dir);
    Look old;
    swapLook(k, old);
    speed_[k] = sp.speed, fleeSpeed_[k] = sp.fleeSpeed;
    fps_[k] = sp.fps, fleeFps_[k] = sp.fleeFps;
    manBodyHX_[k] = manBodyHZ_[k] = 0.0f;
    loadStrip(world, lifeDir_ + "/" + sp.dir, sp.frames, &march_[k], sp.name, &marchHX_[k], &marchHZ_[k],
              sp.matchTol);
    if (march_[k].empty()) {   // a half-written or broken strip: keep what was worn
        swapLook(k, old);
        std::printf("live: %s -- %s will not load, the old frames kept%c", sp.name, base.c_str(), 10);
        return false;
    }
    baked_[k] = true;
    const bool mammal = mammalMarcher(k);
    for (int c = 0; c < kClipCount; ++c)
        clipSpec_[k][c] = mammal ? mammalgen::clipSpec(speciesOf(k), c) : mammalgen::ClipSpec{};
    readManifest(k, base + "/clips.json");
    for (int c = kClipRun; c < kClipCount; ++c) {
        loadBakedClip(world, base, c, &clips_[k][c], sp.name);
        if (clips_[k][c].empty()) std::swap(clips_[k][c], old.clips[c]);   // a clip not on disk keeps its old frames
    }
    if (manBodyHX_[k] > 0.0f) marchHX_[k] = manBodyHX_[k], marchHZ_[k] = manBodyHZ_[k];
    else marchHX_[k] = old.hx, marchHZ_[k] = old.hz;
    if (k == kMarchIguana) marchHX_[k] = 0.25f;   // its trunk, not its sprawl -- see init
    std::printf("live: %s -- %zu walk frames reloaded from %s%c", sp.name, march_[k].size(), base.c_str(), 10);
    return true;
}

bool Bunnies::toggleLook(World &world, int k) {
    // A MODEL 2 TAKEN AWAY WHILE THE GAME RAN (the iguana's, 2026-10-05): the
    // flag set at load still says there is one, and swapping in an empty look
    // would make the animal vanish
    if (k >= 0 && k < kMarchKinds && !altLookDirOf(k)) {
        if (altWorn_[k]) swapLook(k), altWorn_[k] = false;
        hasAlt_[k] = altPending_[k] = false;
        return false;
    }
    if (hasAltLook(k) && altPending_[k]) {   // the first press: load it now
        altPending_[k] = false;
        loadAltLook(world, k);
    }
    if (!hasAltLook(k)) return false;
    const float w0 = float(maxi(1, int(march_[k].size())));
    float c0[kClipCount];
    for (int c = 0; c < kClipCount; ++c) c0[c] = float(maxi(1, int(clips_[k][c].size())));
    swapLook(k);
    altWorn_[k] = !altWorn_[k];
    const float w1 = float(maxi(1, int(march_[k].size())));
    for (March &m : marchers_) {
        if (m.kind != k) continue;
        m.frame = fmodf(m.frame / w0 * w1, w1);
        if (m.clip >= 0 && m.clip < kClipCount) {
            const float n1 = float(maxi(1, int(clips_[k][m.clip].size())));
            m.cf = minf(n1 - 0.001f, m.cf / c0[m.clip] * n1);
        }
    }
    return true;
}

auto Bunnies::genDirOf(int k) -> const char * {
    switch (k) {
        case kMarchDeer: return "gen_deer";
        case kMarchBuck: return "gen_buck";
        case kMarchBear: return "gen_bear";
        case kMarchBearCub: return "gen_bearcub";
        case kMarchCaribou: return "gen_caribou";
        case kMarchMuskOx: return "gen_muskox";
        case kMarchFox: return "gen_arcticfox";
        case kMarchPolarBear: return "gen_polarbear";
        case kMarchWalrus: return "gen_walrus";
        case kMarchPenguin: return "gen_penguin";
        case kMarchPenguinChick: return "gen_penguinchick";
        case kMarchCamel: return "gen_camel";
        case kMarchSkunk: return "gen_skunk";
        case kMarchSquirrel: return "gen_squirrel";
        case kMarchRedFox: return "gen_redfox";
        case kMarchMoose: return "gen_moose";
        case kMarchPorcupine: return "gen_porcupine";
        case kMarchArmadillo: return "gen_armadillo";
        case kMarchMouse: return "gen_mouse";
        case kMarchWhitetail: return "gen_whitetail";
        case kMarchWhitetailBuck: return "gen_whitetailbuck";
        case kMarchWolf: return "gen_wolf";
        case kMarchWolfPup: return "gen_wolfpup";
        case kMarchBeaver: return "gen_beaver";
        case kMarchHare: return "gen_hare";
        case kMarchSnowBunny: return "gen_snowrabbit";
        case kMarchRabbit: return "gen_rabbit";   // (the fallback only -- the rabbit is baked, 2026-12-08)
        case kMarchChipmunk: return "gen_chipmunk";
        case kMarchGrouse: return "gen_grouse";
        case kMarchMonkey: return "gen_monkey";
        case kMarchGorilla: return "gen_gorilla";
        case kMarchSilverback: return "gen_silverback";
        case kMarchOrangutan: return "gen_orangutan";
        case kMarchJaguar: return "gen_jaguar";
        case kMarchPanther: return "gen_panther";
        case kMarchGorillaBaby: return "gen_gorillababy";
        case kMarchChick: return "gen_chick";
        case kMarchCrab: return "gen_crab";
        case kMarchIguana: return "gen_iguana";
        case kMarchWildBoar: return "gen_wildboar";
        case kMarchElk: return "gen_caribou";   // (the fallback only -- the elk is baked)
        case kMarchMountainGoat: return "gen_caribou";   // (the fallback only -- the goat is baked)
        case kMarchChicken: return "gen_grouse";   // (the fallback only -- the chicken is baked)
        case kMarchCow: return "gen_caribou";      // (the fallback only -- the cow is baked)
        case kMarchHorse: return "gen_caribou";    // (the fallback only -- the horse is baked)
        case kMarchTurkey: return "gen_grouse";    // (the fallback only -- the turkey is baked)
        case kMarchRooster: return "gen_grouse";
        case kMarchRaccoon: return "gen_skunk";   // (the fallback only -- the raccoon is baked)
        case kMarchAlligator: return "alligator";   // the hand-made strip
        default: return nullptr;
    }
}

void Bunnies::loadBakedClip(World &world, const std::string &base, int clip, std::vector<Frame> *out, const char *what) {
    loadBakedDir(world, base, clipName(clip), out, what);
}

void Bunnies::loadBakedDir(World &world, const std::string &base, const std::string &sub, std::vector<Frame> *out, const char *what) {
    // READ ON EVERY CORE, REGISTERED IN ORDER (the boot-time pass,
    // 2026-09-29): the camel's, deer's and bears' ~750 baked frames were
    // read one file at a time. The registration below is untouched -- it
    // stops at the first frame that is not there, as the loop always did.
    std::vector<std::future<std::pair<bool, VoxModel>>> reads;
    for (int f = 0; f < 64; ++f) {
        char path[600];
        std::snprintf(path, sizeof path, "%s/%s/%02d.vox", base.c_str(), sub.c_str(), f);
        reads.push_back(std::async(std::launch::async, [p = std::string(path)] {
            std::pair<bool, VoxModel> r;
            std::string err, q = p;
            const bool cock = roosterPath(&q);   // see ai/roostergen.h
            r.first = voxLoad(q, &r.second, &err);
            if (r.first && cock) roosterize(r.second);
            return r;
        }));
    }
    std::vector<std::pair<bool, VoxModel>> got;
    got.reserve(reads.size());
    for (auto &rd : reads) got.push_back(rd.get());
    for (int f = 0; f < 64; ++f) {
        if (!got[size_t(f)].first) break;
        const VoxModel &mo = got[size_t(f)].second;
        int sx = 0, sy = 0, sz = 0;
        // EXACT colours (tolerance 1): the coat as the artist painted it
        const int m = world.addFlyerModel(mo, what, &sx, &sy, &sz, true, 1, true);
        if (m < 0) { out->clear(); return; }
        addCoats(world, mo, m, what, 1);   // (the horse's white and black -- see addCoats)
        Frame fr;
        fr.model = m, fr.sx = sx, fr.sy = sy, fr.sz = sz;
        out->push_back(fr);
    }
}

void Bunnies::readManifest(int k, const std::string &path0) {
    std::string path = path0;
    roosterPath(&path);   // the rooster times his clips as the hen does
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return;
    std::string t;
    char buf[4096];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) t.append(buf, n);
    std::fclose(f);
    auto num = [&](const char *sect, const char *key, float def) {
        const size_t c = t.find(std::string("\"") + sect + "\"");
        if (c == std::string::npos) return def;
        const size_t e = t.find('}', c);
        const size_t kk = t.find(std::string("\"") + key + "\"", c);
        if (kk == std::string::npos || kk > e) return def;
        const size_t colon = t.find(':', kk);
        return colon == std::string::npos ? def : float(std::atof(t.c_str() + colon + 1));
    };
    for (int c = 0; c < kClipCount; ++c) {
        mammalgen::ClipSpec &cs = clipSpec_[k][c];
        cs.fps = num(clipName(c), "fps", cs.fps);
        cs.loopFrom = int(num(clipName(c), "loopFrom", float(cs.loopFrom)));
        cs.frames = int(num(clipName(c), "frames", float(cs.frames)));
        cs.hold = int(num(clipName(c), "hold", float(cs.hold)));
        cs.down = int(num(clipName(c), "down", float(cs.down)));
    }
    // THE SPEEDS THE CLIPS WERE ANIMATED AT, so the planted feet hold
    const float ws = num("walk", "speed", 0.0f), rs = num("run", "speed", 0.0f);
    if (ws > 0.05f) speed_[k] = ws, fps_[k] = clipSpec_[k][kClipWalk].fps;
    if (rs > 0.05f) fleeSpeed_[k] = rs, fleeFps_[k] = clipSpec_[k][kClipRun].fps;
    else if (clipSpec_[k][kClipRun].frames > 0 && t.find("\"run\"") != std::string::npos)
        fleeFps_[k] = clipSpec_[k][kClipRun].fps;   // a run clip with no measured speed: the row's speed
    else if (ws > 0.05f) fleeFps_[k] = fps_[k] * fleeSpeed_[k] / speed_[k];   // no run clip: the walk, quicker
    // THE MOUSE RUNS FROM YOU TWICE AS FAST (user 2026-11-23: "make the mouse 2x faster when running from the player"):
    // the rat's clips measured 1.54 m/s -- its row's 8.0 (11-22, "twice as fast when running") never reached the game,
    // this file's speeds win -- so the x2 is applied here, to the speed it really runs at, and its run's frames go
    // twice as fast with it so the feet still meet the ground they cover
    static constexpr float kMouseRunX = 2.0f;
    if (k == kMarchMouse) fleeSpeed_[k] *= kMouseRunX, fleeFps_[k] *= kMouseRunX;
    manBodyHX_[k] = num("body", "hx", 0.0f), manBodyHZ_[k] = num("body", "hz", 0.0f);
    std::printf("  %-8s baked: walk %.2f m/s @ %.1f fps, run %.2f m/s @ %.1f fps, body %.2f x %.2f m\n",
                kMarchSpec[k].name, double(speed_[k]), double(fps_[k]), double(fleeSpeed_[k]),
                double(fleeFps_[k]), double(manBodyHX_[k] * 2), double(manBodyHZ_[k] * 2));
}

void Bunnies::loadGenClip(World &world, mammalgen::Species sp, int clip, std::vector<Frame> *out, const char *what,
                     int matchTol) {
    const mammalgen::ClipSpec cs = mammalgen::clipSpec(sp, clip);
    // grown on every core, registered in order -- see loadStrip
    std::vector<std::future<VoxModel>> grow;
    for (int f = 0; f < cs.frames; ++f)
        grow.push_back(std::async(std::launch::async, [sp, clip, f] { return mammalgen::frame(sp, clip, f); }));
    for (int f = 0; f < cs.frames; ++f) {
        const VoxModel mo = grow[size_t(f)].get();
        int sx = 0, sy = 0, sz = 0;
        const int m = world.addFlyerModel(mo, what, &sx, &sy, &sz, true,
                                          1 /*exact colours -- user 2026-11-30 "double check the color pallete on life"; was matchTol or kModelMatch*/,
                                          /*avoidFoliage=*/true);
        if (m < 0) { out->clear(); return; }
        Frame fr;
        fr.model = m;
        fr.sx = sx;
        fr.sy = sy;
        fr.sz = sz;
        out->push_back(fr);
    }
}

void Bunnies::closestSeg(const Body &p, const Body &q, float *dx, float *dz) {
    // closest points of two segments in the plane (Ericson 5.1.9)
    const float d1x = p.ax * 2.0f * p.a, d1z = p.az * 2.0f * p.a, d2x = q.ax * 2.0f * q.a, d2z = q.az * 2.0f * q.a;
    const float p1x = p.x - p.ax * p.a, p1z = p.z - p.az * p.a, p2x = q.x - q.ax * q.a, p2z = q.z - q.az * q.a;
    const float rx = p1x - p2x, rz = p1z - p2z;
    const float aa = d1x * d1x + d1z * d1z, ee = d2x * d2x + d2z * d2z, ff = d2x * rx + d2z * rz;
    float u = 0.0f, v = 0.0f;
    if (aa <= 1e-6f && ee <= 1e-6f) {
    } else if (aa <= 1e-6f) {
        v = clampf(ff / ee, 0.0f, 1.0f);
    } else {
        const float cc = d1x * rx + d1z * rz;
        if (ee <= 1e-6f) {
            u = clampf(-cc / aa, 0.0f, 1.0f);
        } else {
            const float bb = d1x * d2x + d1z * d2z, den = aa * ee - bb * bb;
            u = den > 1e-6f ? clampf((bb * ff - cc * ee) / den, 0.0f, 1.0f) : 0.0f;
            v = (bb * u + ff) / ee;
            if (v < 0.0f) v = 0.0f, u = clampf(-cc / aa, 0.0f, 1.0f);
            else if (v > 1.0f) v = 1.0f, u = clampf((bb - cc) / aa, 0.0f, 1.0f);
        }
    }
    *dx = (p1x + d1x * u) - (p2x + d2x * v);
    *dz = (p1z + d1z * u) - (p2z + d2z * v);
}

void Bunnies::huntRabbit(March *s, uint32_t i) {
    const bool was = s->hunt;
    s->hunt = false;
    static const bool kWhy = std::getenv("V2_HUNT_WHY") != nullptr;   // a TEST knob: each fox, once a second
    if (kWhy && s->kind == kMarchRedFox && int(clock_ * 60.0f) % 60 == 0) {
        float nb = 1e9f;
        for (const Bunny &b : buns_)
            if (b.live) nb = fminf(nb, sqrtf((b.x - s->x) * (b.x - s->x) + (b.z - s->z) * (b.z - s->z)));
        std::printf("[hunt] fox %u act %.2f hunting %d play %d spooked %d cool %.0f bunny %.1f m hour %.1f\n", i,
                    double(marchActivity(s->kind, gDayHour)), int(was), int(s->play), int(s->spooked),
                    double(s->huntCool - clock_), double(nb), double(gDayHour));
    }
    if (s->kind != kMarchRedFox || s->play || s->spooked || clock_ < s->huntCool) return;
    if (!was && (marchActivity(s->kind, gDayHour) < 0.5f || rnd(i, uint32_t(clock_ * 2.0f)) > 0.02f)) return;
    const float r = was ? kFoxLoseRabbitM : kFoxSeeRabbitM;
    const Bunny *prey = nullptr;
    float best = r * r;
    for (const Bunny &b : buns_) {
        if (!b.live || b.dying >= 0.0f || fabsf(b.y - s->y) > 3.0f) continue;
        const float dx = b.x - s->x, dz = b.z - s->z, d2 = dx * dx + dz * dz;
        if (d2 < best) best = d2, prey = &b;
    }
    if (!prey) return;
    if (best < kFoxPounceM * kFoxPounceM) {   // the pounce -- and the miss
        s->huntCool = clock_ + kFoxHuntCoolS;
        return;
    }
    s->hunt = s->play = s->chaser = true;
    s->fx = prey->x, s->fz = prey->z;
    s->restT = 0.0f;
    s->seek = false;
    s->flee = true;
}

const char *Bunnies::marchName(int kind) const { return (kind >= 0 && kind < kMarchKinds) ? kMarchSpec[kind].name : ""; }

void Bunnies::behave(March *s, uint32_t i, float dt, float px, float pz) {
    // ONE THAT BOLTS TAKES THE REST WITH IT. Only an animal the PLAYER
    // spooked raises the alarm -- counting ones the alarm itself set off
    // would let two deer keep each other running for ever.
    const int herd = herdOf(s->kind);
    // ...NOT A NEUTRAL ONE THAT IS UNHURT (user 2026-10-20: "the horses still run away when the player gets near. make
    // the horses neutral" / "if the player hits them, then they run away"): a band-mate's alarm moved it as surely as
    // you did -- each horse near you raised it for the others
    if (!s->flee && herd && !(neutral(s->kind) && clock_ >= s->woundedUntil))
        for (const March &o : marchers_) {
            if (!o.live || &o == s || !o.spooked) continue;
            if (herdOf(o.kind) != herd) continue;
            const float dx = o.x - s->x, dz = o.z - s->z;
            if (dx * dx + dz * dz < kHerdAlarmM * kHerdAlarmM) {
                s->flee = true;
                break;
            }
        }
    // THE FIRST FRAME OF A FLIGHT: a deer freezes and stares, head up, and
    // stamps; a bear (most of the time) rears up to look and smell. Then
    // they go. Not again for a while -- a second alert on the way out would
    // read as indecision, not caution.
    if (s->flee && !s->wasFlee && clock_ > s->alertCool && !clips_[s->kind][kClipAlert].empty() &&
        !(s->angryUntil > clock_ && chargesAtOnce(s->kind))) {   // a charging moose or bear does not stop
        const bool bear = fights(s->kind);
        if (!bear || rnd(i, 0x5C1u) < 0.7f) {
            // THE SKUNK'S WARNING IS LONG: it stands and stamps for two
            // seconds or more before it will go (see its row)
            if (s->kind == kMarchSkunk) s->gasDue = true;   // the warning ends in the spray
            s->alertT = bear ? kBearRearSec + rnd(i, 0x5C2u) * 1.2f
                        : (s->kind == kMarchSkunk || s->kind == kMarchPorcupine) ? 1.8f + rnd(i, 0x5C2u) * 0.9f
                                                 : 0.6f + rnd(i, 0x5C2u) * 0.5f;
            s->alertCool = clock_ + 15.0f;
            s->restT = 0.0f;
        }
    }
    // (A BOLT'S FIRST FRAME: its crash through the brush -- takeBolts; not a pair at play, not a hunter's dash)
    if (s->flee && !s->wasFlee && !s->play && !s->hunt && bolts_.size() < 32) bolts_.push_back({s->x, s->y, s->z, s->kind});
    s->wasFlee = s->flee;
    // -- A PAIR AT PLAY: bouts of ~24 s every 40, the roles swapping every
    //    3.5 s -- one runs at its mate, the other away, jinking (the steering
    //    is in stepSkunk). Both at the RUN, which is what `flee` gives the
    //    pace and the clip; a player close enough to spook either ends it.
    s->play = false;
    if (chaseKind(s->kind) && !s->spooked) {
        if (const March *mate = mateOf(*s)) {
            if (!mate->spooked) {
                const uint32_t ch = hashU32(uint32_t(s->cx) * 911u + 7u, uint32_t(s->cz) * 919u + 11u);
                const float off = hashUnit(0x7A11u, ch) * 40.0f;
                if (fmodf(clock_ + off, 40.0f) < 24.0f) {
                    const int turn = int((clock_ + off) / 3.5f);
                    const bool first = s < mate;
                    s->play = true;
                    s->chaser = ((turn & 1) == 0) == first;
                    s->fx = mate->x, s->fz = mate->z;
                    s->restT = 0.0f;
                    s->seek = false;
                    s->flee = true;
                }
            }
        }
    }
    huntRabbit(s, i);
    // THE NEUTRAL BEAR NOTICES YOU: walk up to one and it rears onto its
    // hind legs to look and smell -- and then goes back to what it was
    // doing. It does not run, and it does not come for you unless provoked.
    //
    // -- ...WHENEVER IT SEES YOU (user 2026-09-29: "have it where when the
    //    bear sees the player, it stands up") -----------------------------
    // It used to rear on crossing its 8 m flee sphere, four times in five --
    // which is most of the way to being on top of it. A bear SEES you from
    // kBearSeeM, and it stands up every time it first does (turning to face
    // you -- see the alert below), and again whenever you come back into
    // view after leaving it (kBearSeeM + 6 m, so the edge does not flicker).
    {
        // ...AND THE SILVERBACK STANDS AND BEATS HIS CHEST (2026-10-02): the
        // same edge, his alert is the display -- and its sound (displayEvents)
        const bool bear = s->kind == kMarchBear || s->kind == kMarchPolarBear || s->kind == kMarchSilverback;
        const float seeM = s->sawPlayer ? kBearSeeM + 6.0f : kBearSeeM;
        const bool sees = bear && !gLifeIgnoresPlayer && px * px + pz * pz < seeM * seeM;
        if (sees && !s->sawPlayer && s->angryUntil <= clock_ && clock_ > s->alertCool) {
            if (s->kind == kMarchSilverback) displayEv_.push_back({Vec3(s->x, s->y + 2.0f, s->z), s->kind});
            s->alertT = kBearRearSec + rnd(i, 0x5C4u) * 1.2f;
            s->alertCool = clock_ + 10.0f;
            s->restT = 0.0f;
            s->seek = false;
        }
        s->sawPlayer = sees;
    }
    if (fights(s->kind) && s->kind != kMarchBear && s->kind != kMarchPolarBear && s->angryUntil <= clock_ &&
        s->spooked && !s->wasSpooked && clock_ > s->alertCool && rnd(i, 0x5C3u) < 0.8f) {
        s->alertT = kBearRearSec + rnd(i, 0x5C4u) * 1.2f;
        s->alertCool = clock_ + 20.0f;
        s->restT = 0.0f;
    }
    s->wasSpooked = s->spooked;
    // A CUB KEEPS TO ITS MOTHER: toward her past 4 m, running past 9 m.
    s->follow = s->hurry = false;
    // ...AND AN ARCTIC GROUP TO ITS ELDEST (see groupKind): toward it past
    // a few bodies, running past twice that, so a herd grazes as a herd.
    if (groupKind(s->kind)) {
        const March *lead = nullptr;
        for (const March &o : marchers_)
            if (o.live && o.kind == s->kind && o.cx == s->cx && o.cz == s->cz && o.dying < 0.0f &&
                (!lead || o.age > lead->age))
                lead = &o;
        if (lead && lead != s) {
            const float fm = s->kind == kMarchCaribou ? 9.0f : s->kind == kMarchMuskOx ? 8.0f
                             : s->kind == kMarchWalrus ? 7.0f : s->kind == kMarchAlligator ? 6.0f
                             : s->kind == kMarchCamel ? 10.0f : 5.0f;   // a camel is ~3 m long
            const float dx = lead->x - s->x, dz = lead->z - s->z, d = sqrtf(dx * dx + dz * dz);
            s->fx = lead->x, s->fz = lead->z;
            s->follow = d > fm;
            s->hurry = d > 2.5f * fm;
            if (s->follow) s->restT = 0.0f;
        }
    }
    if (s->kind == kMarchBearCub || s->kind == kMarchGorilla || s->kind == kMarchGorillaBaby ||
        s->kind == kMarchChick || s->kind == kMarchWolfPup || doeOf(s->kind) >= 0) {   // (+ a buck to his doe, 2026-10-17)
        const March *mom = nullptr;
        float best = 1e30f;
        const int pk = parentOf(s->kind);
        for (const March &o : marchers_) {
            if (!o.live || o.kind != pk) continue;
            const float dx = o.x - s->x, dz = o.z - s->z, d = dx * dx + dz * dz;
            if (o.cx == s->cx && o.cz == s->cz && d < best) best = d, mom = &o;
        }
        if (mom) {
            const float d = std::sqrt(best);
            const bool troop = s->kind == kMarchGorilla;   // a female a little further off her silverback
            const bool baby = s->kind == kMarchGorillaBaby;   // an infant close at its mother's side
            const bool chick = s->kind == kMarchChick;   // a chick at the hen's feet, running to catch her up
            const bool pup = s->kind == kMarchWolfPup;   // a pup trotting in the pack's wake (2026-10-12)
            s->fx = mom->x, s->fz = mom->z;
            const bool mate = doeOf(s->kind) >= 0;   // a buck keeping a body or two off his doe (2026-10-17)
            s->follow = d > (chick ? 0.9f : baby ? 2.5f : pup ? 3.0f : mate ? 3.5f : troop ? 6.0f : 4.0f);
            s->hurry = d > (chick ? 2.2f : baby ? 6.0f : pup ? 8.0f : mate ? 9.0f : troop ? 14.0f : 9.0f);
            if (s->follow) s->restT = 0.0f;
        }
    }
    // ...AND THE FLOCK TO YOUR SEEDS (seedLured): you are what it follows -- walking in past 1.3 m, hurrying past 5 m --
    // and nothing about you frightens it; no stare, no going off to water instead
    if (seedLured(s->kind, px * px + pz * pz)) {
        const float d = std::sqrt(px * px + pz * pz);
        s->fx = s->x - px, s->fz = s->z - pz;   // (you: px, pz are it less you)
        s->follow = d > 1.3f;
        s->hurry = d > 5.0f;
        s->flee = s->spooked = false;
        s->seek = false;
        s->alertT = 0.0f;
        if (s->follow) s->restT = 0.0f;
    }
    if (s->alertT > 0.0f) {
        s->alertT -= dt;
        // ...AND WHEN IT ENDS, IT THINKS AGAIN AT ONCE. The alert leaves it
        // facing you; without a fresh think it bolted the way it was
        // staring -- AT you -- until the whim clock ran out (V2_DEER_WATCH:
        // 1.5 m closer at 7 m/s before it turned).
        if (s->alertT <= 0.0f && !marchOldTurn()) s->whimAt = 0.0f, s->holdAt = 0.0f;
        // ...BUT NOT WITH YOU ON TOP OF IT: close in and it goes at once
        // (the bear still has to come down off its hind legs first).
        // (a neutral bear is only looking, so it stays up)
        if (px * px + pz * pz < 4.0f * 4.0f && !fights(s->kind) && s->kind != kMarchSkunk &&
            s->kind != kMarchPorcupine && s->kind != kMarchArmadillo)
            s->alertT = minf(s->alertT, 0.0f);
        // it faces you -- except the porcupine, which turns its BACK, quills first
        s->thWant = s->kind == kMarchPorcupine ? atan2f(px, pz) : atan2f(-px, -pz);
    }
    if (s->flee) s->seek = false;
    s->thirst += dt;
}

bool Bunnies::thirstThink(March *s, uint32_t i, float hz) {
    if (!wet_) return false;
    // V2_THIRST_SEC: a TEST knob, so a headless run sees a drink in seconds.
    static const float kThirst = std::getenv("V2_THIRST_SEC") ? float(std::atof(std::getenv("V2_THIRST_SEC"))) : kThirstSec;
    const float need = kThirst * (0.7f + 0.6f * hashUnit(0x7417u, i));
    if (s->thirst < need) return false;
    // AT THE WATER: any bearing near the one it is going (or facing) that
    // has water just past its nose.
    const float reachW = hz + 0.9f;
    const float base = s->seek ? atan2f(s->goalX - s->x, s->goalZ - s->z) : s->th;
    for (int k = 0; k <= 4; ++k) {
        const float t = base + float((k + 1) / 2) * ((k & 1) ? 0.45f : -0.45f);
        if (wet_(s->x + sinf(t) * reachW, s->z + cosf(t) * reachW)) {
            s->thWant = t;
            s->act = kClipDrink;
            s->restT = 5.0f + 4.0f * rnd(i, 0x5B3u);
            s->thirst = 0.0f;
            s->seek = false;
            return true;
        }
    }
    if (!s->seek || clock_ > s->seekUntil) {
        s->seek = false;
        static const float kRing[] = {5.0f, 9.0f, 14.0f, 20.0f, 27.0f, 35.0f};
        const float a0 = rnd(i, 0x5B5u) * 6.2831853f;
        for (const float r : kRing)
            for (int k = 0; k < 16; ++k) {
                const float a = a0 + float(k) * (6.2831853f / 16.0f);
                const float wx = s->x + sinf(a) * r, wz = s->z + cosf(a) * r;
                if (!wet_(wx, wz)) continue;
                s->seek = true;
                s->goalX = wx, s->goalZ = wz;
                s->seekUntil = clock_ + 45.0f;
                return false;
            }
        s->thirst = need * 0.5f;   // none near: it will think of it again later
    }
    return false;
}

void Bunnies::advanceClip(March *s, float dt, bool open, bool turnStep) {
    const int kd = s->kind;
    // AN IN-BETWEEN PLAYING (trans_ -- see the clip change below): it runs out at kTransFps, and the clip it leads into waits
    // at its first frame until it has
    if (s->trFrom >= 0) {
        const auto &tr = trans_[kd][s->trFrom][s->trTo];
        s->trT += dt;
        if (tr.empty() || s->trT * kTransFps >= float(tr.size()) || s->clip != s->trTo) s->trFrom = s->trTo = -1;
        else return;
    }
    const bool old = marchOldTurn();
    int want = kClipWalk;
    // STILL MOVING, IT KEEPS ITS LEGS: a rest that begins at a walk used to
    // show the graze or the idle while the body slid on to a stop. Now the
    // walk plays on, slowing with the pace, until it is nearly still.
    const bool coasting = !old && s->spd > 0.3f * speed_[kd];
    // THE GAIT IS THE PACE: whenever its legs are moving, walk or run is
    // picked by how fast the body actually goes -- a deer swerving round a
    // trunk at 8 m/s showed the walk until it had slowed.
    // (a pair at play runs at kMarchPlayMaxV, so its gallop starts halfway to that)
    const float runV = (s->play && !s->spooked) ? minf(fleeSpeed_[kd], kMarchPlayMaxV) : fleeSpeed_[kd];
    const int gait = s->spd > 0.5f * (speed_[kd] + runV) ? kClipRun : kClipWalk;
    if (s->alertT > 0.0f) want = kClipAlert;
    else if (s->restT > 0.0f) want = coasting ? gait : s->act;
    else if (!old && (open || turnStep || coasting)) want = gait;   // stepping round -- see stepSkunk
    // (setting off: the walk from the first step, its rate ramping with the
    //  pace -- the idle here slid the standing pose up to walking speed)
    else if (!open || s->spd < 0.25f * speed_[kd]) want = (coasting && open) ? kClipWalk : kClipIdle;
    else if (s->spd > 0.5f * (speed_[kd] + fleeSpeed_[kd])) want = kClipRun;
    // a clip this animal has not got: stand, if it can; else walk
    if (want != kClipWalk && clips_[kd][want].empty())
        want = (want != kClipRun && !clips_[kd][kClipIdle].empty()) ? kClipIdle : kClipWalk;
    if (want != s->clip) {
        // WALK, RUN AND IDLE NEVER FLICKER: one of them held for less than
        // kMarchClipHoldSec is kept a moment longer. The alert and a rest's
        // own clip are intentions and go at once.
        auto loco = [](int c) { return c == kClipWalk || c == kClipRun || c == kClipIdle; };
        if (!old && loco(want) && loco(s->clip) && clock_ - s->clipAt < kMarchClipHoldSec) {
            want = s->clip;
        } else {
            // ...AND A GAIT CHANGE KEEPS ITS PLACE IN THE STRIDE: walk to run
            // and back carry the phase across, so the legs do not snap to
            // frame 0 of the other cycle.
            const int nWalk = int(march_[kd].size()), nRun = int(clips_[kd][kClipRun].size());
            if (!old && want == kClipRun && s->clip == kClipWalk && nWalk > 0 && nRun > 0)
                s->cf = fmodf(s->frame, float(nWalk)) / float(nWalk) * float(nRun);
            else if (!old && want == kClipWalk && s->clip == kClipRun && nWalk > 0 && nRun > 0)
                s->frame = fmodf(s->cf, float(nRun)) / float(nRun) * float(nWalk), s->cf = 0.0f;
            else
                s->cf = 0.0f;
            // ...THROUGH AN IN-BETWEEN, where one was baked (trans_): the old clip's pose into the new one's, once
            if (s->clip >= 0 && s->clip < kClipCount && !trans_[kd][s->clip][want].empty()) {
                s->trFrom = int8_t(s->clip), s->trTo = int8_t(want), s->trT = 0.0f;
                s->cf = 0.0f;
            } else {
                s->trFrom = s->trTo = -1;
            }
            s->clip = want;
            s->clipAt = clock_;
        }
    }
    if (want == kClipWalk) return;
    const mammalgen::ClipSpec cs = clipSpec_[kd][want];
    const int n = int(clips_[kd][want].size());
    // -- THE BAKED REAR-UP: RISE, HOLD STILL, COME DOWN ------------------
    //
    // (user 2026-09-28: "the bear glitches a bit when standing up. it
    //  glitches between standing up and resting".) Two things did it. The
    // hold was four poses of a five-second standing idle cycled at the
    // rise's quickened rate -- a bear twitching between stances -- and the
    // way down was the rise played backwards, which runs through the
    // crouch the artist put before the spring: the bear sank to the ground
    // and popped back up on all fours. Now the hold is ONE still frame and
    // the way down is the model's own Trans_StandHind_to_Stand, timed to
    // end as the alert does.
    if (want == kClipAlert && cs.hold >= 0 && cs.down > cs.hold && cs.down < n) {
        const int downN = n - cs.down;
        const float downSec = float(downN) / maxf(0.1f, cs.fps);
        if (s->alertT < downSec) {
            const float u = 1.0f - maxf(0.0f, s->alertT) / downSec;   // 0 -> 1 on the way down
            s->cf = float(cs.down) + u * float(downN - 1);
        } else if (s->cf < float(cs.hold)) {
            s->cf = minf(float(cs.hold), s->cf + dt * cs.fps);   // rising
        } else {
            s->cf = float(cs.hold);   // standing, still
        }
        return;
    }
    // -- ...AND THE SAME THREE PARTS FOR A HEAD THAT GOES DOWN TO EAT --
    //
    // (user 2026-09-28: "shouldnt the camel be reaching all the way down
    // to the ground to 'eat'".) The camel's graze and drink are the head
    // going down, the chewing (which loops), and the head coming back up
    // -- timed, like the rear-up, to end as the rest does, rather than the
    // head snapping up when the rest runs out.
    if ((want == kClipGraze || want == kClipDrink) && cs.hold > 0 && cs.down > cs.hold && cs.down < n) {
        const int downN = n - cs.down;
        const float downSec = float(downN) / maxf(0.1f, cs.fps);
        if (s->restT < downSec) {
            const float u = 1.0f - maxf(0.0f, s->restT) / downSec;
            s->cf = float(cs.down) + u * float(downN - 1);
        } else {
            s->cf += dt * cs.fps;
            if (s->cf >= float(cs.down))
                s->cf = float(cs.hold) + fmodf(s->cf - float(cs.hold), float(cs.down - cs.hold));
        }
        return;
    }
    // THE BEAR COMES DOWN before it runs: the rise, played backwards, over
    // the alert's last moments. The rise is the clip up to its loop point.
    const float top = float(maxi(1, (cs.loopFrom > 0 ? cs.loopFrom : n) - 1));
    const float down = top / maxf(0.1f, cs.fps);
    if (want == kClipAlert && fights(kd) && s->alertT < down && s->cf >= top) {
        s->cf = top * maxf(0.0f, s->alertT) / down;
        return;
    }
    s->cf += dt * cs.fps;
    if (s->cf >= float(n)) {
        const int lf = mini(cs.loopFrom, n - 1);
        s->cf = float(lf) + fmodf(s->cf - float(lf), float(maxi(1, n - lf)));
    }
}

// THE HORSE'S COATS -- see coatModel_. NO RE-BAKE: the bay frames are recoloured as they load, entry by entry of each
// frame's palette, keeping each shade's light and dark (its luminance over the bay coat's own mean, ~83): the COAT (any
// entry brighter than the mane) to white-grey or to black, the MANE AND TAIL (the bake's near-black hair, under
// kManeLum) to a light grey on the white horse and to black on the black one. The eyes are marks the bake set darker
// still -- they stay. Each copy is a model of its own (the shared palette is full: it takes its own table, as the
// rest of the life does).
void Bunnies::addCoats(World &world, const VoxModel &bay, int bayModel, const char *what, int matchTol) {
    if (std::strcmp(what, "horse") != 0 || bayModel < 0) return;
    static constexpr float kBayLum = 83.0f, kManeLum = 52.0f, kEyeLum = 14.0f;
    static const float kCoat[2][3] = {{232.0f, 228.0f, 220.0f}, {40.0f, 34.0f, 31.0f}};   // white, black
    static const float kMane[2][3] = {{206.0f, 204.0f, 198.0f}, {20.0f, 18.0f, 17.0f}};
    std::array<int, 2> twins{-1, -1};
    for (int c = 0; c < 2; ++c) {
        VoxModel v = bay;
        for (auto &e : v.pal) {
            const float lum = 0.299f * e[0] + 0.587f * e[1] + 0.114f * e[2];
            if (lum < kEyeLum) continue;   // (the eyes)
            const bool mane = lum < kManeLum;
            const float k = mane ? std::clamp(lum / 33.0f, 0.6f, 1.4f) : std::clamp(lum / kBayLum, 0.55f, 1.35f);
            const float *to = mane ? kMane[c] : kCoat[c];
            for (int q = 0; q < 3; ++q) e[size_t(q)] = uint8_t(std::clamp(to[q] * k, 0.0f, 255.0f));
        }
        int sx = 0, sy = 0, sz = 0;
        twins[size_t(c)] = world.addFlyerModel(v, c ? "horse (black)" : "horse (white)", &sx, &sy, &sz, true, matchTol, true);
    }
    coatModel_[bayModel] = twins;
}
// WHICH COAT A HORSE WEARS: ONE OF EACH IN EVERY BAND (user 2026-10-20: "did you add a white horse? I dont see it. just
// everytime you spawn in horses, spawn in 3 horses. one white, brown, and black horse") -- the bands are three now
// (groupSize), and a horse's coat is its place among its cell's live horses, by slot: bay, white, black. (It was a
// hash -- half bay -- and two horses in sight could easily both be bay.)
int Bunnies::coatOf(const March &s) const {
    int rank = 0;
    for (const March &o : marchers_) {
        if (&o == &s) break;
        if (o.live && o.kind == kMarchHorse && o.cx == s.cx && o.cz == s.cz) ++rank;
    }
    // (+ THE CELL'S OWN since 2026-11-21: a horse is born alone now, first in its cell -- rank 0 would make every one bay;
    //  its cell's hash deals the three coats, the same one each time you come back)
    return int((uint32_t(rank) + hashU32(uint32_t(s.cx) * 911u + 7u, uint32_t(s.cz) * 919u + 13u)) % 3u);
}

void Bunnies::putSkunk(World &world, int slot, const March &s) const {
    if (!s.live || march_[s.kind].empty()) {
        world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
        return;
    }
    // THE CLIP IT IS IN -- walk unless advanceClip says otherwise.
    const bool inClip = s.clip != kClipWalk && s.clip >= 0 && s.clip < kClipCount &&
                        !clips_[s.kind][s.clip].empty();
    // (an in-between playing draws instead -- trans_, advanceClip)
    const bool inTrans = s.trFrom >= 0 && s.trTo >= 0 && !trans_[s.kind][s.trFrom][s.trTo].empty();
    const std::vector<Frame> &strip = inTrans ? trans_[s.kind][s.trFrom][s.trTo] : inClip ? clips_[s.kind][s.clip] : march_[s.kind];
    const int n = int(strip.size());
    const int fi = maxi(0, mini(n - 1, int(inTrans ? s.trT * kTransFps : inClip ? s.cf : s.frame)));
    // THE SLOT IS WHEN, `src` IS WHICH FRAME PLAYS THEN -- see BunnyBake.
    // So the walk clock picks the SLOT and the table picks the frame, and
    // a reorder exported off the deck is expressible without touching a
    // .vox. Bounded by the table's own length, not the strip's, for the
    // reason the editor's enter() is.
    BunnyBake bk{fi, 0, 0, 0, 0, 0};
    if (s.kind == kMarchPorcupine && oldPorcupine() && fi < bunnyBakeCount(kStripPorcupine))
        bk = bunnyBake(kStripPorcupine)[fi];
    const int src = maxi(0, mini(n - 1, bk.src));
    // A BIG ANIMAL IS NEVER GROWN IN OR SHRUNK OUT -- born far off and out
    // of sight instead (see fillSkunks); scaled from nothing, a six-metre
    // camel was a thing swelling out of the ground.
    const bool big = farRing(s.kind);
    // THE TURTLE AFLOAT: on water its legless frame, bobbing -- 2.5 cm up and down every ~2.6 s and rocking a little
    // nose-to-tail and side to side, each turtle on its own beat (see the load)
    const bool afloat = s.kind == kMarchTurtle && !clips_[kMarchTurtle][kClipSwing].empty() && wet_ && wet_(s.x, s.z);
    const float bobPh = clock_ * 2.4f + 6.2831853f * hashUnit(0xB0B7u, uint32_t(slot));
    const float bobY = afloat ? 0.025f * std::sin(bobPh)
                              : (inClip && !inTrans ? runLiftM(s.kind, s.clip, s.cf) : 0.0f);   // (the mouse's bound -- runLiftM)
    const float bobP = afloat ? 0.05f * std::sin(bobPh * 0.7f + 1.3f) : 0.0f, bobR = afloat ? 0.04f * std::sin(bobPh * 0.55f + 0.4f) : 0.0f;
    const std::vector<Frame> &shown = afloat ? clips_[kMarchTurtle][kClipSwing] : strip;
    const BunnyPose p = poseOf(shown[afloat ? 0 : size_t(src)], afloat ? BunnyBake{0, 0, 0, 0, 0, 0} : bk, s.th,
                               big ? 1.0f : fadeOf(s.age, s.dying), Vec3(s.x, s.y + bobY, s.z), s.tiltP + bobP, s.tiltR + bobR);
    if (p.model < 0) {
        world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
        return;
    }
    // THE ANIMAL, NOT ITS BOX -- see World::place. Ten frames that are not
    // one size, under a transform that also carries the fade.
    const float anchor[3] = {p.ax, p.ay, p.az};
    // -- ...AND THE TURN, WHICH THE TRANSLATION CANNOT CARRY -----------
    //
    // (user 2026-09-21: "the life is still ghosting".)
    //
    // place() differences the model's BOX CENTRE, so it describes where the
    // animal WENT and nothing about where it FACED. A marcher turns at
    // kMarchYaw -- two radians a second -- and a body turning on the spot
    // moves every voxel of itself while its centre barely moves, so Ray
    // Reconstruction is told the surface held still and blends two
    // headings. That is the same artefact, in the same channel, that the
    // perched songbirds were reported for twice.
    //
    // THE PIVOT IS THE MOTION ANCHOR, not the box centre: the animal turns
    // about itself, and the anchor is the point this file already treats as
    // "where the animal is" (see the note over poseOf and
    // [[v2-flyer-motion-anchor]]). Using the box centre would describe a
    // turn about a point that is not on the animal.
    //
    // THE TURN IS NO LONGER HANDED IN: it is in p.m, and setFlyerInstance
    // derives it from there, about this same anchor (user 2026-09-24).
    // ...IN ITS OWN COAT (the horse -- see addCoats)
    int model = p.model;
    if (s.kind == kMarchHorse && !coatModel_.empty()) {
        const int coat = coatOf(s);
        const auto it = coat > 0 ? coatModel_.find(p.model) : coatModel_.end();
        if (it != coatModel_.end() && it->second[size_t(coat - 1)] >= 0) model = it->second[size_t(coat - 1)];
    }
    world.setFlyerInstance(slot, model, p.m, p.tx, p.ty, p.tz, nullptr, true, nullptr,
                           anchor);
}

void Bunnies::put(World &world, int slot, const Bunny &b) const {
    if (!b.live || hop_.empty()) {
        world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
        return;
    }
    int si = kStripHop;
    float u = 0.0f;
    if (b.state == kHop) {
        u = saturate(b.t / kBunnyHopSec);
    } else if (b.state == kTurn) {
        si = b.dirRight ? kStripTurnR : kStripTurnL;
        if (stripOf(si).empty()) si = kStripHop;
        u = saturate(b.t / kBunnyTurnSec);
    }
    // -- A SITTING RABBIT IS DOING SOMETHING -----------------------------
    // A sit of a second or more plays one of its three sitting clips --
    // nibbling most often, then looking about, then grooming -- chosen per
    // sit (the slot and the sit's own length), from the crouch the hop ends
    // in, which is where every one of them starts.
    if (b.state == kSit && b.hold > 1.0f && !sitIdle_.empty() && !sitGraze_.empty() && !sitGroom_.empty() &&
        !gridBunny()) {
        const float r = hashUnit(0x51Du, hashU32(uint32_t(slot) * 2654435761u, uint32_t(b.hold * 1000.0f)));
        const bool look = r >= 0.45f && r < 0.75f;
        const std::vector<Frame> &st = r < 0.45f ? sitGraze_ : look ? sitIdle_ : sitGroom_;
        const int fs = int(b.t * (look ? 6.3f : 8.4f)) % int(st.size());
        const BunnyBake bk{fs, 0, 0, 0, 0, 0};
        const BunnyPose p = poseOf(st[size_t(fs)], bk, b.th, fadeOf(b.age, b.dying), Vec3(b.x, b.y, b.z));
        if (p.model < 0) {
            world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
            return;
        }
        const float anchor[3] = {p.ax, p.ay, p.az};
        world.setFlyerInstance(slot, p.model, p.m, p.tx, p.ty, p.tz, nullptr, true, nullptr, anchor);
        return;
    }
    const int n = frames(si);
    const int fi = maxi(0, mini(n - 1, int(u * float(n))));
    // -- THE 1 cm RABBIT NEVER LEAVES THE GRID -- see load -----------------
    // The heading in sixteen steps: the part under a quarter is the strip
    // turned in its voxels, the rest an exact quarter turn of the instance;
    // drawn at 1/10 and never faded (a fade is a scale, and a scale takes a
    // voxel off the lattice); the translation snapped to whole centimetres.
    if (gridBunny()) {
        int idx = int(std::lround(b.th / 0.39269908f));
        idx = ((idx % 16) + 16) % 16;
        const int sub = idx % 4, quarter = idx / 4;
        const std::vector<Frame> &st = hopYaw_[sub];
        const BunnyBake bk = bunnyBake(si)[maxi(0, mini(bunnyBakeCount(si) - 1, fi))];
        const int src = maxi(0, mini(int(st.size()) - 1, bk.src));
        constexpr float k = 0.1f;   // 1 cm over VOXEL_M
        BunnyPose p = poseOf(st[size_t(src)], bk, float(quarter) * 1.5707963f, k, Vec3(b.x, b.y, b.z));
        if (p.model < 0) {
            world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
            return;
        }
        for (float &e : p.m) e = std::round(e / k) * k;   // cosf(pi/2) is not 0 -- make the quarter exact
        auto snap = [](float v) { return std::round(v / 0.01f) * 0.01f; };
        p.tx = snap(p.tx), p.ty = snap(p.ty), p.tz = snap(p.tz);
        const float anchor[3] = {p.ax, p.ay, p.az};
        world.setFlyerInstance(slot, p.model, p.m, p.tx, p.ty, p.tz, nullptr, true, nullptr, anchor);
        return;
    }
    const BunnyPose p =
        pose(si, fi, b.th, fadeOf(b.age, b.dying), Vec3(b.x, b.y, b.z), nullptr);
    if (p.model < 0) {
        world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
        return;
    }
    // THE ANIMAL, NOT ITS BOX, AND HERE IT MATTERS. pose() takes the
    // horizontal half-box off and deliberately leaves the VERTICAL one on,
    // because what has to land on b.y is the rabbit's FEET -- so the centre
    // place() derived rose and fell with each frame's own height through
    // the hop and turn strips, which are not one size, and did it again
    // with the fade. None of that is the animal moving. See World::place,
    // and pose(), which works this point out with the bake's nudge IN it.
    const float anchor[3] = {p.ax, p.ay, p.az};
    // ...AND THE TURN, DERIVED FROM p.m BY setFlyerInstance rather than
    // handed in. Bunny::dth was set only inside kTurn, so the heading
    // choose() SNAPS at the start of most hops (up to half a radian in one
    // frame) was never said at all (user 2026-09-24, "creatures are
    // ghosting"). A derived turn cannot miss a branch.
    world.setFlyerInstance(slot, p.model, p.m, p.tx, p.ty, p.tz, nullptr, true, nullptr,
                           anchor);
}

void Bunnies::loadStrip(World &world, const std::string &dir, int frames, std::vector<Frame> *out,
                   const char *what, float *hxOut, float *hzOut, int matchTol) {
    std::vector<VoxModel> mo;
    mo.resize(size_t(frames));
    // THE GENERATED STRIPS ARE GROWN ON EVERY CORE FIRST -- pure functions
    // of the frame, and at twice the size (the camel, the deer, the bear)
    // each is eight times the voxels it was.
    std::vector<char> grown(size_t(frames), 0);
    {
        std::vector<std::future<void>> jobs;
        for (int f = 0; f < frames; ++f)
            jobs.push_back(std::async(std::launch::async, [&, f] {
                VoxModel &o = mo[size_t(f)];
                if (camelgen::camelFrameFor(dir, f, &o) || mammalgen::walkFrameFor(dir, f, &o))
                    grown[size_t(f)] = 1;
            }));
        for (auto &j : jobs) j.get();
    }
    // ...AND THE FILES READ SIDE BY SIDE TOO (the boot-time pass,
    // 2026-09-29). The first frame that will not load, in frame order, is
    // still the one reported, and still nothing of the strip is kept.
    {
        std::vector<std::string> errs(static_cast<size_t>(frames));
        std::vector<char> failed(size_t(frames), 0);
        std::vector<std::future<void>> jobs;
        for (int f = 0; f < frames; ++f) {
            if (grown[size_t(f)]) continue;
            jobs.push_back(std::async(std::launch::async, [&, f] {
                // A GENERATED STRIP (the swamp's alligator and turtle) has no
                // files at all -- see ai/reptilegen.h.
                if (reptilegen::reptileFrame(dir, f, &mo[size_t(f)])) return;
                // THE ROOSTER (ai/roostergen.h): the hen's frame, grown into a cock
                std::string d = dir;
                const bool cock = roosterPath(&d);
                char path[600];
                std::snprintf(path, sizeof(path), "%s/%02d.vox", d.c_str(), f);
                if (!voxLoad(path, &mo[size_t(f)], &errs[size_t(f)])) failed[size_t(f)] = 1;
                else if (cock) roosterize(mo[size_t(f)]);
            }));
        }
        for (auto &j : jobs) j.get();
        for (int f = 0; f < frames; ++f)
            if (failed[size_t(f)]) {
                char path[600];
                std::snprintf(path, sizeof(path), "%s/%02d.vox", dir.c_str(), f);
                std::fprintf(stderr, "v2: %s %s: %s -- skipped\n", what, path, errs[size_t(f)].c_str());
                return;
            }
    }
    for (int f = 0; f < frames; ++f) {
        int sx = 0, sy = 0, sz = 0;
        // AVOIDING FOLIAGE ALWAYS, not only when the tolerance is loose.
        // A land animal wearing a leaf's id is the one palette mistake this
        // engine has a name for -- the fell collider reads that bit to tell
        // a trunk from a canopy -- and skipping those ids costs nothing at
        // the house tolerance, where almost nothing was matching them.
        const int m = world.addFlyerModel(mo[size_t(f)], what, &sx, &sy, &sz, true,
                                          1 /*exact colours -- user 2026-11-30 "double check the color pallete on life"; was matchTol or kModelMatch*/,
                                          /*avoidFoliage=*/true);
        if (m < 0) { out->clear(); return; }
        addCoats(world, mo[size_t(f)], m, what, matchTol > 0 ? matchTol : Palette::kModelMatch);
        // MEASURED, NOT ASSUMED. Only the horizontal half is wanted and it
        // is the same in every frame of every strip -- the frames differ in
        // HEIGHT (8 and 10 rows), which is precisely why the vertical half
        // must not be used for anything.
        // ...AND INTO WHICHEVER ANIMAL ASKED. It used to write the class's
        // own pair, which was fine while there was one animal in this file
        // and silently wrong the moment there were two: the skunk's strip
        // loads last, so the rabbit would have gone hunting for boulders
        // with a skunk's shoulders.
        if (hxOut) *hxOut = 0.5f * float(sx) * VOXEL_M;
        if (hzOut) *hzOut = 0.5f * float(sz) * VOXEL_M;
        Frame fr;
        fr.model = m;
        fr.sx = sx;
        fr.sy = sy;
        fr.sz = sz;
        out->push_back(fr);
    }
}

}  // namespace v2
