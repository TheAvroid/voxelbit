// ---------------------------------------------------------------------------
// bees.cpp -- the BODIES of Bees's longer methods.
//
// Declared in ai/bees.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "ai/bees.h"

namespace v2 {

bool Bees::load(World &world, const std::string &lifeDir) {
    std::vector<VoxModel> mo;
    mo.resize(size_t(kBeeFrames));
    for (int f = 0; f < kBeeFrames; ++f) {
        char path[600];
        std::snprintf(path, sizeof(path), "%s/bee/%02d.vox", lifeDir.c_str(), f);
        std::string err;
        if (!voxLoad(path, &mo[size_t(f)], &err)) {
            std::fprintf(stderr, "v2: bee %s: %s -- no bees\n", path, err.c_str());
            return false;
        }
    }
    for (int f = 0; f < kBeeFrames; ++f) {
        int sx = 0, sy = 0, sz = 0;
        const int m = world.addFlyerModel(mo[size_t(f)], "bee", &sx, &sy, &sz, true);
        if (m < 0) { model_.clear(); return false; }
        model_.push_back(m);
        hx_ = 0.5f * float(sx) * VOXEL_M;
        hy_ = 0.5f * float(sy) * VOXEL_M;
        hz_ = 0.5f * float(sz) * VOXEL_M;
    }
    bees_.assign(size_t(kBeeCount), Bee{});
    hold_.clear();
    ready_ = !model_.empty();
    if (ready_)
        std::printf("  bee      %zu frames, %d slots, %d to a hive\n", model_.size(),
                    kBeeCount, kBeePerHive);
    return ready_;
}

void Bees::update(float dt, const Vec3 &player, const std::vector<Vec3> &hives,
                const std::vector<Vec3> &blooms,
                const std::vector<Solid> *solids) {
    if (!ready_) return;
    solids_ = solids;
    clock_ += dt;
    player_ = player;   // for kAngry, which is the one mode that chases
    stings_ = 0;
    recycle(hives, dt);
    // A bee's hive is recycled when it leaves the app's gather, and that
    // gather is a BOX -- see the disc note in fill() -- so a hive can stay
    // in it out to the diagonal. The hold waits that long. See KillHold.
    hold_.release(player.x, player.z, kBeeHiveM * 1.4142f);
    fill(player, hives);
    for (size_t i = 0; i < bees_.size(); ++i) {
        if (!bees_[i].live) continue;
        step(&bees_[i], uint32_t(i), dt, blooms);
        // THE SAME EXPRESSION put() DRAWS WITH, or the two describe
        // different facings and the vector is worse than none.
        Bee &b = bees_[i];
        const float th = atan2f(b.vx, b.vz) + 3.14159265f;
        const float d = b.thHave ? th - b.thPrev : 0.0f;
        b.dth = atan2f(sinf(d), cosf(d));
        b.thPrev = th;
        b.thHave = true;
    }
}

void Bees::fill(const Vec3 &player, const std::vector<Vec3> &hives) {
    for (size_t i = 0; i < bees_.size(); ++i) {
        Bee &b = bees_[i];
        if (b.live || hold_.held(int(i))) continue;   // see KillHold
        const Vec3 *want = nullptr;
        float best = kBeeHiveM * kBeeHiveM;
        for (const Vec3 &h : hives) {
            if (atHive(h) >= kBeePerHive) continue;
            // ...AND NOT THE SWARM YOU HAVE JUST SWATTED. See KillHold.
            if (hold_.within(h.x, h.z, kKillQuietM)) continue;
            // -- A DISC, BECAUSE THE GATHER IS A BOX ---------------------
            //
            // World::decorNear tests each axis separately, so a hive on the
            // diagonal comes back from a 40 m gather at 56 m -- and the
            // BLOOMS are gathered round the PLAYER at the hive radius plus
            // a bee's flower range. A hive outside this disc therefore has
            // flowers the list does not contain, and its bees would orbit
            // for ever with nothing to forage. MEASURED before this: ten
            // bees at nine hives, 0 of them ever foraging.
            //
            // NEAREST FIRST for the same reason every other population in
            // this engine claims nearest-first: the swarm you can see
            // should be the one that has bees in it.
            const float dx = h.x - player.x, dz = h.z - player.z;
            const float d2 = dx * dx + dz * dz;
            if (d2 >= best) continue;
            best = d2;
            want = &h;
        }
        if (!want) return;

        b = Bee{};
        b.live = true;
        b.hx = want->x;
        b.hy = want->y;
        b.hz = want->z;
        b.cx = want->x + kBeeHiveHalfM;
        b.cy = want->y + kBeeHiveHalfM;
        b.cz = want->z + kBeeHiveHalfM;
        b.orbit = rnd(uint32_t(i), 0xBEE1u) * 6.2831853f;
        b.phase = rnd(uint32_t(i), 0xBEE2u) * 6.2831853f;
        b.frame = rnd(uint32_t(i), 0xBEE3u) * float(kBeeFrames);
        // ON THE RING IT WOULD BE ORBITING AT, not at the hive's own point:
        // a bee born inside the box it is meant to be circling spends its
        // first second flying out of the wood the hive is hung in.
        b.x = b.cx + sinf(b.orbit) * kBeeOrbitM;
        b.y = b.cy;
        // Born on its hive, which is in the crown -- see kBeeHomeFreeM.
        // Nothing to nudge out of: this is home.
        b.z = b.cz + cosf(b.orbit) * kBeeOrbitM;
        b.mode = kOrbit;
        b.until = clock_ + kBeeHiveSec + rnd(uint32_t(i), 0xBEE4u) * kBeeHiveJit;
        b.lookAt = clock_ + rnd(uint32_t(i), 0xBEE5u) * kBeeLookSec;
    }
}

void Bees::step(Bee *b, uint32_t i, float dt, const std::vector<Vec3> &blooms) {
    if (b->mode >= 0 && b->mode < kModeCount) ++modeTicks_[b->mode];
    switch (b->mode) {
        // -- STRAIGHT AT THE PLAYER -- see kBeeAngerM -----------------
        //
        // NO ERRAND AND NO HIVE. An angry bee abandons whatever it was
        // doing; letting it keep a flower target would have it breaking off
        // mid-attack to pollinate, which reads as the anger wearing off
        // early rather than as a bee with priorities.
        //
        // THE TARGET IS RE-READ EVERY TICK because the player moves. It is
        // the one mode here that chases something that does not stand
        // still, which is why it cannot use the fly-to-a-point helper the
        // other four share.
        case kAngry: {
            if (clock_ >= b->angryTo) {
                // Calmed down. Back to the hive it came from, which is
                // where a bee that has lost its errand belongs.
                b->mode = kToHive;
                b->until = clock_ + kBeeHiveSec;
                break;
            }
            const float dx = player_.x - b->x, dy = player_.y - b->y, dz = player_.z - b->z;
            const float d = sqrtf(dx * dx + dy * dy + dz * dz);
            // AT YOUR FACE IT STINGS, once, and goes home -- see kBeeStingM
            if (!b->stung && d <= kBeeStingM) {
                b->stung = true;
                ++stings_;
                b->mode = kToHive;
                b->until = clock_ + kBeeHiveSec;
                break;
            }
            if (d <= kBeeAngryHoldM) break;   // at the face; hold station
            // THROUGH THE VELOCITY, NOT STRAIGHT ONTO THE POSITION. A
            // bee has no `th` -- publish derives its heading from vx/vz
            // (see the note there) -- so writing the step directly would
            // move an insect that went on facing the way it last flew.
            // Setting the velocity turns it and moves it with one number,
            // which is what every other mode here does.
            const float inv = 1.0f / maxf(0.001f, d);
            const float sp = kBeeSpeed * kBeeAngryMul;
            b->vx = dx * inv * sp;
            b->vy = dy * inv * sp;
            b->vz = dz * inv * sp;
            b->x += b->vx * dt;
            b->y += b->vy * dt;
            b->z += b->vz * dt;
            break;
        }
        case kWander:
            // Drifting near the hive, looking. The look is on a clock so a
            // bee that finds nothing is not searching every frame.
            b->tx = b->cx + sinf(clock_ * 0.7f + b->phase) * 1.6f;
            b->ty = b->cy + sinf(clock_ * 1.1f + b->phase) * 0.5f;
            b->tz = b->cz + cosf(clock_ * 0.6f + b->phase) * 1.6f;
            if (clock_ > b->lookAt) {
                b->lookAt = clock_ + kBeeLookSec + rnd(i, 0xBE01u) * kBeeLookSec;
                // THE HIVE FIRST, which is v1's errand skip: a bee with its
                // hive to hand does not go to a flower. Without it the
                // swarm is never at home and a hive is a landmark with
                // nothing round it.
                if (clock_ > b->hiveAt) {
                    b->mode = kToHive;
                    b->until = clock_ + kBeeGiveSec;
                    break;
                }
                const Vec3 *fl = pickBloom(*b, i, blooms);
                if (fl) {
                    b->mode = kToFlower;
                    b->tx = fl->x;
                    b->ty = fl->y + kBeeBloomLiftM;
                    b->tz = fl->z;
                    b->until = clock_ + kBeeGiveSec;
                }
            }
            break;

        case kToFlower: {
            const float dx = b->tx - b->x, dz = b->tz - b->z;
            if (dx * dx + dz * dz < kBeeSitM * kBeeSitM) {
                b->mode = kSit;
                b->until = clock_ + kBeeSitSec + rnd(i, 0xBE02u) * kBeeSitJit;
            } else if (clock_ > b->until) {
                // GAVE UP, AND BANS THIS BLOOM. v1's note is the reason:
                // without the ban the very next look re-picks the flower it
                // just failed to reach and the bee grinds for ever on a
                // lane it cannot solve.
                b->banX = b->tx;
                b->banZ = b->tz;
                b->banUntil = clock_ + kBeeBanSec;
                b->mode = kWander;
                b->lookAt = clock_ + kBeeLookSec;
            }
            break;
        }

        case kSit:
            // PINNED OVER THE BLOOM AND EASED DOWN ONTO IT. The wings keep
            // flapping at the house rate throughout -- v1 is explicit that
            // a settled bee still buzzes and that freezing the strip reads
            // as a dead bee stuck to a petal.
            b->tx = b->tx;
            b->tz = b->tz;
            if (clock_ > b->until) {
                b->mode = kWander;
                b->lookAt = clock_ + kBeeLookSec;
            }
            break;

        case kToHive: {
            b->tx = b->cx;
            b->ty = b->cy;
            b->tz = b->cz;
            const float dx = b->cx - b->x, dz = b->cz - b->z;
            const float r = kBeeOrbitM * 1.6f;
            if (dx * dx + dz * dz < r * r) {
                b->mode = kOrbit;
                b->until = clock_ + kBeeHiveSec + rnd(i, 0xBE03u) * kBeeHiveJit;
            } else if (clock_ > b->until) {
                b->mode = kWander;
                b->hiveAt = clock_ + kBeeHiveGap;
                b->lookAt = clock_ + kBeeLookSec;
            }
            break;
        }

        case kOrbit:
            // A SWARM, NOT A RACETRACK. 1.9 rad/s at 0.65 m is 1.2 m/s,
            // well under the bee's own 5.6 -- v1 makes exactly this point
            // about exactly these two numbers.
            b->orbit += kBeeOrbitW * dt;
            b->tx = b->cx + sinf(b->orbit) * kBeeOrbitM;
            b->ty = b->cy + sinf(clock_ * 1.7f + b->phase) * kBeeOrbitY;
            b->tz = b->cz + cosf(b->orbit) * kBeeOrbitM;
            if (clock_ > b->until) {
                b->mode = kWander;
                b->hiveAt = clock_ + kBeeHiveGap;
                b->lookAt = clock_ + kBeeLookSec;
            }
            break;
    }

    // -- THE FLIGHT, WHICH IS THE SAME WHATEVER IT IS FLYING AT ---------
    //
    // A velocity eased toward the bearing of the target rather than a
    // position lerped at it: the ease is what makes a change of errand read
    // as a bee turning round, and it is also what keeps the model pointing
    // somewhere sensible, since the yaw is taken from the velocity.
    //
    // THE SIT IS THE ONE EXCEPTION AND IT IS v1'S. BEE_DOWN eases it onto
    // the bloom vertically at its own slow rate -- "a settle, never a snap"
    // -- so the last of the approach reads as a landing.
    const float ex = b->tx - b->x, ey = b->ty - b->y, ez = b->tz - b->z;
    const float d = sqrtf(ex * ex + ey * ey + ez * ez);
    const float want = (b->mode == kSit) ? kBeeDownM : kBeeSpeed;
    const float k = minf(1.0f, dt * kBeeEase);
    if (d > 1e-3f) {
        const float s = minf(want, d / maxf(dt, 1e-4f));
        b->vx += (ex / d * s - b->vx) * k;
        b->vy += (ey / d * s - b->vy) * k;
        b->vz += (ez / d * s - b->vz) * k;
    }
    // -- ...AND IT DOES NOT GO THROUGH THE WOOD ------------------------
    //
    // ONE GUARD FOR THE WHOLE STATE MACHINE, and that is deliberate: five
    // modes write five different targets, and a rule applied per mode is a
    // rule that the sixth mode will not have. Everything above only ever
    // sets a TARGET; this is the one place a bee actually moves, so this is
    // the one place it can be stopped.
    //
    // A BLOCKED BEE GIVES UP ON THE ERRAND RATHER THAN GRINDING AT THE
    // STONE. kBeeGiveSec and the bloom ban already exist for exactly this
    // shape of failure -- v1's note, "without the ban the very next look
    // re-picks the flower it just failed to reach and the bee grinds for
    // ever on a lane it cannot solve" -- and a boulder in the way is that
    // lane. So the slide keeps it moving and the deadline does the rest.
    const float nx = b->x + b->vx * dt, ny = b->y + b->vy * dt, nz = b->z + b->vz * dt;
    if (atHome(*b, nx, ny, nz)) {
        b->x = nx;
        b->y = ny;
        b->z = nz;
    } else {
        flySlide(list(), count(), VOXEL_M, kBeeBodyR, &b->x, &b->y, &b->z, nx, ny, nz);
    }
    b->frame = fmodf(b->frame + dt * kBeeFps, float(kBeeFrames));
}

void Bees::put(World &world, int slot, const Bee &b) const {
    if (!b.live || model_.empty()) {
        world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
        return;
    }
    const int n = int(model_.size());
    const int fi = maxi(0, mini(n - 1, int(b.frame)));
    // WHICH WAY IT IS POINTING IS WHICH WAY IT IS GOING, and the half turn
    // is the same one every animal in this engine needs: the nose is at
    // local -z. See LakeLife::yawMat for why adding pi is the fix and
    // negating a column is not -- a negated column is a MIRROR.
    const float th = atan2f(b.vx, b.vz) + 3.14159265f;
    const float k = fadeOf(b.age, b.dying);
    const float c = cosf(th) * k, s = sinf(th) * k;
    const float m[9] = {c, 0.0f, s, 0.0f, k, 0.0f, -s, 0.0f, c};
    // The mesh runs from its own corner and the bee's position is its
    // middle, so the translation is the centre less the half-box carried
    // through the turn.
    const float ox = m[0] * hx_ + m[1] * hy_ + m[2] * hz_;
    const float oy = m[3] * hx_ + m[4] * hy_ + m[5] * hz_;
    const float oz = m[6] * hx_ + m[7] * hy_ + m[8] * hz_;
    // THE ANIMAL, NOT ITS BOX -- see World::place.
    const float anchor[3] = {b.x, b.y, b.z};
    // NO SPIN: the turn is in `m`, and setFlyerInstance derives it from
    // there -- tilt included, which a yaw about the anchor could not say.
    world.setFlyerInstance(slot, model_[size_t(fi)], m, b.x - ox, b.y - oy, b.z - oz, nullptr,
                           true, nullptr, anchor);
}

}  // namespace v2
