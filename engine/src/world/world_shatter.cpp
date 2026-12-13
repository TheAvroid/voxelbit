// ---------------------------------------------------------------------------
// world_shatter.cpp -- World's the shatter: chunks waiting to be built, the substitution, the partition on the worker.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"

namespace v2 {

void World::pumpStumps(Physics &ph, double nowMs) {
    // THE SEAM (2026-10-09) left this empty: no chunk trees since the terrain went. The streamed trees' stumps come
    // through here now (user 2026-10-12: "the trunk wood of the tree doesnt break apart like it did in v1.6. it stays
    // put after the tree is felled") -- v1.6's wait, unchanged: THAT BODY STILL IN ITS SLOT (the birthday, as every
    // wait here) means the trunk is lying there whole; any other answer means it broke, was chopped, absorbed or timed
    // out, and the stump follows (fellStreamStump). What is not due, or has no room yet, goes back for the next frame.
    if (stumpQueue_.empty()) return;
    std::vector<PendingStump> todo;
    todo.swap(stumpQueue_);
    for (const PendingStump &q : todo) {
        if (q.chunk != kStreamTreeOwner) continue;   // (no chunk trees in the world)
        const bool waiting = q.treeSlot >= 0 && q.treeSlot < kDebrisInstances && debris_[q.treeSlot].live &&
                             debris_[q.treeSlot].bornMs == q.treeBorn;
        if (waiting || !fellStreamStump(ph, q.slot, nowMs, q.chunkVox)) stumpQueue_.push_back(q);
    }
}

// ON JOLT THE TREE DOES NOT STOP BEFORE IT BREAKS (user 2026-11-26: "the tree seems to stop before breaking into
// chunks... dont have the tree stop"). The break is read off the fall being arrested, so by the reveal the trunk has
// already been stopped by the ground and its pieces were handed that stillness. So the hinged tree's motion is kept
// at its fastest -- the frame before the ground took it -- and the pieces leave with THAT: each meets the ground with its
// own share of the swing and the pile is made by the impact, not set down after it. (Plain constant-initialised file
// statics -- blink takes them live.)
static int gCarrySlot = -1;
static double gCarryBorn = 0.0;
static float gCarrySpeed = 0.0f;
static Vec3 gCarryLin{0.0f, 0.0f, 0.0f}, gCarryAng{0.0f, 0.0f, 0.0f};
// ...AND IT DOES NOT TURN TO RUBBLE ALL AT ONCE (user 2026-11-26: the tree "breaks too completely" -- "its instant"). On
// Jolt a fallen tree's pieces are let go GLUED to their neighbours (Physics::addGlue): wood joints that tear where they
// are loaded -- the crown that strikes first and hardest goes to pieces, the trunk lies as logs that break again only
// where something bends or strikes them hard enough. Set at the reveal of a felled tree, spent when its pieces wake.
static bool gGlueNext = false;
static float glueScale() {
    // OFF UNLESS ASKED (V2_JOLT_GLUE=1 = the strength below, 2 = twice it): separate convex pieces held by joints never
    // settled -- chains swung at 2-7 m/s, pairs bent into each other and, let go, fought for good (671 of 711 awake at 15 s
    // with no joint left; without glue all sleep by 10 s). The next try is a break in two stages instead: logs, then chunks
    const char *e = std::getenv("V2_JOLT_GLUE");
    return e ? float(std::atof(e)) : 0.0f;
}

// ...AND ON PHYSX (physics.bat, user 2026-12-07: "when the tree tilts over, it launches itself"). Traced: a 22 m fir came
// down at 13 m/s, 76 degrees over, its middle met a rise -- and as ONE RIGID POLE the blow turned its fall into spin (1.19
// -> 1.64 rad/s), the butt swinging UP at ~13 m/s. It broke 64 ms later and every piece left with that spin: the butt's
// flew. But a trunk that breaks where it lands never was that pole -- the lever is an artifact of it being whole for those
// 64 ms. So each raw felled tree's motion is kept at its fastest fall (the frame before the ground took it -- a falling
// tree only speeds up until something stops it), and a tree that breaks ON IMPACT hands its pieces THAT: each meets the
// ground itself with its own share of the swing. A tree that broke lying still keeps its motion now (rawCarry's window)
// ...AND THE TREE BEING REPLACED GOES ON MOVING FOR ITS HOLD FRAMES (user 2026-12-07: "tree still froze at the end before
// breaking" / "the tree should never freeze"): it was STOPPED at the swap and drawn there for kShatterHoldFrames while its
// pieces -- carrying its motion, all awake at once now -- already went on: a tree standing still for a tenth of a second at
// 30 fps, then its pieces a jump further on. Now it is taken out of the solver (no contacts: it cannot shove the pieces it
// overlaps) and carried on along the path it was on -- its own speed and turn, and gravity -- exactly as its pieces are
// moving, until it is retired. (Plain constant-initialised file statics -- blink takes them live)
static int gHoldSlot = -1;
static double gHoldBorn = 0.0, gHoldMs = 0.0;
static Vec3 gHoldLin{0.0f, 0.0f, 0.0f}, gHoldAng{0.0f, 0.0f, 0.0f}, gHoldCom{0.0f, 0.0f, 0.0f};

static double gRawCarryBorn[kDebrisInstances];
static float gRawCarrySp[kDebrisInstances];
static Vec3 gRawCarryLin[kDebrisInstances], gRawCarryAng[kDebrisInstances];
// (12-07, the swap ON the hit: the step BEFORE it -- kept each step until the hit is read, then frozen; the step the hit is
//  read on already has the blow in it)
static Vec3 gRawPrevLin[kDebrisInstances], gRawPrevAng[kDebrisInstances], gRawCurLin[kDebrisInstances], gRawCurAng[kDebrisInstances];

void World::drainShatterQueue(Physics &ph, double nowMs) {
    if (!ph.onJolt() && rawPhysics())
        for (int s = 0; s < kDebrisInstances; ++s) {
            const Debris &fd = debris_[s];
            if (!fd.live || !fd.felled || !fd.topples || fd.phys < 0 || fd.breakNow) continue;
            if (gRawCarryBorn[s] != fd.bornMs) {
                gRawCarryBorn[s] = fd.bornMs;
                gRawCarrySp[s] = 0.0f;
                gRawCarryLin[s] = gRawCarryAng[s] = Vec3{0.0f, 0.0f, 0.0f};
                gRawPrevLin[s] = gRawPrevAng[s] = gRawCurLin[s] = gRawCurAng[s] = Vec3{0.0f, 0.0f, 0.0f};
            }
            Vec3 l{0, 0, 0}, a{0, 0, 0};
            if (!ph.velocityOf(fd.phys, &l, &a)) continue;
            if (fd.hitT0 < -1e8) gRawPrevLin[s] = gRawCurLin[s], gRawPrevAng[s] = gRawCurAng[s], gRawCurLin[s] = l, gRawCurAng[s] = a;
            const float sp = std::sqrt(l.x * l.x + l.y * l.y + l.z * l.z);
            if (sp >= gRawCarrySp[s]) gRawCarrySp[s] = sp, gRawCarryLin[s] = l, gRawCarryAng[s] = a;
        }
    if (ph.onJolt() && shatterParent_ >= 0 && shatterParent_ < kDebrisInstances) {
        const Debris &pd = debris_[shatterParent_];
        if (pd.live && pd.felled && pd.topples && pd.phys >= 0 && !pd.breakNow) {
            if (gCarrySlot != shatterParent_ || gCarryBorn != pd.bornMs)
                gCarrySlot = shatterParent_, gCarryBorn = pd.bornMs, gCarrySpeed = 0.0f;
            Vec3 l{0, 0, 0}, a{0, 0, 0};
            if (ph.velocityOf(pd.phys, &l, &a)) {
                // (its motion NOW -- it breaks once it has settled, so the pieces leave as the tree lies, not with the
                //  swing it fell with: that threw a settled tree's pieces as if it were still coming down)
                gCarrySpeed = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z) + 0.06f, gCarryLin = l, gCarryAng = a;
            }
        }
    }
    // -- THE PARENT IS HELD FOR SEVERAL FRAMES, NOT ONE --------------
    //
    // (user 2026-09-22: "now it is dissapearing breifly".)
    //
    // THE SIM HANDOVER IS CLEAN AND IT IS STILL NOT ENOUGH. Counted at the
    // reveal: frame 1 has the parent live AND 448 pieces drawable, frame 2
    // has the parent gone and 448 drawable -- there is never a frame with
    // neither, which is what the one-frame overlap was written to
    // guarantee. So whatever is being seen is downstream of the instance
    // array: revealShatter rebuilds the TLAS BEFORE flushDebrisInstances
    // uploads, the parent's BLAS and triangles are handed back the moment
    // it retires, and frame generation puts another frame between the
    // simulation and the screen.
    //
    // ONE FRAME OF SLACK CANNOT ABSORB ANY OF THAT. Three can, and the cost
    // of being wrong in this direction is nil: the note over revealShatter
    // already says a frame of the tree twice is invisible, because a chunk
    // is born exactly where its part of the tree was, so the overlap reads
    // as the tree. Holding it for three frames is fifty milliseconds of
    // drawing the same voxels twice.
    if (gHoldSlot >= 0 && gHoldSlot < kDebrisInstances) {   // (the replaced tree carried on -- see gHoldSlot)
        Debris &hd = debris_[gHoldSlot];
        const float dt = float(std::clamp((nowMs - gHoldMs) * 0.001, 0.0, 0.1));
        if (!hd.live || hd.bornMs != gHoldBorn || hd.phys < 0) {
            gHoldSlot = -1;
        } else if (dt > 0.0f) {
            gHoldMs = nowMs;
            Vec3 pos{0, 0, 0};
            float q[4] = {0, 0, 0, 1};
            if (ph.poseOf(hd.phys, &pos, q)) {
                const float wl = std::sqrt(gHoldAng.x * gHoldAng.x + gHoldAng.y * gHoldAng.y + gHoldAng.z * gHoldAng.z);
                float dq[4] = {0, 0, 0, 1};
                if (wl > 1e-6f) {
                    const float h = 0.5f * wl * dt, sn = std::sin(h) / wl;
                    dq[0] = gHoldAng.x * sn, dq[1] = gHoldAng.y * sn, dq[2] = gHoldAng.z * sn, dq[3] = std::cos(h);
                }
                const Vec3 off{pos.x - gHoldCom.x, pos.y - gHoldCom.y, pos.z - gHoldCom.z};
                gHoldCom = Vec3{gHoldCom.x + gHoldLin.x * dt, gHoldCom.y + (gHoldLin.y - 4.905f * dt) * dt, gHoldCom.z + gHoldLin.z * dt};
                gHoldLin.y -= 9.81f * dt;
                const Vec3 offR = quatRot(dq, off);
                float nq[4];
                quatMul(dq, q, nq);
                const float qn = std::sqrt(nq[0] * nq[0] + nq[1] * nq[1] + nq[2] * nq[2] + nq[3] * nq[3]);
                if (qn > 1e-6f) for (int t = 0; t < 4; ++t) nq[t] /= qn;
                const Vec3 np{gHoldCom.x + offR.x, gHoldCom.y + offR.y, gHoldCom.z + offR.z};
                ph.placeAt(hd.phys, np, nq);
                hd.pos = np;
                for (int t = 0; t < 4; ++t) hd.quat[t] = nq[t];
                setDebrisInstance(gHoldSlot, hd.pos, hd.quat);
            }
        }
        if (shatterHold_ <= 1) gHoldSlot = -1;   // (retired after this frame)
    }
    if (shatterHold_ > 0) --shatterHold_;
    // -- WHAT IS ACTUALLY DRAWABLE EITHER SIDE OF THE SWAP -------------
    //
    // (user 2026-09-22: "I still say it dissapear very quickly and come
    //  back".) V2_REVEAL_WATCH=1. Counts the instances that would be drawn
    //  and whether the parent is still one of them, for a few frames after
    //  the reveal -- a frame where the total dips is the artifact, and a
    //  frame where it does not means the flicker is downstream of here.
    if (revWatch_ > 0) {
        --revWatch_;
        int shown = 0, kin = 0;
        for (int i = 0; i < kDebrisInstances; ++i) {
            const Debris &q = debris_[i];
            if (!q.live || q.unseen) continue;
            ++shown;
            if (q.phys >= 0 && !q.sleepy) ++kin;
        }
        const bool parentLive = shatterRetire_ >= 0 &&
                                shatterRetire_ < kDebrisInstances &&
                                debris_[shatterRetire_].live;
        std::printf("  reveal+  frame %d  parent %-11s %d drawable  %d awaiting wake\n",
                    8 - revWatch_, parentLive ? "STILL THERE" : "gone", shown,
                    int(wake_.size()));
        std::fflush(stdout);
    }
    // -- AND THE PIECES THAT ARE WAITING TO FALL -- see the reveal -----
    //
    // kShatterWakePerFrame at a time, so the solver meets sixty new
    // contacts a step instead of four hundred and fifty. They are drawn
    // already; this only decides when each one is handed to gravity.
    const auto wk0 = std::chrono::steady_clock::now();
    if (!wake_.empty()) {
        int woke = 0;
        std::vector<int> glued;   // (this frame's pieces of a felled tree -- gGlueNext)
        // (Jolt: every piece at once -- none held. ...AND A MOVING TREE'S PIECES ALL AT ONCE EVERYWHERE -- user 2026-12-07:
        //  "that tree froze at the end right before breaking into chunks. dont let the tree freeze ever": 64 a frame, a
        //  felled fir's 893 took 14 frames -- half a second at 30 fps -- and the ones waiting hung in mid-air where the
        //  tree had been going 13 m/s. Only a still tree's pieces wait their turn: they are where they will lie)
        while (!wake_.empty() && (woke < kShatterWakePerFrame || ph.onJolt() || !wake_.back().atRest)) {
            const Waking w = wake_.back();
            wake_.pop_back();
            ++woke;
            if (w.slot < 0 || w.slot >= kDebrisInstances) continue;
            // THE SLOT MAY HAVE BEEN HANDED TO SOMETHING ELSE by now --
            // the same birthday check retireShatterParent makes, and for
            // the same reason: waking a stranger is a body chosen at
            // random from the world being dropped where it stands.
            Debris &d = debris_[w.slot];
            if (!d.live || d.phys < 0 || d.bornMs != w.bornMs) continue;
            // ALREADY ON ITS WAY TO THE PLAYER: it was put back in the
            // simulation when the absorb began, and making it dynamic now
            // would drop it out of the flight half way.
            if (d.absorbing) continue;
            d.stillT0 = -1.0;   // its stillness is counted from here, not from birth
            // THE WHOLE HAND-OVER, IN THIS ORDER. Back into the simulation
            // first -- see Physics::setSimulated -- then dynamic, then the
            // velocity, which a kinematic body would have ignored.
            ph.setSimulated(d.phys, true);
            ph.setKinematic(d.phys, false);
            ph.setVelocity(d.phys, w.lin, w.ang);
            // ...AND AWAKE, WHATEVER IT WAS (user 2026-12-13: the cabin's chunks hanging in the air where the lookout stood,
            // "make sure to apply this fix on the trees and anything else. chunks should settle, not float"): a piece is
            // born kinematic and out of the simulation, and handed back with the still parent's velocity -- zero -- it
            // was handed back ASLEEP (setVelocity wakes only for a speed that is not zero). That is harmless for a tree
            // lying on the ground and is a piece hanging in mid-air for anything still that is NOT lying down: a standing
            // lookout cut loose, a tree hung up in its neighbours. Woken, it falls or settles -- and one already where it
            // will lie sleeps again as soon as it stops (allowSleep, below)
            ph.wake(d.phys);
            // ...AND IF THE TREE WAS STILL, IT MAY SLEEP AS SOON AS IT
            // STOPS. See the note at the reveal: a tree that has lain
            // still for five seconds has pieces that are already where they
            // are going to be, and holding them awake for the ordinary two
            // seconds is what a felled oak's worth of contact pile costs.
            if (w.atRest) ph.allowSleep(d.phys, kLootSleepThresh);
            if (gGlueNext) glued.push_back(w.slot);
        }
        // THE WOOD BETWEEN THEM -- every pair whose bounds meet (2 cm), at most 8 a piece: holds 25x the pair's weight
        // pulling, and that on a 0.3 m lever bending (x V2_JOLT_GLUE)
        if (gGlueNext && glued.size() > 1 && wake_.empty()) {
            gGlueNext = false;
            const float k = glueScale();
            if (k > 0.0f) {
                const auto g0 = std::chrono::steady_clock::now();
                struct GB { Vec3 lo, hi; float kg; int h, n; };
                std::vector<GB> gb;
                gb.reserve(glued.size());
                for (int s : glued) {
                    GB b{};
                    b.h = debris_[s].phys, b.n = 0;
                    if (b.h < 0 || !ph.boundsOf(b.h, &b.lo, &b.hi)) continue;
                    b.kg = ph.massOf(b.h);
                    gb.push_back(b);
                }
                int made = 0;
                constexpr float pad = 0.02f;
                // EACH PIECE TO ITS THREE NEAREST THAT IT TOUCHES (centre to centre), not to all of them: every extra
                // joint closes a loop, and a pile of loops buzzes forever (8 a piece: 2,492 joints, nothing slept)
                std::vector<std::pair<int, int>> linked;
                std::vector<std::pair<float, size_t>> nbr;
                auto mid = [](const GB &b) { return Vec3{0.5f * (b.lo.x + b.hi.x), 0.5f * (b.lo.y + b.hi.y), 0.5f * (b.lo.z + b.hi.z)}; };
                for (size_t a = 0; a < gb.size(); ++a) {
                    nbr.clear();
                    const Vec3 ca = mid(gb[a]);
                    for (size_t c = 0; c < gb.size(); ++c) {
                        if (c == a) continue;
                        const GB &A = gb[a], &B = gb[c];
                        if (A.lo.x > B.hi.x + pad || B.lo.x > A.hi.x + pad || A.lo.y > B.hi.y + pad || B.lo.y > A.hi.y + pad ||
                            A.lo.z > B.hi.z + pad || B.lo.z > A.hi.z + pad)
                            continue;
                        const Vec3 cb = mid(B);
                        nbr.push_back({(ca.x - cb.x) * (ca.x - cb.x) + (ca.y - cb.y) * (ca.y - cb.y) + (ca.z - cb.z) * (ca.z - cb.z), c});
                    }
                    std::sort(nbr.begin(), nbr.end());
                    for (size_t q = 0; q < nbr.size() && q < 3; ++q) {
                        const size_t c = nbr[q].second;
                        const std::pair<int, int> key{int(std::min(a, c)), int(std::max(a, c))};
                        if (std::find(linked.begin(), linked.end(), key) != linked.end()) continue;
                        GB &A = gb[a], &B = gb[c];
                        const float n = k * 25.0f * (A.kg + B.kg) * 9.81f;
                        if (ph.addGlue(A.h, B.h, n, n * 0.3f)) ++made, ++A.n, ++B.n, linked.push_back(key);
                    }
                }
                std::printf("  reveal   JOLT: %zu piece(s) glued by %d joint(s) of wood (x%.2f), %.1f ms%c", gb.size(), made,
                            double(k), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g0).count(), 10);
            }
        }
    }
    {   // (the wood torn since the last report -- said once a second while it goes)
        static double tornAt = 0.0;
        static int tornSum = 0;
        tornSum += ph.takeGlueTorn();
        if (tornSum > 0 && nowMs - tornAt > 1000.0) {
            std::printf("  glue     %d joint(s) of wood tore, %d hold%c", tornSum, ph.liveGlue(), 10);
            tornSum = 0, tornAt = nowMs;
        }
    }
    udWakeMs_ = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - wk0).count();
    // LAST FRAME'S TREE, whose pieces are already on screen -- held for
    // kShatterHoldFrames, see the note above.
    if (shatterRetire_ >= 0 && shatterHold_ <= 0) retireShatterParent(ph);
    if (!retireLater_.empty()) retireLaterTick(ph);   // (a parent a second reveal moved aside -- see RetireLater)
    lyingWholeWatch(nowMs);
    // ...AND THE PARTITION, IF THE WORKER HAS FINISHED ONE. Before the
    // drain rather than after it, so the cuts it collects start draining on
    // this frame rather than the next.
    pumpShatter(ph, nowMs);
    // ...and any stump a fell left standing -- see pumpStumps. Here because
    // this is already the once-a-frame door for everything to do with a
    // body coming apart, and fellTree must not be re-entered from itself.
    {
        const auto t0 = std::chrono::steady_clock::now();
        pumpStumps(ph, nowMs);
        udStumpMs_ = std::chrono::duration<double, std::milli>(
                         std::chrono::steady_clock::now() - t0).count();
    }
    // A JOB WHOSE RESULT NOBODY COLLECTED -- see kShatterJobGiveUpMs. This
    // cannot happen while the worker is healthy and is here because the
    // cost of it happening is that felling stops working for the session.
    if (shatterJobLive_ && nowMs - shatterJobT0_ > kShatterJobGiveUpMs) {
        std::printf("  shatter  GAVE UP on a partition after %.0f s\n",
                    kShatterJobGiveUpMs * 0.001);
        std::fflush(stdout);
        shatterJobLive_ = false;
        if (shatterParent_ >= 0 && shatterParent_ < kDebrisInstances &&
            debris_[shatterParent_].live &&
            debris_[shatterParent_].bornMs == shatterParentBorn_)
            debris_[shatterParent_].noBreak = false;
        shatterParent_ = -1;
    }
    // NOTHING BELOW MAY RUN WHILE A PARTITION IS IN FLIGHT. The queue is
    // empty and shatterParent_ is set, which is exactly the state the
    // reveal fires on -- see shatterJobLive_.
    if (shatterJobLive_) return;
    // -- A JAMMED BATCH MUST NOT FREEZE EVERY FUTURE TREE -----------
    //
    // (user 2026-09-19: "sometimes the tree doesnt even break into chunks.
    //  audit that.")
    //
    // The one-batch rule in shatterFelled refuses a second tree while one
    // is coming apart, on the argument that the caller asks every frame so
    // it is a wait of a few frames. That holds only while the queue DRAINS,
    // and it stops draining when the table has no free slot -- which is
    // exactly the state a felled wood is in, because a chunk holds its slot
    // for kFelledLifeMs. The queue then sits, `shatterParent_` stays set,
    // and NOTHING in the world can break again until it clears. A tree you
    // cut in that window simply lies there whole.
    //
    // So the batch gives up. Its parent is left standing as an unbroken
    // felled tree -- which is a worse picture than chunks and a far better
    // one than a wood where felling has silently stopped working -- and
    // `noBreak` is lifted so the ordinary trigger can try it again once
    // there is room.
    if (!shatterQueue_.empty() && shatterParent_ >= 0 &&
        nowMs - shatterProgressMs_ > kShatterGiveUpMs) {
        std::printf("  shatter  GAVE UP on %d queued chunk(s) -- nothing built for "
                    "%.1f s, the table is full\n",
                    int(shatterQueue_.size()), kShatterGiveUpMs * 0.001);
        std::fflush(stdout);
        shatterQueue_.clear();
        for (int slot : shatterShown_)
            if (slot >= 0 && slot < kDebrisInstances && debris_[slot].unseen)
                retireDebris(ph, slot);
        shatterShown_.clear();
        if (shatterParent_ >= 0 && shatterParent_ < kDebrisInstances &&
            debris_[shatterParent_].live &&
            debris_[shatterParent_].bornMs == shatterParentBorn_)
            debris_[shatterParent_].noBreak = false;   // let it be asked again
        shatterParent_ = -1;
    }
    // -- WHAT THE DRAIN COSTS, PER PHASE -----------------------------
    //
    // (user 2026-09-22: "theres bad lag" when a tree breaks.)
    //
    // ONE TOTAL CANNOT FIND A HITCH -- the lesson [[v2-shatter-cost]]
    // learned the hard way when four attempts were aimed at the wrong half
    // of a flood fill. The partition is off the frame now, so whatever is
    // left is in here, and "in here" is four different things: finding a
    // free slot, meshing the piece, building its BLAS, and giving it to
    // PhysX. They are timed apart.
    const auto dq0 = std::chrono::steady_clock::now();
    if (drainFrames_ == 0 && !shatterQueue_.empty()) {
        drainWall0_ = nowMs;
        drainCompact0_ = prof_.drainMs;
        // RESET AT THE START OF A BATCH, not at the end of the report: the
        // first report otherwise carries every chunk build since launch,
        // and a chunk's mesh is twenty times a debris piece's.
        blasAcquireMs_ = blasUpdateMs_ = blasPrebuildMs_ = 0.0;
        blasResultMs_ = blasCreateMs_ = 0.0;
        blasRecordN_ = 0;
    }
    double slotMs = 0.0;
    // ...AND THE PER-FRAME COUNT IS SWEEPABLE, for the same reason.
    static const int perFrame = [] {
        const char *e = std::getenv("V2_DRAIN_PER_FRAME");
        const int v = e ? std::atoi(e) : 0;
        return v > 0 ? v : kShatterPerFrame;
    }();
    // -- A BUDGET IN MILLISECONDS, NOT A COUNT -------------------------
    //
    // (user 2026-09-22: "the cherry trees and oak trees break into chunks
    //  very late".)
    //
    // A FIXED COUNT MAKES A BIG TREE SLOW IN WALL CLOCK, which is exactly
    // what was reported. Four a frame is four whether the tree has seven
    // pieces or four hundred and forty-eight, so an oak -- which hits the
    // slot cap -- took 112 frames, and the note below measures that as
    // 1850 ms of standing there whole. A pine took 55. The count was tuned
    // against the cost of a piece at the time, and the cost of a piece has
    // since halved twice.
    //
    // SO IT SPENDS TIME. As many pieces as fit in kShatterBudgetMs, which
    // is what the frame can actually afford, and the number per frame then
    // follows the cost of a piece automatically -- every optimisation below
    // this line now shortens the wait instead of just making the frames
    // emptier.
    //
    // THE FIRST PIECE IS ALWAYS BUILT, budget or no budget: a drain that
    // can build nothing never finishes, and the give-up timer would
    // eventually abandon a tree that was making progress.
    //
    // V2_DRAIN_PER_FRAME STILL OVERRIDES, as a hard count, because that is
    // what a sweep needs -- see the table above.
    const bool byCount = perFrame != kShatterPerFrame;
    // -- ...AND MORE OF IT IF THE CLOCK WILL NOT WAIT -------------------
    //
    // See kShatterBudgetMaxMs. Game ms to the swap, over this frame's game
    // ms, is the frames left; the pieces left over that is the rate
    // needed; times what a piece has cost so far, with a quarter spare, is
    // the budget. Nothing to aim at for a breakNow body (a stump), and
    // nothing measured yet on the first frame of a batch.
    double budget = kShatterBudgetMs;
    const double frameGameMs = nowMs - drainPrevNowMs_;
    drainPrevNowMs_ = nowMs;
    // -- ...JUDGED ON WHAT A PIECE COSTS ONCE THE BATCH IS UNDER WAY ------
    //
    // (user 2026-10-01: "pursue some smaller stutters ... when trees break
    //  apart".) The first frame of a batch pays one-offs -- the loose
    // ring's buffers on the session's first tree, a slab -- and one piece
    // measured 5.7 ms. Averaged in from the start, that read as 5.7 ms a
    // piece, the rate "needed" came out past the ceiling, and a tree with
    // five seconds in hand spent 13-15 ms of each of its next frames: the
    // drain's own stutter. So the first frame is left out, and nothing is
    // raised until there are kDrainJudgeN pieces past it to judge by.
    // Measured on one ~890-piece oak, three pairs: worst drain frame
    // 15.5/5.5/15.1 -> 7.8/6.5/7.3 ms. V2_DRAIN_OLD=1 is the old average.
    static const bool drainOld = std::getenv("V2_DRAIN_OLD") != nullptr;
    const int judgedN = drainOld ? drainBuilt_ : drainBuilt_ - drainFirstN_;
    const double judgedMs = drainOld ? drainMs_ : drainMs_ - drainFirstMs_;
    if (!byCount && !shatterQueue_.empty() && judgedN >= (drainOld ? 1 : kDrainJudgeN) &&
        frameGameMs > 0.0 && shatterParent_ >= 0 && shatterParent_ < kDebrisInstances &&
        debris_[shatterParent_].live && !debris_[shatterParent_].breakNow) {
        const double left = debris_[shatterParent_].bornMs + kBreakAfterMs - nowMs;
        const double framesLeft = std::max(1.0, left / frameGameMs);
        const double perPiece = judgedMs / double(judgedN);
        const double need = double(shatterQueue_.size()) / framesLeft * perPiece * 1.25;
        budget = std::min(kShatterBudgetMaxMs, std::max(kShatterBudgetMs, need));
    }
    // -- ...AND NO MORE PIECES A FRAME THAN THE CLOCK NEEDS (user 2026-10-13: "there is a really bad hitch right at the
    //    moment the tree starts falling and tilting over ... this has been an issue in the past") -------------------------
    // The CPU budget let ~110 pieces through a frame, so a 700-piece tree's structures went to the GPU in 6-8 frames,
    // just as it began to tilt -- and the frames after waited 20-30 ms on it (--hitch: "pre" 23-29 ms, 97% unaccounted,
    // clustered on each shatter). It has five seconds: a cap of twice the rate the clock asks (8 at the least) spreads
    // the same builds over a second or so. A body breaking at once (a stump) is not capped.
    int pieceCap = 1 << 30;
    if (!byCount && !shatterQueue_.empty() && frameGameMs > 0.0 && shatterParent_ >= 0 && shatterParent_ < kDebrisInstances &&
        debris_[shatterParent_].live && !debris_[shatterParent_].breakNow) {
        const double left = debris_[shatterParent_].bornMs + kBreakAfterMs - nowMs;
        const double framesLeft = std::max(1.0, left / frameGameMs);
        static const int kCapMin = std::getenv("V2_DRAIN_CAP_MIN") ? std::atoi(std::getenv("V2_DRAIN_CAP_MIN")) : 8;
        pieceCap = std::max(kCapMin, int(std::ceil(2.0 * double(shatterQueue_.size()) / framesLeft)));
        if (std::getenv("V2_DRAIN_NOCAP")) pieceCap = 1 << 30;   // (the old way, for an A/B)
    }
    int built = 0;
    while (!shatterQueue_.empty() && built < pieceCap &&
           (byCount ? built < perFrame
                    : (built == 0 ||
                       std::chrono::duration<double, std::milli>(
                           std::chrono::steady_clock::now() - dq0).count() < budget))) {
        PendingChunk &c = shatterQueue_.front();
        int use = -1;
        const auto ds0 = std::chrono::steady_clock::now();
        // -- FROM WHERE THE LAST ONE STOPPED, NOT FROM ZERO -------------
        //
        // This walked the whole table from index 0 for every piece, and a
        // batch fills the table from the low end -- so piece n skipped n
        // live slots before finding a free one, and a 448-piece break paid
        // a hundred thousand probes into a struct big enough that each one
        // is a cache miss.
        //
        // A ROLLING CURSOR MAKES IT ONE PROBE in the common case. It wraps
        // the whole table, so it still finds a slot freed behind it -- this
        // is a starting point, not a claim about what is free.
        for (int n = 0; n < kDebrisInstances; ++n) {
            const int i = (debrisCursor_ + n) % kDebrisInstances;
            if (!debris_[i].live) {
                use = i;
                debrisCursor_ = (i + 1) % kDebrisInstances;
                break;
            }
        }
        slotMs += std::chrono::duration<double, std::milli>(
                      std::chrono::steady_clock::now() - ds0).count();
        // NO SLOT: leave it queued and try again next frame. The pool
        // drains on its own -- a chunk is gone in a minute now -- so this
        // is a wait, not a loss.
        if (use < 0) return;
        // -- BORN WHERE THE TREE IS NOW, NOT WHERE IT WAS -----------
        //
        // (user 2026-09-19: "it seems you are teleporting the chunks from
        //  the tree. the fellen tree chunks are very glitchy", then "the
        //  existing object TURNS INTO chunks".)
        //
        // A QUEUED PIECE IS BORN LATE AND CARRIES THE POSE THE TREE HAD
        // WHEN IT BROKE. That pose is several frames old by the time the
        // piece is built, and a tree that has just come down is still
        // settling -- rolling off its stump, dropping the last of its lean
        // -- so pieces built from it materialise where the trunk used to
        // be. That is the teleport.
        //
        // THE PARENT IS STILL HERE, so just ask it. It stands in for the
        // whole batch until the reveal (see revealShatter), which means the
        // authoritative answer to "where are these voxels" is live in the
        // solver rather than something to extrapolate towards. An earlier
        // version fast-forwarded the stored pose ballistically; that is a
        // guess, it applies gravity to a tree that is already resting on
        // the ground, and it cannot see a rotation at all.
        //
        // The stored pose is the fallback for the one case the parent
        // cannot answer: it was retired under us while the queue drained.
        Vec3 cp = c.pos, cl = c.lin, ca = c.ang;
        float cq[4] = {c.quat[0], c.quat[1], c.quat[2], c.quat[3]};
        if (shatterParent_ >= 0 && debris_[shatterParent_].live &&
            debris_[shatterParent_].bornMs == shatterParentBorn_) {
            const Debris &pd = debris_[shatterParent_];
            cp = pd.pos;
            for (int t = 0; t < 4; ++t) cq[t] = pd.quat[t];
            if (pd.phys >= 0) ph.velocityOf(pd.phys, &cl, &ca);
        }
        if (makeLooseBody(ph, use, std::move(c.vox), c.sx, c.sy, c.sz, c.off, cp, cq,
                          cl, ca, /*felled=*/false, /*scenery=*/false, c.takesAs,
                          c.tint, c.bornMs, nowMs, /*withWindow=*/false)) {
            Debris &nb = debris_[use];
            nb.matBase = c.matBase;   // the parent's colours -- see spawnDebris
            // EVERY PIECE IS LOOT, a mushroom cap's as much as a tree's --
            // see the end of the note on PendingChunk. It used to take its
            // parent's `scenery`, and the only parent left that had one was
            // the cap.
            nb.loot = true;
            nb.absorbR = kFellLootReachM;
            // ...AND IT COMES STRAIGHT TO YOU IF ITS PARENT SAID SO -- see
            // Debris::absorbNow. A separate question from whether it can be
            // picked up at all.
            nb.absorbNow = c.absorbNow;
            nb.wheat = c.wheat;   // (a wheat plant's pieces are wheat -- Debris::wheat)
            nb.asFoliage = c.asFoliage;
            nb.asString = c.asString;
            nb.lifeMs = kFelledLifeMs;
            nb.noBreak = true;   // see the copy in shatterFelled
            // ...AND IT IS NOT DRAWN YET -- see Debris::unseen. The tree it
            // came out of is still standing in for it.
            nb.unseen = true;
            // ...AND OUT OF THE SIMULATION WHILE IT WAITS.
            //
            // (user 2026-09-22: "it also shakes as whole tree right before
            //  breaking into chunks".)
            //
            // KINEMATIC ALONE WAS NOT ENOUGH AND WAS THE SHAKE. A
            // kinematic body does not fall -- which is all this needed --
            // but it still has shapes and still PUSHES what it overlaps.
            // Every piece is born exactly where the parent's own voxels
            // are, a handful per frame for the whole drain, so the tree
            // spent that whole time rolling around inside hundreds of
            // colliders it had just produced, being shoved out of each one
            // as it appeared. See Physics::setSimulated, which is the flag
            // that means what was wanted: pose kept, contacts none.
            //
            // BOTH, not one. The disable is what stops the shoving; the
            // kinematic flag is what the reveal clears to let go, and
            // leaving it set means a piece cannot start falling early even
            // if it is re-simulated by some path this does not know about.
            ph.setKinematic(nb.phys, true);
            ph.setSimulated(nb.phys, false);
            setDebrisInstance(use, nb.pos, nb.quat);   // which hides it
            shatterShown_.push_back(use);
        } else {
            // -- A PIECE THAT COULD NOT BE BUILT, AND SAID NOTHING ------
            //
            // (user 2026-09-22: "the trees are now dissapearing briefly
            //  again... the birch forest froze again, and then broke
            //  down".)
            //
            // THIS BRANCH DID NOT EXIST. makeLooseBody returns false four
            // different ways -- no voxels, no triangles, no structure, a
            // bad slot -- and every one of them dropped the piece on the
            // floor: the queue entry was erased, drainBuilt_ counted it,
            // and nothing was ever shown. A birch reported 120 pieces
            // drained and 61 revealed, and the missing 59 were the reason
            // the tree appeared to lose half of itself.
            ++drainLost_;
            // NOT c.vox -- it was std::move'd into the call above. The
            // DIMENSIONS are what identify the piece anyway.
            if (drainLost_ <= 6)
                std::printf("  drain    piece LOST: %d x %d x %d box, %d solid voxel(s)"
                            "  --  %s\n",
                            c.sx, c.sy, c.sz, looseVox_,
                            looseFail_ ? looseFail_ : "(no reason recorded)");
        }
        shatterQueue_.erase(shatterQueue_.begin());
        ++drainBuilt_;
        shatterProgressMs_ = nowMs;   // see kShatterGiveUpMs
        ++built;
    }
    if (built > 0) {
        const double ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - dq0).count();
        drainMs_ += ms;
        drainSlotMs_ += slotMs;
        drainFrames_ += 1;
        if (drainFrames_ == 1) drainFirstMs_ = ms, drainFirstN_ = built;   // see kDrainJudgeN
        if (ms > drainWorstMs_) drainWorstMs_ = ms;
    }
    // -- THE PIECES MAY BE READY EARLY; THE SWAP IS NOT -----------------
    //
    // See the trigger, which now starts the work kShatterLeadMs before the
    // five seconds are up. The tree still comes apart ON the five seconds:
    // a small tree finishes its drain long before then and waits, a big one
    // finishes just in time, and neither of them looks different from the
    // other any more. Without this the lead would simply make everything
    // break early, which is a different wrong answer.
    //
    // breakNow BODIES ARE EXEMPT -- a stump has no clock to wait for and is
    // sinking into the ground while it waits. See Debris::breakNow.
    // -- ...AND A TREE STILL GOING OVER WAITS FOR ITS IMPACT -----------
    // (user 2026-09-30: break when it hits the terrain, not on the 5 s
    //  clock) -- a tilting tree's pieces are held until tiltTick says it
    //  has met the ground (breakNow); kFellBreakMs is the backstop for one
    //  that somehow never does. Everything else keeps the clock.
    const bool parentTilting = shatterParent_ >= 0 && shatterParent_ < kDebrisInstances &&
                               debris_[shatterParent_].live && debris_[shatterParent_].tilt == 1 &&
                               nowMs - debris_[shatterParent_].bornMs < kFellBreakMs;
    // (ON JOLT a hinged tree has no clock: its pieces wait for it to hit or lie still -- breakNow, set in
    //  updateDebris off its own fall -- with kFellBreakMs the backstop. See the hinge in updateDebris.)
    const bool joltFell = shatterParent_ >= 0 && shatterParent_ < kDebrisInstances && ph.onJolt() &&
                          debris_[shatterParent_].live && debris_[shatterParent_].felled &&
                          debris_[shatterParent_].topples;
    // (...and a raw PhysX tree, 12-07: its pieces are built as it falls and held until it HITS -- breakNow -- 20 s at most)
    const bool rawFell = shatterParent_ >= 0 && shatterParent_ < kDebrisInstances && !ph.onJolt() && rawPhysics() &&
                         debris_[shatterParent_].live && debris_[shatterParent_].felled && debris_[shatterParent_].topples;
    const bool onTheClock =
        shatterParent_ >= 0 && shatterParent_ < kDebrisInstances &&
        debris_[shatterParent_].live && !debris_[shatterParent_].breakNow &&
        ((joltFell || rawFell) ? nowMs - debris_[shatterParent_].bornMs < kFellBreakMs
                  : (nowMs - debris_[shatterParent_].bornMs < kBreakAfterMs || parentTilting));
    if (shatterQueue_.empty() && shatterParent_ >= 0 && !onTheClock) {
        if (drainFrames_ > 0) {
            std::printf("  drain    %d piece(s) over %d frame(s)  %.1f ms total, "
                        "worst frame %.1f, %.2f ms each   (slot scan %.1f, "
                        "mesh %.1f  blas %.1f  upload %.1f  phys %.1f)\n",
                        drainBuilt_, drainFrames_, drainMs_, drainWorstMs_,
                        drainBuilt_ ? drainMs_ / drainBuilt_ : 0.0, drainSlotMs_,
                        bodyMeshMs_, bodyBlasMs_, bodyUploadMs_, bodyPhysMs_);
            std::printf("  drain    blas %d record(s):  acquire %.1f  update %.1f  "
                        "prebuild %.1f  resultbuf %.1f  ascreate %.1f\n",
                        blasRecordN_, blasAcquireMs_, blasUpdateMs_, blasPrebuildMs_,
                        blasResultMs_, blasCreateMs_);
            blasAcquireMs_ = blasUpdateMs_ = blasPrebuildMs_ = 0.0;
            blasResultMs_ = blasCreateMs_ = 0.0;
            blasRecordN_ = 0;
            std::printf("  drain    compaction spent %.1f ms while it ran%s\n",
                        prof_.drainMs - drainCompact0_,
                        std::getenv("V2_COMPACT_ALL") ? "   (V2_COMPACT_ALL)" : "");
            // WHERE A DRAIN'S DEVICE MEMORY GOES -- V2_POOL_STATS=1.
            // Kept because it is what found the megabyte floor: 222 slots
            // holding 226 MB in each of three pools, for pieces that need
            // eight kilobytes each. Off by default; the answer it gives is
            // a property of the pools, not of any one tree, so it does not
            // belong in the ordinary report.
            static const bool poolStats = [] {
                const char *e = std::getenv("V2_POOL_STATS");
                return e && *e && *e != '0';
            }();
            if (poolStats) {
                vertPool_.poolStats("verts", deviceDone_);
                idxPool_.poolStats("idx", deviceDone_);
                scratchPool_.poolStats("scratch", deviceDone_);
                rawPool_.poolStats("raw", deviceDone_);
            }
            std::fflush(stdout);
        }
        const bool report = drainFrames_ > 0;
        // HOW LATE THE SWAP WAS, against the five seconds the tree was
        // promised -- see kShatterLeadMs. This used to be the length of the
        // drain, which stopped being the interesting number when the drain
        // moved INTO the wait: what matters now is whether the tree came
        // apart on time, and zero is the answer to look for.
        const double stood =
            (shatterParent_ >= 0 && shatterParent_ < kDebrisInstances &&
             debris_[shatterParent_].live)
                ? std::max(0.0, (nowMs - debris_[shatterParent_].bornMs) - kBreakAfterMs)
                : (nowMs - drainWall0_);
        drainMs_ = drainSlotMs_ = drainWorstMs_ = 0.0;
        drainFrames_ = drainBuilt_ = drainLost_ = 0;
        bodyMeshMs_ = bodyBlasMs_ = bodyUploadMs_ = bodyPhysMs_ = 0.0;
        revealShatter(ph, nowMs);
        shatterHold_ = kShatterHoldFrames;
        static const bool watch = [] {
            const char *e = std::getenv("V2_REVEAL_WATCH");
            return e && *e && *e != '0';
        }();
        if (watch) revWatch_ = 8;
        // AFTER THE REVEAL, or it prints the previous batch's numbers --
        // which it did, and the 448 it showed belonged to the tree before
        // the stump.
        //
        // `stood` IS THE ONE THE PLAYER FEELS: how long the parent stood in
        // for its own pieces, in sim time. It is what the drain budget buys
        // and what the give-up must never be allowed to mistake for a stall
        // -- see kShatterGiveUpMs.
        if (report) {
            std::printf("  reveal   %d piece(s) let go on one frame: %.1f ms "
                        "(%d shared window(s), %.1f ms of it);  the swap was "
                        "%.0f ms LATE;  worst piece was %.2f m stale%s\n",
                        revealN_, revealMs_, revealWinN_, revealWinMs_, stood, revealSkewM_,
                        drainLost_ ? "  *** AND PIECES WERE LOST ***" : "");
            std::fflush(stdout);
        }
    }
}

void World::revealShatter(Physics &ph, double nowMs) {
    // -- THE PIECES FIRST, THE TREE NEXT FRAME ----------------------
    //
    // (user 2026-09-19: "when the tree breaks into chunks, right at the
    //  moment of transition. it dissapears. prevent that from happening.")
    //
    // THIS USED TO RETIRE THE PARENT HERE, one line above showing the
    // pieces. Both writes go into the same instance array and are uploaded
    // together, so in principle there is no frame with neither -- but the
    // TLAS is rebuilt from inside this function and the upload happens
    // after it returns, and that is a window the size of exactly the
    // artifact reported: one frame in which the tree is already gone and
    // its chunks are not yet in the structure.
    //
    // So the two are SEPARATED BY A FRAME instead, in the safe direction.
    // The pieces appear now; the parent is retired at the top of the next
    // drain. For that one frame the tree and its chunks are both drawn --
    // and they are the same voxels in the same places, because a chunk is
    // born exactly where its part of the tree was, so the overlap reads as
    // the tree rather than as a doubling.
    //
    // OVERLAP IS CHEAP AND A GAP IS NOT. A frame of the tree twice is
    // invisible; a frame of nothing is the thing being complained about.
    const auto rv0 = std::chrono::steady_clock::now();
    const int shown = int(shatterShown_.size());
    // (the last reveal's parent still on its hold: it keeps the frames it had left, in retireLater_ -- never dropped)
    if (shatterRetire_ >= 0) {
        retireLater_.push_back({shatterRetire_, shatterRetireBorn_, std::max(1, shatterHold_)});
        std::printf("  shatter  a second reveal inside the last one's hold -- the earlier tree (slot %d) is retired on its own "
                    "clock\n", shatterRetire_);
        std::fflush(stdout);
        shatterRetire_ = -1;
    }
    shatterRetire_ = shatterParent_;
    shatterRetireBorn_ = shatterParentBorn_;
    shatterParent_ = -1;
    // THE WHOLE SET LET GO ON ONE FRAME. Until here every piece has been
    // kinematic and exactly where the tree's voxels were; this is the
    // moment the tree becomes the chunks, and nothing has moved before it.
    Vec3 plin{0, 0, 0}, pang{0, 0, 0}, pcom{0, 0, 0};
    bool spin = false;
    const int par = shatterRetire_;   // the tree is still standing in
    // -- WHERE THE TREE IS *NOW*, NOT WHERE EACH PIECE WAS BORN ---------
    //
    // (user 2026-09-22: "it looks like the tree goes back in time and then
    //  breaks".)
    //
    // THE PIECES ARE STALE AND THAT IS UNAVOIDABLE. They are built a few
    // per frame across the whole drain and frozen as they are made, so the
    // first of them holds a pose forty frames older than the last. Nothing
    // is wrong with any one of them; what is wrong is that they are not all
    // from the SAME MOMENT, and the moment they should all be from is this
    // one -- the frame the substitution actually happens on.
    //
    // So the parent's pose is taken here, once, and every piece is placed
    // against it from its own parent-local centre. The tree stops jumping
    // because the chunks are now exactly where the tree is, which is what
    // the overlap frame was always claiming.
    Vec3 ppos{0, 0, 0};
    float pquat[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    bool haveParent = false;
    if (par >= 0 && par < kDebrisInstances && debris_[par].live && debris_[par].phys >= 0) {
        ph.velocityOf(debris_[par].phys, &plin, &pang);
        // (Jolt: the swing it had before the ground stopped it -- see gCarrySlot)
        if (ph.onJolt() && gCarrySlot == par && gCarryBorn == debris_[par].bornMs && gCarrySpeed > 0.05f) {
            plin = gCarryLin, pang = gCarryAng;
            std::printf("  reveal   JOLT: the pieces carry the tree's swing, %.2f rad/s, %.1f m/s%c", double(gCarrySpeed),
                        double(std::sqrt(plin.x * plin.x + plin.y * plin.y + plin.z * plin.z)), 10);
            gCarrySlot = -1;
        }
        // (OFF 12-07, the same morning: it drove the pieces into the ground at once -- "that tree just froze at the end again";
        //  a raw tree now breaks once it has come to rest from its hit -- world_debris' byHit. Kept for an A/B)
        // (PhysX, V2_RAW_PHYSICS: broken ON IMPACT -- its hit under 0.6 s ago -- the pieces carry its fastest fall, not
        //  the spin the blow put into the whole pole -- see gRawCarryBorn)
        // (...OFF 2026-12-08 -- user, v2_edit_032: "the tree stuttered before breaking into chunks" + "the chunks still dont
        //  seem to be obeying the same laws of gravity as the felled tree": a 32 m tree came down crown first, the ground
        //  stopped it to 0.11 rad/s, and its 892 pieces were handed the 1.86 rad/s it had the step BEFORE -- the butt's
        //  pieces thrown ~30-40 m/s up into the sky in a chain. Energy the tree no longer had: not raw. Now every piece
        //  leaves with the body's own motion at the break, as the solver has it -- kRawCarryPreHit brings the old way back)
        constexpr bool kRawCarryPreHit = false;
        {
            const Debris &pd = debris_[par];
            if (kRawCarryPreHit && !ph.onJolt() && rawPhysics() && pd.felled && pd.topples && gRawCarryBorn[par] == pd.bornMs &&
                pd.hitT0 > -1e8 && nowMs - pd.hitT0 < 250.0) {
                gRawCarryLin[par] = gRawPrevLin[par], gRawCarryAng[par] = gRawPrevAng[par];   // (12-07: the step before the hit, not the fastest)
                gRawCarrySp[par] = std::sqrt(gRawPrevLin[par].x * gRawPrevLin[par].x + gRawPrevLin[par].y * gRawPrevLin[par].y +
                                             gRawPrevLin[par].z * gRawPrevLin[par].z);
                std::printf("  reveal   RAW: the pieces carry the fall it hit with, %.1f m/s %.2f rad/s (not the %.1f m/s %.2f rad/s after the blow)%c",
                            double(gRawCarrySp[par]),
                            double(std::sqrt(gRawCarryAng[par].x * gRawCarryAng[par].x + gRawCarryAng[par].y * gRawCarryAng[par].y +
                                             gRawCarryAng[par].z * gRawCarryAng[par].z)),
                            double(std::sqrt(plin.x * plin.x + plin.y * plin.y + plin.z * plin.z)),
                            double(std::sqrt(pang.x * pang.x + pang.y * pang.y + pang.z * pang.z)), 10);
                plin = gRawCarryLin[par], pang = gRawCarryAng[par];
            }
        }
        if (ph.onJolt() && debris_[par].felled && debris_[par].topples) gGlueNext = true;   // (its pieces go glued)
        spin = ph.centreOfMass(debris_[par].phys, &pcom);
        // A TREE HELD AT ITS IMPACT IS KINEMATIC, so the solver reports it
        // still: its pieces take kImpactCarry of the swing it struck with,
        // about the same hinge -- they crumble on through the impact
        // instead of stopping dead and then dropping (see tiltTick).
        // -- A MOVING TREE STOPS ON THE FRAME ITS PIECES REPLACE IT --------
        // Its pieces are let go 64 a frame, held where they were shown
        // until then; a parent still falling for its hold frames would
        // draw a second tree beside them. So it is stopped here, at the
        // swap -- not before, which froze trees in the air while their
        // pieces were made -- and the pieces carry its real motion.
        const float mv2 = plin.x * plin.x + plin.y * plin.y + plin.z * plin.z +
                          pang.x * pang.x + pang.y * pang.y + pang.z * pang.z;
        if (mv2 > 1e-4f && rawPhysics() && !ph.onJolt() && spin) {
            // (raw: out of the solver and carried on its path for the hold -- see gHoldSlot)
            ph.setSimulated(debris_[par].phys, false);
            gHoldSlot = par, gHoldBorn = debris_[par].bornMs, gHoldMs = nowMs;
            gHoldLin = plin, gHoldAng = pang, gHoldCom = pcom;
        } else if (mv2 > 1e-4f) {
            ph.stopBody(debris_[par].phys);
            ph.setKinematic(debris_[par].phys, true);
        }
        // THE POSE THE TREE IS DRAWN AT THIS FRAME -- the solver has
        // already stepped, and d.pos is last frame's. Placing the pieces
        // against that put them a step behind the tree they overlap.
        if (!ph.poseOf(debris_[par].phys, &ppos, pquat)) {
            ppos = debris_[par].pos;
            for (int t = 0; t < 4; ++t) pquat[t] = debris_[par].quat[t];
        }
        haveParent = true;
    }
    float prot[9];
    quatMat3(pquat, prot);
    revealSkewM_ = 0.0f;   // per reveal, not per session
    // WAS IT ACTUALLY DOING ANYTHING -- see the sleep note in the loop.
    // Both speeds, because a trunk can be turning on the spot without its
    // centre of mass going anywhere.
    const float lin2 = plin.x * plin.x + plin.y * plin.y + plin.z * plin.z;
    const float ang2 = pang.x * pang.x + pang.y * pang.y + pang.z * pang.z;
    const bool atRest = lin2 < kShatterRestLin * kShatterRestLin &&
                        ang2 < kShatterRestAng * kShatterRestAng;
    const size_t wakeFrom = wake_.size();   // this reveal's entries -- see the sort below
    for (int slot : shatterShown_) {
        if (slot < 0 || slot >= kDebrisInstances) continue;
        Debris &nb = debris_[slot];
        if (!nb.live || !nb.unseen) continue;
        nb.unseen = false;
        if (par >= 0 && par < kDebrisInstances)   // (a watched tree's pieces carry its thud -- thudWatchTick)
            for (ThudWatch &tw : thudWatch_)
                if (tw.slot == par && tw.born == debris_[par].bornMs) tw.pieces.push_back(slot);
        // -- MOVED TO WHERE IT BELONGS ON *THIS* FRAME ------------------
        //
        // See the note above. The body is still out of the simulation here,
        // which is why this is placeAt (a teleport) and not setPose (a
        // kinematic target the solver would interpolate towards, and that a
        // disabled actor never receives at all).
        if (haveParent) {
            const Vec3 was = nb.pos;
            const Vec3 &m = nb.bornLocal;
            nb.pos = Vec3{ppos.x + prot[0] * m.x + prot[1] * m.y + prot[2] * m.z,
                          ppos.y + prot[3] * m.x + prot[4] * m.y + prot[5] * m.z,
                          ppos.z + prot[6] * m.x + prot[7] * m.y + prot[8] * m.z};
            for (int t = 0; t < 4; ++t) nb.quat[t] = pquat[t];
            ph.placeAt(nb.phys, nb.pos, nb.quat);
            // HOW STALE IT WAS. This distance is the artifact itself: it is
            // how far the piece had drifted from the tree between being
            // built and being shown, and before the re-place it was what
            // you SAW -- the tree apparently jumping back to an older pose.
            // Reported below so a regression here is a number and not a
            // video.
            const float dx = nb.pos.x - was.x, dy = nb.pos.y - was.y,
                        dz = nb.pos.z - was.z;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > revealSkewM_ * revealSkewM_) revealSkewM_ = sqrtf(d2);
        }
        // Dynamic again, carrying whatever the tree was doing -- a trunk
        // still rolling hands its motion to every piece of itself.
        // -- EACH PIECE'S SHARE OF WHAT THE TREE WAS DOING -------------
        //
        // WORKED OUT BEFORE THE STAGGER BELOW, because a piece that waits
        // its turn has to take this with it: setVelocity on a body that is
        // still kinematic does nothing, so applying it here and waking the
        // body three frames later would hand it exactly zero.
        // -- ...BUT A STILL TREE DOES NOT GET A SYNTHESISED KICK -------
        //
        // v = v_cm + w x r is the right hand-over for a body that is
        // MOVING. At rest it is a trap: "at rest" means under
        // kShatterRestAng, which is 0.10 rad/s, and r reaches twelve metres
        // at the crown of an oak -- so a tree that is visibly doing nothing
        // was handing its outermost pieces 1.2 m/s. Four hundred of them,
        // all outward, all at once.
        //
        // MEASURED, and it is not subtle: a dozen consecutive
        // "PHYSICS STEP 20-30 ms with 448 live bodies" several seconds
        // AFTER the break, which is a pile that was kicked apart and could
        // not settle. The centre-of-mass velocity is still handed over --
        // it is under 0.25 m/s by definition here -- and so is the spin.
        // What is dropped is the lever arm, which at rest is amplifying
        // noise.
        Vec3 v = plin;
        if (spin && !atRest) {
            Vec3 pc{0.0f, 0.0f, 0.0f};
            if (!ph.centreOfMass(nb.phys, &pc)) pc = nb.pos;
            const Vec3 r{pc.x - pcom.x, pc.y - pcom.y, pc.z - pcom.z};
            v = Vec3{plin.x + pang.y * r.z - pang.z * r.y,
                     plin.y + pang.z * r.x - pang.x * r.z,
                     plin.z + pang.x * r.y - pang.y * r.x};
        }
        // -- A STILL TREE LETS ITS PIECES GO A FEW AT A TIME ----------
        //
        // (user 2026-09-22: "its still freezing as well before it turns
        //  into chunks".)
        //
        // MEASURED: the frame every piece goes dynamic costs 21 ms in the
        // SOLVER alone, with 449 live bodies. They are born overlapping --
        // the colliders are 0.4 m cells around 1 m pieces -- so waking all
        // of them at once hands PhysX a dense contact pile to resolve in
        // one step.
        //
        // THE VISUAL REVEAL STAYS ATOMIC, which is the part that must not
        // change: every piece is shown on this frame, all of them, because
        // the tree is being substituted and a substitution that arrives in
        // instalments is the "grows from a tiny point" this whole
        // arrangement exists to prevent. What is staggered is only when
        // each piece starts to FALL -- and they are all standing exactly
        // where the tree's voxels were, so a piece that waits two frames
        // has not moved from where it is drawn.
        //
        // ONLY WHEN THE TREE WAS STILL. If it was rolling, every piece has
        // somewhere to be on this frame and a stagger would show as the
        // crown hanging while the bole goes -- see the momentum hand-over
        // below, which is the case this must not touch.
        // -- SHOWN NOW, SIMULATED OVER THE NEXT FEW FRAMES -------------
        //
        // (user 2026-09-22: "the tree should just smoothly transition into
        //  chunks".)
        //
        // BOTH CASES GO THROUGH THE QUEUE NOW, moving tree or still one.
        // Taking 448 actors out of eDISABLE_SIMULATION on a single frame
        // costs a 23.1 ms solver step -- measured, with the loud-step
        // warning -- because the broadphase has to take all of them at
        // once. That is a visible stutter at exactly the moment this whole
        // arrangement exists to make invisible.
        //
        // THE VISUAL SWAP IS STILL ATOMIC. Every piece is drawn on THIS
        // frame; what is spread is only when each one starts being solved.
        // A piece is born exactly where the tree's voxels were, so one that
        // waits two frames has not moved from where it is drawn -- and it
        // carries its share of the tree's velocity with it, so when it does
        // start it starts from the right speed rather than from nothing.
        //
        // EVEN FOR A MOVING TREE. Two frames at a metre a second is three
        // centimetres; a third of a voxel, against a body the size of a
        // tree. The alternative is the stutter above.
        wake_.push_back(Waking{slot, nb.bornMs, v, pang, atRest});
        // -- AND IF THE TREE WAS NOT MOVING, THEY MAY SLEEP AT ONCE ----
        //
        // (user 2026-09-22: "right before it breaks into chunks, it
        //  freezes for a second".)
        //
        // A PIECE IS BORN UNSLEEPABLE ON PURPOSE -- see Physics::allowSleep
        // -- and updateDebris only lifts that after kDebrisSettleMs, which
        // is TWO SECONDS. That rule was written for a chip you might walk
        // into mid-wobble, and for one chip it costs nothing. For a felled
        // oak it means 448 bodies, every one of them born overlapping its
        // neighbours because the colliders are 0.4 m cells around 1 m
        // pieces, held awake in a contact pile for two seconds. That is the
        // freeze, and the solver step that measures 20 ms is one frame of
        // it.
        //
        // A TREE THAT HAS LAIN STILL FOR FIVE SECONDS HAS NOTHING TO DO.
        // Its pieces are already where they are going to be, so they can be
        // allowed to sleep the moment they stop moving rather than two
        // seconds later. They still WAKE on contact -- walking into one, or
        // landing on it, behaves exactly as before -- which is the same
        // argument allowSleep's own note makes.
        //
        // AND IF IT WAS STILL MOVING THEY STAY AWAKE, which is the other
        // half of the ask above: a rolling trunk hands its momentum to its
        // pieces, and a piece that fell asleep holding it would simply stop
        // in mid-air.
        if (atRest) nb.sleepy = true;   // the threshold is set on waking
        // -- ITS "LAST FRAME" IS THE TREE'S -- see SlotXf. A piece was
        //    hidden last frame, so it has no motion of its own to report;
        //    but it IS the tree, and the tree was drawn last frame. Carrying
        //    the tree's last pose onto the piece -- rigidly, through the
        //    tree's pose now -- gives the swap frame the same motion the
        //    tree had, instead of a frame where 896 pieces claim to have
        //    stood still (or, in a recycled slot, to have jumped from
        //    wherever the last occupant was).
        if (haveParent && debrisDrawnXf_[size_t(par)].valid) {
            const SlotXf &pw = debrisDrawnXf_[size_t(par)];
            const Vec3 &po = debris_[par].originOff;
            const float tpn[3] = {ppos.x + prot[0] * po.x + prot[1] * po.y + prot[2] * po.z,
                                  ppos.y + prot[3] * po.x + prot[4] * po.y + prot[5] * po.z,
                                  ppos.z + prot[6] * po.x + prot[7] * po.y + prot[8] * po.z};
            float xr[9];
            quatMat3(nb.quat, xr);
            const Vec3 &xo = nb.originOff;
            const float tx[3] = {nb.pos.x + xr[0] * xo.x + xr[1] * xo.y + xr[2] * xo.z,
                                 nb.pos.y + xr[3] * xo.x + xr[4] * xo.y + xr[5] * xo.z,
                                 nb.pos.z + xr[6] * xo.x + xr[7] * xo.y + xr[8] * xo.z};
            // D = (tree then) * (tree now)^T; the piece then is D * piece now
            // for its rotation, and D * (t - tree now) + tree then for its
            // origin.
            float dm[9];
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c)
                    dm[r * 3 + c] = pw.m[r * 3 + 0] * prot[c * 3 + 0] +
                                    pw.m[r * 3 + 1] * prot[c * 3 + 1] +
                                    pw.m[r * 3 + 2] * prot[c * 3 + 2];
            SlotXf &sw = debrisDrawnXf_[size_t(slot)];
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c)
                    sw.m[r * 3 + c] = dm[r * 3 + 0] * xr[0 * 3 + c] +
                                      dm[r * 3 + 1] * xr[1 * 3 + c] +
                                      dm[r * 3 + 2] * xr[2 * 3 + c];
                sw.t[r] = dm[r * 3 + 0] * (tx[0] - tpn[0]) + dm[r * 3 + 1] * (tx[1] - tpn[1]) +
                          dm[r * 3 + 2] * (tx[2] - tpn[2]) + pw.t[r];
            }
            sw.valid = true;
        }
        setDebrisInstance(slot, nb.pos, nb.quat);
        revealed_.push_back(slot);
    }
    // -- THE CROWN COMES DOWN FIRST -------------------------------------
    // The queue is woken from the back, 64 a frame, so this reveal's
    // entries are ordered low to high: the highest pieces -- the ones
    // that have somewhere to fall -- go first and the trunk lying on the
    // ground last, which reads as the tree settling onto its own wreck
    // rather than bits dropping out of it at random (user 2026-09-30:
    // "just smooth that transition out a bit").
    if (wake_.size() > wakeFrom + 1)
        std::sort(wake_.begin() + std::ptrdiff_t(wakeFrom), wake_.end(),
                  [this](const Waking &a, const Waking &b) {
                      return debris_[a.slot].pos.y < debris_[b.slot].pos.y;
                  });
    shatterShown_.clear();
    // -- ...AND THE SOLID WORLD UNDER THEM: A FEW WINDOWS, SHARED ---------
    //
    // (user 2026-09-22: "the trees are flickering when the player chops
    //  them down. the cherry and oak trees are significantly delayed ...
    //  all the trees should mimic the pine tree chunk mechanics".)
    //
    // ONE WINDOW PER PIECE WAS THE DELAY -- see shareWindow for the
    // measurement. A window is a static actor and every static collides
    // with every dynamic, so a pile of pieces each carrying its own copy of
    // the same ground met that ground once per copy it overlapped.
    //
    // SO THE PIECES SHARE, ONE WINDOW PER kWinShareCellM CELL OF WHERE THEY
    // ARE NOW -- built here, after the re-place above, not at each piece's
    // stale birth pose (see makeLooseBody). Every piece still has the same
    // world under it that its own window gave it; it is simply given once.
    // `sharesWin` keeps it that way for the piece's whole life: one that
    // rolls out of its window joins another rather than cutting its own.
    const auto rw0 = std::chrono::steady_clock::now();
    const int built0 = winSharedBuilt_;
    for (int slot : revealed_) {
        Debris &nb = debris_[slot];
        nb.sharesWin = true;
        // NOTHING SOLID NEAR: no window, and updateDebris' ordinary
        // re-centre takes over for this piece as it would for a chip.
        shareWindow(ph, slot, nowMs, /*mayBuild=*/true);
    }
    revealWinN_ = winSharedBuilt_ - built0;
    revealed_.clear();
    revealWinMs_ = std::chrono::duration<double, std::milli>(
                       std::chrono::steady_clock::now() - rw0).count();
    // -- NO TOP-LEVEL REBUILD HERE. A PIECE APPEARING IS A REFIT --------
    //
    // (user 2026-09-22: "I still say it dissapear very quickly and come
    //  back", after the simulation side was shown gapless twice: counted
    //  per frame with V2_REVEAL_WATCH, the drawable total never dips.)
    //
    // rebuildTlas DOES NOT REBUILD FROM THE DEBRIS -- it writes the WHOLE
    // debris band back to mask 0 with a placeholder structure and sets
    // debrisDirty_, trusting a later pass to re-publish every live piece.
    // That is correct when the instance layout has actually changed, and
    // on this frame it has not: the band is reserved whole at start-up
    // precisely so that showing or hiding a piece is a mask write and a
    // refit. Its own note says so -- "A SLOT THAT ALWAYS EXISTS IS A
    // REFIT".
    //
    // SO THE REBUILD WAS DOING TWO THINGS AND ONLY WANTED ONE. It blanked
    // every piece of debris in the world -- not just this tree's -- and
    // leaned on the re-publish to put them back inside the same frame.
    // Anything that reads the structure between the two sees a world with
    // no debris in it at all, which is a flicker of exactly the shape
    // being reported and one that no counter on this side can see.
    //
    // setDebrisInstance has already written each piece's transform, mask
    // and structure address into the instance array; the frame's ordinary
    // flush uploads them and refitTlas picks them up. Changing an
    // instance's acceleration structure on a refit is allowed, which is
    // what the band was built to rely on.
    revealTlasMs_ = 0.0;
    revealMs_ = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - rv0).count();
    revealN_ = shown;
}

void World::lyingWholeWatch(double nowMs) {
    if (nowMs - lyingWatchMs_ < 2000.0) return;   // (every two seconds is plenty: it only reports)
    lyingWatchMs_ = nowMs;
    for (int i = 0; i < kDebrisInstances; ++i) {
        const Debris &d = debris_[i];
        if (!d.live || !d.felled || d.loot || d.unseen || d.absorbing) continue;
        if (nowMs - d.bornMs < kBreakAfterMs + 15000.0) continue;
        bool said = false;
        for (const auto &w : lyingWarned_) said = said || (w.first == i && w.second == d.bornMs);
        if (said) continue;
        lyingWarned_.push_back({i, d.bornMs});
        if (lyingWarned_.size() > 256) lyingWarned_.erase(lyingWarned_.begin());
        std::printf("  shatter  WARNING: a felled body lies WHOLE %.0f s after it fell -- slot %d, %d voxels at local (%.1f, %.1f, %.1f)"
                    "%s%s%s, tilt %d, parent %d retiring %d, %zu retiring later\n",
                    (nowMs - d.bornMs) * 0.001, i, d.voxels, double(d.pos.x), double(d.pos.y), double(d.pos.z),
                    d.noBreak ? ", noBreak" : "", i == shatterParent_ ? ", PARENT" : "", i == shatterRetire_ ? ", RETIRING" : "",
                    d.tilt, shatterParent_, shatterRetire_, retireLater_.size());
        std::fflush(stdout);
    }
}

void World::cancelShatter(Physics &ph) {
    if (shatterParent_ < 0) return;
    shatterQueue_.clear();
    for (int slot : shatterShown_)
        if (slot >= 0 && slot < kDebrisInstances && debris_[slot].live &&
            debris_[slot].unseen)
            retireDebris(ph, slot);
    shatterShown_.clear();
    if (shatterParent_ < kDebrisInstances && debris_[shatterParent_].live &&
        debris_[shatterParent_].bornMs == shatterParentBorn_)
        debris_[shatterParent_].noBreak = false;   // ask again, with the new voxels
    drainFrames_ = drainBuilt_ = drainLost_ = 0;
    drainMs_ = drainSlotMs_ = drainWorstMs_ = 0.0;
    // A PARTITION STILL RUNNING HOLDS THE LATCH until it lands, and is then
    // dropped -- see pumpShatter. Releasing it now would let the retry
    // submit a second job behind it, and the first result to come back
    // would be taken for the second.
    if (shatterJobLive_) shatterDiscard_ = true;
    else shatterParent_ = -1;
    std::printf("  shatter  CANCELLED -- the trunk was chopped while its pieces were "
                "being made; starting again from its voxels as they are now\n");
    std::fflush(stdout);
}

int World::shatterFelled(Physics &ph, int slot, double nowMs, int chunkVox) {
    if (slot < 0 || slot >= kDebrisInstances) return 0;
    // ONE TREE COMES APART AT A TIME. The queue is one list and the reveal
    // is one moment, so a second tree breaking mid-drain would be revealed
    // with the first one's pieces and would retire the wrong parent. The
    // caller asks every frame, so this is a wait of a few frames, not a
    // refusal -- the same contract `room` below has.
    //
    // AND THE JOB COUNTS AS A BATCH. shatterParent_ is set here, at the
    // SUBMIT, rather than when the cuts come back -- so the second tree is
    // refused for the whole time the worker is running and not just for the
    // drain behind it.
    if (shatterParent_ >= 0) return 0;
    Debris &d = debris_[slot];
    if (!d.live || d.absorbing || d.vox.empty()) return 0;
    const int nx = d.vsx, ny = d.vsy, nz = d.vsz;
    if (nx <= 0 || ny <= 0 || nz <= 0) { d.noBreak = true; return 0; }
    if (d.vox.size() != size_t(nx) * size_t(ny) * size_t(nz)) { d.noBreak = true; return 0; }
    // HOW MANY PIECES THERE IS ROOM FOR, DECIDED BEFORE ANY WORK -- v1's
    // own ordering note, and it matters more now than it did: a refused
    // break used to throw away a bbox scan and a sort, and would now throw
    // away a thread's worth of partition. It needs no count, only the
    // table, so it is the one question that can still be asked here.
    // THE BODY'S OWN TARGET WINS -- see Debris::chunkVox. The argument is
    // the caller's default (the wheat passes its own); the field is set
    // only where two bodies out of one object have to come apart the same
    // way, which today is a felled tree and its stump.
    if (d.chunkVox > 0) chunkVox = d.chunkVox;

    // -- A FULL TABLE MAY NOT HOLD A TREE PAST ITS FIVE SECONDS ----------
    //
    // (user 2026-09-22: "every tree/object that breaks off the terrain is
    //  subject to a 5 second timer before it breaks into chunks".)
    //
    // An oak or a cherry takes 896 of the table's 1024 slots and keeps
    // them for kFelledLifeMs. The next big tree inside that minute got the
    // 118 that were left, and the one after that got NOTHING: `room < 2`
    // refused it, and it lay there whole until a minute-old piece expired.
    // That is a delay of up to sixty seconds, on exactly the woods with
    // trees big enough to fill the table.
    //
    // So the oldest settled pieces of earlier trees make way -- only as
    // many as this body wants, and only ones past kFellReclaimAgeMs, which
    // were going to vanish at kFelledLifeMs anyway. See reclaimLoot.
    {
        // `voxels` on a felled trunk is its BOX, not its wood -- so the
        // solid count is taken, and only when the table is actually short:
        // a pine wants 218 slots, not the 896 its box would ask for.
        const int free0 = debrisFree();
        if (free0 - kFellSlotsKeep < kFellSlotsShare) {
            int solid = 0;
            if (d.voxIx && d.voxIxOf == d.vox.data()) {
                for (const uint32_t vi : *d.voxIx)
                    if (d.vox[vi] != mat::AIR) ++solid;
            } else
                for (uint8_t v : d.vox)
                    if (v != mat::AIR) ++solid;
            const int want = mini(kFellSlotsShare, maxi(2, solid / maxi(1, chunkVox)));
            const int short_ = want + kFellSlotsKeep - free0;
            if (short_ > 0) reclaimLoot(ph, short_, nowMs, slot);
        }
    }
    const int room = mini(debrisFree() - kFellSlotsKeep, kFellSlotsShare);
    if (room < 2) return 0;   // no room yet: the caller asks again

    ShatterJob j;
    if (d.voxIx && d.voxIxOf == d.vox.data()) {
        j.ix = d.voxIx;        // the wood and its bytes -- see ShatterJob::ix
        j.mats.resize(d.voxIx->size());
        for (size_t k = 0; k < d.voxIx->size(); ++k) j.mats[k] = d.vox[(*d.voxIx)[k]];
    } else
        j.vox = d.vox;         // the copy -- see the note above
    j.nx = nx; j.ny = ny; j.nz = nz;
    j.room = room;
    j.chunkVox = chunkVox;
    // WHAT THE NEW BODIES INHERIT, read BEFORE the old one is retired,
    // because retiring it clears all of it -- breakDebris' own note, and
    // the same trap. It used to be read at the cut, which was still on this
    // frame; it is read at the submit now, which is the same instant.
    j.pos = d.pos;
    j.oOff = d.originOff;
    j.takesAs = d.takesAs;
    j.matBase = d.matBase;
    j.absorbNow = d.absorbNow;
    j.wheat = d.wheat;
    j.asFoliage = d.asFoliage;
    j.asString = d.asString;
    j.tint = d.tint;
    for (int k = 0; k < 4; ++k) j.quat[k] = d.quat[k];
    if (d.phys >= 0) ph.velocityOf(d.phys, &j.lin, &j.ang);
    // THE FOLIAGE BIT, AS A TABLE. The worker cannot hold a reference to
    // `palette` -- it is a live object that adopts colours as models load
    // -- and isFoliage is a 256-entry byte lookup, so a snapshot is exact
    // rather than an approximation of it.
    for (int q = 0; q < 256; ++q) j.foliage[q] = palette.isFoliage(uint8_t(q));
    j.slot = slot;
    j.parentBorn = d.bornMs;
    j.bornMs = nowMs;

    // NOTHING MAY TOUCH THIS BODY UNTIL THE CUTS COME BACK. `noBreak` stops
    // the caller -- which asks every frame of every felled wooden body --
    // walking straight back in and partitioning the same tree behind its
    // own job, exactly as it stopped it partitioning behind its own queue.
    d.noBreak = true;
    shatterParent_ = slot;
    shatterParentBorn_ = d.bornMs;
    shatterShown_.clear();
    shatterJobLive_ = true;
    shatterJobT0_ = nowMs;
    // THE STALL CLOCK STARTS HERE -- see kShatterGiveUpMs. The partition
    // itself counts as progress: nothing can be built while it runs, and
    // shatterJobLive_ already holds the drain off until it lands.
    shatterProgressMs_ = nowMs;
    shatterer_.submit(std::move(j));
    return 1;   // accepted, not finished: see pumpShatter
}

void World::pumpShatter(Physics &ph, double nowMs) {
    (void)ph;
    ShatterDone done;
    if (!shatterer_.take(&done)) return;
    shatterJobLive_ = false;
    // CANCELLED WHILE IT RAN -- see cancelShatter. The parent's noBreak is
    // already lifted, so the trigger submits a fresh partition next frame.
    if (shatterDiscard_) {
        shatterDiscard_ = false;
        shatterParent_ = -1;
        return;
    }
    const double wall = nowMs - shatterJobT0_;

    Debris *p = nullptr;
    if (done.slot >= 0 && done.slot < kDebrisInstances && debris_[done.slot].live &&
        debris_[done.slot].bornMs == done.parentBorn)
        p = &debris_[done.slot];

    // A PARTITION OF A BODY THAT IS NO LONGER THERE. It was absorbed, or
    // chopped into new bodies, while the worker ran -- the birthday check
    // is the same one the reveal carries and for the same reason. The cuts
    // are dropped and the latch is cleared, or nothing in the world can
    // ever break again.
    if (!p) {
        if (shatterParent_ == done.slot) shatterParent_ = -1;
        return;
    }
    // A REFUSAL THAT WILL NOT CHANGE -- see Debris::noBreak. `noBreak` is
    // already set from the submit, so this only has to release the latch.
    // ONE PIECE IS ENOUGH FOR A FELLED BODY -- see the note where
    // shatterWork hands a single lump back -- AND FOR A CUT PLANT, which
    // is a felled body in every way but the flag's other meanings (see
    // spawnCutPlant). --fell-test on a desert shrub: the first blow nicked
    // off a 3-voxel twig, which lay there as scenery for half an hour.
    const bool cutPlant = p->scenery && p->severed;
    if (done.noBreak || done.cuts.empty() ||
        (done.cuts.size() < 2 && !p->felled && !cutPlant)) {
        // ...AND ONE THAT CANNOT BE PARTITIONED AT ALL (a lone voxel) IS
        // ITS OWN PIECE: loot, as its chunks would have been.
        if (cutPlant) {
            p->scenery = false;
            p->loot = true;
            p->absorbR = kFellLootReachM;
        }
        shatterParent_ = -1;
        return;
    }

    {
        const std::vector<ShatterCut> &cuts = done.cuts;
        // The block below is the report as it was written, and it was
        // written against the local struct this function used to declare.
        using Cut = ShatterCut;
        const int span = done.span, cap = done.cap, woodSpan = done.woodSpan;
        // -- ARE THEY ACTUALLY THE SAME SIZE ------------------------------
        //
        // (user 2026-09-20: "make sure all of the chunks ... are consistently
        //  the same size. for example the wooden trunk of the tree is still
        //  too long".)
        //
        // The average cannot answer that: 160 pieces averaging 228 voxels is
        // the same number whether they are all 228 or one of them is 4513. So
        // the SPREAD is reported -- biggest, smallest, and the longest edge any
        // piece has against the span the flood was trying to hold. The trunk
        // shows up in the last one, and the numbers are what said that bounding
        // the flood harder was not the answer: see the note over the leftover
        // pass, and kFellSlotsShare, which is what really sets the size.
        {
            int nlo = cuts[0].n, nhi = cuts[0].n, worst = 0;
            // SPLIT, because the ask was about the TRUNK and a single worst
            // edge over every piece is dominated by whichever kind is bigger.
            int worstWood = 0, worstLeaf = 0, nWood = 0;
            // -- AND THE WOOD'S OWN DISTRIBUTION -----------------------------
            //
            // (user 2026-09-21: "the trunk of the wood is still too long and
            //  needs to be broken into smaller chunks, everything else is
            //  fine".)
            //
            // ONE WORST EDGE CANNOT SAY WHETHER THE BOLE IS THE PROBLEM. If the
            // typical wood piece is 20 voxels and a single island-fed one is 60,
            // the lever is the island rule; if the MEDIAN is 40, it is the cap,
            // and the cap is set by how many seeds the wood gets. These two
            // lines are what tells those apart.
            std::vector<int> we, le;
            long woodVox = 0, leafVox = 0;
            for (const Cut &c : cuts) {
                const int ce = maxi(c.sx, maxi(c.sy, c.sz));
                if (c.wood) { we.push_back(ce); woodVox += c.n; }
                else { le.push_back(ce); leafVox += c.n; }
            }
            std::sort(we.begin(), we.end());
            std::sort(le.begin(), le.end());
            for (const Cut &c : cuts) {
                nlo = mini(nlo, c.n);
                nhi = maxi(nhi, c.n);
                const int e = maxi(c.sx, maxi(c.sy, c.sz));
                worst = maxi(worst, e);
                if (c.wood) { worstWood = maxi(worstWood, e); ++nWood; }
                else worstLeaf = maxi(worstLeaf, e);
            }
            // -- ...AND WHAT THE MIDDLE OF THE DISTRIBUTION LOOKS LIKE -----
            //
            // (user 2026-09-20: "I want you to double check that all the peices
            //  are consistent".)
            //
            // MIN AND MAX ARE TWO PIECES OUT OF TWO HUNDRED and they are the
            // two least representative ones there are: a single 4,700-voxel
            // outlier makes a set that is otherwise uniform read as a 7x
            // spread. The quartiles and the median say whether the BULK is
            // even, which is what the question is actually about, and `cap` is
            // what the seeded flood was aiming every piece at -- so p90/cap is
            // the honest measure of how far the leftover pass pushed things.
            std::vector<int> sz;
            sz.reserve(cuts.size());
            for (const Cut &c : cuts) sz.push_back(c.n);
            std::sort(sz.begin(), sz.end());
            const size_t nS = sz.size();
            const int p10 = sz[(nS * 10) / 100];
            const int p50 = sz[nS / 2];
            const int p90 = sz[mini(int(nS) - 1, int((nS * 90) / 100))];
            std::printf("  shatter  %d pieces, %d..%d voxels, longest edge %d (span %d)\n",
                        int(cuts.size()), nlo, nhi, worst, span);
            std::printf("  shatter  spread  p10 %d  median %d  p90 %d   cap %d   "
                        "p90/cap %.2f  max/median %.2f\n",
                        p10, p50, p90, cap, double(p90) / double(maxi(1, cap)),
                        double(nhi) / double(maxi(1, p50)));
            if (!we.empty())
                std::printf("  shatter  wood  %zu pieces %ld vox   edge p50 %d  p90 %d  max %d\n",
                            we.size(), woodVox, we[we.size() / 2],
                            we[mini(int(we.size()) - 1, int(we.size() * 9 / 10))], we.back());
            if (!le.empty())
                std::printf("  shatter  leaf  %zu pieces %ld vox   edge p50 %d  p90 %d  max %d\n",
                            le.size(), leafVox, le[le.size() / 2],
                            le[mini(int(le.size()) - 1, int(le.size() * 9 / 10))], le.back());
            std::printf("  shatter  wood %d piece(s), longest edge %d (span %d)   "
                        "leaf %d, longest edge %d (span %d)\n",
                        nWood, worstWood, woodSpan, int(cuts.size()) - nWood, worstLeaf, span);
            std::fflush(stdout);
        }
    }

    int made = 0;
    for (size_t k = 0; k < done.cuts.size(); ++k) {
        PendingChunk q;
        q.vox = std::move(done.cuts[k].vox);
        q.sx = done.cuts[k].sx;
        q.sy = done.cuts[k].sy;
        q.sz = done.cuts[k].sz;
        q.off = done.cuts[k].off;
        q.pos = done.pos;
        q.lin = done.lin;
        q.ang = done.ang;
        q.tint = done.tint;
        for (int t = 0; t < 4; ++t) q.quat[t] = done.quat[t];
        q.takesAs = done.takesAs;
        q.matBase = done.matBase;
        q.bornMs = nowMs;
        q.absorbNow = done.absorbNow;
        q.wheat = done.wheat;
        q.asFoliage = done.asFoliage;
        q.asString = done.asString;
        shatterQueue_.push_back(std::move(q));
        ++made;
    }
    std::printf("  fell     broke into %d pieces of ~%d voxels on %s, %.0f ms after the cut"
                "  (%.0f ms off-frame)\n",
                made, made ? done.cells / made : 0, fellWhy_, done.bornMs - p->bornMs, wall);
    std::fflush(stdout);
    if (done.totalMs > shatterWorstMs_) {
        shatterWorstMs_ = done.totalMs;
        std::printf("  shatter  %.1f ms for %d chunk(s)  "
                    "walk %.1f  sort %.1f  flood %.1f (grow %.1f join %.1f isle %.1f)  "
                    "cut %.1f   %d cells of %d   -- OFF THE FRAME, %.0f ms wall\n",
                    done.totalMs, made, done.walkMs, done.sortMs, done.floodMs,
                    done.growMs, done.joinMs, done.isleMs,
                    done.totalMs - done.walkMs - done.sortMs - done.floodMs,
                    done.cells, done.box, wall);
        std::fflush(stdout);
    }
}

void World::shatterWork(const ShatterJob &j, ShatterDone *out) {
    const auto wall0 = std::chrono::steady_clock::now();
    out->slot = j.slot;
    out->parentBorn = j.parentBorn;
    out->bornMs = j.bornMs;
    out->pos = j.pos;
    out->lin = j.lin;
    out->ang = j.ang;
    out->tint = j.tint;
    for (int k = 0; k < 4; ++k) out->quat[k] = j.quat[k];
    out->takesAs = j.takesAs;
    out->matBase = j.matBase;
    out->absorbNow = j.absorbNow;
    out->wheat = j.wheat;
    out->asFoliage = j.asFoliage;
    out->asString = j.asString;
    const int nx = j.nx, ny = j.ny, nz = j.nz;
    const size_t plane = size_t(nx) * size_t(nz);
    auto ix = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(nx) + size_t(y) * plane;
    };
    const auto isFol = [&](uint8_t m) { return j.foliage[m]; };
    struct Guard {
        ShatterDone *o;
        std::chrono::steady_clock::time_point t;
        ~Guard() {
            o->totalMs =
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - t).count();
        }
    } guard{out, wall0};
    // ---- HOW MANY PIECES THERE IS ROOM FOR, DECIDED BEFORE ANY WORK ---
    //
    // v1's own ordering note: this test used to sit after the bbox scan,
    // the cell build and an n log n sort, all of which a refused break threw
    // away and redid on the very next frame, forever, on a body of tens of
    // thousands of cells. It needs the count and nothing else.
    // -- ONE WALK OF THE VOLUME, NOT THREE --------------------------
    //
    // (user 2026-09-19: "theres hitching when a tree breaks into chunks.
    //  optimize and fix it".)
    //
    // MEASURED FIRST, and the measurement is the whole reason this is the
    // change that was made. A felled oak took 275 ms to come apart -- a
    // sixteen-frame stall -- and the split was 129 ms building the eighty
    // bodies against 146 ms in the partition below. Halving the chunk
    // count to forty moved the total to 240: the bodies halved with it and
    // THE PARTITION DID NOT MOVE. It is per-VOLUME, not per-chunk.
    //
    // AND THE VOLUME IS ALMOST ALL AIR. The load report says it: a tree
    // model is 4% solid. This function walked the whole box three times --
    // once to count, once for the lower bound, once to fill the cell list
    // -- so it paid twenty-five cells of air for every voxel of wood, three
    // times over.
    //
    // The three are one now. The bounds fall out of the same visit that
    // collects the cell, and the Morton code moves to its own pass over
    // the COMPACT list, which is 4% of the work it was. Three walks of the
    // box become one walk plus one walk of the wood.
    //
    // RESERVED AT A SIXTEENTH, which is generous against the measured 4%
    // and still four times smaller than the box; a tree denser than that
    // costs one regrow, not twenty-five.
    const auto pA = std::chrono::steady_clock::now();
    std::vector<uint32_t> cells;
    cells.reserve(j.vox.size() / 16 + 16);
    int lox = nx, loy = ny, loz = nz;
    for (int y = 0; y < ny; ++y)
        for (int z = 0; z < nz; ++z)
            for (int x = 0; x < nx; ++x) {
                const size_t i0 = ix(x, y, z);
                if (j.vox[i0] == mat::AIR) continue;
                cells.push_back(uint32_t(i0));
                if (x < lox) lox = x;
                if (y < loy) loy = y;
                if (z < loz) loz = z;
            }
    const int count = int(cells.size());
    if (count < 2) { out->noBreak = true; return; }   // a lone voxel is not a chunk
    // NO +1 ANY MORE. It used to count this body's own slot, which was
    // about to be freed by the retire below; the parent now stands in until
    // the batch is ready (see the note at the queue) and its slot is not
    // available to its own pieces. Capped at one tree's SHARE of the table
    // either way -- see kFellSlotsShare.
    // ROOM WAS DECIDED AT SUBMIT, where debrisFree() means something --
    // this thread cannot see the debris table and must not touch it.
    const int room = j.room;
    const int K = maxi(2, mini((count + j.chunkVox - 1) / j.chunkVox, room));
    const int cap = maxi(j.chunkVox, (count + K - 1) / K);
    const int span = maxi(kFellChunkSpan, 3 * int(std::cbrt(double(cap)) + 0.5));
    // -- A TIGHTER SPAN FOR WOOD WAS TRIED HERE AND DOES NOTHING --------
    //
    // (user 2026-09-20: "when the trees break into chunks, the trunk chunks
    //  are still large and long. break them up more.")
    //
    // Halving the span for wood-seeded pieces was measured and CHANGED
    // NOTHING: longest wood edge 68 at span 21, against 68 at span 42.
    // The note over the report says why, and it was already written down --
    // "bounding the flood harder was not the answer".
    //
    // THE LEFTOVER PASS IS WHY. Every cell the bounded flood refuses is
    // picked up afterwards by an unbounded 26-connected flood that joins it
    // to whichever piece reached it, because the count has to come out at
    // exactly K. `span` shapes the ORDER voxels are claimed in; it does not
    // bound the piece that ends up existing.
    //
    // SO THE ONLY LEVER ON PIECE SIZE IS K, and K here is capped by the
    // debris slots (kFellSlotsShare = 160), not by kFellChunkVox = 175 --
    // which would ask for 2643. A 460k-voxel oak is therefore always 160
    // pieces of ~2891, whatever the span says.
    const int woodSpan = span;   // kept so the report can print both

    // ---- THE CELLS, IN MORTON ORDER -----------------------------------
    //
    // Interleaving the bits keeps a run of the ordering spatially COMPACT,
    // so seeds taken at even intervals along it are spread through the tree
    // rather than bunched down one axis -- and a leftover grown in this
    // order starts next to the last one. It is the reason to pay for a sort
    // at all; sorting on one axis would give the same counts and terrible
    // shapes. A 3-pass LSD radix on the 24-bit code: eight bits an axis is
    // exact, because a model box is at most 256 voxels on a side.
    // (the bounds and the cell list both came out of the single walk above)
    // NOT `cells(size_t(count))`. That is the most vexing parse -- with
    // `count` a variable, `size_t(count)` still reads as a parameter
    // declaration, so the line declares a FUNCTION and every use of it
    // afterwards is "subscript requires array or pointer type". A named
    // size cannot be read that way.
    out->walkMs = std::chrono::duration<double, std::milli>(
                         std::chrono::steady_clock::now() - pA).count();
    out->cells = count;
    out->box = int(j.vox.size());
    const auto pB = std::chrono::steady_clock::now();
    const size_t nCell = size_t(count), nK = size_t(K);
    std::vector<uint32_t> code(nCell);
    {
        const auto mort = [](uint32_t x, uint32_t y, uint32_t z) {
            uint32_t m = 0;
            for (int q = 0; q < 8; ++q)
                m |= ((x >> q) & 1u) << (3 * q) | ((y >> q) & 1u) << (3 * q + 1) |
                     ((z >> q) & 1u) << (3 * q + 2);
            return m;
        };
        // OVER THE WOOD, not over the box -- see the walk above. `cells`
        // is already in volume order, which is the order the box walk
        // produced, so the Morton code is the only thing left to compute.
        for (size_t q = 0; q < nCell; ++q) {
            const uint32_t i0 = cells[q];
            const int y = int(i0 / uint32_t(plane));
            const uint32_t r = i0 - uint32_t(y) * uint32_t(plane);
            const int z = int(r / uint32_t(nx));
            const int x = int(r - uint32_t(z) * uint32_t(nx));
            code[q] = mort(uint32_t(x - lox), uint32_t(y - loy), uint32_t(z - loz));
        }
        std::vector<uint32_t> tc(nCell), tm(nCell);
        uint32_t *sc = cells.data(), *sm = code.data(), *dc = tc.data(), *dm = tm.data();
        int cnt[256];
        for (int sh = 0; sh < 24; sh += 8) {
            for (int q = 0; q < 256; ++q) cnt[q] = 0;
            for (int q = 0; q < count; ++q) ++cnt[(sm[q] >> sh) & 255u];
            for (int q = 0, acc = 0; q < 256; ++q) { const int c = cnt[q]; cnt[q] = acc; acc += c; }
            for (int q = 0; q < count; ++q) {
                const int p = cnt[(sm[q] >> sh) & 255u]++;
                dc[p] = sc[q];
                dm[p] = sm[q];
            }
            std::swap(sc, dc);
            std::swap(sm, dm);
        }
        if (sc != cells.data()) std::copy(sc, sc + count, cells.begin());
    }

    // ---- THE GROW ------------------------------------------------------
    //
    // `own` is one int16 per voxel of the model box and is the whole of the
    // bookkeeping: 0 unowned, q+1 for piece q. A flat array rather than a
    // hash because the frontier probes it 26 times per claimed cell -- on a
    // felled oak that is twelve million lookups inside one frame.
    //
    // -- AND -1 IS AIR, WHICH IS WHAT MAKES IT ONE ARRAY ----------------
    //
    // (user 2026-09-20: "can you optimize the hitching of the chunks".)
    //
    // `nbrs` USED TO PROBE TWO ARRAYS PER NEIGHBOUR: `j.vox[a]` to ask
    // whether the cell is solid and then `own[a]` to ask whether it is
    // free. Those are a 7 MB uint8 box and a 14 MB int16 box, indexed the
    // same way at the same moment, so every one of the twelve million
    // lookups took TWO cache misses in two different 7-million-element
    // arrays -- and this partition has been measured as cache-bound four
    // times ([[v2-shatter-cost]] lists the four things that did not help,
    // all of which tried to reduce the NUMBER of probes rather than their
    // cost).
    //
    // Folding solidity into the sentinel makes it one array and one miss.
    // Nothing else in the partition changes meaning: every other test here
    // is applied to a cell that came out of `nbrs` or out of `cells`, and
    // both of those are solid by construction, so `own` is >= 0 at every
    // one of them and "non-zero means owned" still reads correctly.
    // -- AND IT IS A BYTE, WHICH HALVES THE ARRAY ----------------------
    //
    // 0 air, 1 free, 2+q owned by piece q. The grow probes this twelve
    // million times on an oak and is memory-bound doing it -- measured at
    // 6.3 ns a probe, which is main memory, not cache -- so the size of the
    // array IS the cost. int16 made it 16 MB for a value that never exceeds
    // kDebrisInstances; a byte makes it 8 MB and holds every piece index
    // this engine can allocate a slot for.
    // A WORD, NOT A BYTE -- and the byte is why this assert exists. The
    // encoding below is 0 air, 1 free, 2+q owned, so a byte caps a
    // shatter at 253 pieces; raising kDebrisInstances to 384 for the
    // trunk walked straight into it, which is exactly what the assert is
    // for. The byte was measured as worth nothing on its own (see
    // [[v2-shatter-cost]]), so widening it back costs nothing and the
    // encoding -- and every comparison written against it -- is unchanged.
    static_assert(kDebrisInstances + 2 <= 65535,
                  "own[] holds 0 air, 1 free, 2+q owned, so the piece count "
                  "must fit its element type");
    std::vector<uint16_t> own(j.vox.size(), 0);
    for (uint32_t c : cells) own[c] = 1;
    std::vector<std::vector<uint32_t>> bucket(nK), queue(nK);
    // -- RESERVED, BECAUSE 160 VECTORS GROWING FROM EMPTY IS THE COST ---
    //
    // (user 2026-09-19: "theres hitching when a tree breaks into chunks.")
    //
    // MEASURED before anything was changed: 275 ms for eighty chunks, and
    // 146 ms of that was this partition rather than the eighty meshes and
    // BLASes it feeds (129 ms). A flood fill over a hundred thousand cells
    // is not what costs -- growing a hundred and sixty heap vectors one
    // push_back at a time is, and every regrow copies and re-faults the
    // block.
    //
    // `cap` is the per-piece ceiling the loop below enforces, so a bucket
    // never exceeds it and this is an exact reservation rather than a
    // guess. The queue holds CANDIDATES and runs a little ahead of its
    // bucket, so it gets the same figure with room over.
    for (size_t k = 0; k < nK; ++k) {
        bucket[k].reserve(size_t(cap) + 8);
        // 26 OFFERS PER CLAIMED CELL, NOT ONE. A cell is pushed once by
        // every claimed neighbour, so a queue that holds `cap` claims sees
        // an order of magnitude more entries than that -- and the note
        // that stood here reserved for the claims. See the measurement in
        // the report line.
        queue[k].reserve(size_t(cap) * 8 + 64);
    }
    std::vector<size_t> head(nK, 0);
    // WOOD OR LEAF, PER PIECE -- see the woodSpan note above. Decided at
    // the seed because that is the one voxel a piece is guaranteed to own.
    std::vector<uint8_t> seedWood(size_t(K), 0);
    std::vector<int> bx0(size_t(K), 0), bx1(size_t(K), 0), by0(size_t(K), 0),
        by1(size_t(K), 0), bz0(size_t(K), 0), bz1(size_t(K), 0);
    const auto at = [&](uint32_t i, int *x, int *y, int *z) {
        *y = int(size_t(i) / plane);
        const size_t r = size_t(i) - size_t(*y) * plane;
        *z = int(r / size_t(nx));
        *x = int(r % size_t(nx));
    };
    uint32_t nb[26];
    const auto nbrs = [&](uint32_t i) {
        int x, y, z;
        at(i, &x, &y, &z);
        int m = 0;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy && !dz) continue;
                    const int ax = x + dx, ay = y + dy, az = z + dz;
                    if (ax < 0 || ay < 0 || az < 0 || ax >= nx || ay >= ny || az >= nz)
                        continue;
                    const size_t a = ix(ax, ay, az);
                    // ONE ARRAY, NOT TWO -- see the sentinel note over
                    // `own`. This was `j.vox[a] != mat::AIR`.
                    if (own[a]) nb[m++] = uint32_t(a);
                }
        return m;
    };
    // -- THE SEEDS ARE DEALT BY KIND, NOT BY VOLUME ---------------------
    //
    // (user 2026-09-20: "break them up more. the leave chunks are fine".)
    //
    // Spacing K seeds evenly over the Morton walk deals them in proportion
    // to VOXEL COUNT, and a crown is four times the bole -- so the trunk
    // got 59 of 160 and its pieces came out four times the length of a
    // leaf's. That is the whole of the complaint, and the span does not
    // touch it (see the woodSpan note: the leftover flood grows every piece
    // past its bound anyway, so only the COUNT matters).
    //
    // So: split the walk by kind and deal each list separately. Order
    // inside each list is untouched, which is what keeps a piece spatially
    // compact -- the Morton walk is why that works and it survives the
    // partition.
    std::vector<uint32_t> woodCells, leafCells;
    woodCells.reserve(size_t(count));
    leafCells.reserve(size_t(count));
    for (uint32_t c : cells)
        (isFol(j.vox[c]) ? leafCells : woodCells).push_back(c);
    // LEAVES AT THE DENSITY THEY ALREADY HAD -- see kFellLeafSeedCap. The
    // crown was right; everything the bigger budget bought goes to wood.
    // V2_LEAF_SEEDS overrides the cap, for the same reason V2_SHATTER_BURST
    // and V2_FELL_LEAN do: --fell-test does not chop the same tree twice,
    // so both arms of a tune have to come out of one build.
    static const int leafCap = [] {
        const char *e = std::getenv("V2_LEAF_SEEDS");
        const int v = e ? std::atoi(e) : 0;
        return v > 0 ? v : kFellLeafSeedCap;
    }();
    // -- A BODY WITH NO CROWN GETS NO LEAF SEEDS ---------------------
    //
    // (found 2026-09-22, chasing "the stump did not break".)
    //
    // `maxi(1, ...)` DEALT A LEAF SEED TO A BODY MADE ENTIRELY OF WOOD, and
    // the seeding loop below then hits `if (from.empty()) continue` and
    // that piece is never seeded at all. So an all-wood body comes apart
    // into K-1 pieces, silently.
    //
    // ON AN OAK THAT IS 447 PIECES INSTEAD OF 448 and nobody could ever
    // see it. ON A STUMP IT IS THE WHOLE FEATURE: a stump is bark all the
    // way through and K is 2, so one seed went to leaves that do not
    // exist, the leftover flood joined everything to the one piece that
    // was seeded, `cuts.size() < 2` refused the break and the stump was
    // marked noBreak for good. The same is true from the other side for a
    // body that is all foliage -- a severed crown, which breakDebris
    // makes -- so both ends are answered rather than the one that was
    // reported.
    const int leafShare =
        maxi(1, mini(K - 1, int((long long)(leafCap) *
                                (long long)(leafCells.size()) / maxi(1, count))));
    const int leafSeeds = leafCells.empty() ? 0 : (woodCells.empty() ? K : leafShare);
    const int woodSeeds = K - leafSeeds;
    for (int k = 0; k < K; ++k) {
        const bool wantWood = k < woodSeeds;
        const std::vector<uint32_t> &from = wantWood ? woodCells : leafCells;
        if (from.empty()) continue;   // a tree with no bark, or no crown
        const int rank = wantWood ? k : (k - woodSeeds);
        const int of = wantWood ? woodSeeds : leafSeeds;
        const uint32_t start = from[size_t(std::min<long long>(
            (long long)(from.size()) - 1,
            (long long)(rank) * (long long)(from.size()) / maxi(1, of)))];
        if (own[start] > 1) continue;   // two seeds on one cell: the second waits
        own[start] = uint16_t(k + 2);
        // WHAT THIS PIECE IS MADE OF, decided at the SEED and kept. The
        // palette's foliage bit is the only thing in the engine that knows
        // a green from a bark -- World::fellTree builds a felled collider
        // by asking exactly this -- and a piece grows out from one seed, so
        // the seed's answer is the piece's answer.
        seedWood[size_t(k)] = !isFol(j.vox[start]);
        bucket[size_t(k)].push_back(start);
        int x, y, z;
        at(start, &x, &y, &z);
        bx0[size_t(k)] = bx1[size_t(k)] = x;
        by0[size_t(k)] = by1[size_t(k)] = y;
        bz0[size_t(k)] = bz1[size_t(k)] = z;
        const int m = nbrs(start);
        for (int t = 0; t < m; ++t)
            if (own[nb[t]] == 1) queue[size_t(k)].push_back(nb[t]);
    }
    // ONE CELL PER PIECE PER ROUND. The queue holds CANDIDATES, not owned
    // cells -- a neighbour another piece claimed first is popped and thrown
    // away, which is what lets the head pointer stay monotonic. v1 records
    // that pushing a live candidate back is the defect behind the stalled
    // queues this replaced.
    out->sortMs = std::chrono::duration<double, std::milli>(
                         std::chrono::steady_clock::now() - pB).count();
    const auto pC = std::chrono::steady_clock::now();
    bool live = true;
    const auto pG = std::chrono::steady_clock::now();
    static const int burst = [] {
        const char *e = std::getenv("V2_SHATTER_BURST");
        const int v = e ? std::atoi(e) : 0;
        return v > 0 ? v : kShatterBurst;
    }();
    // -- A ROUND IS kShatterBurst CELLS A PIECE, NOT ONE ---------------
    //
    // (user 2026-09-20: "can you optimize the hitching of the chunks".)
    //
    // MEASURED, and this loop is where the hitch lives. Splitting the
    // flood's timer into its three phases put 78.9 ms of a 111.8 ms flood
    // right here, against 32.6 in the leftover join and 0.3 in the islands
    // -- so the leftover pass, which is where four previous attempts were
    // aimed, was never the expensive half.
    //
    // WHY ONE CELL A ROUND IS SLOW. `own` is fourteen megabytes and the K
    // frontiers are scattered through all of it. Claiming one cell for
    // piece 0, then one for piece 1, ... then one for piece 191, and only
    // then coming back to piece 0, means every piece's frontier has been
    // evicted from cache by the 191 visits in between. At cap 2168 that is
    // two thousand rounds of walking the whole array.
    //
    // A BURST IS THE SAME ALGORITHM AT A COARSER GRAIN. Every piece still
    // grows at the same RATE -- which is the rule this loop exists to keep,
    // and what stops one piece eating a bole -- they just take their cells
    // sixteen at a time, so a piece's frontier is touched sixteen times per
    // cache load instead of once. The most two pieces can differ by at any
    // moment is kShatterBurst cells, against a cap of two thousand.
    while (live) {
        live = false;
        for (int k = 0; k < K; ++k) {
            std::vector<uint32_t> &q = queue[size_t(k)];
            // A/B-ABLE, because --fell-test does not pick the same tree
            // twice (see v2-ab-renders-need-spawn) and a phase timer against
            // a different oak proves nothing. V2_SHATTER_BURST overrides it,
            // so both arms run on ONE tree out of ONE build.
            for (int b = 0; b < burst; ++b) {
                if (bucket[size_t(k)].empty() || int(bucket[size_t(k)].size()) >= cap) break;
                uint32_t got = 0xffffffffu;
                int gx = 0, gy = 0, gz = 0;
                while (head[size_t(k)] < q.size()) {
                    const uint32_t c = q[head[size_t(k)]++];
                    if (own[c] > 1) continue;
                    int x, y, z;
                    at(c, &x, &y, &z);
                    const int sp = seedWood[size_t(k)] ? woodSpan : span;
                    if (maxi(bx1[size_t(k)], x) - mini(bx0[size_t(k)], x) >= sp) continue;
                    if (maxi(by1[size_t(k)], y) - mini(by0[size_t(k)], y) >= sp) continue;
                    if (maxi(bz1[size_t(k)], z) - mini(bz0[size_t(k)], z) >= sp) continue;
                    got = c;
                    gx = x; gy = y; gz = z;
                    break;
                }
                // NOTHING LEFT IN THIS PIECE'S QUEUE. Out of the burst, not
                // out of the round -- the next piece still gets its turn.
                if (got == 0xffffffffu) break;
                bx0[size_t(k)] = mini(bx0[size_t(k)], gx);
                bx1[size_t(k)] = maxi(bx1[size_t(k)], gx);
                by0[size_t(k)] = mini(by0[size_t(k)], gy);
                by1[size_t(k)] = maxi(by1[size_t(k)], gy);
                bz0[size_t(k)] = mini(bz0[size_t(k)], gz);
                bz1[size_t(k)] = maxi(bz1[size_t(k)], gz);
                own[got] = uint16_t(k + 2);
                bucket[size_t(k)].push_back(got);
                const int m = nbrs(got);
                for (int t = 0; t < m; ++t)
                    if (own[nb[t]] == 1) q.push_back(nb[t]);
                live = true;
            }
        }
    }

    // ---- ...AND WHAT THE CAPPED PIECES WALKED PAST --------------------
    //
    // THIS IS WHERE THIS PARTS COMPANY WITH v1, DELIBERATELY. v1 seeds the
    // leftovers as FURTHER pieces of the same quota, which is the better
    // answer when there are 256 slots to put them in; here there are 64 and
    // an oak is five times v1's biggest tree, so new pieces would run the
    // table out and the code that catches that has to merge unrelated
    // voxels into one body -- which is how a body ends up with a lump of
    // itself hanging in the air.
    //
    // So the leftovers JOIN the piece that reached them: an unbounded
    // 26-connected flood out of every frontier at once. Every cell it adds
    // is adjacent to a cell the piece already owns, so a piece stays one
    // lump; the quota and the span stop being honoured out here, which is
    // the price of the count being exactly K.
    out->growMs = std::chrono::duration<double, std::milli>(
                         std::chrono::steady_clock::now() - pG).count();
    const auto pJ = std::chrono::steady_clock::now();
    // -- AND IT STARTS AT THE BOUNDARY, NOT AT EVERY CLAIMED CELL -----
    //
    // (user 2026-09-20: "can you optimize the hitching of the chunks".)
    //
    // This used to seed `front` with every cell the grow had claimed --
    // all 462,000 of them on an oak -- and then probe 26 neighbours of
    // each to discover that about 90% of them were surrounded by cells
    // already owned. Measured at 32.8 ms of a 108 ms flood, nearly all of
    // it spent re-proving that the interior of a piece is interior.
    //
    // THE FRONTIER WAS ALREADY WRITTEN DOWN. Every cell a piece claims
    // pushes its unowned neighbours onto that piece's queue, and cells
    // never become unowned again -- so any cell still unowned at the end
    // that TOUCHES a claimed cell is sitting in some queue past that
    // queue's head. Those entries are exactly the boundary, they carry the
    // piece that reached them, and there are a few thousand of them rather
    // than half a million.
    //
    // The BFS below is unchanged and still unbounded, so anything further
    // out is reached the same way it always was; this only stops the walk
    // starting from the inside.
    {
        std::vector<uint32_t> front;
        front.reserve(size_t(count) / 8 + 64);
        // -- GIVING THE LEFTOVERS TO THE HUNGRIEST PIECE WAS TRIED AND
        //    DOES NOTHING (user 2026-09-20: "double check that all the
        //    peices are consistent") --------------------------------
        //
        // Sorting the pieces smallest-first and refusing a piece already
        // at `cap` its share of the leftovers, with a second unbounded
        // round behind it so every cell still lands somewhere. Measured on
        // the pinned oak: p90 3173 -> 3204, max 4746 -> 4735, p10
        // unchanged. The pine did not move by a single voxel.
        //
        // THE LEFTOVERS ARE NOT WHAT MAKES THE TAIL, which is the same
        // answer a quota-bounded pass gave from the other side in
        // [[v2-shatter-cost]] ("placed NOTHING"). The seeded grow already
        // caps every piece, and the median piece IS the cap -- 2313
        // against 2409. What is left over is the ISLAND RULE: a detached
        // leaf clump with no slot of its own rides with the piece whose
        // middle is nearest, so one piece ends up at about twice quota.
        // That is a piece plus an island, and it cannot be fixed by
        // ordering.
        for (int k = 0; k < K; ++k) {
            const std::vector<uint32_t> &q = queue[size_t(k)];
            for (size_t h = head[size_t(k)]; h < q.size(); ++h) {
                const uint32_t c = q[h];
                if (own[c] > 1) continue;
                own[c] = uint16_t(k + 2);
                bucket[size_t(k)].push_back(c);
                front.push_back(c);
            }
        }
        for (size_t h = 0; h < front.size(); ++h) {
            const uint32_t c = front[h];
            const uint16_t o = own[c];
            const int m = nbrs(c);
            for (int t = 0; t < m; ++t)
                if (own[nb[t]] == 1) {
                    own[nb[t]] = o;
                    // o IS k + 2, NOT k + 1 -- see the byte note over
                    // `own`. This read `o - 1` when the owner code was
                    // k+1, and carrying it over filed every joined cell
                    // under the NEXT piece. The partition still came out
                    // at exactly K pieces and still owned every cell, so
                    // nothing failed: the only symptom was the SHAPE, the
                    // longest piece edge going from 53 voxels to 162 -- a
                    // 16 m splinter. An off-by-one into an index that is
                    // still in range is invisible to every check here, and
                    // the piece-span line in the report is the only thing
                    // that caught it.
                    bucket[size_t(o - 2)].push_back(nb[t]);
                    front.push_back(nb[t]);
                }
        }
    }

    // ---- ...AND WHAT NO PIECE COULD REACH AT ALL ----------------------
    //
    // A GENUINELY DETACHED ISLAND, and a pine has them: the canopy is a
    // scatter of leaf clumps that touch the branches diagonally or not at
    // all, and they have been travelling with the tree only because nothing
    // ever asked. (breakDebris met the same fact from the other side -- one
    // blow at the butt of a felled pine turned it into eighteen bodies.)
    //
    // An island gets a piece of its own while there are slots, because it
    // IS a separate object. Past that it rides with the piece whose middle
    // is nearest: a body with a leaf clump a metre off it is a poor answer
    // and losing the clump is not an answer at all -- see the rule over
    // kMinBodyVoxels.
    out->joinMs = std::chrono::duration<double, std::milli>(
                         std::chrono::steady_clock::now() - pJ).count();
    const auto pI = std::chrono::steady_clock::now();
    for (int q = 0; q < count; ++q) {
        // NOT `seed`: World has a member of that name and /WX turns C4458
        // into an error. Same reason `start` above is not called one.
        const uint32_t orphan = cells[size_t(q)];
        if (own[orphan] > 1) continue;
        const bool fresh = int(bucket.size()) < room;
        int k = int(bucket.size());
        if (fresh) {
            bucket.push_back({});
        } else {
            // Nearest bucket by centre of its own cells, measured once.
            int x, y, z;
            at(orphan, &x, &y, &z);
            long long best = -1;
            for (size_t b = 0; b < bucket.size(); ++b) {
                if (bucket[b].empty()) continue;
                long long sx = 0, sy = 0, sz = 0;
                const size_t step = 1 + bucket[b].size() / 256;
                long long n = 0;
                for (size_t t = 0; t < bucket[b].size(); t += step) {
                    int ax, ay, az;
                    at(bucket[b][t], &ax, &ay, &az);
                    sx += ax; sy += ay; sz += az; ++n;
                }
                const long long dx = sx / n - x, dy = sy / n - y, dz = sz / n - z;
                const long long dd = dx * dx + dy * dy + dz * dz;
                if (best < 0 || dd < best) { best = dd; k = int(b); }
            }
            if (best < 0) { out->noBreak = true; return; }   // no bucket: nothing to join
        }
        std::vector<uint32_t> st{orphan};
        own[orphan] = uint16_t(k + 2);
        bucket[size_t(k)].push_back(orphan);
        for (size_t h = 0; h < st.size(); ++h) {
            const int m = nbrs(st[h]);
            for (int t = 0; t < m; ++t)
                if (own[nb[t]] == 1) {
                    own[nb[t]] = uint16_t(k + 2);
                    bucket[size_t(k)].push_back(nb[t]);
                    st.push_back(nb[t]);
                }
        }
    }

    // ---- CUT THE VOLUMES OUT WHILE THE PARENT STILL HAS THEM ----------
    //
    // Everything the new bodies inherit is read BEFORE the old one is
    // retired, because retiring it clears all of it -- breakDebris' own
    // note, and the same trap.
    // The parent snapshot was taken at SUBMIT -- see ShatterJob. Only the
    // origin offset is needed here, to place each piece inside the model.
    const Vec3 oOff = j.oOff;

    // `Cut` IS ShatterCut NOW, hoisted to class scope so the result can
    // carry it back across the thread -- see the struct for the fields.
    using Cut = ShatterCut;
    out->isleMs = std::chrono::duration<double, std::milli>(
                         std::chrono::steady_clock::now() - pI).count();
    out->floodMs = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - pC).count();
    std::vector<Cut> cuts;
    cuts.reserve(bucket.size());
    for (size_t bi = 0; bi < bucket.size(); ++bi) {
        const std::vector<uint32_t> &b = bucket[bi];
        if (b.size() < 2) continue;   // a lone voxel is not a chunk
        int gx0 = nx, gx1 = -1, gy0 = ny, gy1 = -1, gz0 = nz, gz1 = -1;
        for (uint32_t c : b) {
            int x, y, z;
            at(c, &x, &y, &z);
            gx0 = mini(gx0, x); gx1 = maxi(gx1, x);
            gy0 = mini(gy0, y); gy1 = maxi(gy1, y);
            gz0 = mini(gz0, z); gz1 = maxi(gz1, z);
        }
        Cut c;
        c.sx = gx1 - gx0 + 1;
        c.sy = gy1 - gy0 + 1;
        c.sz = gz1 - gz0 + 1;
        c.n = int(b.size());
        c.wood = seedWood[bi] != 0;
        c.off = Vec3{oOff.x + float(gx0) * VOXEL_M, oOff.y + float(gy0) * VOXEL_M,
                     oOff.z + float(gz0) * VOXEL_M};
        c.vox.assign(size_t(c.sx) * size_t(c.sy) * size_t(c.sz), mat::AIR);
        for (uint32_t q : b) {
            int x, y, z;
            at(q, &x, &y, &z);
            c.vox[size_t(x - gx0) + size_t(z - gz0) * size_t(c.sx) +
                  size_t(y - gy0) * size_t(c.sx) * size_t(c.sz)] = j.vox[q];
        }
        cuts.push_back(std::move(c));
    }
    if (cuts.size() < 2) {
        // -- ...BUT ONE LUMP IS STILL A PIECE (2026-09-23) --------------
        //
        // Handed back rather than refused, and pumpShatter decides: a FELLED
        // body leaves as the one piece it is, because "everything that
        // breaks from the static environment" ends up as loot on the same
        // clock, however small. Refusing it left a stalk or a stump the
        // partition could not split standing as a felled body -- coarse
        // 0.4 m boxes and no floor backstop -- for kFelledLifeMs, which is
        // the invisible mushroom barrier the stump queue's old tree-only
        // gate was written to avoid. A cut plant (scenery + severed) takes
        // it too. Anything else still refuses, as before.
        if (cuts.size() == 1) {
            out->cuts = std::move(cuts);
            out->K = 1;
            out->cap = cap;
            out->span = span;
            out->woodSpan = woodSpan;
            return;
        }
        // NOTHING TO GAIN, AND IT WILL NOT CHANGE. See Debris::noBreak.
        out->noBreak = true;
        return;
    }

    // BIGGEST FIRST, so that if a slot goes missing between the count above
    // and the build below it is the smallest offcut that is lost. Same rule
    // breakDebris sorts by and for the same reason.
    std::sort(cuts.begin(), cuts.end(),
              [](const Cut &a, const Cut &b) { return a.n > b.n; });
    out->cuts = std::move(cuts);
    out->K = K;
    out->cap = cap;
    out->span = span;
    out->woodSpan = woodSpan;
}

}  // namespace v2
