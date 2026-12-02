// ---------------------------------------------------------------------------
// birdflock.cpp -- the BODIES of BirdFlock's longer methods.
//
// Declared in ai/birdflock.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "ai/birdflock.h"

namespace v2 {

bool BirdFlock::load(World &world, const std::string &lifeDir) {
    // WHICH BAND A BIRD IS OVER -- see the desert gate in step(). Captured
    // here rather than handed to update() because update() already takes a
    // ground functor and a solids list, and this is the same kind of fact
    // about the world that birds.h captures at exactly this point.
    terrain_ = &world.terrain;
    // -- THREE, WHICH IS WHAT THIS ARRAY ACTUALLY HOLDS ---------------
    //
    // It was sized kBirdSpecies with three initialisers. That was exact
    // until the PINK BIRD took kBirdSpecies from 3 to 4 for the cherry
    // wood, and then the fourth slot was a null pointer the loop below
    // dutifully fed to snprintf -- every run of the engine printed
    //
    //   v2: flight .../life/(null)/flight/00.vox: cannot open -- skipped
    //
    // and carried on with three, which is why it was only ever noise.
    //
    // kBirdWoodSpecies is the count birds.h already keeps for exactly this
    // question -- "every bird EXCEPT the pink one" -- so the flying flock
    // asks it rather than holding a 3 of its own. The pink bird belongs to
    // the blossom and is dealt by the PERCHED birds alone; a flock of them
    // crossing every wood is the thing that constant exists to prevent.
    // -- ...AND THE PINK ONE, WHICH IS THE BLOSSOM'S AND ONLY THE BLOSSOM'S
    //
    // (user 2026-09-20: "there doesnt seem to be any flying pink song birds
    //  in the cherry forest".)
    //
    // THE NOTE ABOVE IS STILL RIGHT and is not being undone: "a flock of
    // them crossing every wood is the thing that constant exists to
    // prevent". What was missing is the other half of it -- the pink bird
    // was excluded from the AIR everywhere, including the one wood it
    // belongs to, so the cherry forest had no flyers of any colour (see the
    // refusal in spawn()).
    //
    // Loaded LAST so the wood's three keep indices 0..kBirdWoodSpecies-1
    // and `sp` can still be chosen by a plain modulo over them.
    static const char *kNames[kBirdWoodSpecies + 1] = {"blue_bird", "robin", "cardinal",
                                                       "pink_bird"};
    // THE HAND-MADE FLIGHT STRIPS BY DEFAULT, the grown ones with
    // V2_SONGBIRD_GEN=1 -- see Birds::init and songgen::grown.
    const bool grown = songgen::grown();
    drawScale_ = grown ? songgen::voxelM() / VOXEL_M : 1.0f;
    gridLock_ = songgen::gridLock();
    // THE SONGBIRDS OF TODAY IN THE AIR (user 2026-10-12: "I meant make the current song birds in the sky, not bring
    // in the old ones"): the blue bird, robin and cardinal the perched birds wear -- the grown hummingbird's body in
    // their colours (Birds::init's humPaint, songgen::airFrameAs) -- not v1.6's hand-made flight strips.
    // V2_SONGBIRD_HAND=1 flies the old ones again.
    // (THE USER'S OWN BY DEFAULT, as Birds -- user 2026-11-18: "you didnt take out the old song birds. you were supposed to
    //  replace the current song birds with the new vox models that are in the asset editor" + "keep the old song birds in
    //  code though": the flying flock had kept the repainted hummingbirds; V2_SONGBIRD_HUM=1 brings them back, both places)
    static const bool kHandBirds = std::getenv("V2_SONGBIRD_HUM") == nullptr;
    for (int s = 0; s < kBirdWoodSpecies + 1; ++s) {
        const bool humPaint = s <= 2 && !kHandBirds && !grown;
        std::vector<VoxModel> mo;
        for (int f = 0; f < kFlightFrames; ++f) {
            if (humPaint) { mo.push_back(songgen::airFrameAs(songgen::kHummingbird, songgen::Kind(s), f)); continue; }
            if (grown) { mo.push_back(songgen::flightFrame(songgen::Kind(s), f)); continue; }
            char path[64];
            std::snprintf(path, sizeof(path), "/%s/flight/%02d.vox", kNames[s], f);
            VoxModel one;
            std::string err;
            if (!voxLoad(lifeDir + path, &one, &err)) {
                std::fprintf(stderr, "v2: flight %s -- skipped\n", err.c_str());
                break;
            }
            mo.push_back(std::move(one));
        }
        if (mo.size() != size_t(kFlightFrames)) continue;
        // ...AND, ON THE GRID, THE SAME BEAT AT 22.5 / 45 / 67.5 DEGREES,
        // grown on every core (they are 1 cm: half a million cells each)
        std::vector<VoxModel> yaw;
        if (gridLock_) {
            std::vector<std::future<VoxModel>> jobs;
            for (int q = 0; q < songgen::kGridYaws; ++q)
                for (int f = 0; f < kFlightFrames; ++f)
                    jobs.push_back(std::async(std::launch::async, [s, q, f, humPaint] {
                        return humPaint ? songgen::airFrameAs(songgen::kHummingbird, songgen::Kind(s), f, float(q) * 0.39269908f)
                                        : songgen::flightFrame(songgen::Kind(s), f, float(q) * 0.39269908f);
                    }));
            for (auto &j : jobs) yaw.push_back(j.get());
        }
        Strip st;
        for (int f = 0; f < kFlightFrames; ++f) {
            int sx = 0, sy = 0, sz = 0;
            const int m = world.addFlyerModel(mo[size_t(f)], kNames[s], &sx, &sy, &sz, true, /*matchTol=*/1);   // (exact colours -- see birds.cpp kBirdMatch)
            if (m < 0) { st.model.clear(); break; }
            st.model.push_back(m);
        }
        if (gridLock_ && st.model.size() == size_t(kFlightFrames)) {
            for (int q = 0; q < songgen::kGridYaws; ++q)
                for (int f = 0; f < kFlightFrames; ++f) {
                    int sx = 0, sy = 0, sz = 0;
                    const int m = world.addFlyerModel(yaw[size_t(q * kFlightFrames + f)], kNames[s], &sx, &sy, &sz, true, /*matchTol=*/1);
                    if (m < 0) { st.yawModel.clear(); q = songgen::kGridYaws; break; }
                    st.yawModel.push_back(m);
                    st.bx[q] = sx, st.by[q] = sy, st.bz[q] = sz;
                }
        }
        if (st.model.size() == size_t(kFlightFrames)) {
            // WHICH INDEX THE PINK ONE LANDED ON. -1 if its art is missing,
            // and spawn() reads that as "keep the old refusal" -- a cherry
            // wood with no flyers is what this was before, so failing that
            // way costs nothing that was not already lost.
            if (s == kBirdWoodSpecies) pinkStrip_ = int(strips_.size());
            strips_.push_back(std::move(st));
        }
    }
    birds_.resize(kFlockBirds);
    hold_.clear();
    ready_ = !strips_.empty();
    if (ready_)
        std::printf("  flock    %zu songbird species in the air, %d frames each\n",
                    strips_.size(), kFlightFrames);
    return ready_;
}

void BirdFlock::pairUp() {
    for (size_t i = 0; i < birds_.size(); ++i) {
        Bird &b = birds_[i];
        if (b.chase < 0) continue;
        const Bird &o = birds_[size_t(b.chase)];
        const float dx = o.x - b.x, dz = o.z - b.z;
        const bool lost = !b.live || !o.live || o.sp != b.sp || o.chase >= 0 ||
                          dx * dx + dz * dz > kSongPairDropM * kSongPairDropM;
        if (lost || clock_ > b.chaseT) {
            b.chase = -1;
            b.pairAt = clock_ + kSongChaseCool;
        }
    }

    int live = 0, paired = 0;
    for (const Bird &b : birds_) {
        live += b.live ? 1 : 0;
        paired += (b.live && b.chase >= 0) ? 2 : 0;
    }
    if (live < 2 || (paired + 2) * 4 > live) return;

    for (size_t i = 0; i < birds_.size(); ++i) {
        Bird &b = birds_[i];
        if (!b.live || b.chase >= 0 || clock_ < b.pairAt || isChased(int(i))) continue;
        int best = -1;
        float bestD2 = kSongPairM * kSongPairM;
        for (size_t j = 0; j < birds_.size(); ++j) {
            if (j == i) continue;
            const Bird &o = birds_[j];
            if (!o.live || o.sp != b.sp || o.chase >= 0 || isChased(int(j))) continue;
            const float dx = o.x - b.x, dz = o.z - b.z;
            const float d2 = dx * dx + dz * dz;
            if (d2 >= bestD2) continue;
            bestD2 = d2;
            best = int(j);
        }
        if (best < 0) continue;
        b.chase = best;
        b.chaseT = clock_ + kSongChaseMin +
                   rnd(uint32_t(i), 0xC1u) * (kSongChaseMax - kSongChaseMin);
        return;   // one pair a pass -- see the note above
    }
}

void BirdFlock::put(World &world, int slot, const Bird &b) const {
    if (!b.live || strips_.empty()) {
        world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
        return;
    }
    // -- THE 1 cm BIRD NEVER LEAVES THE GRID -- see songgen::gridLock -----
    // The heading (angle from -z toward +x) quantised to 16; the part under
    // a quarter turn is the re-sampled model, the rest an exact quarter turn
    // of the instance; centred on the bird and snapped to whole cells. No
    // bank, no pitch.
    {
        const Strip &st = strips_[size_t(b.sp) % strips_.size()];
        if (gridLock_ && st.yawModel.size() == size_t(songgen::kGridYaws * kFlightFrames)) {
            const float phi = 3.14159265f - b.th;
            int idx = int(std::lround(phi / 0.39269908f));
            idx = ((idx % 16) + 16) % 16;
            const int sub = idx % songgen::kGridYaws, quarter = idx / songgen::kGridYaws;
            static const float kC[4] = {1.0f, 0.0f, -1.0f, 0.0f}, kS[4] = {0.0f, -1.0f, 0.0f, 1.0f};   // a = -quarter * 90
            const float k = drawScale_;
            const float c = kC[quarter] * k, sn = kS[quarter] * k;
            const float m[9] = {c, 0.0f, sn, 0.0f, k, 0.0f, -sn, 0.0f, c};
            const int fi = int(b.animClk) % kFlightFrames;
            const float hx = 0.5f * float(st.bx[sub]) * VOXEL_M, hy = 0.5f * float(st.by[sub]) * VOXEL_M,
                        hz = 0.5f * float(st.bz[sub]) * VOXEL_M;
            const float ox = m[0] * hx + m[1] * hy + m[2] * hz, oy = m[3] * hx + m[4] * hy + m[5] * hz,
                        oz = m[6] * hx + m[7] * hy + m[8] * hz;
            const float anchor[3] = {b.x, b.y, b.z};
            world.setFlyerInstance(slot, st.yawModel[size_t(sub * kFlightFrames + fi)], m,
                                   songgen::snapGrid(b.x - ox), songgen::snapGrid(b.y - oy),
                                   songgen::snapGrid(b.z - oz), nullptr, true, nullptr, anchor);
            return;
        }
    }
    const float hx = sinf(b.th), hz = cosf(b.th);
    const float fy = clampf(b.vyS / kSongSpeed * 3.0f, -0.6f, 0.6f);
    const float fl = sqrtf(1.0f + fy * fy);
    const float Fx = hx / fl, Fy = fy / fl, Fz = hz / fl;

    const float xl = maxf(1e-4f, sqrtf(Fx * Fx + Fz * Fz));
    const float ax = Fz / xl, az = -Fx / xl;                 // Xw0, up x F
    const float ux = Fy * az, uy = Fz * ax - Fx * az, uz = -Fy * ax;   // Zw0 = F x Xw0

    // ROLLS INTO THE TURN, and harder the faster it is going -- v.om/g.
    const float spd = kSongSpeed * (1.0f + clampf(-b.vyS * 0.45f, -0.28f, 0.5f));
    const float bank = clampf(spd * b.om / 9.81f * 1.8f, -0.5f, 0.5f);
    const float cb = cosf(bank), sb = sinf(bank);
    const float wx = ax * cb - ux * sb, wy = -uy * sb, wz = az * cb - uz * sb;
    const float bx = ux * cb + ax * sb, by = uy * cb, bz = uz * cb + az * sb;

    // COLUMNS ARE WHERE THE MODEL'S OWN AXES GO. World::place reads m by
    // ROWS (see the ox/oy/oz product in birds.h), so the image of the
    // model's local x is (m0, m3, m6).
    //
    // The strip is authored beak-along -z, which is the JS engine's "the
    // beak (model -depth) points along it" carried through toWorld's
    // Z-up-to-Y-up swap.
    const float k = drawScale_;   // the generated bird's voxel over VOXEL_M -- see init
    const float m[9] = {wx * k, bx * k, -Fx * k,
                        wy * k, by * k, -Fy * k,
                        wz * k, bz * k, -Fz * k};
    const Strip &st = strips_[size_t(b.sp) % strips_.size()];
    const int fi = int(b.animClk) % int(st.model.size());
    // THE BIRD, NOT ITS BOX, AND HERE IT MATTERS. This publish hands
    // place() the bird's position as the TRANSLATION -- the model's corner
    // -- and takes no half-box off at all, so the centre it derived was the
    // corner plus half of whichever of the seven flight frames is up. They
    // are not one size, so that centre bobbed a voxel or two a beat on top
    // of the flight, and the bob went into the motion vector. See
    // World::place, where the perched songbirds' version of this was
    // measured.
    const float anchor[3] = {b.x, b.y, b.z};
    // ...AND THE TURN, WHICH IS NOT HANDED IN. A flock wheels AND banks AND
    // pitches, and `spin` could only say the first: setFlyerInstance now
    // derives all three from `m` (user 2026-09-24, "creatures are
    // ghosting"). Bird::dth is no longer read here.
    // TURNED ABOUT ITS MIDDLE, NOT ITS CORNER (user 2026-10-12: "the song birds are jittery in the sky"): with the
    // bird's place as the model's corner every roll, pitch and wheel above swung the whole body round that corner --
    // half a box out, at drawScale -- and the flock's restless bank (b.om) shook it about. The frames all share one
    // flight grid, so its half box off the place keeps the body where the bird is.
    int sx = 0, sy = 0, sz = 0;
    float tx = b.x, ty = b.y, tz = b.z;
    if (world.flyerModelDims(st.model[size_t(fi)], &sx, &sy, &sz)) {
        const float gx = 0.5f * float(sx) * VOXEL_M, gy = 0.5f * float(sy) * VOXEL_M, gz = 0.5f * float(sz) * VOXEL_M;
        tx -= m[0] * gx + m[1] * gy + m[2] * gz;
        ty -= m[3] * gx + m[4] * gy + m[5] * gz;
        tz -= m[6] * gx + m[7] * gy + m[8] * gz;
    }
    world.setFlyerInstance(slot, st.model[size_t(fi)], m, tx, ty, tz, nullptr, true, nullptr, anchor);
}

}  // namespace v2
