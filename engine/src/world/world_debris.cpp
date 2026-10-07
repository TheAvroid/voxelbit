// ---------------------------------------------------------------------------
// world_debris.cpp -- World's every loose piece once a frame (the read-back), the axe, a placement coming away.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"

namespace v2 {

void World::updateDebris(Physics &ph, const Vec3 &eye, double nowMs,
                      const std::function<float(float, float)> &terrainAt) {
    // THE CLOCK THE CORPSE FADE READS. setDebrisInstance is handed no time
    // of its own -- it is called from here and from the spawn -- so the one
    // place that has it every frame keeps it. See corpseFade.
    //
    // AND HOW LONG SINCE THE LAST ONE, for anything below that applies a
    // RATE rather than a one-shot -- see kFellLeanAcc. Clamped, so a stall
    // or the first frame cannot deliver a second of torque in one tick.
    //
    // IT HAS TO BE TAKEN HERE AND NOWHERE ELSE. `lastDebrisMs_` is written
    // by shatterFlyer as well, and a first-match edit that put this there
    // instead left updateDebris reading a dt of zero every frame -- so the
    // lean assist below was dead code whose trace was byte-identical to the
    // build before it. Two writers of one clock, and only one of them is
    // per-frame.
    debrisDt_ = (lastDebrisMs_ > 0.0 && nowMs > lastDebrisMs_)
                    ? minf(0.05f, float((nowMs - lastDebrisMs_) * 0.001))
                    : 0.0f;
    lastDebrisMs_ = nowMs;
    sweepLoose();    // free what the device has finished with
    pumpFellMeshes();   // a big felled tree's two meshes -- see FellMeshJob
    pumpRemesh();    // ...and take whatever the re-mesher finished

    // How many collision windows may be rebuilt this frame -- see the
    // re-centre block below for why there is a ceiling on it at all.
    // ...AND A FEW OF THE CHUNKS A SHATTER LEFT WAITING -- see
    // shatterQueue_. Before the sweep below, so a piece built this frame is
    // live for the rest of it; and once per frame, so the cost is a known
    // eight bodies rather than however many a tree happened to make.
    const auto ud0 = std::chrono::steady_clock::now();
    drainShatterQueue(ph, nowMs);
    const auto ud1 = std::chrono::steady_clock::now();
    // ...AND EVERYTHING THAT CHANGED UNDER A FROZEN PIECE SINCE LAST FRAME.
    applyThaws(ph);
    const auto ud2 = std::chrono::steady_clock::now();
    udDrainMs_ = std::chrono::duration<double, std::milli>(ud1 - ud0).count();
    udThawMs_ = std::chrono::duration<double, std::milli>(ud2 - ud1).count();
    udLoopT0_ = ud2;
    whyMoving_ = whyOnNothing_ = whyOnMoving_ = 0;

    int winBudget = kWinRebuildsPerFrame;
    // V2_DEBRIS_PROF: where the per-piece loop's time goes, on any frame it
    // spends more than 10 ms (a big tree's 880 pieces landing).
    static const bool dprof = std::getenv("V2_DEBRIS_PROF") != nullptr;
    double dpA = 0.0, dpWin = 0.0, dpB = 0.0, dpRest = 0.0, dpShare = 0.0, dpCube = 0.0;
    int dpN = 0, dpShareN = 0, dpCubeN = 0;
    using DpClock = std::chrono::steady_clock;
    const auto dpT0 = DpClock::now();
    for (int i = 0; i < kDebrisInstances; ++i) {
        Debris &d = debris_[i];
        if (!d.live) continue;
        ++dpN;
        auto dpT = dprof ? DpClock::now() : DpClock::time_point{};
        auto dpLap = [&](double &acc) {
            if (!dprof) return;
            const auto n = DpClock::now();
            acc += std::chrono::duration<double, std::milli>(n - dpT).count();
            dpT = n;
        };

        if (!d.absorbing) {
            // Where the solver put it.
            ph.poseOf(d.phys, &d.pos, d.quat);

            // ...AND IT MAY SLEEP NOW. Once per body and never again --
            // see kDebrisSettleMs. This only stops FORBIDDING sleep;
            // whether the piece actually sleeps is PhysX's call, and a
            // piece still rolling downhill will not.
            if (!d.sleepy && d.phys >= 0 && nowMs - d.bornMs > kDebrisSettleMs) {
                // A TREE'S PIECES SLEEP AT THE TREE'S THRESHOLD -- see
                // kLootSleepThresh. Everything else keeps the chip's.
                ph.allowSleep(d.phys, d.loot ? kLootSleepThresh : kDebrisSleepThresh);
                d.sleepy = true;
            }
            // ...AND ONCE IT HAS SETTLED ON SOMETHING FIXED, IT LEAVES THE
            // SOLVER -- see kFreezeAfterMs. A tree's pieces only (`loot`),
            // and not while it is still hidden behind its tree.
            // ...AND A CORPSE'S PIECES TOO (user 2026-10-06: "when the red life
            // chunks hit the ground they stutter on the ground. this was an issue
            // in the past with the nuketown chunks"): the freeze below was the
            // nuketown cure and only loot had it, so a corpse piece -- scenery,
            // not loot -- went on shivering in the solver where it lay.
            const bool corpsePiece = d.hurtT0 > -1e8 && d.sinkT0 < -1e8;
            // -- A CORPSE PIECE IS SET ON THE GROUND THE MOMENT IT REACHES IT --
            //
            // (user 2026-10-06: "the broken red chunks from the life are still
            // glitching in the ground breifly"). The freeze below waits for
            // 150 ms of stillness, and until then a small hull chatters on the
            // ground patch -- or, a one-voxel slab, sinks into it (see the
            // sawtooth measured in the corpse branch). So once the piece's
            // bottom is at the ground, coming down or barely moving, or is in
            // it at any speed, it is put exactly on the ground -- the walk's
            // own floor, holes and all -- and held there. A piece still flying,
            // bouncing up or rolling fast is the solver's until it slows.
            if (corpsePiece && !d.frozen && !d.unseen && d.phys >= 0 && (level_ || terrainAt) &&
                nowMs - d.hurtT0 > 60.0) {
                Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                if (ph.boundsOf(d.phys, &bl, &bh)) {
                    const auto groundAt = [&](float x, float z) {
                        return level_ ? levelFloorBelowM(x, bh.y, z) : terrainAt(x, z);
                    };
                    const float ix = maxf(0.0f, 0.5f * (bh.x - bl.x) - 0.02f);
                    const float iz = maxf(0.0f, 0.5f * (bh.z - bl.z) - 0.02f);
                    const float cx = 0.5f * (bl.x + bh.x), cz = 0.5f * (bl.z + bh.z);
                    // the HIGHEST ground under it: it lies on the top of the
                    // columns it overlaps, never sunk into the tallest of them
                    float g = groundAt(cx, cz);
                    g = maxf(g, groundAt(cx - ix, cz - iz));
                    g = maxf(g, groundAt(cx + ix, cz - iz));
                    g = maxf(g, groundAt(cx - ix, cz + iz));
                    g = maxf(g, groundAt(cx + ix, cz + iz));
                    const float gap = bl.y - g;
                    Vec3 lv{0, 0, 0}, av{0, 0, 0};
                    ph.velocityOf(d.phys, &lv, &av);
                    const float sp2 = lv.x * lv.x + lv.y * lv.y + lv.z * lv.z;
                    const bool inside = gap < -0.04f;
                    const bool landed = gap < 0.03f && lv.y < 0.6f && sp2 < 1.5f * 1.5f;
                    if (std::isfinite(g) && g > -1e6f && (inside || landed)) {
                        d.pos.y += g - bl.y;
                        ph.stopBody(d.phys);
                        ph.makeKinematic(d.phys);
                        ph.placeAt(d.phys, d.pos, d.quat);
                        d.frozen = true;
                        ++frozenNow_;
                        if (d.restT0 < -1e8) d.restT0 = nowMs;
                    }
                }
            }
            if ((d.loot || corpsePiece) && !d.frozen && !d.unseen && d.phys >= 0) {
                Vec3 lv{0, 0, 0}, av{0, 0, 0};
                ph.velocityOf(d.phys, &lv, &av);
                const bool moving =
                    lv.x * lv.x + lv.y * lv.y + lv.z * lv.z > kFreezeLin * kFreezeLin ||
                    av.x * av.x + av.y * av.y + av.z * av.z > kFreezeAng * kFreezeAng;
                if (moving) {
                    d.stillT0 = -1.0;
                    ++whyMoving_;
                } else if (d.stillT0 < 0.0) {
                    d.stillT0 = nowMs;
                } else if (nowMs - d.stillT0 > (corpsePiece ? 150.0 : kFreezeAfterMs)) {   // a corpse lies only 1.5 s
                    const float reach =
                        maxf(d.halfM[0], maxf(d.halfM[1], d.halfM[2])) + 0.35f;
                    const int sup = ph.supportBelow(d.phys, d.pos, reach);
                    if (sup == 1 || sup == 3) {   // the world, or a frozen piece
                        ph.makeKinematic(d.phys);
                        d.frozen = true;
                        ++frozenNow_;
                    } else {
                        d.stillT0 = nowMs;   // not on anything fixed yet: ask again
                        if (sup == 0) ++whyOnNothing_;
                        else ++whyOnMoving_;   // 2: a piece still free to move
                    }
                }
            }

            // ...and a floor under it wherever the ground patch does not
            // reach. A BACKSTOP, not a contact: it only fires when a piece
            // is already well below the surface, which means it has left
            // the part of the world the simulation covers.
            // A FLOOR WHEREVER THE GROUND PATCH DOES NOT REACH -- a
            // backstop, not a contact: it only fires when a piece is
            // already well below the surface, which means it has left the
            // part of the world the simulation covers.
            //
            // NOT FOR A TREE. This clamps the body's ORIGIN by the body's
            // half height, and a tree's half height is thirteen metres --
            // it would hold the thing in the sky. A felled tree's origin is
            // its butt end, which is on the ground where it was cut.
            // ...AND IT ASKS ABOUT THE HOLE, NOT ABOUT THE WALL BESIDE
            // IT (user 2026-09-14, twice: "when diging deep tin the ground
            // dirt voxels teleport to the surface instantly").
            //
            // MEASURED, WITH --shaft-test. A chip cut four metres down sat
            // still for fourteen frames and then went from 26.52 m to
            // 31.20 m in ONE -- and 31.20 m is the RIM plus the chip's own
            // half height, which is this clamp firing with the ground under
            // the wall it had rolled against. One column is the wrong
            // question to ask on behalf of a body that has width: a pick
            // bite is three voxels across and a chip is nearly two, so the
            // column under its origin is not reliably the column it is
            // standing in.
            //
            // SO THE LOWEST GROUND IT OVERLAPS. This is a backstop for a
            // body that has fallen out of the world, and the two ways of
            // being wrong are not equal -- see the same argument over
            // groundPatch. Too low is a chip that stays in a pit half a
            // metre longer than it might have; too high is the report.
            //
            // AND AT LEAST TWO VOXELS OUT, because half of a chip is one
            // and a half and the shaft it was cut from is three: probing
            // its own width alone can miss the hole it is in.
            // -- ...AND INDOORS IT IS A DIFFERENT QUESTION ------------
            //
            // ASKED OF THE WORLD ITSELF, NOT THROUGH THE CALLBACK. The
            // level is World's own asset, so routing this back out to a
            // lambda in App that then calls a World method was a loop
            // through the one object that already had the answer -- and
            // the lambda could only be handed (x, z), which is precisely
            // the information that is NOT sufficient inside a building.
            // See levelFloorBelowM for what that cost.
            // ...AND NOT FOR A LONG ONE EITHER (see kLongBodyM). The
            // exclusion above is written for the felled tree -- "its half
            // height is thirteen metres, and clamping a body's ORIGIN by
            // that holds it in the sky" -- and that argument is about
            // LENGTH, not about being a tree. A 3.4 m light pole clamped by
            // its 1.7 m half height hangs exactly as wrongly.
            // (not a corpse piece sinking away on purpose -- see kCorpseSinkMs)
            if (!d.felled && !d.longBody && d.sinkT0 < -1e8 && (level_ || terrainAt)) {
                const float px = maxf(d.halfM[0], VOXEL_M * 2.0f);
                const float pz = maxf(d.halfM[2], VOXEL_M * 2.0f);
                // THE LOWEST FLOOR IT OVERLAPS, at its own corners -- the
                // shaft-test argument, unchanged: one column is the wrong
                // question on behalf of a body that has width.
                const auto at = [&](float x, float z) {
                    return level_ ? levelFloorBelowM(x, d.pos.y, z) : terrainAt(x, z);
                };
                float g = at(d.pos.x, d.pos.z);
                g = minf(g, at(d.pos.x - px, d.pos.z - pz));
                g = minf(g, at(d.pos.x + px, d.pos.z - pz));
                g = minf(g, at(d.pos.x - px, d.pos.z + pz));
                g = minf(g, at(d.pos.x + px, d.pos.z + pz));
                const float floorY = g + d.halfM[1];
                if (d.pos.y < floorY - 0.5f) {
                    ph.clampAbove(d.phys, floorY);
                    ph.poseOf(d.phys, &d.pos, d.quat);
                    ++floorClamps_;
                }
            }
            // ---- THE HINGE FIRES ON THE FRAME IT LANDS ---------------
            //
            // Not at the cut. A trunk severed halfway up has to DROP onto
            // its own stump first -- see the note over the stop in
            // fellTree -- and only then go over. "Landed" is the frame its
            // descent is arrested: it was born falling, so a downward speed
            // that is no longer downward means something is underneath it.
            //
            // The 100 ms floor is so the very first frame, before gravity
            // has moved it at all, is not read as a landing; a tree cut at
            // the base has nothing to fall and arms on the next one.
            // THE CLASSIC FALL HINGES AT THE CUT ITSELF, at once: waiting to
            // "land" first dropped a trunk cut at chest height 1.3 m onto
            // the ground before it tipped (--fell-test: y 251.40 -> 250.05
            // in the first half second), which is not how a tree goes.
            const bool atOnce = classicFell() && d.topples;
            if (d.felled && d.tipArmed && (atOnce || nowMs - d.bornMs > 100.0)) {
                Vec3 lin{0, 0, 0}, ang{0, 0, 0};
                if (ph.velocityOf(d.phys, &lin, &ang) && (atOnce || lin.y > -0.35f)) {
                    if (classicFell() && d.topples) {
                        startTilt(ph, d);   // THE CLASSIC TILT AND FALL -- see tiltTick
                    } else {
                        // ABOUT ITS FOOT -- see Physics::spinAbout
                        ph.spinAbout(d.phys, d.tipAxis, kFellNudge, fellFoot(ph, d.phys, d.pos), false);
                    }
                    d.tipArmed = false;
                }
            }
            if (d.felled && d.tilt == 1 && debrisDt_ > 0.0f) tiltTick(ph, d, terrainAt);
            // HELD AT ITS IMPACT and no pieces have come for it: back to the
            // solver, at rest -- see tiltTick's landing
            if (d.impactHeld && nowMs - d.tiltLandMs > 1500.0) {
                d.impactHeld = false;
                ph.setKinematic(d.phys, false);
                ph.stopBody(d.phys);
            }
            // ...AND IT KEEPS LEANING UNTIL IT IS COMMITTED -- see
            // kFellLeanAcc for why the opening of the fall needs help and
            // the rest of it does not.
            // NOT GATED ON tipArmed. That flag stays TRUE for the whole
            // descent -- it is cleared on the frame the fall is ARRESTED,
            // which is what applies the landing hinge -- so `!tipArmed`
            // here meant "only once it has already landed" and the assist
            // never ran at all. Measured: the trace was identical to the
            // frame before the change, which is the only reason it was
            // caught.
            // ...AND ONLY FOR A BODY THAT IS BALANCED ON ITS CUT -- see
            // Debris::topples. This was every felled body, pushed about the
            // DEFAULT axis when it had none of its own: a cut cactus could
            // not turn against its stump, read as stuck, and the branch
            // below lifted it 0.3 m every second -- the jitter.
            if (d.felled && d.topples && debrisDt_ > 0.0f && !classicFell()) {
                const float uyNow =
                    1.0f - 2.0f * (d.quat[0] * d.quat[0] + d.quat[2] * d.quat[2]);
                static const float leanAcc = [] {
                    const char *e = std::getenv("V2_FELL_LEAN");
                    const float v = e ? float(std::atof(e)) : -1.0f;
                    return v >= 0.0f ? v : kFellLeanAcc;
                }();
                // -- ...HARDER FOR AS LONG AS IT IS NOT GOING ------------------
                //
                // (user 2026-09-22: "make sure no trees get stuck in the air
                //  after being cut down ... theyre not tilting over when they
                //  get stuck".)
                //
                // kFellLeanAcc is gentle on purpose (see its note: past ~0.6
                // it throws a tree that would have gone anyway). But a butt
                // that lands wedged on the hillside's steps holds against it
                // indefinitely -- measured on --fell-test --oak --spawn 3:
                // 4.5 degrees at 1.5 s, 4.9 at 5 s, spin 0.01, and with the
                // push raised to 2 it went straight over and came to rest on
                // the slope. So the push only grows while the tree is near
                // vertical AND not turning, by kFellLeanRamp per stuck
                // second, and falls back the moment it moves. A tree that
                // tips on its own never sees it.
                if (uyNow > kFellCommitUp) {
                    // STUCK IS TURNING TOO SLOWLY THE WAY IT IS PUSHED,
                    // SMOOTHED. Two measures failed first, both traced:
                    //   * the raw spin: every push makes a wedged trunk
                    //     twitch past any threshold, which reset the ramp as
                    //     fast as it grew (0.6 -> 2.2 -> 0.7, over and over);
                    //   * progress in the lean's cosine: near vertical the
                    //     cosine barely moves, so it called eight of twelve
                    //     healthy falls "stuck" at 1-4 degrees in their first
                    //     second and sent them downhill.
                    // The spin ALONG tipAxis, low-passed over kFellStuckTau,
                    // separates them: a tree that is going passes kFellStuckW
                    // within a fifth of a second, a wedged one sits at
                    // 0.002-0.04 however it twitches. Stuck time builds under
                    // it and drains at twice the rate over it.
                    {
                        Vec3 lv{0, 0, 0}, av{0, 0, 0};
                        ph.velocityOf(d.phys, &lv, &av);
                        const float wt = av.x * d.tipAxis.x + av.y * d.tipAxis.y +
                                         av.z * d.tipAxis.z;
                        d.leanW += (wt - d.leanW) * minf(1.0f, debrisDt_ / kFellStuckTau);
                        d.leanStuckS = d.leanW < kFellStuckW
                                           ? d.leanStuckS + debrisDt_
                                           : maxf(0.0f, d.leanStuckS - 2.0f * debrisDt_);
                    }
                    // -- ...AND IF THE WAY IT WAS PUSHED IS BLOCKED, DOWNHILL --
                    //
                    // A tree goes the way the swing sends it, and on a steep
                    // slope that can be straight up the hill: the coarse boxes
                    // round its butt dig into the rising ground and nothing
                    // will turn it. Measured on --fell-test --oak --spawn 3:
                    // 9.5 degrees at 4 s with the push at 3.3 rad/s^2 and the
                    // spin 0.002 -- every bit of it taken by the contact. So
                    // after kFellTurnS of that it falls the way a real tree on
                    // a slope does, down the fall line of the ground under
                    // it; on the flat, a quarter turn from where it was
                    // failing, and again each time that fails too.
                    if (d.leanStuckS > kFellTurnS && terrainAt) {
                        Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                        const bool hasB = ph.boundsOf(d.phys, &bl, &bh);
                        const float bx = hasB ? 0.5f * (bl.x + bh.x) : d.pos.x;
                        const float bz = hasB ? 0.5f * (bl.z + bh.z) : d.pos.z;
                        const float e = 2.0f;
                        const float gx = terrainAt(bx + e, bz) - terrainAt(bx - e, bz);
                        const float gz = terrainAt(bx, bz + e) - terrainAt(bx, bz - e);
                        const float gl = sqrtf(gx * gx + gz * gz);
                        // The way it falls now, from the axis it spins about.
                        Vec3 f{d.tipAxis.z, 0.0f, -d.tipAxis.x};
                        const char *how = "a quarter turn round";
                        if (!d.leanTurned && gl > 0.2f) {   // a real slope: downhill
                            f = Vec3{-gx / gl, 0.0f, -gz / gl};
                            how = "down the slope";
                        } else if (!d.leanTurned) {         // flat: turn
                            f = Vec3{-f.z, 0.0f, f.x};
                        } else {
                            // -- STILL STUCK AFTER BEING TURNED: LIFT IT CLEAR --
                            //
                            // The last case, traced on --fell-test --oak
                            // --spawn 3: jammed at ~10 degrees whichever way
                            // it was pushed, at the full kFellLeanMax. The
                            // butt is 0.9 m collider cells, wider than the
                            // trunk, sat across the 0.4 m steps the window's
                            // ground is made of, with its edges caught on the
                            // risers. kFellUnjamM up takes it off them, and
                            // the push -- still pointed downhill -- turns it
                            // before it lands again.
                            ph.liftBy(d.phys, kFellUnjamM);
                            how = "downhill again, lifted clear of the ground it was caught on";
                        }
                        d.tipAxis = Vec3{-f.z, 0.0f, f.x};
                        d.leanTurned = true;
                        d.leanStuckS = 0.0f;
                        d.leanW = 0.0f;
                        std::printf("  fell     stuck at %.1f degrees -- tipping it %s\n",
                                    double(acosf(minf(1.0f, uyNow)) * 57.29578f), how);
                        if (fellWhy()) {
                            Vec3 cm{0, 0, 0};
                            ph.centreOfMass(d.phys, &cm);
                            std::printf("  fellwhy  bounds (%.2f %.2f %.2f)..(%.2f %.2f %.2f)  com (%.2f %.2f %.2f)  "
                                        "ground under com %.2f, under the box middle %.2f\n",
                                        double(bl.x), double(bl.y), double(bl.z), double(bh.x), double(bh.y),
                                        double(bh.z), double(cm.x), double(cm.y), double(cm.z),
                                        double(terrainAt(cm.x, cm.z)), double(terrainAt(bx, bz)));
                            float dd = -1.0f;
                            const int ty = ph.typeBelow(Vec3{cm.x, bl.y - 0.02f, cm.z}, 5.0f, &dd);
                            std::printf("  fellwhy  under the foot: geometry type %d at %.2f m; the body rests on %d "
                                        "(1 static, 3 kinematic, 2 simulated); %d statics live\n",
                                        ty, double(dd), ph.supportBelow(d.phys, cm, 20.0f), ph.liveStatics());
                            std::vector<int> ids;
                            ph.staticsNear(Vec3{cm.x, bl.y + 0.3f, cm.z}, 1.2f, &ids);
                            for (const int id : ids) {
                                int owner = -1;
                                bool ownerFelled = false;
                                for (int k = 0; k < kDebrisInstances; ++k)
                                    if (debris_[k].live && debris_[k].window == id) {
                                        owner = k;
                                        ownerFelled = debris_[k].felled;
                                    }
                                std::printf("  fellwhy  at the foot: static %d, the window of debris %d%s (this is %d)\n", id,
                                            owner, ownerFelled ? " (felled)" : "", int(&d - &debris_[0]));
                            }
                        }
                        std::fflush(stdout);
                    }
                    const float acc =
                        minf(kFellLeanMax, leanAcc + kFellLeanRamp * d.leanStuckS);
                    ph.spinAbout(d.phys, d.tipAxis, acc * debrisDt_, fellFoot(ph, d.phys, d.pos), true);
                }
            }

            dpLap(dpA);
            // ...AND THE SOLID WORLD FOLLOWS IT DOWN.
            //
            // A window built once at the stump is a window the far end of
            // the tree leaves in the first second of the fall. The bounds
            // are asked every frame -- they are free, PhysX keeps them --
            // and the window is rebuilt only when the body has actually
            // reached the edge of what it covers.
            // A SHATTER PIECE NEVER CUTS A WINDOW OF ITS OWN -- see
            // shareWindow. While it is inside the one it holds nothing
            // happens; once it is not, it joins whichever shared window
            // covers it now, or cuts one that the next piece can join.
            // Joining is free; only a cut spends the frame's budget.
            if (d.sharesWin && d.frozen) {
                // KINEMATIC: statics do not touch it, so it needs no floor
                // until it thaws -- see applyThaws, which re-cuts one then.
            } else if (d.sharesWin) {
                Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                const bool inside =
                    d.window >= 0 && ph.boundsOf(d.phys, &bl, &bh) && bl.x >= d.winLo.x &&
                    bl.y >= d.winLo.y && bl.z >= d.winLo.z && bh.x <= d.winHi.x &&
                    bh.y <= d.winHi.y && bh.z <= d.winHi.z;
                if (inside) {
                    d.winCentre = d.pos;
                } else {
                    const int tried0 = winSharedTried_;
                    const auto swT = std::chrono::steady_clock::now();
                    shareWindow(ph, i, nowMs, winBudget > 0);
                    dpShare += msSince(swT);
                    ++dpShareN;
                    if (winSharedTried_ != tried0) --winBudget;   // tried, found or not
                }
            } else if (d.felled || d.longBody) {
                Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                if (ph.boundsOf(d.phys, &bl, &bh) &&
                    (bl.x < d.winLo.x || bl.y < d.winLo.y || bl.z < d.winLo.z ||
                     bh.x > d.winHi.x || bh.y > d.winHi.y || bh.z > d.winHi.z)) {
                    d.winLo = Vec3{bl.x - kStaticPadM, bl.y - kStaticPadM, bl.z - kStaticPadM};
                    d.winHi = Vec3{bh.x + kStaticPadM, bh.y + kStaticPadM, bh.z + kStaticPadM};
                    const int nw = buildSolidWindow(ph, d.winLo, d.winHi, d.felled,
                                                    /*reachGround=*/true, &d.winLo,
                                                    /*skipStumps=*/false, d.srcChunk,
                                                    d.topples ? d.srcSlot : -1);
                    dropWindow(ph, d.window);   // it may be shared
                    d.window = nw;
                    d.winNow = false;
                }
            }

            // -- ...AND SO DOES EVERY OTHER FALLING PIECE ------------
            //
            // (user 2026-09-17, on the level: "the chunks ... proceed to
            //  endlessly fall forever".)
            //
            // A CHIP'S WINDOW WAS BUILT ONCE, AT THE HOLE, AND NEVER
            // AGAIN. It is 3.2 m of solid world around where the piece was
            // cut, which is everything a chip that drops onto the floor
            // below needs -- and nothing at all for one that falls further
            // than that. Past the edge of its own window a body has no
            // collider anywhere near it, so it accelerates through every
            // floor, wall and roof in its path until the backstop above
            // catches it. In the wood that is invisible: the terrain clamp
            // is only a metre or two down. In a building it is the whole
            // bug -- there is real geometry it should have landed on.
            //
            // The felled branch above has had this since trees were felled
            // and the argument is identical: a window the body has left is
            // not a window. The difference is only how the test is put --
            // a tree is long and is tracked by its bounds, a chip is small
            // and its centre is enough.
            //
            // BUDGETED, because buildWindow samples 32,768 cells and sixty
            // pieces coming off a wall at once would spend all of it in one
            // frame. Two a frame is plenty: a body only leaves its window
            // after falling a metre, which at terminal speed is several
            // frames apart, and a piece that waits one frame for its
            // collider falls 5 mm further than it should have.
            else {
                const float dx = d.pos.x - d.winCentre.x;
                const float dy = d.pos.y - d.winCentre.y;
                const float dz = d.pos.z - d.winCentre.z;
                // -- ...UNLESS IT IS STILL INSIDE A WINDOW THAT KNOWS ITS
                //    OWN BOUNDS. A shatter piece is handed a window many
                //    metres across (see revealShatter), and trading that
                //    for a private 3.2 m cube the first time the piece
                //    rolls a metre is how a felled oak's 896 pieces would
                //    each end up with one again. winHi > winLo only for a
                //    window cut to a box; buildWindow's cube leaves it zero.
                Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                const bool inside =
                    d.window >= 0 && d.winHi.x > d.winLo.x &&
                    ph.boundsOf(d.phys, &bl, &bh) && bl.x >= d.winLo.x &&
                    bl.y >= d.winLo.y && bl.z >= d.winLo.z && bh.x <= d.winHi.x &&
                    bh.y <= d.winHi.y && bh.z <= d.winHi.z;
                if (inside) {
                    d.winCentre = d.pos;
                } else if ((winBudget > 0 || d.winNow) &&
                           dx * dx + dy * dy + dz * dz > kWinRecentreM * kWinRecentreM) {
                    const auto bwT = std::chrono::steady_clock::now();
                    const int nw = buildWindow(ph, d.pos);
                    dpCube += msSince(bwT);
                    ++dpCubeN;
                    // ONLY IF THE NEW ONE IS REAL. buildWindow returns -1
                    // where there is nothing solid nearby, and swapping a
                    // good window for that would take the floor out from
                    // under a piece that was resting on it.
                    if (nw >= 0) {
                        dropWindow(ph, d.window);   // it may be shared
                        d.window = nw;
                        d.winCentre = d.pos;
                        // A CUBE, NOT A BOX -- so the inside test above
                        // stops applying to it.
                        d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};
                        if (!d.winNow) --winBudget;
                    } else {
                        // Nothing near it: re-centre the bookkeeping anyway
                        // so this is not re-asked every frame for a piece
                        // falling through open air.
                        d.winCentre = d.pos;
                    }
                    d.winNow = false;
                }
            }

            dpLap(dpWin);
            // ...AND A FELLED TREE GETS A FLOOR TEST TOO, MEASURED RIGHT.
            //
            // Not the one that was here before -- that one is described
            // below and it was the bug. This asks the SHAPES where they
            // are, through their world bounds, instead of asking the
            // actor's origin: a felled tree's origin is the model's
            // corner, which is metres below the wood and, once the tree is
            // down, metres to one side of it as well.
            //
            // It fires only when the whole body is under the ground, which
            // is not a contact the solver has lost -- it is a body that
            // has gone THROUGH the floor, and the only cure is to put it
            // back. MEASURED with --float-test: an undermined pine tumbled
            // to 170 degrees and then fell 40 m in two seconds at 27 m/s.
            // A LONG BODY NEEDS THIS AS MUCH AS A TREE DOES, and inside
            // the level it has to ask the LEVEL where the floor is: this
            // used to read terrainAt unconditionally, which in nuketown is
            // the wood 640 m below and is never reached, so the backstop
            // could not fire at all.
            if ((terrainAt || level_) && (d.felled || d.longBody)) {
                Vec3 lo{0, 0, 0}, hi{0, 0, 0};
                if (ph.boundsOf(d.phys, &lo, &hi)) {
                    // The ground under the body's own footprint, at its
                    // corners and middle -- a 26 m trunk lies across a lot
                    // of hillside and the lowest of it is what matters.
                    // -- AND IT IS THE LOWEST, WHICH IS WHAT THE LINE
                    //    ABOVE ALREADY SAID -------------------------------
                    //
                    // (user 2026-09-17: "I cut down a tree and it fell right
                    //  through the terrain ... and then it teleported to the
                    //  top of another tree.")
                    //
                    // THE COMMENT SAID LOWEST AND THE CODE TOOK THE HIGHEST.
                    // Both halves of that are wrong and they compound:
                    //
                    //   * the TRIGGER fires when the body is under the
                    //     highest ground its bounding box touches, which on
                    //     any slope is true long before the body is
                    //     actually under the world;
                    //   * the LIFT then puts it at that highest ground -- so
                    //     a trunk lying at the foot of a rise is thrown up
                    //     to the top of the rise, in one frame, which is
                    //     the teleport in the report.
                    //
                    // A 14 m bounding box on a hillside spans several metres
                    // of relief, so the two readings are not close. Lowest
                    // makes the trigger mean what it says (the WHOLE body is
                    // under the world) and the lift conservative.
                    const auto ground = [&](float x, float z) {
                        return level_ ? levelFloorBelowM(x, hi.y, z)
                                      : (terrainAt ? terrainAt(x, z) : -1.0e9f);
                    };
                    float g = ground(lo.x, lo.z);
                    g = minf(g, ground(hi.x, lo.z));
                    g = minf(g, ground(lo.x, hi.z));
                    g = minf(g, ground(hi.x, hi.z));
                    g = minf(g, ground((lo.x + hi.x) * 0.5f, (lo.z + hi.z) * 0.5f));
                    // The TOP of it has to be under the ground, not just
                    // the bottom: a trunk resting in a hollow has its
                    // underside below the ground at the corners of its own
                    // bounding box, every frame, and lifting for that is
                    // the bobbing all over again.
                    // ...AND IT COMES BACK OUT, AND THEN IT STAYS PUT.
                    //
                    // Two attempts at doing this with forces alone are
                    // worth recording, because both oscillate. Lifting to
                    // the TRIGGER height leaves the body buried with its
                    // top just under the surface, so it fires again the
                    // next frame -- 4 m/s of rise, forever. Lifting to put
                    // its UNDERSIDE on the surface throws a 26 m trunk
                    // nine metres into the air, and it falls through again.
                    //
                    // The honest reading is that a body which has gone
                    // through the floor is one the solver has already lost:
                    // PhysX's CCD is a linear sweep and says nothing about
                    // ROTATION, and a 26 m trunk turning at 2.5 rad/s has
                    // ends moving at thirty metres a second whatever its
                    // centre is doing. So it is put back on the surface and
                    // parked there. A felled tree is scenery by then, and
                    // scenery that lies still beats scenery that tumbles
                    // through the world.
                    if (hi.y < g - kUnderWorldM) {
                        ph.liftBy(d.phys, g - lo.y);
                        ph.makeKinematic(d.phys);
                        ph.poseOf(d.phys, &d.pos, d.quat);
                    }
                }
            }

            // ---- AND WHEN IT HAS COME DOWN, IT COMES APART ------------
            //
            // (user 2026-09-19: "when the tree lands on the ground it
            //  breaks up into smaller chunks that can then be absorbed by
            //  the player".)
            //
            // THE BREAK CLOCK LIVES IN THIS SWEEP AND NOT IN THE SOLVER
            // STEP, which is v1's own correction: a severed trunk resting
            // on its own stump is asleep inside a second, and a test that
            // only ran for a moving body could never fire on the one case
            // it exists for. Every body is visited here whatever its state.
            //
            // NOT WHILE IT IS STILL GOING OVER. tipArmed means the hinge
            // has not fired yet -- the tree has dropped onto its cut face
            // and is about to be rolled over -- so the dwell restarts while
            // it is set. v1 spent a long note on detecting impact from the
            // velocity trace because it had nothing better; here the engine
            // already knows, because landing is exactly what clears this.
            //
            // WOOD ONLY. fellTree gives `felled` to anything it brings down
            // including an undercut boulder, and a boulder that shatters
            // into collectable chunks when it lands is a different feature
            // nobody asked for.
            // -- ...AND A CUT MUSHROOM BREAKS UP THE SAME WAY --------
            //
            // (user 2026-09-19: "when the mushroom break from its stem
            //  have it follow the break apart rule like a felled tree".)
            //
            // kDebrisSoft IS THE MUSHROOM -- see the swing that spawns it,
            // where `soft` picks that id and --kill-test prints it as
            // "mushroom -- either tool takes it". It is the one severed
            // thing in the engine that is small and still scenery, and it
            // was excluded from this branch by the takesAs test alone.
            //
            // NOT `felled`, WHICH IS THE PART TO BE CAREFUL WITH. That
            // flag means "this was a standing tree that came down" and it
            // drives the tilt tracking below -- fellPeak, tipArmed, the
            // uprightness test. A cap has none of that history, so it is
            // admitted on the material instead and simply never trips the
            // tilt branch; what carries it into the shatter is `byCalm`
            // (it came to rest) or `byTime` (the backstop), which is the
            // felled tree's own rule minus the one clause about falling.
            //
            // IT CAN REACH REST because a mushroom is already exempt from
            // the auto-collect -- see the note over that exemption, which
            // is the ask that stopped caps being flown into your hands.
            // -- ...BUT A CORPSE IS ALREADY IN PIECES ---------------
            //
            // (user 2026-09-19: "when killing life in the desert, the red
            //  peices upon death turn back into the lifes former voxels
            //  instead of dissapearing. are the desert life on different
            //  mechanics then the rest of the world?")
            //
            // THEY ARE NOT, AND IT IS NOT THE DESERT. --kill-test in the
            // PINE prints it: "broke into 2 pieces of ~4 voxels", four
            // times, on bodies that are corpse pieces of a rabbit. The
            // desert is where it was seen because the sand is open and its
            // animals are small, not because anything there is special.
            //
            // WHAT GOES WRONG. shatterFlyer already breaks a killed animal
            // into eight octants, and those octants are kDebrisSoft -- so
            // the branch above admitted them and broke each one AGAIN. The
            // pieces of a piece are built by makeLooseBody, which starts
            // from a fresh Debris{}, and that resets `hurtT0`. hurtT0 is
            // what draws the red (see corpseFade) AND what routes a body to
            // the corpse expiry a few hundred lines down -- so the new
            // pieces lose the blood, come back wearing the animal's own
            // palette, and inherit a felled chunk's SIXTY SECOND life
            // instead of retiring half a second after they settle. That is
            // "turn back into the lifes former voxels instead of
            // dissapearing", exactly.
            //
            // It also undid markScenery: the chunks are born `loot`, which
            // is v1's "the player seems to absorb the life when it breaks
            // into chunks" all over again.
            //
            // hurtT0 IS THE WHOLE TEST -- the same words the corpse branch
            // uses, and the same field. A mushroom has none and goes on
            // breaking; an animal has one and is already as broken as it
            // gets.
            // -- EVERYTHING FELLED, WHATEVER IT IS MADE OF (2026-09-23) --
            //
            // (user: "EVERYTHING that breaks from the static environment
            //  should obey the same rules".)
            //
            // "WOOD ONLY" above is superseded twice over: by the five
            // second clock, which the user asked to apply "to everything
            // that breaks from the static terrain", and now by this. A cut
            // cactus was SOFT, so it was sent down the cut-plant branch --
            // which waits for it to tip past kFellTiltUp -- and a cactus
            // that never tipped came apart at the twenty-second backstop.
            // A slab cut off a boulder was STONE and never came apart.
            // The material still says which tool cuts it; it no longer says
            // when the thing breaks.
            const bool wood = d.felled;
            const bool corpse = d.hurtT0 > -1e8;
            // -- EVERYTHING THAT CAME OFF THE STATIC WORLD -------------
            //
            // (user 2026-09-20: "apply the 5 second timer to everything
            //  that breaks from the static terrain".)
            //
            // `severed` is stamped at spawnDebris, which the codebase
            // already calls the one door that rule can be enforced at --
            // so a slab of hillside a blow cut loose and a chunk knocked
            // off a boulder break up on the same clock a felled tree does,
            // and neither needed a call site of its own here.
            //
            // NOT THE PIECES OF ONE. The three internal callers that make
            // a body out of something that has ALREADY broken -- the dice
            // job, the bulb's octants, the level's bullet chips -- pass
            // severed=false, or a chunk would break into chunks for as
            // long as the arithmetic allowed.
            //
            // AND A FLOOR AT kAbsorbSize. Under 600 voxels the player can
            // already pocket the thing whole, so breaking it buys nothing
            // and spends debris slots, which are the scarcest thing in
            // this file -- see kFellSlotsShare.
            //
            // ...UNLESS IT IS SCENERY, which the player cannot pocket at
            // any size -- so the floor's reason does not hold, and a cut
            // mushroom cap under 600 voxels was left on the cut-plant
            // branch: that waits for a tilt past kFellTiltUp, and a cap
            // that landed upright sat there until the 20 s backstop -- the
            // cut cactus's bug over again. It takes the tree's five seconds
            // now. A corpse is scenery too, but it is not `severed` and
            // never gets here.
            const bool severed =
                d.severed && (d.voxSolid > kAbsorbSize || d.scenery);
            if ((wood || severed || (d.takesAs == kDebrisSoft && !corpse)) && !d.noBreak) {
                Vec3 lv{0, 0, 0}, av{0, 0, 0};
                // A BODY THE SOLVER WILL NOT ANSWER FOR IS NOT MOVING --
                // PhysX sleeps a settled body, and asleep is the state this
                // is waiting for. Same reading the corpse rest test takes.
                const bool got = ph.velocityOf(d.phys, &lv, &av);
                // -- THE IMPACT, WHICH IS THE ANSWER -------------------
                //
                // See kFellHitVy. The trunk's own +Y out of its quaternion:
                // while that is within kFellTiltUp of vertical the tree is
                // still on its stump and any arrest is the cut face, not
                // the ground -- so the peak is thrown away rather than
                // merely ignored, or the seat would leave a peak behind
                // that the first frame of the real fall reads as an arrest.
                const float uy =
                    1.0f - 2.0f * (d.quat[0] * d.quat[0] + d.quat[2] * d.quat[2]);
                const float down = (got && lv.y < 0.0f) ? -lv.y : 0.0f;
                if (uy > kFellTiltUp) {
                    d.fellPeak = 0.0f;
                    d.hitT0 = -1e9;
                } else {
                    if (down > d.fellPeak) d.fellPeak = down;
                    const bool arrested = d.fellPeak > kFellHitVy &&
                                          down < d.fellPeak * kFellHitFrac;
                    if (!arrested) d.hitT0 = -1e9;
                    else if (d.hitT0 < -1e8) d.hitT0 = nowMs;
                }
                // -- ...AND GOING QUIET, WHICH IS ONLY THE FALLBACK ----
                //
                // For a tree that never falls fast enough to arm the test
                // above -- one cut flush with the ground has nothing to
                // drop and topples without ever leaving its own footprint.
                const bool moving =
                    got && (lv.x * lv.x + lv.y * lv.y + lv.z * lv.z >
                                kFellCalmLin * kFellCalmLin ||
                            av.x * av.x + av.y * av.y + av.z * av.z >
                                kFellCalmAng * kFellCalmAng);
                if (moving || d.tipArmed || d.calmT0 < -1e8) d.calmT0 = nowMs;
                const double age = nowMs - d.bornMs;
                const bool byHit = d.hitT0 > -1e8 && nowMs - d.hitT0 > kFellHitMs;
                // -- ...AND IT HAS TO BE DOWN ----------------------
                //
                // (user 2026-09-19: "sometimes the tree breaks into chunks
                //  too early ... the fellen tree should break upon impact
                //  with the terrain.")
                //
                // `byCalm` asked two questions -- is it a second old, has
                // it been still for four hundred milliseconds -- and NOT
                // the one that matters, which is whether it has fallen. A
                // trunk that hangs up on its neighbour, or that is cut and
                // merely settles back onto its own stump, satisfies both
                // within 1.3 seconds while it is still standing in the air.
                // That is the early break.
                //
                // uy is the trunk's own +Y and the tilt test above already
                // computes it: over kFellTiltUp the tree is still upright
                // and every other branch here treats it as not yet fallen.
                // The quiet fallback now agrees with them.
                //
                // THE BACKSTOP KEEPS ITS OWN RULE. byTime is there for the
                // cases nothing else catches -- a tree wedged upright for
                // twenty seconds is not going to fall, and leaving it whole
                // forever is worse than breaking it where it stands.
                const bool over = uy <= kFellTiltUp;
                const bool byCalm =
                    over && age > kFellMinMs && nowMs - d.calmT0 > kFellCalmMs;
                const bool byTime = age > kFellBreakMs;
                // -- AND THE CLOCK IS WHAT ACTUALLY DECIDES -- see
                //    kBreakAfterMs ------------------------------------
                //
                // The three readings above are KEPT AND STILL COMPUTED,
                // and they are the report rather than the trigger now:
                // `fellWhy_` is the only thing that can tell a tree that
                // broke where it landed from one that broke standing in
                // the air, and --fell-test reads it. Deleting them would
                // cost the diagnosis and save nothing -- this is four
                // floats of arithmetic on a body that breaks once.
                // -- ...AND THE CLOCK IS FOR THE THINGS THAT FALL -------
                //
                // "Everything that breaks from the static terrain" is the
                // ask, and a felled tree, a severed hillside and a chunk
                // off a boulder are all that -- they come loose, they
                // fall, and five seconds later they break up.
                //
                // A CUT PLANT IS NOT ONE OF THOSE, and --wheat-test said
                // so the moment the clock went in: the sheaves used to
                // appear about a second after the swing and now appeared
                // five seconds after it, so the "still there a second
                // later" check went from 64 pieces to 1. Nothing was
                // broken -- the pieces had simply not been made yet -- but
                // standing over harvested wheat for five seconds waiting
                // for it to become pickable is a worse answer than the one
                // this replaced, and the wheat break has already been
                // reported four times.
                //
                // So the soft bodies -- wheat, mushrooms, a carcass --
                // keep the prompt trigger, which was never the unreliable
                // one: they have nothing to fall, so "it went quiet" fires
                // for them at once and always has. Said out loud because
                // it is narrower than the words of the ask.
                const bool falls = wood || severed;
                // -- ...AND ONE BODY DOES NOT WAIT -- see Debris::breakNow.
                //    A stump is born inside the ground it is standing in
                //    and has no floor backstop to hold it there, so five
                //    seconds of lying about is five seconds of sinking.
                // -- STARTED EARLY, SO IT IS READY ON TIME ------------
                //
                // (user 2026-09-22: "the cherry trees seem to be on a
                //  delay", and "make it match the pine forests
                //  physics/chunking mechanics".)
                //
                // THE DELAY WAS THE DRAIN, AND IT SCALED WITH THE TREE.
                // Measured, standing whole after the clock ran out: a pine
                // 300 ms, a small birch 150, a big birch 600, a cherry and
                // an oak 850. Every one of those is the time it takes to
                // BUILD the pieces, and a big tree has twice as many as a
                // pine -- so the woods with the biggest trees were the
                // woods that looked broken, which is exactly the pair that
                // got reported.
                //
                // AND THE FIVE SECONDS BEFORE IT ARE DEAD. The tree is
                // lying there whole, doing nothing, with its voxels
                // settled. So the partition and the drain are moved INTO
                // that window -- started kShatterLeadMs before the clock --
                // and the swap still happens at exactly five seconds, for
                // every tree, whatever its size. The work is the same work;
                // it just happens while nobody is waiting for it.
                const bool byClock = falls
                                         ? (d.breakNow ||
                                            age > kBreakAfterMs - kShatterLeadMs)
                                         : (byHit || byCalm || byTime);
                if (byClock) {
                    // WHAT THE TREE WAS DOING WHEN THE CLOCK RAN OUT.
                    // A tree that broke on IMPACT and one that sat there
                    // wedged look identical from outside, and only the
                    // second is the report this answers. v1 keeps the
                    // same tap for the same reason.
                    fellWhy_ = byHit ? "impact" : (byCalm ? "it went quiet"
                                                         : (byTime ? "backstop" : "5 s"));
                    // A REFUSAL IS A WAIT, NOT A FAILURE. shatterFelled
                    // returns 0 when there is no room for the pieces; the
                    // dwell is restarted so it is asked again rather than
                    // every frame, and the tree stays whole in the meantime.
                    {
                        // -- AND THIS IS A SUBMIT NOW, NOT THE WORK ----
                        //
                        // The phase report used to be printed here, around
                        // a call that did all 175 ms of it. It is in
                        // pumpShatter now, because timing this call would
                        // measure a memcpy: what it does is copy the volume
                        // and hand it to a thread. See shatterFelled.
                        //
                        // A NON-ZERO RETURN STILL MEANS "DO NOT ASK AGAIN",
                        // which is the only thing this branch ever read out
                        // of it -- it means "accepted" rather than
                        // "finished" now, and `noBreak` is set either way.
                        const auto st0 = std::chrono::steady_clock::now();
                        const int made = shatterFelled(ph, i, nowMs);
                        const double sms = std::chrono::duration<double, std::milli>(
                                               std::chrono::steady_clock::now() - st0)
                                               .count();
                        if (made > 0 && sms > shatterSubmitMs_) {
                            shatterSubmitMs_ = sms;
                            std::printf("  shatter  submit %.1f ms (the volume copy)\n", sms);
                            std::fflush(stdout);
                        }
                        // -- ...AND IT IS STILL DRAWN THIS FRAME ------------
                        //
                        // (user 2026-09-22: "everytime I hit the tree as it
                        //  is falling, it flickers".)
                        //
                        // This `continue` used to skip the publish at the
                        // bottom of the loop, and on its own that was
                        // harmless: last frame's instance was still in the
                        // array. Not on a frame that REBUILT the top level
                        // -- rebuildTlas writes every debris slot back to
                        // mask 0 and trusts this loop to show each one again
                        // -- and a hit on a falling trunk is exactly that
                        // frame: the re-mesh rebuilds, and the hit cancels
                        // the tree's in-flight pieces (cancelShatter), which
                        // lifts noBreak, which brings it straight back here
                        // to submit again. So the trunk was the one body not
                        // re-shown, for one frame per blow. Captured with
                        // --fell-live V2_FELL_LIVE_SHOTS: the frame after a
                        // hit had no tree in it at all.
                        if (made > 0) {
                            setDebrisInstance(i, d.pos, d.quat);
                            continue;
                        }
                    }
                    d.calmT0 = nowMs;
                    d.hitT0 = -1e9;
                }
            }
            // THE BACKSTOP THAT WAS HERE BEFORE, AND THE TRACE IS WHY NOT.
            //
            // There was one: six points down the trunk axis, lift the body
            // if the worst of them was far enough under the terrain. It was
            // measuring the body's ORIGIN, and for a felled tree that is the
            // model's base corner -- which sits well BELOW the ground by
            // construction, because the collider starts at the CUT and the
            // cut is over a metre up the trunk. So a tree that had landed
            // perfectly looked, to the backstop, like one that had sunk, and
            // it was hoisted back into the air.
            //
            // Headless trace (App::runFellTest), 60 Hz, a felled pine:
            //
            //      400 ms   y 29.96   falling at 4.0 m/s
            //      500 ms   y 29.93   LANDED -- spin damped 0.23 -> 0.06
            //     1000 ms   y 31.24   lifted 1.4 m, falling again
            //     1500 ms   y 31.28   ...and again, every half second
            //
            // That sawtooth IS "it bobs up and down in place". The ground
            // height field catches the tree perfectly well on its own -- the
            // landing at 500 ms is it doing exactly that -- and what the
            // tree needed was to be left alone.
        }

        dpLap(dpB);
        // ---- and then it comes to you ---------------------------------
        //
        // ...UNLESS IT IS A MUSHROOM, WHICH IS THE ONE THING HERE THAT IS
        // SMALL AND STILL SCENERY. This is the whole of "when cutting the
        // mushroom from the static terrain it just flies": a severed cap is
        // a couple of hundred voxels, comfortably under kAbsorbSize, so it
        // fell correctly for half a second and was then made KINEMATIC and
        // flown into the player's hands on a curve. Nothing was wrong with
        // the fall -- what looked like broken physics was the collect.
        //
        // A felled tree is excluded on the same grounds and by the flag
        // beside this one; see kDebrisSoft for why a mushroom needs its own
        // rather than borrowing `felled`, which also means KIND_TREE
        // shading and a mesh whose shades are NOT resolved per voxel.
        // ...AND IT HAS TO BE WITHIN REACH, IF THIS ONE WAS GIVEN A REACH.
        //
        // (user 2026-09-15: "dont have the chipped chunk caused by the
        // arrow get absorbed by the player. only when the player is close
        // enough to absorbe the chunk".)
        //
        // THERE WAS NO DISTANCE TEST HERE AT ALL, and until the arrow
        // there was no need of one: every chip in the game was made by a
        // tool, and swinging a tool puts you beside what you hit. A shaft
        // is the first thing that can knock a piece off something across
        // the clearing, and the piece flew the whole way back.
        //
        // HORIZONTAL, so standing on a ledge above a chip does not put it
        // out of reach -- the player's eye is 1.6 m over their feet and the
        // reach was 1.6 m when this was written, which made a chip at your
        // toes a borderline case measured in 3D. See kArrowAbsorbM.
        const float adx = d.pos.x - eye.x, adz = d.pos.z - eye.z;
        const bool inReach = d.absorbR >= kAbsorbAnywhere ||
                             (d.absorbR >= 0.0f &&
                              adx * adx + adz * adz <= d.absorbR * d.absorbR);
        // ...AND SIZE MUST NOT REFUSE A PIECE OF A TREE YOU FELLED. See
        // Debris::loot, which is the whole of that exemption.
        const bool carryable = d.voxels <= kAbsorbSize || d.loot;
        // ...AND NOT WHILE IT IS STILL UNSEEN. A shatter's pieces are built
        // hidden and held kinematic until revealShatter shows the whole
        // batch at once (see Debris::unseen). Absorbing one in that window
        // flies an invisible body to the player and retires it out from
        // under the reveal, which is a retired slot the reveal then writes
        // to. The half-second kAbsorbWaitMs used to hide this; absorbNow
        // waives that wait, so the real condition has to be said.
        if (!d.absorbing && !d.unseen && inReach && !d.felled && !d.scenery && carryable &&
            nowMs - d.bornMs > (d.absorbNow ? 0.0 : kAbsorbWaitMs)) {
            d.absorbing = true;
            d.absorbT0 = nowMs;
            d.from = d.pos;
            // BACK IN THE SIMULATION FIRST -- a shatter piece can be
            // collected on the frame it is shown, while it is still waiting
            // its turn in wake_ with simulation disabled, and a kinematic
            // body the solver is not running cannot be flown. See
            // Physics::setPose, which is where that used to crash.
            ph.setSimulated(d.phys, true);
            // ...AND WHAT WAS LYING ON IT MUST BE FREE TO FALL -- see
            // kFreezeAfterMs. It is kinematic from here either way.
            thawAt(d.pos, maxf(d.halfM[0], maxf(d.halfM[1], d.halfM[2])));
            if (d.frozen) { d.frozen = false; --frozenNow_; }
            // The solver stops owning it. It is on a curve now, not in a
            // fall, and the two would argue.
            ph.makeKinematic(d.phys);
            // -- ...AND IT STOPS TOUCHING ANYTHING (2026-09-23) ----------
            //
            // (user: "when cutting a mushroom down from its stem, it gets
            //  slingshot everywhere".)
            //
            // A KINEMATIC BODY IS NOT A GHOST -- the shatter learned this
            // as "the shake" (see Physics::setSimulated) and the absorb had
            // the same bug. PhysX gives a kinematic body infinite mass, so
            // a chip on its curve to the player SHOVED whatever it went
            // through, as hard as it was flying. Every bite of a stem is
            // born in the cut, right under the cap, and flies from there.
            // Measured with --fell-test (V2_FELL_KIND=3): all five bites
            // leaving together threw a 0.7 m cap at 7.3 m/s and flipped it
            // to 164 degrees; at a swing's pace, two in flight shoved it
            // sideways at 1.9 m/s until it fell off its stump.
            //
            // OUT OF THE SIMULATION is the flag that means it: the pose is
            // still set every frame below (setPose teleports a body the
            // solver is not running), and it makes no contacts. The pose
            // it is drawn at is d.pos, which the curve writes, so nothing
            // on screen depends on the solver from here. Not undone: the
            // flight ends in retireDebris, and wake_ skips a body that is
            // absorbing.
            ph.setSimulated(d.phys, false);
        }

        if (d.absorbing) {
            const double kk = (nowMs - d.absorbT0) / kAbsorbFlyMs;
            const float k = kk >= 1.0 ? 1.0f : (kk <= 0.0 ? 0.0f : float(kk));
            const float e = k * k * (3.0f - 2.0f * k);   // leaves gently, arrives fast
            const Vec3 to{eye.x, eye.y + kAbsorbY - d.halfM[1], eye.z};
            d.pos.x = d.from.x + (to.x - d.from.x) * e;
            d.pos.y = d.from.y + (to.y - d.from.y) * e + sinf(e * 3.14159265f) * 0.3f;
            d.pos.z = d.from.z + (to.z - d.from.z) * e;
            ph.setPose(d.phys, d.pos, d.quat);
            if (k >= 1.0f) { retireDebris(ph, i); continue; }
        }
        // ---- ...OR IT RUNS OUT OF TIME -------------------------------
        //
        // A MUSHROOM LASTS AS LONG AS A FELLED TREE. A chip's thirty
        // seconds is the lifetime of something you were going to pick up
        // anyway; a cap is never collected now, so at that figure it would
        // simply blink out of the wood while you stood next to it -- the one
        // complaint this engine has heard more than once.
        //
        // WHAT IT COSTS: one of kDebrisInstances' sixty-four slots for half
        // an hour, and there is no eviction -- a full band means spawnPiece
        // returns -1 and the next thing cut loose does not fall at all. That
        // is the same bargain a felled tree already makes, and a player cuts
        // mushrooms in ones rather than dozens; it is recorded here because
        // the failure would look like NOTHING FLOATS breaking rather than
        // like a full slot table.
        // ---- ...OR IT IS A CORPSE AND THE RED HAS RUN OUT ------------
        //
        // (user 2026-09-15: "when the life is killed, it should stay red
        // while it breaks into peices, then it should dissapear completely
        // as it drops the raw steak as it does currently".)
        //
        // THE PIECES GO WITH THE FLASH, which is v1's own sequence and its
        // own words: "the sparks are the death, so nothing is left behind
        // to collect ... they have been tumbling since the hit, red for as
        // long as HURT ran". Without this the corpse lay in the wood for
        // the full scenery lifetime -- half an hour of grey lumps where an
        // animal used to be, long after the red that explained them.
        //
        // hurtT0 IS THE WHOLE TEST and only a shattered animal has one --
        // see corpseFade, where the same field draws the red. An ordinary
        // chip of stone keeps its sentinel and its thirty seconds.
        // ...AND THEN IT LIES THERE FOR HALF A SECOND -----------------
        //
        // (user 2026-09-15: "have it turn red, split into peices, then rest
        // on the ground for half a second where it then dissapears".)
        //
        // THREE BEATS, NOT TWO. The first cut retired the pieces when the
        // RED ran out, which is 500 ms after the blow -- and 500 ms after
        // the blow they are still in the air, so they blinked out mid-fall
        // and read as an animal going through the floor. The red is the
        // first beat; landing is the second; the half second asked for here
        // is the third and it starts when the tumbling stops.
        //
        // REST IS MEASURED, not timed: a piece thrown off a bank falls
        // further than one dropped on the flat, and waiting a fixed span
        // would catch the first mid-air and leave the second lying. The
        // solver already knows -- see Physics::velocityOf.
        else if (d.hurtT0 > -1e8) {
            // -- A CORPSE IS PLACED ON THE GROUND, NOT DROPPED ON IT -----
            //
            // (user 2026-09-15: "it clips straight through the ground ...
            // then rest on the ground for half a second".)
            //
            // THE SOLVER CANNOT HOLD THESE UP AND THE TRACE SAYS SO. An
            // octant of an animal is frequently a ONE-VOXEL SLAB, and a
            // convex hull that thin cooks to nothing -- so the piece has no
            // collider at all. It does not land: it falls through the
            // world until the backstop in this same function catches it
            // half a metre down, puts it back, and it falls again.
            // Measured, one piece of a rabbit, every frame:
            //
            //     f0   y 37.34  under -0.04  speed 0.33
            //     f10  y 36.98  under +0.32  speed 3.66
            //     f40  y 37.39  under -0.09  speed 0.33
            //     f50  y 37.03  under +0.27  speed 3.66
            //
            // A 0.4 m sawtooth that never decays, a third of a metre of it
            // inside the hillside. That is the clipping, and no amount of
            // waiting for it to "settle" would ever have ended.
            //
            // ...AND IT STAYS A RIGID BODY (user 2026-09-15: "turn the
            // red pecies into rigid bodies. it should obey physics").
            //
            // A previous cut PARKED them: placed on the ground and made
            // kinematic the moment they reached it. That did stop the
            // clipping, and it stopped them being physics -- they landed
            // dead flat wherever they happened to arrive, which is not what
            // a corpse coming apart looks like. The clipping had one cause
            // and it was the BIRTH, not the simulation: see the lift in
            // shatterFlyer. With the pieces born above the ground the
            // solver holds them up by itself and there is nothing here to
            // correct.
            //
            // REST IS MEASURED rather than timed, because a piece thrown
            // off a bank falls further than one dropped on the flat.
            Vec3 lin{0, 0, 0}, ang{0, 0, 0};
            // A BODY THE SOLVER WILL NOT ANSWER FOR IS NOT MOVING -- PhysX
            // puts a settled body to sleep, and asleep is exactly the state
            // this is waiting for.
            const bool got = ph.velocityOf(d.phys, &lin, &ang);
            const bool still =
                !got || lin.x * lin.x + lin.y * lin.y + lin.z * lin.z < 0.25f;
            if (still && d.restT0 < -1e8) d.restT0 = nowMs;
            if (!still) d.restT0 = -1e9;
            // ...AND THE CAP IS WHAT COVERS A PIECE THROWN CLEAR. One that
            // lands on a ledge the terrain query does not describe still
            // goes, half a second late.
            // ...AND THEN IT SINKS AWAY, NOT BLINKS OUT (user 2026-10-06: "have
            // them dissapear smoothly, not instantly"). Out of the solver, as
            // an absorbing piece is, and drawn down into the ground over
            // kCorpseSinkMs, slowly at first; gone when it is under.
            // (user, the same evening: "now theres no red chunks from the life at
            // all" -- half a second on the ground was too short to see them; they
            // now lie there 1.5 s before they go, 3.5 s at most)
            constexpr double kCorpseSinkMs = 1500.0;
            const bool lain = d.restT0 > -1e8 && nowMs - d.restT0 > 1500.0;
            if (d.sinkT0 < -1e8 && (lain || nowMs - d.hurtT0 > 3500.0)) {
                d.sinkT0 = nowMs;
                d.sinkFrom = d.pos;
                ph.setSimulated(d.phys, false);
            }
            if (d.sinkT0 > -1e8) {
                const double kk = (nowMs - d.sinkT0) / kCorpseSinkMs;
                const float k = kk >= 1.0 ? 1.0f : (kk <= 0.0 ? 0.0f : float(kk));
                const float depth = 2.0f * std::max(d.halfM[0], std::max(d.halfM[1], d.halfM[2])) + 0.15f;
                d.pos = d.sinkFrom;
                d.pos.y -= depth * k * k;
                ph.setPose(d.phys, d.pos, d.quat);
                if (k >= 1.0f) {
                    retireDebris(ph, i);
                    continue;
                }
            }
        }
        else if (nowMs - d.bornMs >
                 (d.lifeMs > 0.0 ? d.lifeMs
                                 : ((d.felled || d.scenery) ? kFelledLifeMs
                                                            : kDebrisLifeMs))) {
            retireDebris(ph, i);
            continue;
        }
        // ---- ...OR IT IS OUTSIDE THE RING -----------------------------
        //
        // (user 2026-09-17: "a tree that was felled over never despawns in
        //  the renderer. fix this. have it render within render distance
        //  like everything else.")
        //
        // A FELLED TREE LASTS HALF AN HOUR (kFelledLifeMs) and that was the
        // whole of its lifetime rule -- so a trunk you cut and walked away
        // from stayed in the TLAS, and stayed a PhysX body with a static
        // collision window around it, for the rest of the session. Every
        // other piece of the world is bounded by the chunk ring: walk far
        // enough and the chunk unloads. A debris body was the one thing
        // with no such bound, which is exactly what "never despawns" is.
        //
        // THE SAME DISC THE CHUNKS USE, so "render distance" means one
        // thing here -- see the ring in update(), which is viewChunks of
        // CHUNK_VOX voxels and is a disc rather than a square.
        //
        // HORIZONTAL, because the ring is: a body in a valley below you is
        // not further away in the sense that matters.
        //
        // RETIRED RATHER THAN HIDDEN. The slot table is sixty-four for the
        // whole world and a hidden body still holds one, still holds its
        // triangles and still costs the solver a step. Coming back to where
        // a tree fell and finding it gone is what unloading a chunk already
        // does to everything else standing there.
        {
            const float rdx = d.pos.x - eye.x, rdz = d.pos.z - eye.z;
            const float ring = float(maxi(1, viewChunks)) * float(CHUNK_VOX) * VOXEL_M;
            if (rdx * rdx + rdz * rdz > ring * ring) {
                retireDebris(ph, i);
                continue;
            }
        }

        // ...AND IT IS NEVER QUITE STILL.
        //
        // DRAWN ONLY, on top of whatever the solver says: it moves nothing,
        // applies nothing, and cannot push the piece into stone. It exists
        // because a chip that has landed and settled is, correctly, a rock
        // lying on the ground -- and a rock lying on the ground for the
        // half second before you pick it up reads as frozen.
        //
        // IT DOES NOT DECAY TO NOTHING. The version before this faded out
        // over half a second and then stopped, which is exactly the "wobble
        // and then freeze" it was meant to cure. This one keeps a small
        // amplitude for as long as the piece is on the ground.
        //
        // NOT ON A MUSHROOM EITHER. The shiver is there because a chip you
        // are about to collect reads as frozen in the half second before it
        // lifts; nothing is about to collect a cap, so the same motion is
        // just scenery that will not settle.
        // -- ...AND NOT ON THE PIECES OF A TREE --------------------------
        //
        // (user 2026-09-22: "the trees are flickering when the player chops
        //  them down", the second time -- "still flickering".)
        //
        // THE MUSHROOM ARGUMENT ABOVE, AT THE SIZE OF A TREE. A shatter
        // piece is not a chip about to be picked up: it lies in the wood for
        // up to kFelledLifeMs, and it goes to the player the moment they are
        // within kFellLootReachM, so there is no half second of "frozen" for
        // this to cure. What it did instead was shiver every chunk of every
        // felled tree at 3.3 Hz, 3.5 degrees, for ever -- 896 of them on an
        // oak, each a metre across, so a couple of centimetres of edge
        // motion apiece -- and until V6Instance::flap it did so with NO
        // motion vector, which Ray Reconstruction draws as shimmer. The big
        // woods have the most pieces and the biggest ones, which is where
        // it was reported. `sharesWin` is exactly the shatter's pieces.
        float wq[4] = {d.quat[0], d.quat[1], d.quat[2], d.quat[3]};
        if (!d.absorbing && !d.felled && !d.scenery && !d.sharesWin) {
            const float t = float((nowMs - d.bornMs) * 0.001);
            const float a = kWobbleRad * (0.55f + 0.45f * expf(-2.0f * t));
            const float w = sinf(t * 21.0f) * a;
            // A small turn about the piece's own leaning axis, composed
            // onto the solver's quaternion: q = wobble * q.
            const float hw = w * 0.5f;
            const float sw = sinf(hw), cw = cosf(hw);
            const float ax = d.wobbleAxis.x * sw, ay = d.wobbleAxis.y * sw,
                        az = d.wobbleAxis.z * sw;
            const float bx = d.quat[0], by = d.quat[1], bz = d.quat[2], bw = d.quat[3];
            wq[0] = cw * bx + ax * bw + ay * bz - az * by;
            wq[1] = cw * by - ax * bz + ay * bw + az * bx;
            wq[2] = cw * bz + ax * by - ay * bx + az * bw;
            wq[3] = cw * bw - ax * bx - ay * by - az * bz;
        }
        setDebrisInstance(i, d.pos, wq);
        dpLap(dpRest);
    }
    if (dprof) {
        const double tot = std::chrono::duration<double, std::milli>(DpClock::now() - dpT0).count();
        if (tot > 10.0)
            std::printf("  dprof    %d live: %.1f ms  (pose..lean %.1f  windows %.1f  floor..rest-test %.1f  "
                        "absorb..instance %.1f)  share %d: %.1f  cube %d: %.1f\n",
                        dpN, tot, dpA, dpWin, dpB, dpRest, dpShareN, dpShare, dpCubeN, dpCube);
    }
}

bool World::toppleShape(const std::vector<uint8_t> &v, int sx, int sy, int sz,
                            float *ratio) {
    *ratio = 0.0f;
    int yLo = -1;
    long n = 0;
    double sumY = 0.0;
    const size_t plane = size_t(sx) * size_t(sz);
    for (int y = 0; y < sy; ++y) {
        const uint8_t *row = v.data() + size_t(y) * plane;
        for (size_t i = 0; i < plane; ++i) {
            if (row[i] == mat::AIR) continue;
            if (yLo < 0) yLo = y;
            ++n;
            sumY += double(y) + 0.5;
        }
    }
    if (n == 0) return false;
    int x0 = sx, x1 = -1, z0 = sz, z1 = -1;
    for (int y = yLo; y < mini(sy, yLo + kToppleFootRows); ++y)
        for (int z = 0; z < sz; ++z)
            for (int x = 0; x < sx; ++x) {
                if (v[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane] == mat::AIR)
                    continue;
                x0 = mini(x0, x); x1 = maxi(x1, x);
                z0 = mini(z0, z); z1 = maxi(z1, z);
            }
    const float half = maxf(0.5f * VOXEL_M, 0.25f * float((x1 - x0 + 1) + (z1 - z0 + 1)) * VOXEL_M);
    const float comH = float(sumY / double(n) - double(yLo)) * VOXEL_M;
    *ratio = comH / half;
    return *ratio > kToppleRatio;
}

bool World::toppleShapeIx(const std::vector<uint32_t> &ix, int sx, int sz, float *ratio) {
    *ratio = 0.0f;
    if (ix.empty()) return false;
    const size_t plane = size_t(sx) * size_t(sz);
    const int yLo = int(ix.front() / plane);
    double sumY = 0.0;
    int x0 = sx, x1 = -1, z0 = sz, z1 = -1;
    for (const uint32_t i : ix) {
        const int y = int(i / plane);
        sumY += double(y) + 0.5;
        if (y >= yLo + kToppleFootRows) continue;
        const int r = int(i - size_t(y) * plane);
        const int z = r / sx, x = r - z * sx;
        x0 = mini(x0, x); x1 = maxi(x1, x);
        z0 = mini(z0, z); z1 = maxi(z1, z);
    }
    const float half = maxf(0.5f * VOXEL_M, 0.25f * float((x1 - x0 + 1) + (z1 - z0 + 1)) * VOXEL_M);
    const float comH = float(sumY / double(ix.size()) - double(yLo)) * VOXEL_M;
    *ratio = comH / half;
    return *ratio > kToppleRatio;
}

void World::pumpFellMeshes() {
    for (size_t n = 0; n < fell_.fellMeshJobs_.size();) {
        FellMeshJob &jb = fell_.fellMeshJobs_[n];
        if (jb.fut.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            ++n;
            continue;
        }
        const auto a0 = std::chrono::steady_clock::now();
        if (!jb.got) jb.res = jb.fut.get(), jb.got = true;
        const FellMeshes &r = jb.res;
        bool bodyIn = false, stumpIn = false, bodyLate = false, stumpLate = false;
        if (!jb.bodyDone && jb.slot >= 0 && jb.slot < kDebrisInstances) {
            Debris &bd = debris_[jb.slot];
            if (bd.live && bd.bornMs == jb.bornMs && !bd.blas.valid() && !bd.borrowAs &&
                r.fall.triCount() > 0) {
                Blas fb = recordLooseBuild(r.fall);
                if (fb.valid()) {
                    bd.blas = std::move(fb);
                    bd.triOffset = pool_.upload(ctx_, r.fall.tri);
                    bd.tris = r.fall.tri.size();
                    setDebrisInstance(jb.slot, bd.pos, bd.quat);   // with the stump, this frame
                    debrisDirty_ = true;
                    bodyIn = true;
                } else
                    bodyLate = true;
            }
        }
        if (!bodyLate) jb.bodyDone = true;
        // -- THE STANDING TREE GOES, WHATEVER HAS HAPPENED SINCE --------
        //
        // (user 2026-09-30: "I saw a tree fall, break into pieces, but
        //  there was a duplicate that stayed behind. I thought we fixed
        //  this.") Until this lands the instance IS the tree -- whole,
        //  notch and all -- and everything that stopped it landing left
        //  that tree standing beside the one coming down: the edit's seq
        //  moved on, the chunk was evicted and came back with the old
        //  mesh, the structure could not be built. So a slot that is down
        //  for good is hidden here unconditionally; a stump is taken into
        //  its record even with its chunk gone (reapplyDamage draws it
        //  from there); and a structure that could not be built is tried
        //  again next frame rather than dropped.
        const auto ch = chunks_.find(jb.key.first);
        Chunk *sc = ch != chunks_.end() && jb.key.second >= 0 &&
                            size_t(jb.key.second) < ch->second.decorDesc.size()
                        ? &ch->second
                        : nullptr;
        const auto dit = damaged_.find(jb.key);
        // THE STUMP WAITS FOR THE BODY: swapped in while the body could
        // not be drawn, the tree would be gone for as long as that lasts
        // (on the last try it goes in regardless -- never a standing duplicate)
        const bool stumpWaits = bodyLate && jb.tries < 119;
        if (!jb.stumpDone && !stumpWaits) {
            if (jb.hide || fellSlots_.count(jb.key)) {
                if (sc) sc->decorDesc[size_t(jb.key.second)].instanceMask = 0;
                stumpIn = true;
            } else if (dit != damaged_.end() && dit->second.seq == jb.seq) {
                // (a stump that meshed to nothing is down for good -- adoptMesh)
                if (adoptMesh(sc, jb.key, dit->second, r.stump)) stumpIn = true;
                else stumpLate = true;
            }
            // ...else it was hit again since: that blow's own remesh, of
            // the stump as it is now, is in flight and draws it (pumpRemesh)
        }
        if (!stumpLate && !stumpWaits) jb.stumpDone = true;
        if (bodyIn || stumpIn) rebuildTlas();
        if (hitTiming() || ((bodyLate || stumpLate) && fellWhy()))
            std::printf("  fellmesh in: body %s (%zu tris), stump %s (%zu tris), %.1f ms\n",
                        bodyIn ? "yes" : bodyLate ? "LATE" : "no", r.fall.triCount(),
                        stumpIn ? "yes" : stumpLate ? "LATE" : "no", r.stump.triCount(), msSince(a0));
        // NO STRUCTURE THIS FRAME: once more next frame, for two seconds of
        // them. Past that the tree is HIDDEN, never left standing -- a
        // stump you walk into and cannot see is the lesser wrong.
        if ((bodyLate || stumpLate) && ++jb.tries < 120) {
            ++n;
            continue;
        }
        if (stumpLate && sc) {
            sc->decorDesc[size_t(jb.key.second)].instanceMask = 0;
            rebuildTlas();
            std::printf("v2: a felled tree's stump could not be drawn -- hidden\n");
        }
        fell_.fellMeshJobs_.erase(fell_.fellMeshJobs_.begin() + std::ptrdiff_t(n));
    }
}

bool World::fellWhole(Physics &ph, const Solid &so, Chunk &c, const ModelTemplate &t,
                   const std::vector<uint8_t> &vol, double nowMs, int chunkVoxHint,
                   bool breakAtOnce) {
    const auto fw0 = std::chrono::steady_clock::now();
    const int sx = t.sx, sy = t.sy, sz = t.sz;
    int x0 = sx, y0 = sy, z0 = sz, x1 = -1, y1 = -1, z1 = -1, solid = 0;
    joinPrep();
    if (const std::vector<uint32_t> *wix = solidIndexOf(t)) {
        // the template's wood, not its box -- see ModelTemplate::solidIx
        const size_t pl = size_t(sx) * size_t(sz);
        for (const uint32_t si : *wix) {
            if (vol[si] == mat::AIR) continue;
            const int vy = int(si / pl);
            const int vr = int(si - size_t(vy) * pl);
            const int vz = vr / sx, vx = vr - vz * sx;
            ++solid;
            x0 = mini(x0, vx); x1 = maxi(x1, vx);
            y0 = mini(y0, vy); y1 = maxi(y1, vy);
            z0 = mini(z0, vz); z1 = maxi(z1, vz);
        }
    } else
        for (int y = 0; y < sy; ++y) {
            const uint8_t *row = vol.data() + size_t(y) * size_t(sx) * size_t(sz);
            for (int z = 0; z < sz; ++z)
                for (int x = 0; x < sx; ++x) {
                    if (row[size_t(x) + size_t(z) * size_t(sx)] == mat::AIR) continue;
                    ++solid;
                    x0 = mini(x0, x); x1 = maxi(x1, x);
                    y0 = mini(y0, y); y1 = maxi(y1, y);
                    z0 = mini(z0, z); z1 = maxi(z1, z);
                }
        }
    if (solid == 0) return false;
    const int cx = x1 - x0 + 1, cy = y1 - y0 + 1, cz = z1 - z0 + 1;
    std::vector<uint8_t> box(size_t(cx) * size_t(cy) * size_t(cz), mat::AIR);
    for (int y = 0; y < cy; ++y)
        for (int z = 0; z < cz; ++z)
            for (int x = 0; x < cx; ++x)
                box[size_t(x) + size_t(z) * size_t(cx) + size_t(y) * size_t(cx) * size_t(cz)] =
                    vol[size_t(x + x0) + size_t(z + z0) * size_t(sx) +
                        size_t(y + y0) * size_t(sx) * size_t(sz)];
    // A MIRRORED TREE becomes a body as its flipped voxels under the plain
    // quarter turn -- a quaternion cannot reflect. The crop's corner moves
    // to where x1 lands once flipped. See yawOnlyCorner.
    const bool mirrored = (so.yaw & kYawMirror) != 0;
    if (mirrored) flipVolumeX(box, cx, cy, cz);
    const Vec3 off{float(mirrored ? sx - 1 - x1 : x0) * VOXEL_M, float(y0) * VOXEL_M,
                   float(z0) * VOXEL_M};
    float bodyTx = 0.0f, bodyTz = 0.0f;
    const uint8_t bodyYaw = yawOnlyCorner(so, float(sx) * VOXEL_M, &bodyTx, &bodyTz);

    int slot = -1;
    for (int i = 0; i < kDebrisInstances; ++i)
        if (!debris_[i].live) { slot = i; break; }
    if (slot < 0) return false;
    // THE SAME TARGET fellTree works out -- see Debris::chunkVox.
    const int wholeK = maxi(2, mini((solid + kFellChunkVox - 1) / kFellChunkVox,
                                    kFellSlotsShare));
    const int wholeCap =
        chunkVoxHint > 0
            ? mini(chunkVoxHint, maxi(kStumpMinVox, solid / kStumpPieces))
            : maxi(kFellChunkVox, (solid + wholeK - 1) / wholeK);

    const VoxMesh mesh = meshVolume(box, cx, cy, cz, VOXEL_M);
    if (mesh.triCount() == 0) return false;
    Blas blas = recordLooseBuild(mesh);
    if (!blas.valid()) return false;
    // WHAT IT IS MADE OF decides which TOOL cuts it -- see fellTree. It no
    // longer decides anything about how it comes down.
    const bool fleshy = so.modelKind == 3 || so.modelKind == 7 || so.modelKind == 8 || so.modelKind == 9;
    const uint8_t takes = so.modelKind == 0 ? uint8_t(kDebrisWood)
                          : fleshy          ? uint8_t(kDebrisSoft)
                                            : uint8_t(kDebrisStone);
    // LEAVES HOLD NOTHING UP -- unless leaves are all there is. See fellTree.
    bool leafRule = false;
    for (uint8_t mv : box)
        if (mv != mat::AIR && !palette.isFoliage(mv)) { leafRule = true; break; }
    float wholeRatio = 0.0f;
    const bool topples = toppleShape(box, cx, cy, cz, &wholeRatio);
    // THE COLLIDER, fellTree's search on the crop: the same cells, the same
    // wood-or-dense-crown rule, the grid shifted to where the crop sits.
    float cell = kFellCellM;
    for (int tries = 0; tries < 6; ++tries) {
        const int q = maxi(1, int(cell / VOXEL_M + 0.5f));
        const int gx = (cx + q - 1) / q, gy = (cy + q - 1) / q, gz = (cz + q - 1) / q;
        const int need = maxi(1, int(float(q * q * q) * kFellFillFrac));
        const int needAny = leafRule ? maxi(1, int(float(q * q * q) * kFellCrownFrac)) : need;
        greedyBoxes(
            gx, gy, gz, off, cell,
            [&](int i, int j, int k) {
                int wood = 0, any = 0;
                for (int b2 = 0; b2 < q; ++b2)
                    for (int a2 = 0; a2 < q; ++a2)
                        for (int e2 = 0; e2 < q; ++e2) {
                            const int x = i * q + e2, y = j * q + b2, z = k * q + a2;
                            if (x >= cx || y >= cy || z >= cz) continue;
                            const uint8_t mv = box[size_t(x) + size_t(z) * size_t(cx) +
                                                   size_t(y) * size_t(cx) * size_t(cz)];
                            if (mv == mat::AIR) continue;
                            ++any;
                            if (!(leafRule && palette.isFoliage(mv))) ++wood;
                            if (wood >= need || any >= needAny) return true;
                        }
                return false;
            },
            &winBoxes_, kFellMaxBoxes * 4);
        // TOO COARSE TO HOLD A SMALL STUMP: halve, as makeLooseBody does.
        if (winBoxes_.empty() && cell > VOXEL_M * 1.01f) { cell *= 0.5f; continue; }
        if (winBoxes_.size() <= kFellMaxBoxes) break;
        cell *= 1.5f;
    }
    if (winBoxes_.empty()) {
        retireLoose(std::move(blas), TriPool::kInvalid, 0);
        return false;
    }
    const float yawRad = float(bodyYaw) * 1.57079633f;
    const float density = takes == kDebrisWood ? kTimberDensity : densityOfTakes(takes);
    const int phys = ph.addCompoundBody(winBoxes_.data(), int(winBoxes_.size()),
                                        Vec3{bodyTx, so.baseY, bodyTz}, yawRad, density);
    if (phys < 0) {
        retireLoose(std::move(blas), TriPool::kInvalid, 0);
        return false;
    }
    {
        // EVERY BODY WEIGHS WHAT ITS BOXES WEIGH -- see fellTree.
        double logVol = 0.0;
        for (const VoxBox &b : winBoxes_) logVol += 8.0 * double(b.hx) * b.hy * b.hz;
        ph.setBodyMass(phys, maxf(50.0f, float(logVol * density)));
    }
    ph.stopBody(phys);
    ph.markFelled(phys, true);   // it ignores the other bodies' windows of trees -- see v2FelledVsTrees

    Debris &d = debris_[slot];
    d = Debris{};
    d.live = true;
    d.felled = true;
    d.chunkVox = wholeCap;
    d.breakNow = breakAtOnce;
    d.boxes = winBoxes_;
    d.phys = phys;
    d.bornMs = nowMs;
    d.lastMs = nowMs;
    d.blas = std::move(blas);
    d.triOffset = pool_.upload(ctx_, mesh.tri);
    d.tris = mesh.tri.size();
    d.tint = c.decorInfo[size_t(so.decorSlot)].tint;
    d.voxels = cx * cy * cz;   // the box, as fellTree records it
    d.vox = std::move(box);
    d.vsx = cx;
    d.vsy = cy;
    d.vsz = cz;
    d.takesAs = takes;
    d.matBase = t.matBase;   // its own colours -- see spawnDebris
    // THE SAME SHAPE RULE AS A CUT -- see Debris::topples. No swing, so no
    // hinge and the default lean axis, exactly as before; what changed is
    // that a squat body is no longer pushed (and lifted) at all.
    d.topples = topples;
    d.halfM[0] = 0.5f * float(cx) * VOXEL_M;
    d.halfM[1] = 0.5f * float(cy) * VOXEL_M;
    d.halfM[2] = 0.5f * float(cz) * VOXEL_M;
    d.originOff = off;
    d.pos = Vec3{bodyTx, so.baseY, bodyTz};
    d.quat[0] = 0.0f;
    d.quat[1] = std::sin(yawRad * 0.5f);
    d.quat[2] = 0.0f;
    d.quat[3] = std::cos(yawRad * 0.5f);
    d.winCentre = d.pos;
    dropHangers(c, so, t);   // whatever hangs inside it, whatever it is

    // NOTHING IS LEFT STANDING. The placement's own record goes to all air
    // at its full size -- other code indexes it by the model's dimensions --
    // and the instance and its collider go.
    const std::pair<long long, int> key{so.ownerChunk, int(so.decorSlot)};
    auto dit = damaged_.find(key);
    if (dit == damaged_.end()) dit = damaged_.emplace(key, Damaged{}).first;
    Damaged &dm = dit->second;
    dm.vol.assign(size_t(sx) * size_t(sy) * size_t(sz), mat::AIR);
    ++dm.seq;
    dm.meshed = dm.seq;
    c.decorDesc[size_t(so.decorSlot)].instanceMask = 0;
    dropSolid(c, so);
    markFelled(c, so.ownerChunk, int(so.decorSlot));
    {
        Vec3 lo{0, 0, 0}, hi{0, 0, 0};
        if (ph.boundsOf(phys, &lo, &hi)) {
            d.winLo = Vec3{lo.x - kStaticPadM, lo.y - kStaticPadM, lo.z - kStaticPadM};
            d.winHi = Vec3{hi.x + kStaticPadM, hi.y + kStaticPadM, hi.z + kStaticPadM};
            d.window = buildSolidWindow(ph, d.winLo, d.winHi, d.felled, /*reachGround=*/true, &d.winLo);
        }
    }
    std::printf("  fell     whole, cropped to %d x %d x %d of %d x %d x %d  (%d voxels, "
                "%.1f ms)\n",
                cx, cy, cz, sx, sy, sz, solid,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                          fw0).count());
    std::fflush(stdout);
    // -- AND THE BODY IS DRAWN ON THIS FRAME, NOT THE NEXT --------------
    //
    // (user 2026-09-30: "right when the tree falls from being felled it
    //  dissapears very briefly".) The standing instance was just hidden
    //  or swapped for its stump, and the TLAS rebuilt below -- but the
    //  body's own slot was only written by the next updateDebris, so a
    //  fell that landed after it this frame drew NEITHER: one frame with
    //  no tree, which Ray Reconstruction then smears. Written here, both
    //  go in together. (A big one with its mesh still on the worker is
    //  hidden by this, as it should be: the instance still shows it.)
    setDebrisInstance(slot, d.pos, d.quat);
    debrisDirty_ = true;
    rebuildTlas();
    return true;
}

bool World::fellTree(Physics &ph, const Solid &so, const Vec3 &swingDir, double nowMs,
                  bool whole, int chunkVoxHint, bool breakAtOnce) {
    if (so.decorSlot < 0 || so.modelKind < 0) return false;
    joinPrep();
    // A TREE (OR STUMP) LEAVING THE STATIC WORLD takes its trunk out from
    // under anything frozen against it -- see kFreezeAfterMs.
    thawAt(Vec3{so.cx, 0.5f * (so.baseY + so.top), so.cz},
           maxf(maxf(so.hx, so.hz), 0.5f * (so.top - so.baseY)),
           // A STUMP IS IN NO PIECE'S WINDOW (see skipStumps), so its going
           // thaws what leans on it without re-cutting every window round
           // the tree -- which measured 52 ms on the frame after the swap.
           /*world=*/!breakAtOnce);
    const auto ch = chunks_.find(so.ownerChunk);
    if (ch == chunks_.end()) return false;
    Chunk &c = ch->second;
    if (size_t(so.decorSlot) >= c.decorDesc.size()) return false;
    if (!c.decorDesc[size_t(so.decorSlot)].instanceMask) return false;   // already down

    const ModelTemplate &t = templateFor(so.modelKind, so.modelIndex);
    if (t.volume.empty() || t.sx <= 0) return false;
    const std::pair<long long, int> key{so.ownerChunk, int(so.decorSlot)};
    auto dit = damaged_.find(key);
    const std::vector<uint8_t> &vol = (dit == damaged_.end()) ? t.volume : dit->second.vol;
    // A WHOLE BODY -- a stump, or a placement with nothing left under it --
    // goes the cropped way. See fellWhole.
    if (whole) return fellWhole(ph, so, c, t, vol, nowMs, chunkVoxHint, breakAtOnce);
    struct FellClock {
        std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
        ~FellClock() {
            if (hitTiming()) std::printf("  hit      fellTree %.1f ms\n", msSince(t0));
        }
    } fellClock;

    // The fill leaves sevSolid_ and sevSeen_ describing this volume: which
    // coarse cells hold wood, and which of those are still standing on the
    // ground. That is the cut line, and it is the only thing that decides
    // what falls -- no height, no guess about where the axe was.
    // HOW MUCH HAS TO COME AWAY BEFORE IT IS WORTH A BODY.
    //
    // Two thresholds, because they answer two different questions. The
    // FRACTION is what stops a tree falling over because a twig came off:
    // measured on the real models, a glancing blow leaves 0.4% of a pine
    // disconnected and a cut through the trunk leaves 99%.
    //
    // The SIZE is what makes an undercut boulder drop its top. A rock does
    // not have a trunk, so a piece coming off it is often a small part of
    // the whole -- but it is still a piece that is standing on nothing, and
    // the user's rule is that nothing floats. The floor under it exists
    // only so that three stray voxels do not each take one of the sixty-four
    // debris slots.
    // WHAT THIS BLOW DID, and not what the model was drawn like -- see
    // ModelTemplate::bornLoose, which is what three pines falling over on
    // their first blow cost to find.
    const std::vector<uint32_t> *six = solidIndexOf(t);
    const std::shared_ptr<const SeverGraph> sg = severGraphOf(t);
    if (t.bornLoose < 0) {
        looseFraction(t.volume, t.sx, t.sy, t.sz, six, sg);
        t.bornLoose = fell_.sevLooseCells_;
    }
    const auto hS0 = std::chrono::steady_clock::now();
    looseFraction(vol, t.sx, t.sy, t.sz, six, sg);
    if (hitTiming()) std::printf("  hit      sever flood %.1f ms\n", msSince(hS0));
    // PER CALL, or the `whole` path below inherits the last tree's hinge
    // and splits this one at a row that means nothing here.
    hingeCut_ = -1;
    if (whole) {
        // NOTHING IS CONNECTED TO THE GROUND, because the ground is gone --
        // see dropUndermined. The fill's answer is about the model's own
        // bottom row, which is exactly the assumption that has stopped
        // being true, so it is thrown away and all of it falls.
        fell_.sevGraph_.reset();
        fell_.sevSeen_.assign(fell_.sevCells_, 0);
    } else {
        const int cut = fell_.sevLooseCells_ - t.bornLoose;
        // the same VOLUME as kMinLooseCells coarse cells, on whichever grid
        // looseFraction flooded (severCellFor): a crumb is not a fell
        const int sf = kSeverCell / severCellFor(t.sx, t.sy, t.sz);
        const int minLoose = kMinLooseCells * sf * sf * sf;
        // -- ...OR THE HINGE IS TOO THIN TO HOLD IT UP ------------------
        //
        // See kHingeFrac. The connectivity test above is the honest answer
        // to "has anything come away", and a trunk hanging by one voxel has
        // not -- which is why it needed a second question rather than a
        // looser version of the first.
        if (t.bornHinge < 0) {
            int r0 = 0, c0 = 0;
            long a0 = 0;
            hingeRow(t.volume, t.sx, t.sy, t.sz, &r0, &c0, &a0, nullptr, nullptr, six);
            t.bornHinge = maxi(1, c0);
        }
        int hr = -1, hc = 0, ho = 0;
        long habove = 0;
        // THE CUT ROW, AGAINST ITS OWN ORIGINAL -- see hingeRow's `orig`.
        // A quarter or less of that row's wood left and it goes over.
        hingeRow(vol, t.sx, t.sy, t.sz, &hr, &hc, &habove, &t.volume, &ho, six);
        const bool hinged = hr >= 0 && habove >= kHingeAboveVox &&
                            hc <= maxi(1, int(float(ho) * kHingeFrac));
        if (fellWhy())
            std::printf("  fellwhy  kind %d model %d: loose cells %d (born %d, cut %d), frac %.3f, hinge row %d "
                        "count %d above %ld of %d -> %s\n",
                        int(so.modelKind), int(so.modelIndex), fell_.sevLooseCells_, t.bornLoose, cut,
                        double(fell_.sevLooseFrac_), hr, hc, habove, ho,
                        (!hinged && cut < minLoose && fell_.sevLooseFrac_ < kFellFraction) ? "STANDS" : "falls");
        if (!hinged && cut < minLoose && fell_.sevLooseFrac_ < kFellFraction) return false;
        sevSeenDense();   // it falls: the split below reads the dense grid
        // THE SPLIT IS BY ROW WHEN IT IS THE HINGE THAT GAVE, not by
        // connectivity -- the point is that the thread is still joined, so
        // asking the flood where to cut would put the whole tree in the
        // stump. Everything above the hinge goes over; the hinge row and
        // below stay as the stump, which is what is left standing after a
        // real tree comes down.
        hingeCut_ = hinged ? hr : -1;
    }

    int slot = -1;
    for (int i = 0; i < kDebrisInstances; ++i)
        if (!debris_[i].live) { slot = i; break; }
    if (slot < 0) { if (fellWhy()) std::printf("  fellwhy  no free debris slot\n"); return false; }

    // -- HOW BIG THIS TREE'S CHUNKS WILL BE, DECIDED FOR THE WHOLE TREE --
    //
    // (user 2026-09-22: "make sure they are the same sized chunks as
    //  everything else".)
    //
    // COMPUTED HERE, BEFORE THE SPLIT, and stamped on both halves. It is
    // shatterFelled's own arithmetic -- K from the chunk target capped by
    // the slot share, then the cap back out of K -- run over the tree as it
    // still stands. Run separately on each half it gives two different
    // answers, because the bole is 1% of the tree and `cap` is a division
    // by a slot count that neither half changes. See Debris::chunkVox.
    //
    // THE FALLING HALF IS UNCHANGED BY THIS, which is the test that it is
    // the right number: it is 95%+ of the tree, so the cap taken over the
    // whole and the cap taken over that half agree to within a voxel or
    // two. What moves is the stump, from a sixth of a chunk to one.
    int wholeVox = 0;
    if (six) {   // the wood, not the 33 M-voxel box -- see ModelTemplate::solidIx
        for (const uint32_t si : *six)
            if (vol[si] != mat::AIR) ++wholeVox;
    } else
        for (uint8_t mv : vol)
            if (mv != mat::AIR) ++wholeVox;
    const int wholeK = maxi(2, mini((wholeVox + kFellChunkVox - 1) / kFellChunkVox,
                                    kFellSlotsShare));
    // -- ...AND A STUMP IS DICED, NOT HALVED ------------------------
    //
    // (user 2026-09-22: "make sure the stump also breaks into multiple
    //  pieces, right now it just breaks into one big long chunk".)
    //
    // THE HINT WAS THE TREE'S CHUNK SIZE AND THAT IS TOO BIG FOR A STUMP.
    // The previous round asked for the stump's pieces to match the trunk's
    // -- 1,034 voxels on the measured oak -- and a stump is 438 of them.
    // shatterFelled then does `K = max(2, count / target)`, which for a
    // body SMALLER than one target is 2 whatever the numbers say, and two
    // halves of a bole is two lengths of bole. That is the "one big long
    // chunk", twice.
    //
    // SO THE STUMP ASKS FOR A COUNT, NOT A SIZE. kStumpPieces is the
    // number of pieces a stump should come apart into whatever it weighs,
    // and the target is its own voxels divided by that.
    //
    // AND IT IS STILL CAPPED BY THE TREE'S OWN CHUNK, which is the other
    // half of the previous ask and is not being thrown away: on a BIG
    // stump `count / kStumpPieces` exceeds the trunk's chunk size, and a
    // piece of stump larger than a piece of trunk is the complaint that
    // started this. So the stump's pieces are the smaller of the two --
    // never bigger than the trunk's, and never fewer than a handful.
    //
    // kStumpMinVox IS THE FLOOR. Below it the pieces are litter -- see the
    // `count < 2` refusal and kMinBodyVoxels -- and a stump that comes
    // apart into thirty specks is not better than one that does not.
    const int wholeCap =
        chunkVoxHint > 0
            ? mini(chunkVoxHint, maxi(kStumpMinVox, wholeVox / kStumpPieces))
            : maxi(kFellChunkVox, (wholeVox + wholeK - 1) / wholeK);

    // ---- SPLIT IT IN TWO ----------------------------------------------
    //
    // THE STUMP STAYS BOLTED DOWN. It is still the placed instance: same
    // slot, same transform, just with everything above the cut gone. Only
    // the severed part becomes a body, which is what a felled tree does --
    // the butt end does not walk off with the trunk.
    const int f = severCellFor(t.sx, t.sy, t.sz);   // looseFraction's grid
    const int nx = (t.sx + f - 1) / f, nz = (t.sz + f - 1) / f;
    auto cellIx = [&](int x, int y, int z) {
        return size_t(x / f) + size_t(z / f) * size_t(nx) +
               size_t(y / f) * size_t(nx) * size_t(nz);
    };
    // V2_HIT_TIMING: where the frame a tree comes loose goes (user
    // 2026-09-28: "theres hitching right after a tree gets seperated and
    // starts falling. especially on bigger trees").
    auto fT = std::chrono::steady_clock::now();
    double fLap[12] = {};
    auto fl = [&](int k) {
        const auto n = std::chrono::steady_clock::now();
        fLap[k] += std::chrono::duration<double, std::milli>(n - fT).count();
        fT = n;
    };
    // ALREADY ZERO when the wind-up made them -- see prepareCarve.
    if (!(fell_.fallZero_ && fell_.fallVol_.size() == vol.size())) fell_.fallVol_.assign(vol.size(), mat::AIR);
    if (!(fell_.stumpZero_ && fell_.stumpVol_.size() == vol.size())) fell_.stumpVol_.assign(vol.size(), mat::AIR);
    fell_.fallZero_ = fell_.stumpZero_ = false;
    int woodLo = INT_MAX, woodHi = INT_MIN;
    long fallN = 0, stayN = 0;   // how big each half is -- see the stump gate
    // EACH HALF'S OWN LIST TOO, when the template has one -- the mesher,
    // the topple test and the collider walk those instead of the box.
    // (user 2026-09-28: "theres hitching right after a tree gets seperated
    //  and starts falling. especially on bigger trees".)
    fell_.fallIx_.clear();
    fell_.stumpIx_.clear();
    auto splitOne = [&](size_t i, int x, int y, int z) {
                // THE HINGE'S OWN CUT LINE, when that is what fired -- see
                // hingeCut_. Otherwise the flood's.
                const bool stays = (hingeCut_ >= 0) ? (y <= hingeCut_)
                                                    : (fell_.sevSeen_[cellIx(x, y, z)] != 0);
                if (stays) {
                    fell_.stumpVol_[i] = vol[i];   // still connected to the ground
                    ++stayN;
                    if (six) fell_.stumpIx_.push_back(uint32_t(i));
                } else {
                    fell_.fallVol_[i] = vol[i];    // no longer standing on anything
                    ++fallN;
                    if (six) fell_.fallIx_.push_back(uint32_t(i));
                    if (!palette.isFoliage(vol[i])) {   // see boleTop below
                        woodLo = mini(woodLo, y);
                        woodHi = maxi(woodHi, y);
                    }
                }
    };
    if (six) {
        const size_t pl = size_t(t.sx) * size_t(t.sz);
        for (const uint32_t si : *six) {
            if (vol[si] == mat::AIR) continue;
            const int vy = int(si / pl);
            const int vr = int(si - size_t(vy) * pl);
            const int vz = vr / t.sx;
            splitOne(si, vr - vz * t.sx, vy, vz);
        }
    } else
        for (int y = 0; y < t.sy; ++y)
            for (int z = 0; z < t.sz; ++z)
                for (int x = 0; x < t.sx; ++x) {
                    const size_t i = size_t(x) + size_t(z) * size_t(t.sx) +
                                     size_t(y) * size_t(t.sx) * size_t(t.sz);
                    if (vol[i] == mat::AIR) continue;
                    splitOne(i, x, y, z);
                }

    // ---- the half that falls, as geometry ------------------------------
    // A MIRRORED TREE falls as its flipped half under the plain quarter
    // turn -- a quaternion cannot reflect -- from the corner that puts it
    // exactly where it stood. The stump stays in the model's own frame: it
    // is still drawn by the mirrored instance. See yawOnlyCorner.
    fl(0);
    if ((so.yaw & kYawMirror) && six) {
        // THE FLIP, VOXEL BY VOXEL: lift every falling voxel out, then set
        // each down at x -> sx-1-x in the same row. The box is 33 M voxels
        // and the wood ~200 k -- see ModelTemplate::solidIx.
        fell_.flipMats_.resize(fell_.fallIx_.size());
        for (size_t k = 0; k < fell_.fallIx_.size(); ++k) {
            fell_.flipMats_[k] = fell_.fallVol_[fell_.fallIx_[k]];
            fell_.fallVol_[fell_.fallIx_[k]] = mat::AIR;
        }
        for (size_t k = 0; k < fell_.fallIx_.size(); ++k) {
            uint32_t &i = fell_.fallIx_[k];
            const uint32_t x = i % uint32_t(t.sx);
            i = i - x + uint32_t(t.sx - 1) - x;
            fell_.fallVol_[i] = fell_.flipMats_[k];
        }
    } else if (so.yaw & kYawMirror) {
        flipVolumeX(fell_.fallVol_, t.sx, t.sy, t.sz);
    }
    float bodyTx = 0.0f, bodyTz = 0.0f;
    const uint8_t bodyYaw = yawOnlyCorner(so, float(t.sx) * VOXEL_M, &bodyTx, &bodyTz);
    fl(11);
    // -- THE MESHES ARE MADE OFF THE FRAME, FOR A BIG ONE ------------------
    //
    // (user 2026-09-28: "theres hitching right after a tree gets seperated
    //  and starts falling. especially on bigger trees".) Measured on the
    // 66-72 m trees: the falling half is 580-650 k triangles, and meshing
    // it and the stump and building both structures was ~70 ms of a 130 ms
    // frame. So a model with a solid index (see solidIndexOf) hands both
    // halves to a worker and keeps drawing what is on screen: the body is
    // made now -- collider, mass, window -- but drawn by nothing, and the
    // instance goes on drawing the standing tree, until pumpFellMeshes puts
    // both meshes in on one frame a few frames later. The body starts at
    // rest, so in that time it has settled a centimetre or two; nothing
    // anybody can see has moved. See FellMeshJob.
    const bool asyncMesh = six != nullptr;
    VoxMesh fallMesh;
    std::vector<uint8_t> fallMats;
    if (asyncMesh) {
        if (fell_.fallIx_.empty()) { if (fellWhy()) std::printf("  fellwhy  the falling half is empty\n"); return false; }
        fallMats.resize(fell_.fallIx_.size());
        for (size_t k = 0; k < fell_.fallIx_.size(); ++k) fallMats[k] = fell_.fallVol_[fell_.fallIx_[k]];
    } else {
        fallMesh = meshVolume(fell_.fallVol_, t.sx, t.sy, t.sz, VOXEL_M);
    }
    fl(1);
    if (!asyncMesh && fallMesh.triCount() == 0) { if (fellWhy()) std::printf("  fellwhy  the falling half meshed empty\n"); return false; }
    Blas fallBlas;
    if (!asyncMesh) {
        fallBlas = recordLooseBuild(fallMesh);
        if (!fallBlas.valid()) return false;
    }
    fl(2);

    // ---- ...and as a collider ------------------------------------------
    //
    // A convex hull is not an option and it is worth saying why: the hull
    // of a pine is a fat cone, so a felled one would come to rest balanced
    // on its canopy with the trunk in the air. Boxes off its own voxels,
    // coarsened until the count is one a dynamic body can carry -- see
    // kFellCellM, which is measured rather than chosen.
    // -- ONE SET OF RULES FOR WHATEVER WAS CUT -----------------------------
    //
    // (user 2026-09-23: "EVERYTHING that breaks from the static
    //  environment should obey the same rules. theres shouldnt be seperate
    //  mechanics for seperate objects.")
    //
    // This used to ask "is it a tree" (modelKind == 0) and hand a tree the
    // hinge, the lean, a wood-only collider, a mass, its hangers and a stump
    // that comes away -- and everything else none of them. A cut cactus
    // therefore stood on its own stump while the lean, which ran anyway,
    // lifted it 0.3 m a second. Every one of those is now asked of the
    // THING, not of its kind:
    //
    //   * does it go over         -> toppleShape, below
    //   * what holds it up        -> wood, unless leaves are all there is
    //   * what it weighs          -> its boxes, at its material's density
    //   * what hangs on it        -> whatever is inside its own box
    //
    // What is left keyed on the kind is WHICH TOOL CUTS IT (takesAs), which
    // is a fact about the material and not a mechanic.
    const bool fleshy = so.modelKind == 3 || so.modelKind == 7 || so.modelKind == 8 || so.modelKind == 9;
    const uint8_t takes = so.modelKind == 0 ? uint8_t(kDebrisWood)
                          : fleshy          ? uint8_t(kDebrisSoft)
                                            : uint8_t(kDebrisStone);
    // LEAVES HOLD NOTHING UP, UNLESS LEAVES ARE ALL THERE IS -- the rule
    // makeLooseBody already has for a piece of crown. woodLo <= woodHi is
    // "something in the falling half is not foliage".
    const bool leafRule = woodLo <= woodHi;
    float toppleRatio = 0.0f;
    const bool topples = six ? toppleShapeIx(fell_.fallIx_, t.sx, t.sz, &toppleRatio)
                             : toppleShape(fell_.fallVol_, t.sx, t.sy, t.sz, &toppleRatio);        fl(3);
    std::printf("  fell     balance: centre of mass %.1f x its footing's half-width over the "
                "cut -- %s\n",
                double(toppleRatio), topples ? "it goes over" : "it stands, gravity only");
    // -- THE BOLE IS ALWAYS IN THE COLLIDER, HOWEVER THIN ------------------
    //
    // (user 2026-09-22: "the birch trees are getting 'hung' in the air ...
    //  theyre not tilting over when they get stuck".)
    //
    // kFellFillFrac asks a cell to be 15% wood before it counts, which is
    // what keeps thin outer branches out. A birch's TRUNK is two or three
    // voxels across, so wherever it straddles a cell edge it is thin
    // branch by that test too -- and it failed all the way up. Measured on
    // a birch on a slope (--fell-test --birch --spawn 6): the collider
    // started EIGHT METRES above the cut. The window is cut around the
    // collider, so it held none of the hillside; the tree dropped with
    // nothing under its visible trunk until the crown boxes caught, and it
    // stood there upright, jammed, with its bole in its own stump.
    //
    // So in the LOWER HALF of the felled wood -- the bole, before a birch
    // or a pine branches -- any wood in a cell counts. The collider then
    // reaches the cut on every tree, which is where it lands and pivots.
    //
    // ONLY WHEN THE ORDINARY COLLIDER FALLS SHORT OF THE CUT. An oak's lower
    // half is thick limbs as well as bole; counting every wood cell there
    // pushed it past kFellMaxBoxes, the cells grew to 1.35 m, the collider
    // reached down into its own stump from row 0 and the OAK hung at 2
    // degrees. So the ordinary search runs first, and the bole pass runs
    // again only if what it built starts more than kBoleGapM above the
    // wood -- a thin trunk. An oak and a pine keep the collider they had.
    const int boleTop = woodLo <= woodHi ? woodLo + (woodHi - woodLo) / 2 : -1;
    constexpr float kBoleGapM = 1.0f;
    bool bole = false;
    float cell = kFellCellM;
    for (int pass = 0; pass < 2; ++pass) {
    if (pass == 1) {
        if (winBoxes_.empty() || woodLo > woodHi) break;
        float cLo0 = 1e9f;
        for (const VoxBox &b : winBoxes_) cLo0 = minf(cLo0, b.cy - b.hy);
        if (cLo0 <= float(woodLo) * VOXEL_M + kBoleGapM) break;
        bole = true;
        cell = kFellCellM;
    }
    for (int tries = 0; tries < 4; ++tries) {
        const int q = maxi(1, int(cell / VOXEL_M + 0.5f));
        const int cx = (t.sx + q - 1) / q, cy = (t.sy + q - 1) / q, cz = (t.sz + q - 1) / q;
        const int need = maxi(1, int(float(q * q * q) * kFellFillFrac));
        // WHICH CELLS HOLD ANYTHING, off the falling half's list: most of a
        // 33 M-voxel box is air, and an empty cell read voxel by voxel is
        // q^3 reads to say no.
        // ...AND WHAT EACH CELL HOLDS, counted once: the predicate below
        // then reads three numbers instead of q^3 voxels. Same answer --
        // the counts only grow, so "reached the bar at some voxel" is
        // "the total reaches it", and the bole test is "any wood that low".
        const bool useAny = six != nullptr;
        if (useAny) {
            const size_t ncell = size_t(cx) * size_t(cy) * size_t(cz);
            fell_.cellWood_.assign(ncell, 0);
            fell_.cellAnyN_.assign(ncell, 0);
            fell_.cellAny_.assign(ncell, 0);   // bit 0: any; bit 1: wood at or below boleTop
            const size_t pl = size_t(t.sx) * size_t(t.sz);
            for (const uint32_t fi : fell_.fallIx_) {
                const int vy = int(fi / pl);
                const int vr = int(fi - size_t(vy) * pl);
                const int vz = vr / t.sx, vx = vr - vz * t.sx;
                const size_t ci = size_t(vx / q) + size_t(vz / q) * size_t(cx) +
                                  size_t(vy / q) * size_t(cx) * size_t(cz);
                fell_.cellAny_[ci] |= 1;
                ++fell_.cellAnyN_[ci];
                if (!(leafRule && palette.isFoliage(fell_.fallVol_[fi]))) {
                    ++fell_.cellWood_[ci];
                    if (vy <= boleTop) fell_.cellAny_[ci] |= 2;
                }
            }
        }
        // A ROCK HAS NO CANOPY, so the second bar is the first one for
        // anything that is not a tree and the loop below is what it was.
        const int needAny =
            leafRule ? maxi(1, int(float(q * q * q) * kFellCrownFrac)) : need;
        greedyBoxes(
            cx, cy, cz, Vec3{0.0f, 0.0f, 0.0f}, cell,
            [&](int i, int j, int k) {
                // ---------------------------------------------------
                // A TREE'S COLLIDER IS ITS WOOD.
                //
                // This used to be a vertical PRISM over the stump: keep
                // every cell within the base footprint's half extents of
                // where the model meets the ground, drop the rest as
                // canopy. On a pine that is the trunk, because a pine's
                // trunk is straight and central. ON A BIRCH IT IS A STUB.
                //
                // Measured with --fell-test in the birch band: the felled
                // body's own shape bounds came back
                //
                //     lo.y 15.19   hi.y 16.00
                //
                // -- an EIGHTY CENTIMETRE collider under an eleven metre
                // tree. A birch leans, so its trunk leaves the prism a
                // metre up and everything above that was classed canopy
                // and thrown away. The body then had no length to topple
                // with: it dropped 0.37 m, came to rest at pitch 0.0 and
                // sat there, while the MESH -- the whole tree -- hung off
                // it wherever that stub happened to stop. That is the tree
                // standing in the air, and it is why a felled birch never
                // looked like it fell.
                //
                // The honest question was never "is this cell over the
                // stump" -- it was "is this cell WOOD", and the palette
                // has known the answer since the model was loaded, because
                // it classified every colour as foliage or bark to decide
                // what was translucent. So leaves simply do not count
                // towards the fill, and the collider follows the trunk
                // wherever the trunk actually goes, lean and all.
                //
                // THE CANOPY IS STILL NOT IN THE SOLVER, which is the part
                // that must not regress: a crown collider is a fat cone
                // that cannot lie down, and the recorded result of trying
                // was a tree gaining spin until it tumbled out of the world
                // at 28 m/s. Leaves are foliage by colour, so they are
                // excluded here as completely as the prism excluded them --
                // and the thin outer branches fail kFellFillFrac on their
                // own, being mostly air at this cell size.
                //
                // A BOULDER IS UNCHANGED. It has no foliage in it, so the
                // test is vacuous for a rock and the loop is what it was.
                // ---------------------------------------------------
                // TWO COUNTS, TWO BARS. Wood at kFellFillFrac is the
                // trunk and the thick branches, exactly as before; anything
                // solid at kFellCrownFrac is the dense inner canopy, which
                // is what a felled conifer actually comes to rest on. A
                // cell passes on either.
                if (useAny) {
                    const size_t ci = size_t(i) + size_t(k) * size_t(cx) +
                                      size_t(j) * size_t(cx) * size_t(cz);
                    if (!fell_.cellAny_[ci]) return false;
                    if (bole && (fell_.cellAny_[ci] & 2)) return true;   // the bole
                    return int(fell_.cellWood_[ci]) >= need || int(fell_.cellAnyN_[ci]) >= needAny;
                }
                int wood = 0, any = 0;
                for (int b2 = 0; b2 < q; ++b2)
                    for (int a2 = 0; a2 < q; ++a2)
                        for (int e2 = 0; e2 < q; ++e2) {
                            const int x = i * q + e2, y = j * q + b2, z = k * q + a2;
                            if (x >= t.sx || y >= t.sy || z >= t.sz) continue;
                            const uint8_t mv =
                                fell_.fallVol_[size_t(x) + size_t(z) * size_t(t.sx) +
                                         size_t(y) * size_t(t.sx) * size_t(t.sz)];
                            if (mv == mat::AIR) continue;
                            ++any;
                            if (!(leafRule && palette.isFoliage(mv))) {
                                ++wood;
                                if (bole && y <= boleTop) return true;   // the bole
                            }
                            if (wood >= need || any >= needAny) return true;
                        }
                return false;
            },
            &winBoxes_, kFellMaxBoxes * 4);
        if (winBoxes_.size() <= kFellMaxBoxes) break;
        cell *= 1.5f;
    }
    }   // pass
    fl(4);
    if (winBoxes_.empty()) { if (fellWhy()) std::printf("  fellwhy  no collider box held %ld voxels\n", fallN); return false; }
    if (fellWhy())
        for (const VoxBox &b : winBoxes_)
            if (b.cy - b.hy < 3.0f)
                std::printf("  fellwhy  low box at (%.1f, %.1f, %.1f) half (%.2f %.2f %.2f) of a %.1f x %.1f m model\n",
                            double(b.cx), double(b.cy), double(b.cz), double(b.hx), double(b.hy), double(b.hz),
                            double(t.sx * VOXEL_M), double(t.sz * VOXEL_M));
    {
        float cLo = 1e9f;
        for (const VoxBox &b : winBoxes_) cLo = minf(cLo, b.cy - b.hy);
        std::printf("  fell     collider %zu boxes at %.2f m cells%s%s, from %.2f m up the "
                    "model; the wood starts at %.2f m\n",
                    winBoxes_.size(), double(cell), leafRule ? "  (wood + dense leaves)" : "",
                    bole ? " + the whole bole" : "",
                    double(cLo), woodLo <= woodHi ? double(woodLo) * VOXEL_M : -1.0);
    }

    // THE ACTOR STANDS WHERE THE MODEL DOES, at its origin corner, wearing
    // the model's own quarter turn -- which is the frame the boxes are in
    // and the frame the mesh is in, so the solver and the renderer describe
    // the same object with the same numbers, and the tree does not jump on
    // the frame it is cut.
    const float yawRad = float(bodyYaw) * 1.57079633f;
    const float density = takes == kDebrisWood ? kTimberDensity : densityOfTakes(takes);
    const int phys = ph.addCompoundBody(winBoxes_.data(), int(winBoxes_.size()),
                                        Vec3{bodyTx, so.baseY, bodyTz}, yawRad, density);
    if (phys < 0) { if (fellWhy()) std::printf("  fellwhy  the solver refused the body\n"); return false; }

    // ...AND IT WEIGHS WHAT ITS BOXES WEIGH. Left to the shapes a tree came
    // out at over a hundred tonnes -- see Physics::setBodyMass. The same
    // arithmetic for anything, at its own material's density.
    {
        // FROM THE BOXES THE SOLVER ACTUALLY HAS, which are the trunk. Left
        // to PhysX this came from the shape VOLUME at timber density and
        // measured 128 to 297 tonnes; a felled pine is nearer a tonne.
        double logVol = 0.0;   // not `vol`: the model's voxels are already that
        for (const VoxBox &b : winBoxes_) logVol += 8.0 * double(b.hx) * b.hy * b.hz;
        ph.setBodyMass(phys, maxf(50.0f, float(logVol * density)));
    }

    // AWAY FROM THE AXE, AND ONLY FOR A TREE. A severed trunk standing
    // upright is in equilibrium and would stay there; a real one hinges on
    // the fibres the cut has not reached and goes over away from whoever
    // swung. That is a felling nudge and it is the one force this applies.
    //
    // A piece of rock gets none of it. It was never balanced -- it was
    // resting on stone that is no longer there -- so gravity is the whole
    // story and anything else would be a shove.
    // -------------------------------------------------------------------
    // ARMED, NOT DRIVING -- and this is v1's own correction, word for word:
    //
    //     "the drive PRESCRIBES rotation, which the contact solver cannot
    //      argue with, so starting it at the cut let the trunk rotate
    //      straight through its own stump. Drop cleanly onto the cut face
    //      first; phStep starts the topple once it has actually landed."
    //
    // v2 spun the body AT THE CUT, so a trunk severed halfway up was born
    // leaning on its own stump with a quarter radian a second of turn in
    // it, wedged, and it crept over across five seconds while barely
    // descending. Reported as "a felled tree when cut at the trunk just
    // stays stationary while it falls ... instead of floating while it
    // falls".
    //
    // So the piece is STOPPED here -- no spin, no sideways drift -- and
    // falls straight down onto the cut face under gravity alone. The hinge
    // is armed and applied by updateDebris on the frame it lands.
    // -------------------------------------------------------------------
    ph.stopBody(phys);
    ph.markFelled(phys, true);   // it ignores the other bodies' windows of trees -- see v2FelledVsTrees

    Debris &d = debris_[slot];
    d = Debris{};
    d.live = true;
    d.felled = true;
    // Both halves of this tree come apart into pieces this big -- see the
    // note over wholeCap and Debris::chunkVox.
    d.chunkVox = wholeCap;
    d.breakNow = breakAtOnce;
    // THE HINGE, HELD UNTIL IT LANDS -- see the note at the stop above. A
    // rock gets none: it was never balanced, it was resting on stone that
    // is no longer there, so gravity is the whole story.
    {
        const float dl = sqrtf(swingDir.x * swingDir.x + swingDir.z * swingDir.z);
        if (topples && dl > 1e-4f) {
            d.tipAxis = Vec3{-swingDir.z / dl, 0.0f, swingDir.x / dl};
            d.tipArmed = true;
        }
    }
    d.boxes = winBoxes_;   // before buildSolidWindow reuses the scratch
    d.phys = phys;
    d.bornMs = nowMs;
    d.lastMs = nowMs;
    d.blas = std::move(fallBlas);   // none yet, for a big one -- see asyncMesh
    if (!asyncMesh) {
        d.triOffset = pool_.upload(ctx_, fallMesh.tri);
        d.tris = fallMesh.tri.size();
    }
    d.tint = c.decorInfo[size_t(so.decorSlot)].tint;
    // Its voxels are a whole tree's, which is far past kAbsorbSize: a
    // felled tree is scenery, not loot, and is never collected.
    d.voxels = t.sx * t.sy * t.sz;
    // ...AND IT KEEPS THE WOOD ITSELF, which is what an axe meets from here
    // on. A COPY: fallVol_ is scratch and the next tree to come down
    // overwrites it. The body's origin is the model's corner, so these are
    // in the frame the mesh is in with no offset -- see originOff below.
    fl(5);
    d.vox = std::move(fell_.fallVol_);   // scratch: re-assigned by the next fell
    fell_.fallVol_.clear();
    if (six) {   // its wood, for the shatter -- see Debris::voxIx
        d.voxIx = std::make_shared<const std::vector<uint32_t>>(fell_.fallIx_);
        d.voxIxOf = d.vox.data();
    }
    fl(6);
    d.vsx = t.sx;
    d.vsy = t.sy;
    d.vsz = t.sz;
    // A MUSHROOM IS THE THIRD ANSWER HERE. modelKind 3 is the mushroom
    // set (makeInstance, which sets `bouncy` off the same number), and a
    // cap big enough to reach this path rather than dropModelHangers' must
    // be cuttable by the same two tools the standing one was.
    //
    // -- ...AND SO ARE THE DESERT'S TWO, FOR THE SAME REASON ----------
    //
    // (user 2026-09-20: "when a cut down cactus makes impact with the
    //  terrain, have it break into chunks like the trees. also I cant hit
    //  the cactus when its cut down".)
    //
    // A CACTUS WAS FALLING AS STONE, and that one word is both halves of
    // the report. The impact-shatter gate a few hundred lines down accepts
    // a felled body only if it is WOOD or SOFT -- stone is what a boulder
    // is, and a boulder is not meant to come apart when it lands -- so a
    // felled saguaro lay there whole however hard it hit. And a swing
    // classifies what it is cutting by the same field, so a stone cactus
    // asked the wrong two tools to cut it.
    //
    // SOFT, NOT WOOD: a saguaro is a fleshy plant, which is what a mushroom
    // is and what kDebrisSoft already means. Kinds 7 and 8 are the cactus
    // and the desert shrub -- see makeInstance, where the same two numbers
    // decide standable.
    d.takesAs = takes;
    d.matBase = t.matBase;   // its own colours -- see spawnDebris
    // ...AND THE REST OF THE ONE RULE SET -- see Debris::topples.
    d.topples = topples;
    d.srcChunk = so.ownerChunk;
    d.srcSlot = int(so.decorSlot);
    d.halfM[0] = 0.5f * float(t.sx) * VOXEL_M;
    d.halfM[1] = 0.5f * float(t.sy) * VOXEL_M;
    d.halfM[2] = 0.5f * float(t.sz) * VOXEL_M;
    // The mesh's origin IS the actor's origin here -- both are the model's
    // corner -- so there is no offset to carry, unlike a chip, whose body
    // sits at its centre of mass.
    d.originOff = Vec3{0.0f, 0.0f, 0.0f};
    d.pos = Vec3{bodyTx, so.baseY, bodyTz};
    d.quat[0] = 0.0f;
    d.quat[1] = std::sin(yawRad * 0.5f);
    d.quat[2] = 0.0f;
    d.quat[3] = std::cos(yawRad * 0.5f);
    d.winCentre = d.pos;

    // ---- AND WHAT WAS HUNG ON IT GOES WITH IT --------------------------
    //
    // Cones and hives are their own placements, hung in the canopy by
    // hangPinecones -- so a tree that leaves without them leaves them in
    // the air where its branches used to be. Asked of anything cut: what
    // is hung inside its own box goes with it (see dropHangers' bound).
    dropHangers(c, so, t);

    // ---- the stump: the same instance, with the top gone ---------------
    if (dit == damaged_.end()) {
        Damaged nd;
        nd.vol = t.volume;
        dit = damaged_.emplace(key, std::move(nd)).first;
    }
    Damaged &dm = dit->second;
    fl(5);
    dm.vol.swap(fell_.stumpVol_);   // stumpVol_ is scratch from here on
    fl(6);

    // ---- AND THE WHOLE TREE STOPS BEING ON ITS WAY BACK ----------------
    //
    // THE BLOW THAT FELLED IT ALREADY QUEUED A MESH OF IT. carveModel runs
    // first and hands the worker a copy of the volume as it was then --
    // which is the entire tree, minus the last bite. This function then
    // replaces that volume with the STUMP and meshes it here and now.
    //
    // Without bumping the sequence, the worker's result comes back a frame
    // or two later still carrying the seq the instance has, so pumpRemesh
    // adopts it and the standing tree is back -- while the half that fell
    // is lying on the ground beside it. That is the second copy, and
    // because a tree is always over kInlineMeshVox it happened every time.
    //
    // `meshed` moves with it, so the stump built below is what the instance
    // is recorded as already having.
    ++dm.seq;
    dm.meshed = dm.seq;

    VoxMesh stump;
    if (!asyncMesh) stump = meshVolume(dm.vol, t.sx, t.sy, t.sz, VOXEL_M);
    fl(7);
    const bool stumpEmpty = asyncMesh ? fell_.stumpIx_.empty() : stump.triCount() == 0;
    if (stumpEmpty) {
        // CUT OFF AT THE VERY GROUND: there is no stump to leave, so the
        // slot is hidden -- and remembered, because chunk decor is
        // regenerated from the deterministic scatter and would otherwise
        // put the whole tree back on the next adopt.
        // (Hidden when the body's mesh goes in, if that is still to come:
        // until then the instance is what shows the tree.)
        if (!asyncMesh) c.decorDesc[size_t(so.decorSlot)].instanceMask = 0;
        dropSolid(c, so);
        markFelled(c, so.ownerChunk, int(so.decorSlot));
    } else if (asyncMesh) {
        // WHAT YOU WALK INTO IS THE STUMP NOW; what you see follows with
        // the worker's mesh. The stump comes away as below -- see there.
        refitSolid(c, so, t, dm);
        fl(8);
        if (topples && fallN >= stayN)
            stumpQueue_.push_back(PendingStump{so.ownerChunk, int(so.decorSlot),
                                               Vec3{so.tx, so.baseY, so.tz}, wholeCap,
                                               slot, nowMs});
    } else if (Blas sb = recordLooseBuild(stump); sb.valid()) {
        retireLoose(std::move(dm.blas), dm.triOffset, dm.tris);
        dm.triOffset = pool_.upload(ctx_, stump.tri);
        dm.tris = stump.tri.size();
        dm.blas = std::move(sb);
        c.decorDesc[size_t(so.decorSlot)].accelerationStructure = dm.blas.as->getGpuAddress();
        c.decorInfo[size_t(so.decorSlot)].triOffset = dm.triOffset;
        refitSolid(c, so, t, dm);
        // -- ...AND THE STUMP COMES AWAY TOO -------------------------
        //
        // (user 2026-09-22: "when the tree falls, make sure the trunk
        //  thats still in the ground also breaks into chunks as well".)
        //
        // THE STUMP IS STILL THE PLACED INSTANCE at this point -- same
        // slot, same transform, with everything above the cut gone -- and
        // that is what "bolted down" has always meant here. What the ask
        // changes is that it does not STAY bolted down: it is severed wood
        // like the half that fell, so it breaks up like the half that fell.
        //
        // NEXT FRAME, NOT THIS ONE, and that is not a preference. Turning
        // the stump loose is another fellTree, and fellTree is holding
        // fallVol_, stumpVol_ and winBoxes_ right now -- all three are
        // shared scratch, and re-entering would overwrite the volumes this
        // call is still meshing from. The queue is how it waits.
        //
        // `whole` IS WHAT IT IS ASKED FOR, and it is the same door
        // dropUndermined uses: everything left in the instance falls,
        // nothing stays, and the slot is hidden for good. A stump has no
        // swing direction, so it gets no hinge and no lean -- both are
        // gated on a tipAxis this leaves at zero -- and simply sits on the
        // ground it is standing on until its own five seconds are up.
        // -- A TREE ONLY, AND THAT WAS THE BUG ------------------------
        //
        // (user 2026-09-22: "the mushroom, when fellen, creates invisible
        //  barriers around it bumping into the player".)
        //
        // THIS QUEUE IS ABOUT "the trunk thats still in the ground" and it
        // was not gated, so every mushroom, cactus, shrub and boulder that
        // left a stump got one too. What that does to a mushroom is the
        // report, in three steps:
        //
        //   * the cap is severed and becomes a SOFT body, which breaks up
        //     almost at once -- so the wait below is over in a moment;
        //   * the stalk is then felled `whole`, which DROPS ITS SOLID and
        //     makes a debris body instead. The player walks against Solids
        //     AND against debris, so the barrier does not disappear with
        //     the collider -- it changes shape;
        //   * and the shape is the problem. The body's collider comes from
        //     greedyBoxes at kFellCellM, which is 0.4 m -- five voxels --
        //     and needs kFellFillFrac of a cell to fill before it makes a
        //     box. A stalk a voxel or two across either fails that outright
        //     or is wrapped in 0.4 m cubes several times its own width. A
        //     tree trunk is wide enough for that cell size; a mushroom
        //     stem is not.
        //
        // It cannot shatter its way out either: a stalk is under the
        // kAbsorbSize floor, so `cuts.size() < 2` refuses the break, and
        // `felled` exempts it from the floor backstop -- so it sits there
        // as an invisible fat cylinder for kFelledLifeMs.
        //
        // NOT DUE YET -- see PendingStump::treeSlot. `slot` is the body
        // this call just made out of the half that fell, and the stump
        // waits for it to come apart.
        // -- ...AND NOW THE RULE IS THE SHAPE, NOT THE KIND --------------
        //
        // (user 2026-09-23: "everything should obey the same rules".) A
        // stump is what is left of something that WENT OVER, so the stump
        // comes away whenever the half that fell toppled -- a cactus's does
        // now, a slab knocked off a boulder still leaves the boulder. And a
        // stalk too thin to come apart no longer lingers as a fat collider:
        // a body the partition cannot split leaves as ONE piece (see
        // pumpShatter), which is what the gate above was protecting.
        // -- ...BUT ONLY WHEN WHAT FELL WAS THE TREE, NOT A LIMB ----------
        //
        // (user 2026-09-27: "I chopped down a birch tree and it broke into
        //  chunks as usual, however there was another copy that never broke
        //  at all".)
        //
        // "What is left" is only a STUMP when most of the tree went over.
        // A blow that shears a low limb off -- easy on the measured birches,
        // whose trunks are true to size (a 16 m birch is 26 cm through) and
        // whose crowns start low -- severs a few hundred voxels, and the
        // limb topples; queueing "the stump" then felled everything that
        // was still standing, the whole tree, crown and all, as a second
        // body. Measured with --fell-live in the birch wood: a 452-voxel
        // limb, then the 25,413-voxel remainder felled `whole`. So the
        // stump follows only when the falling half is at least as big as
        // the standing one; a limb falls, and the tree keeps standing
        // without it, as the stump volume already leaves it.
        fl(8);
        if (topples && fallN >= stayN)
            stumpQueue_.push_back(PendingStump{so.ownerChunk, int(so.decorSlot),
                                               Vec3{so.tx, so.baseY, so.tz}, wholeCap,
                                               slot, nowMs});
    }

    // ---- ...AND ONLY NOW IS THERE STONE TO FALL AGAINST ----------------
    //
    // AFTER THE STUMP, AND THAT ORDER IS THE WHOLE OF IT. buildWindow reads
    // the world's CURRENT voxels through Solid::vol -- so built one line
    // earlier, before the stump was committed, it sampled the tree that is
    // in the act of leaving and handed PhysX a solid box for every cell of
    // the standing trunk. The falling body was then born entirely inside a
    // collider of its own former self: the solver pushed it out, gravity
    // pulled it back, and the result was a tree glitching up and down as it
    // sank slowly to the ground. Built here it sees the stump and the
    // neighbours, which is what is actually still there.
    // EVERYTHING AROUND IT IS SOLID, ALONG ITS WHOLE LENGTH.
    //
    // Not the 3.2 m cube buildWindow makes. That is the right window for a
    // chip and it is a joke for a trunk: a 26 m tree was given stone to
    // fall against for the first three metres of itself and clipped through
    // every rock past that, which is exactly what was reported. This covers
    // the body's own bounds with room to turn in, and updateDebris rebuilds
    // it as the tree comes down.
    fl(5);
    if (asyncMesh) {
        FellMeshJob job;
        job.slot = slot;
        job.bornMs = nowMs;
        job.key = key;
        job.seq = dm.seq;
        job.hide = stumpEmpty;
        // COPIES: the lists and scratch are the next fell's.
        std::vector<uint32_t> ofIx = fell_.fallIx_;
        std::vector<uint32_t> osIx;
        std::vector<uint8_t> osM;
        if (!stumpEmpty) {
            osIx = fell_.stumpIx_;
            osM.resize(osIx.size());
            for (size_t k = 0; k < osIx.size(); ++k) osM[k] = dm.vol[osIx[k]];
        }
        const int jx = t.sx, jy = t.sy, jz = t.sz;
        job.fut = std::async(std::launch::async,
                             [jx, jy, jz, jfIx = std::move(ofIx), jfM = std::move(fallMats),
                              jsIx = std::move(osIx), jsM = std::move(osM)]() {
                                 FellMeshes out;
                                 std::vector<uint8_t> box(size_t(jx) * size_t(jy) * size_t(jz), mat::AIR);
                                 for (size_t e = 0; e < jfIx.size(); ++e) box[jfIx[e]] = jfM[e];
                                 out.fall = meshVolume(box, jx, jy, jz, VOXEL_M, false, nullptr, &jfIx);
                                 if (!jsIx.empty()) {
                                     for (const uint32_t e : jfIx) box[e] = mat::AIR;
                                     for (size_t e = 0; e < jsIx.size(); ++e) box[jsIx[e]] = jsM[e];
                                     out.stump = meshVolume(box, jx, jy, jz, VOXEL_M, false, nullptr, &jsIx);
                                 }
                                 return out;
                             });
        fell_.fellMeshJobs_.push_back(std::move(job));
    }
    // ...AND ITS STONE ON THE NEXT FRAME, for a big one: winLo/winHi left
    // at zero are a window the body is outside of, so updateDebris cuts
    // it there. The body is at rest; one frame without is 0.3 mm.
    if (!asyncMesh) {
        Vec3 lo{0, 0, 0}, hi{0, 0, 0};
        if (ph.boundsOf(phys, &lo, &hi)) {
            d.winLo = Vec3{lo.x - kStaticPadM, lo.y - kStaticPadM, lo.z - kStaticPadM};
            d.winHi = Vec3{hi.x + kStaticPadM, hi.y + kStaticPadM, hi.z + kStaticPadM};
            // DOWN TO THE GROUND, ALWAYS -- see buildSolidWindow's
            // reachGround. A felled body whose collider started high was
            // handed a window with no hillside in it and went through.
            // ...AND WITHOUT ITS OWN STUMP, if it is going over -- see
            // Debris::topples. A tree's stump was already out with every
            // other tree; a cactus's was IN, under a collider born at the
            // cut, and it stood on it.
            d.window = buildSolidWindow(ph, d.winLo, d.winHi, d.felled,
                                        /*reachGround=*/true, &d.winLo,
                                        /*skipStumps=*/false, d.srcChunk,
                                        d.topples ? d.srcSlot : -1);
        }
    }
    d.winCentre = d.pos;
    // WHAT THE FALLING TREE WAS ACTUALLY GIVEN TO LAND ON -- see
    // buildSolidWindow's skipTrees. "still hanging on other trees" is
    // either a filter that is not running or a collider that is not this
    // window, and these three numbers tell the two apart.
    std::printf("  fell     window %zu boxes, %d tree(s) cut, %d tree(s) left in\n",
                winBoxes_.size(), winTreesCut_, winTreesIn_);
    std::fflush(stdout);

    fl(9);
    // -- AND THE BODY IS DRAWN ON THIS FRAME, NOT THE NEXT --------------
    //
    // (user 2026-09-30: "right when the tree falls from being felled it
    //  dissapears very briefly".) The standing instance was just hidden
    //  or swapped for its stump, and the TLAS rebuilt below -- but the
    //  body's own slot was only written by the next updateDebris, so a
    //  fell that landed after it this frame drew NEITHER: one frame with
    //  no tree, which Ray Reconstruction then smears. Written here, both
    //  go in together. (A big one with its mesh still on the worker is
    //  hidden by this, as it should be: the instance still shows it.)
    setDebrisInstance(slot, d.pos, d.quat);
    debrisDirty_ = true;
    rebuildTlas();
    fl(10);
    if (hitTiming())
        std::printf("  fellprof split %.1f  fallMesh %.1f (%zu tris)  fallBlas %.1f  topple %.1f  collider %.1f  "
                    "misc %.1f  copies %.1f  stumpMesh %.1f  stumpBlas+refit %.1f  window %.1f  tlas %.1f ms\n",
                    fLap[0], fLap[1], fallMesh.triCount(), fLap[2], fLap[3], fLap[4], fLap[5], fLap[6],
                    fLap[7], fLap[8], fLap[9], fLap[10]);
    if (hitTiming())
        std::printf("  fellprof (flip %.1f ms, mirrored %d, %zu fall voxels)\n", fLap[11],
                    int((so.yaw & kYawMirror) != 0), fell_.fallIx_.size());
    return true;
}

void World::dropHangers(Chunk &c, const Solid &so, const ModelTemplate &t) {
    const float ex = float(t.sx) * VOXEL_M, ez = float(t.sz) * VOXEL_M;
    float ax = 0.0f, az = 0.0f, bx = 0.0f, bz = 0.0f;
    solidWorldSpace(so, 0.0f, 0.0f, &ax, &az);
    solidWorldSpace(so, ex, ez, &bx, &bz);
    const float x0 = minf(ax, bx), x1 = maxf(ax, bx);
    const float z0 = minf(az, bz), z1 = maxf(az, bz);
    for (size_t i = 0; i < c.decorAt.size() && i < c.decorDesc.size(); ++i) {
        const DecorAt &q = c.decorAt[i];
        if (q.kind != 4 && q.kind != 5 && q.kind != 6) continue;   // cones, hives, fruit
        if (!c.decorDesc[i].instanceMask) continue;
        if (q.x < x0 || q.x > x1 || q.z < z0 || q.z > z1) continue;
        if (q.y < so.baseY) continue;
        // ...AND NOT ABOVE IT. Asked for anything that is cut now, not only a
        // tree, so a mushroom under a pine must not take the pine's cones.
        if (q.y > so.top) continue;
        c.decorDesc[i].instanceMask = 0;
        // -- THE FRUIT COMES DOWN; IT DOES NOT VANISH AND IT DOES NOT HANG --
        //
        // (user 2026-09-22: "when cutting down a oak tree with
        //  apples/oranges, they float in place and dont fall with the
        //  tree".)
        //
        // This loop hid cones and hives and never looked at kind 6, so an
        // oak's crop stayed hanging in the air where its branches had been.
        // Hiding it would be the cone's answer; a fruit is food, so it is
        // queued with where it hung and which fruit it is, and the app --
        // which owns the drops and the kit -- lets it fall: as a pickable
        // fruit, exactly as one shot off the branch does, while there is a
        // drop slot for it, and as a falling body after that (see
        // spawnFruitBody). Recorded as taken the way a pick records it, so
        // a re-adopted chunk does not hang it back up.
        if (q.kind == 6) {
            const ModelTemplate &ft = templateFor(6, int(q.index));
            fallenFruit_.push_back(
                FallenFruit{Vec3{q.midX(), q.y + 0.5f * float(ft.sy) * VOXEL_M, q.midZ()},
                            int(q.index)});
            hiddenScatter_.insert({so.ownerChunk, int(i)});
            continue;
        }
        markFelled(c, so.ownerChunk, int(i));
    }
}

void World::spawnFruitBody(Physics &ph, const Vec3 &at, int kind, double nowMs) {
    if (!ph.available()) return;
    const ModelTemplate &t = templateFor(6, kind);
    if (t.volume.empty() || t.sx <= 0) return;
    const int n = maxi(maxi(t.sx, t.sy), t.sz);
    std::vector<uint8_t> cube(size_t(n) * size_t(n) * size_t(n), mat::AIR);
    const int ox = (n - t.sx) / 2, oy = (n - t.sy) / 2, oz = (n - t.sz) / 2;
    for (int y = 0; y < t.sy; ++y)
        for (int z = 0; z < t.sz; ++z)
            for (int x = 0; x < t.sx; ++x) {
                const uint8_t v = t.volume[size_t(x) + size_t(z) * size_t(t.sx) +
                                           size_t(y) * size_t(t.sx) * size_t(t.sz)];
                if (v == mat::AIR) continue;
                cube[size_t(x + ox) + size_t(z + oz) * size_t(n) +
                     size_t(y + oy) * size_t(n) * size_t(n)] = v;
            }
    const Vec3 still{0.0f, 0.0f, 0.0f};
    const Vec3 spin{jitter(1.4f), jitter(1.4f), jitter(1.4f)};
    spawnDebris(ph, cube, n, at, still, spin, nowMs, 0.0f, nullptr, kDebrisSoft,
                kAbsorbAnywhere, t.matBase);
}

void World::hingeRow(const std::vector<uint8_t> &vol, int sx, int sy, int sz, int *row,
                         int *count, long *above, const std::vector<uint8_t> *orig,
                         int *origCount, const std::vector<uint32_t> *solidIx) {
    int bestRow = -1, bestN = INT_MAX, bestO = 0;
    float bestFrac = 2.0f;
    const int top = maxi(2, sy / 2);
    std::vector<int> perRow(size_t(sy), 0), origRow(size_t(sy), 0);
    const size_t plane = size_t(sx) * size_t(sz);
    if (solidIx) {
        // The template's solid voxels -- a superset of `vol` and of `orig`,
        // which is the template itself. See ModelTemplate::solidIx.
        for (const uint32_t i : *solidIx) {
            const int y = int(i / plane);
            if (vol[i] != mat::AIR) ++perRow[size_t(y)];
            if (orig && y < top && (*orig)[i] != mat::AIR) ++origRow[size_t(y)];
        }
    } else
        for (int y = 0; y < sy; ++y) {
            const size_t y0 = size_t(y) * plane;
            int n = 0, o = 0;
            for (size_t k = 0; k < plane; ++k) {
                if (vol[y0 + k] != mat::AIR) ++n;
                if (orig && y < top && (*orig)[y0 + k] != mat::AIR) ++o;
            }
            perRow[size_t(y)] = n;
            origRow[size_t(y)] = o;
        }
    for (int y = 0; y < sy; ++y) {
        const int n = perRow[size_t(y)], o = origRow[size_t(y)];
        // ROW ZERO IS THE FOOT and is never the hinge -- a tree standing on
        // the ground has its narrowest section there by construction on
        // anything that tapers.
        if (y < 1 || y >= top) continue;
        if (orig) {
            if (o <= 0 || n >= o) continue;   // not cut here
            const float f = float(n) / float(o);
            if (f < bestFrac || (f == bestFrac && n < bestN)) {
                bestFrac = f;
                bestN = n;
                bestO = o;
                bestRow = y;
            }
        } else if (n < bestN) {
            bestN = n;
            bestRow = y;
        }
    }
    if (origCount) *origCount = bestO;
    if (bestRow < 0) {
        if (row) *row = -1;
        if (count) *count = 0;
        if (above) *above = 0;
        return;
    }
    long up = 0;
    for (int y = bestRow + 1; y < sy; ++y) up += perRow[size_t(y)];
    if (row) *row = bestRow;
    if (count) *count = bestN;
    if (above) *above = up;
}

float World::looseFraction(const std::vector<uint8_t> &vol, int sx, int sy, int sz,
                        const std::vector<uint32_t> *solidIx,
                        const std::shared_ptr<const SeverGraph> &graph) const {
    const int f = severCellFor(sx, sy, sz);   // the split in fellTree reads the same grid
    const int nx = (sx + f - 1) / f, ny = (sy + f - 1) / f, nz = (sz + f - 1) / f;
    const size_t n = size_t(nx) * size_t(ny) * size_t(nz);
    if (!n) return 0.0f;
    fell_.sevCells_ = n;
    fell_.sevGraph_.reset();
    if (solidIx && graph) {
        // THE COMPACT FLOOD -- see SeverGraph. sevSeen_ is left for
        // sevSeenDense to write, on the one blow that fells the tree.
        const auto gT0 = std::chrono::steady_clock::now();
        const SeverGraph &g = *graph;
        const size_t nc = g.dense.size();
        fell_.sevAlive_.assign(nc, 0);
        size_t solidC = 0;
        for (size_t k = 0; k < solidIx->size(); ++k)
            if (vol[(*solidIx)[k]] != mat::AIR) {
                uint8_t &a = fell_.sevAlive_[g.cellOf[k]];
                if (!a) { a = 1; ++solidC; }
            }
        if (!solidC) return 0.0f;
        fell_.sevSeenC_.assign(nc, 0);
        fell_.sevStack_.clear();
        size_t reachedC = 0;
        for (const uint32_t c : g.ground)
            if (fell_.sevAlive_[c] && !fell_.sevSeenC_[c]) {
                fell_.sevSeenC_[c] = 1;
                ++reachedC;
                fell_.sevStack_.push_back(int(c));
            }
        while (!fell_.sevStack_.empty()) {
            const size_t p = size_t(fell_.sevStack_.back());
            fell_.sevStack_.pop_back();
            for (int o = 0; o < 6; ++o) {
                const int32_t q = g.nbr[p * 6 + size_t(o)];
                if (q < 0 || !fell_.sevAlive_[size_t(q)] || fell_.sevSeenC_[size_t(q)]) continue;
                fell_.sevSeenC_[size_t(q)] = 1;
                ++reachedC;
                fell_.sevStack_.push_back(int(q));
            }
        }
        fell_.sevGraph_ = graph;
        if (hitTiming())
            std::printf("  hit      flood: %zu cells of %zu (compact): %.2f ms\n", solidC, n, msSince(gT0));
        fell_.sevLooseCells_ = int(solidC - reachedC);
        fell_.sevLooseFrac_ = float(double(solidC - reachedC) / double(solidC));
        return fell_.sevLooseFrac_;
    }
    fell_.sevSolid_.assign(n, 0);
    auto ix = [&](int i, int j, int k) {
        return size_t(i) + size_t(k) * size_t(nx) + size_t(j) * size_t(nx) * size_t(nz);
    };
    size_t solid = 0;
    if (solidIx) {
        // THE TEMPLATE'S SOLID VOXELS ONLY -- see ModelTemplate::solidIx.
        const size_t plane = size_t(sx) * size_t(sz);
        for (const uint32_t i : *solidIx) {
            if (vol[i] == mat::AIR) continue;
            const int y = int(i / plane);
            const int r = int(i - size_t(y) * plane);
            const int z = r / sx;
            uint8_t &cell = fell_.sevSolid_[ix((r - z * sx) / f, y / f, z / f)];
            if (!cell) { cell = 1; ++solid; }
        }
    } else
        for (int y = 0; y < sy; ++y)
            for (int z = 0; z < sz; ++z)
                for (int x = 0; x < sx; ++x)
                    if (vol[size_t(x) + size_t(z) * size_t(sx) +
                            size_t(y) * size_t(sx) * size_t(sz)] != mat::AIR) {
                        uint8_t &cell = fell_.sevSolid_[ix(x / f, y / f, z / f)];
                        if (!cell) { cell = 1; ++solid; }
                    }
    if (!solid) return 0.0f;

    fell_.sevSeen_.assign(n, 0);
    fell_.sevStack_.clear();
    size_t reached = 0;
    for (int k = 0; k < nz; ++k)
        for (int i = 0; i < nx; ++i)
            if (fell_.sevSolid_[ix(i, 0, k)] && !fell_.sevSeen_[ix(i, 0, k)]) {
                fell_.sevSeen_[ix(i, 0, k)] = 1;
                ++reached;
                fell_.sevStack_.push_back(int(ix(i, 0, k)));
            }
    while (!fell_.sevStack_.empty()) {
        const int p = fell_.sevStack_.back();
        fell_.sevStack_.pop_back();
        const int i = p % nx;
        const int k = (p / nx) % nz;
        const int j = p / (nx * nz);
        static const int off[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                      {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
        for (const int *o : off) {
            const int a = i + o[0], b = j + o[1], e = k + o[2];
            if (a < 0 || b < 0 || e < 0 || a >= nx || b >= ny || e >= nz) continue;
            const size_t q = ix(a, b, e);
            if (!fell_.sevSolid_[q] || fell_.sevSeen_[q]) continue;
            fell_.sevSeen_[q] = 1;
            ++reached;
            fell_.sevStack_.push_back(int(q));
        }
    }
    fell_.sevLooseCells_ = int(solid - reached);
    fell_.sevLooseFrac_ = float(double(solid - reached) / double(solid));
    return fell_.sevLooseFrac_;
}

void World::reapplyDamage(Chunk &c, long long key) {
    // THE PLACED BUILDINGS COME BACK ([B] -- see placeStructure): the decor
    // was just rebuilt from the scatter, which has never heard of them.
    // Appended, so every scatter slot below keeps its number.
    for (PlacedStructure &ps : placed_)
        if (ps.key == key) appendStructure(c, ps);

    // THE MARKS FIRST: find each felled tree in THIS scatter by where it
    // stood, and point fellSlots_ at the slot it has now -- or at nothing,
    // if this scatter does not grow it (the mark stays, in case the ground
    // goes back). See FellMark above.
    {
        auto &marks = fellMarks();
        for (auto it = marks.lower_bound(key); it != marks.end() && it->first == key; ++it) {
            FellMark &m = it->second;
            int found = -1;
            if (m.slot >= 0 && size_t(m.slot) < c.decorAt.size()) {
                const DecorAt &q = c.decorAt[size_t(m.slot)];
                if (fellMarkAt(m, int(q.kind), int(q.index), q.midX(), q.midZ())) found = m.slot;
            }
            for (size_t i = 0; found < 0 && i < c.decorAt.size(); ++i) {
                const DecorAt &q = c.decorAt[i];
                if (fellMarkAt(m, int(q.kind), int(q.index), q.midX(), q.midZ())) found = int(i);
            }
            if (found == m.slot) continue;   // still in its slot: the loop below hides it
            fellSlots_.erase({key, m.slot}); // that slot is another tree now, or none
            if (found >= 0) fellSlots_.insert({key, found});
            m.slot = found;
        }
    }
    // A TREE THAT WAS FELLED STAYS FELLED.
    //
    // Chunk decor is regenerated from the deterministic scatter every time
    // a chunk is adopted, so without this a tree you cut down comes back
    // standing the moment you walk far enough away and return -- and the
    // one lying on the ground is still lying there, which is two of it.
    // Damage survives eviction because damaged_ is keyed by chunk and slot
    // and outlives the chunk; this is the same trick for the fact of being
    // down at all.
    for (auto it = fellSlots_.lower_bound({key, INT_MIN});
         it != fellSlots_.end() && it->first == key; ++it) {
        const int slot = it->second;
        if (slot >= 0 && size_t(slot) < c.decorDesc.size()) {
            c.decorDesc[size_t(slot)].instanceMask = 0;
            for (Solid &sl : c.solids)
                if (sl.decorSlot == slot) { sl.hx = 0.0f; sl.hz = 0.0f; sl.col = nullptr;
                                            sl.vol = nullptr; }
        }
    }
    // ...AND THE SCATTER A TILL PUT AWAY. Same trick, same reason: decor
    // is regenerated from the scatter on every adopt, so a flower over a
    // seed bed stands back up unless it is put down again here. See
    // hiddenScatter_ for how this was reported three times.
    for (auto it = hiddenScatter_.lower_bound({key, INT_MIN});
         it != hiddenScatter_.end() && it->first == key; ++it) {
        const int slot = it->second;
        if (slot >= 0 && size_t(slot) < c.decorDesc.size())
            c.decorDesc[size_t(slot)].instanceMask = 0;
    }
    if (damaged_.empty()) return;
    for (auto it = damaged_.lower_bound({key, INT_MIN});
         it != damaged_.end() && it->first.first == key; ++it) {
        const int slot = it->first.second;
        if (slot < 0 || size_t(slot) >= c.decorDesc.size()) continue;
        Damaged &d = it->second;
        if (!d.blas.valid()) continue;
        c.decorDesc[size_t(slot)].accelerationStructure = d.blas.as->getGpuAddress();
        c.decorInfo[size_t(slot)].triOffset = d.triOffset;
        for (Solid &sl : c.solids) {
            if (sl.decorSlot != slot) continue;
            if (!d.colTop.empty()) sl.col = d.colTop.data();
            // THE HOLE HAS TO SURVIVE THE RE-ADOPT TOO. Without this the
            // instance goes back to answering out of the pristine template
            // and the rock you broke is whole again to everything that
            // asks, while still LOOKING broken.
            if (!d.vol.empty()) sl.vol = d.vol.data();
        }
    }
}

}  // namespace v2
