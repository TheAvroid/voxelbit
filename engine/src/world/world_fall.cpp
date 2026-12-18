// ---------------------------------------------------------------------------
// world_fall.cpp -- World's setting a piece loose, plants cut free, static stone, the tilt and fall, ground contact.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"

namespace v2 {

int World::spawnDebris(Physics &ph, const std::vector<uint8_t> &vol, int n, const Vec3 &centre,
                    const Vec3 &vel, const Vec3 &spin, double nowMs, float yawRad,
                    const Solid *src, uint8_t takesAs,
                    float absorbR, uint32_t matBase,
                    // DID THIS COME OFF THE STATIC WORLD -- see Debris::severed
                    // and kBreakAfterMs. TRUE BY DEFAULT because that is what
                    // this door is for; the callers that build a body out of
                    // something already broken say so.
                    bool severed) {
    // -- A PIECE OF A MODEL WEARS THE MODEL'S COLOURS (user 2026-09-27:
    //    "when hitting bushes in the birch forest, the wood turns to birch
    //    color") -------------------------------------------------------
    // A model loaded with its OWN table (privateOnly_: the chaparral, the
    // boreal understory, the lily pads) stores ids that mean its colours
    // only through V6Instance::matBase. A chip or a cut piece built from
    // those voxels with matBase 0 reads them in the WOOD's table -- where
    // the same ids are the birch's bark and leaves. So a body cut from a
    // model inherits that model's table unless the caller says otherwise.
    if (matBase == 0u && src && src->modelKind >= 0) matBase = matBaseOf(*src);
    // ...a streamed tree's chip the same way: its kind's model's table (see kStreamTreeOwner)
    if (matBase == 0u && src && src->ownerChunk == kStreamTreeOwner) matBase = streamTreeMatBase(*src);
    // `src` is no longer read. buildWindow asks the world for everything
    // solid near the bite, which of course includes the rock it came out
    // of -- and also the one beside it, which naming a single source could
    // never have covered. Kept on the signature because the caller has it
    // and a tree being felled will want it.
    (void)src;
    if (n < 1 || vol.size() != size_t(n) * size_t(n) * size_t(n)) return -1;
    int count = 0;
    for (uint8_t v : vol)
        if (v != mat::AIR) ++count;
    // -- THE RULE, AT THE ONE DOOR IT CAN BE ENFORCED AT ---------------
    //
    // (user 2026-09-17: "whenever something breaks apart from the static
    //  terrain, it becomes a rigid body. This needs to become a RULE in
    //  the codebase. no matter what.")
    //
    // THIS LINE USED TO READ `count < 2` and it was the last place in the
    // engine where severed voxels could still simply cease to exist. The
    // comment defending it was v1's "a lone voxel is still not a chunk",
    // and as an argument about LITTER that is sound -- but it is an
    // argument about tidiness, and the rule above is not. A voxel that
    // left the static world and did not become a body is a voxel that
    // vanished, which is the exact complaint this rule exists to answer.
    //
    // kMinBodyVoxels is 1: whatever comes out, comes out as something.
    // See the RULE block over it for what is and is not covered.
    if (count < kMinBodyVoxels) return -1;
    // -- THE TWO FAMILY IDS, RESOLVED -- see the note above.
    //
    // ROCK AND SAND ARE THE ONLY TWO. Every other ground family is stored
    // as a concrete shade already (the grass, soil, litter and wheat ramps
    // are ids the mesher writes one of); these two are stored as ONE id and
    // spread on the device, which is exactly the spreading a loose body
    // does not get.
    std::vector<uint8_t> shaded = vol;
    const uint32_t cell = hashU32(uint32_t(int(std::floor(centre.x / VOXEL_M))),
                                  uint32_t(int(std::floor(centre.z / VOXEL_M))));
    const uint8_t stone =
        uint8_t(mat::STONE_0 + int(cell % uint32_t(mat::STONE_COUNT)));
    const uint8_t grain =
        uint8_t(mat::SAND_0 + int((cell >> 8) % uint32_t(mat::SAND_COUNT)));
    for (uint8_t &v : shaded) {
        if (v == mat::ROCK) v = stone;
        else if (v == mat::SAND) v = grain;
    }
    const int slot = spawnPiece(ph, shaded, n, count, centre, vel, spin, nowMs, yawRad,
                                takesAs, absorbR, matBase);
    // -- AND IT REMEMBERS THAT IT CAME OFF THE STATIC WORLD -----------
    //
    // See Debris::severed and kBreakAfterMs. Stamped here rather than in
    // spawnPiece because spawnPiece is ALSO how a piece of an already
    // broken body is made -- it is the slot allocator, not the door.
    if (slot >= 0) {
        debris_[size_t(slot)].severed = severed;
        debris_[size_t(slot)].voxSolid = count;
    }
    return slot;
}

int World::reclaimLoot(Physics &ph, int need, double nowMs, int keepSlot) {
    if (need <= 0) return 0;
    std::vector<std::pair<double, int>> old;
    for (int i = 0; i < kDebrisInstances; ++i) {
        const Debris &q = debris_[i];
        if (i == keepSlot || !q.live || !q.loot || q.felled || q.unseen || q.absorbing)
            continue;
        if (nowMs - q.bornMs < kFellReclaimAgeMs) continue;
        old.push_back({q.bornMs, i});
    }
    std::sort(old.begin(), old.end());
    const int n = mini(need, int(old.size()));
    for (int k = 0; k < n; ++k) retireDebris(ph, old[size_t(k)].second);
    if (n > 0) {
        std::printf("  shatter  made room: retired the %d oldest piece(s) of earlier "
                    "trees (asked for %d)\n", n, need);
        std::fflush(stdout);
    }
    return n;
}

int World::makeRoomForBodies(Physics &ph, int want, int maxVox) {
    int free = debrisFree();
    // Two passes: settled litter first, then any litter at all.
    for (int pass = 0; pass < 2 && free < want; ++pass) {
        for (;;) {
            if (free >= want) break;
            int victim = -1;
            double oldest = 0.0;
            for (int i = 0; i < kDebrisInstances; ++i) {
                const Debris &d = debris_[i];
                if (!d.live || d.felled || d.longBody || d.absorbing) continue;
                if (d.absorbR != kAbsorbNever || d.lifeMs <= 0.0) continue;
                if (d.voxels > maxVox) continue;
                // Pass 0 takes only what has stopped moving -- restT0 is
                // the sentinel until updateDebris has seen it still.
                if (pass == 0 && d.restT0 < -1e8) continue;
                if (victim < 0 || d.bornMs < oldest) {
                    victim = i;
                    oldest = d.bornMs;
                }
            }
            if (victim < 0) break;
            retireDebris(ph, victim);
            ++free;
        }
    }
    return free;
}

int World::spawnCutPlant(Physics &ph, const std::vector<uint8_t> &vol, int n, const Vec3 &centre,
                      float yawRad, uint8_t takesAs, double nowMs, uint32_t matBase) {
    if (n < 1 || vol.size() != size_t(n) * size_t(n) * size_t(n)) return -1;
    int slot = -1;
    for (int i = 0; i < kDebrisInstances; ++i)
        if (!debris_[i].live) { slot = i; break; }
    if (slot < 0) return -1;
    auto at = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(n) + size_t(y) * size_t(n) * size_t(n);
    };
    int x0 = n, x1 = -1, y0 = n, y1 = -1, z0 = n, z1 = -1, count = 0;
    for (int y = 0; y < n; ++y)
        for (int z = 0; z < n; ++z)
            for (int x = 0; x < n; ++x) {
                if (vol[at(x, y, z)] == mat::AIR) continue;
                x0 = mini(x0, x); x1 = maxi(x1, x);
                y0 = mini(y0, y); y1 = maxi(y1, y);
                z0 = mini(z0, z); z1 = maxi(z1, z);
                ++count;
            }
    if (x1 < 0) return -1;
    const int tx = x1 - x0 + 1, ty = y1 - y0 + 1, tz = z1 - z0 + 1;
    std::vector<uint8_t> trimmed(size_t(tx) * size_t(ty) * size_t(tz), mat::AIR);
    for (int y = 0; y < ty; ++y)
        for (int z = 0; z < tz; ++z)
            for (int x = 0; x < tx; ++x)
                trimmed[size_t(x) + size_t(z) * size_t(tx) + size_t(y) * size_t(tx) * size_t(tz)] =
                    vol[at(x + x0, y + y0, z + z0)];
    // THE CUBE'S MIDDLE IS `centre` AND IT WEARS THE MODEL'S QUARTER TURN
    // -- spawnPiece's frame -- so the trimmed box's corner is this far from
    // it, in the model's own axes.
    const Vec3 corner{(float(x0) - 0.5f * float(n)) * VOXEL_M,
                      (float(y0) - 0.5f * float(n)) * VOXEL_M,
                      (float(z0) - 0.5f * float(n)) * VOXEL_M};
    const float q[4] = {0.0f, std::sin(yawRad * 0.5f), 0.0f, std::cos(yawRad * 0.5f)};
    const Vec3 still{0.0f, 0.0f, 0.0f};
    if (!makeLooseBody(ph, slot, std::move(trimmed), tx, ty, tz, corner, centre, q, still, still,
                       /*felled=*/false, /*scenery=*/true, takesAs, float3{1.0f, 1.0f, 1.0f},
                       nowMs, nowMs, /*withWindow=*/false, /*cell0=*/VOXEL_M))
        return -1;
    Debris &d = debris_[size_t(slot)];
    d.matBase = matBase;   // the plant's own colours -- see spawnDebris
    // spawnDebris' two stamps: it came off the static world, this big.
    d.severed = true;
    d.voxSolid = count;
    // ...and spawnPiece's window, by the same rule.
    if (d.longBody) {
        d.winLo = Vec3{d.pos.x - d.halfM[0] - kStaticPadM, d.pos.y - d.halfM[1] - kStaticPadM,
                       d.pos.z - d.halfM[2] - kStaticPadM};
        d.winHi = Vec3{d.pos.x + d.halfM[0] + kStaticPadM, d.pos.y + d.halfM[1] + kStaticPadM,
                       d.pos.z + d.halfM[2] + kStaticPadM};
        d.window = buildSolidWindow(ph, d.winLo, d.winHi, false, /*reachGround=*/true, &d.winLo);
    } else {
        d.window = buildWindow(ph, d.pos);
        d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};
    }
    d.winCentre = d.pos;
    return slot;
}

int World::spawnHangerBody(Physics &ph, const std::vector<uint8_t> &vol, int n, const Vec3 &centre,
                        float yawRad, uint8_t takesAs, bool plant, double nowMs, uint32_t matBase) {
    looseFail_ = "no free slot";
    int slot = plant ? spawnCutPlant(ph, vol, n, centre, yawRad, takesAs, nowMs, matBase) : -1;
    if (plant) {
        // WHICH BODY IT BECAME, because the fallback is silent on screen:
        // a chip looks exactly like the bug this replaced.
        if (slot >= 0)
            std::printf("  cut      plant freed as a body of %d voxels, %zu box(es)\n",
                        debris_[size_t(slot)].voxSolid, debris_[size_t(slot)].boxes.size());
        else
            std::printf("  cut      plant freed as a CHIP -- %s\n",
                        looseFail_ ? looseFail_ : "?");
        std::fflush(stdout);
    }
    if (slot >= 0) return slot;
    const Vec3 still{0.0f, 0.0f, 0.0f};
    slot = spawnDebris(ph, vol, n, centre, still, still, nowMs, yawRad, nullptr, takesAs, kAbsorbAnywhere,
                       matBase);
    if (slot >= 0 && plant) markScenery(slot);
    return slot;
}

int World::spawnPiece(Physics &ph, const std::vector<uint8_t> &vol, int n, int count,
                   const Vec3 &centre, const Vec3 &vel, const Vec3 &spin, double nowMs,
                   float yawRad, uint8_t takesAs,
                   float absorbR, uint32_t matBase) {
    if (count <= 0) return -1;
    int slot = -1;
    for (int i = 0; i < kDebrisInstances; ++i)
        if (!debris_[i].live) { slot = i; break; }
    if (slot < 0) return -1;   // the world is already as busy as it is allowed to be

    // -------------------------------------------------------------------
    // THE TIGHT BOX AND THE CENTRE OF MASS, which is how v1 builds a body
    // (sim/physics.js, phBuildBody0: com, the folded-in bbox, rMax).
    //
    // The carve hands over a (2r+1) cube with the piece somewhere inside
    // it, and most of that cube is air. Using the CUBE's middle as the
    // body's centre spins the piece about a point that is not its own --
    // it orbits instead of tumbling -- and using the cube's extent as the
    // collider makes a 30 cm chip collide like a 70 cm one.
    //
    // So the volume is trimmed to what is actually in it, the body is
    // placed at the voxels' centre of mass, and the mesh is offset back to
    // meet it.
    // -------------------------------------------------------------------
    int x0 = n, x1 = -1, y0 = n, y1 = -1, z0 = n, z1 = -1;
    double sxm = 0.0, sym = 0.0, szm = 0.0;
    for (int y = 0; y < n; ++y)
        for (int z = 0; z < n; ++z)
            for (int x = 0; x < n; ++x) {
                if (vol[size_t(x) + size_t(z) * size_t(n) + size_t(y) * size_t(n) * size_t(n)]
                    == mat::AIR)
                    continue;
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
                if (z < z0) z0 = z;
                if (z > z1) z1 = z;
                sxm += double(x) + 0.5;
                sym += double(y) + 0.5;
                szm += double(z) + 0.5;
            }
    if (x1 < 0) return -1;
    const int tx = x1 - x0 + 1, ty = y1 - y0 + 1, tz = z1 - z0 + 1;
    std::vector<uint8_t> trimmed(size_t(tx) * size_t(ty) * size_t(tz), mat::AIR);
    for (int y = 0; y < ty; ++y)
        for (int z = 0; z < tz; ++z)
            for (int x = 0; x < tx; ++x)
                trimmed[size_t(x) + size_t(z) * size_t(tx) +
                        size_t(y) * size_t(tx) * size_t(tz)] =
                    vol[size_t(x + x0) + size_t(z + z0) * size_t(n) +
                        size_t(y + y0) * size_t(n) * size_t(n)];

    const auto kp0 = std::chrono::steady_clock::now();
    const VoxMesh mesh = meshVolume(trimmed, tx, ty, tz, VOXEL_M, /*resolveShades=*/true);
    if (mesh.triCount() == 0) return -1;
    const auto kp1 = std::chrono::steady_clock::now();
    const double kq[5] = {blasAcquireMs_, blasUpdateMs_, blasPrebuildMs_, blasResultMs_, blasCreateMs_};
    Blas b = recordLooseBuild(mesh);   // NOT buildBlas: see the note there
    if (!b.valid()) return -1;
    const auto kp2 = std::chrono::steady_clock::now();
    killProfSplit_[0] += blasAcquireMs_ - kq[0], killProfSplit_[1] += blasUpdateMs_ - kq[1];
    killProfSplit_[2] += blasPrebuildMs_ - kq[2], killProfSplit_[3] += blasResultMs_ - kq[3];
    killProfSplit_[4] += blasCreateMs_ - kq[4];
    killProfMesh_ += std::chrono::duration<double, std::milli>(kp1 - kp0).count();
    killProfBlas_ += std::chrono::duration<double, std::milli>(kp2 - kp1).count();

    // The centre of mass, in the cube's voxels and then in metres from the
    // cube's own middle -- which is where the caller said the bite was.
    const double cmx = sxm / double(count), cmy = sym / double(count),
                 cmz = szm / double(count);
    const float half = 0.5f * float(n);
    const Vec3 comOff{float(cmx - double(half)) * VOXEL_M,
                      float(cmy - double(half)) * VOXEL_M,
                      float(cmz - double(half)) * VOXEL_M};

    Debris &d = debris_[slot];
    // SET BEFORE ANYTHING ELSE ABOUT THE PIECE, because the slot is
    // RECYCLED: whatever body last used it left its own table here, and a
    // rock chip taking a dead koi's slot would come up wearing the koi's
    // private entries. See Debris::matBase.
    d.matBase = matBase;
    d.blas = std::move(b);
    d.triOffset = pool_.upload(ctx_, mesh.tri);
    d.tris = mesh.tri.size();
    d.voxels = count;
    d.halfM[0] = 0.5f * float(tx) * VOXEL_M;
    d.halfM[1] = 0.5f * float(ty) * VOXEL_M;
    d.halfM[2] = 0.5f * float(tz) * VOXEL_M;
    // The trimmed mesh's corner, relative to the centre of mass.
    d.originOff = Vec3{float(double(x0) - cmx) * VOXEL_M, float(double(y0) - cmy) * VOXEL_M,
                       float(double(z0) - cmz) * VOXEL_M};
    // ...and the body itself stands at the centre of mass, not at the
    // middle of the cube the carve happened to hand over.
    // THE OFFSET IS IN THE MODEL'S AXES, NOT THE WORLD'S.
    //
    // A boulder is placed with a quarter turn, and carveModel records the
    // spoil by walking THAT MODEL'S voxel grid. So the step from the bite's
    // centre to the piece's centre of mass means nothing in the world until
    // it is turned the same way -- and the body has to be born wearing that
    // turn too, or the piece is the right voxels in the wrong orientation,
    // which is what makes it read as a different chunk from the hole.
    const float cyaw = std::cos(yawRad), syaw = std::sin(yawRad);
    const Vec3 com{centre.x + comOff.x * cyaw + comOff.z * syaw, centre.y + comOff.y,
                   centre.z - comOff.x * syaw + comOff.z * cyaw};
    d.bornMs = nowMs;
    d.absorbing = false;
    d.absorbR = absorbR;
    // -- AND IT IS NOT A CORPSE UNTIL SOMETHING SAYS SO -----------------
    //
    // (user 2026-09-15: "when hitting objects with the stone tools, the
    // chunks are just dissapearing instead of floating towards the
    // player".)
    //
    // A FRESH BODY IN A USED SLOT. hurtT0 is what marks a piece of a killed
    // animal -- it draws the red and, half a second later, retires it. The
    // slots are a pool of sixty-four and a kill takes up to eight of them,
    // so after one rabbit those eight slots carried a hurtT0 from the last
    // thing that died: the next chip of stone cut in one of them inherited
    // it and was retired at 500 ms.
    //
    // WHICH IS EXACTLY WHEN THE ABSORB STARTS (kAbsorbWaitMs), so what the
    // player saw was a chunk that vanished at the precise moment it should
    // have lifted off toward them -- and only after they had killed
    // something, which is what made it look like a different feature.
    //
    // Beside `absorbing`, because it is the same kind of fact: state that
    // belongs to the last occupant and must not outlive it.
    d.hurtT0 = -1e9;
    d.restT0 = -1e9;
    d.netRefT = -1e9, d.netStill = false, d.braked = false;   // (the freeze's own clocks: this body's, not the slot's last)
    d.live = true;
    // ---- IT BECOMES A RIGID BODY -------------------------------------
    //
    // A convex hull of this piece's own voxel corners, at granite's
    // density, born exactly where its voxels were and wearing the model's
    // own quarter turn so it lines up with the hole. No velocity, no spin,
    // no impulse: gravity and contacts are the only things that touch it
    // from here until the player collects it.
    //
    // The cloud is in the MODEL'S axes relative to the centre of mass,
    // which is the same frame the drawn mesh is in -- so the shape the
    // solver holds and the shape you can see are the same shape, and the
    // body turns about its middle rather than orbiting a corner.
    std::vector<Vec3> cloud;
    cloud.reserve(size_t(count) * 8);
    {
        // EACH CORNER ONCE (2026-10-07, the kill hitch): neighbouring voxels share
        // corners, so the cloud was up to eight copies of every point and the cook
        // paid for all of them -- 24 ms for a bear's sixty pieces. The hull of the
        // unique corners is the same hull.
        const int stride = 1 + count / 512;   // a big chip need not send every corner
        int seen = 0;
        std::vector<uint32_t> corners;
        corners.reserve(size_t(count) * 8);
        for (int y = 0; y < ty; ++y)
            for (int z = 0; z < tz; ++z)
                for (int x = 0; x < tx; ++x) {
                    if (trimmed[size_t(x) + size_t(z) * size_t(tx) +
                                size_t(y) * size_t(tx) * size_t(tz)] == mat::AIR)
                        continue;
                    if ((seen++ % stride) != 0) continue;
                    for (int c = 0; c < 8; ++c)
                        corners.push_back(uint32_t(x + ((c & 1) ? 1 : 0)) |
                                          (uint32_t(y + ((c & 2) ? 1 : 0)) << 10) |
                                          (uint32_t(z + ((c & 4) ? 1 : 0)) << 20));
                }
        std::sort(corners.begin(), corners.end());
        corners.erase(std::unique(corners.begin(), corners.end()), corners.end());
        for (const uint32_t k : corners) {
            const int x = int(k & 1023u), y = int((k >> 10) & 1023u), z = int(k >> 20);
            const float px = float(x0 + x) - float(cmx);
            const float py = float(y0 + y) - float(cmy);
            const float pz = float(z0 + z) - float(cmz);
            // A HAIR SMALLER THAN ITS VOXELS. A bite is a digital sphere and its
            // convex hull cuts the corners off that staircase -- so parts of the
            // hull lie OUTSIDE the voxels that were removed, which is to say
            // inside the stone that was not. Born like that the piece is
            // penetrating on frame one and gets pushed, which is the pop this
            // whole exercise is about not having. Five per cent is two
            // centimetres on a chip and it is invisible.
            cloud.push_back(Vec3{px * VOXEL_M * kHullShrink, py * VOXEL_M * kHullShrink,
                                 pz * VOXEL_M * kHullShrink});
        }
    }
    // WHAT IT IS MADE OF (2026-09-30, core/physrules.h): every chip was
    // stone-heavy, a splinter of wood and a dead rabbit's piece included.
    const auto kp3 = std::chrono::steady_clock::now();
    d.phys = ph.addChunkBody(cloud.data(), int(cloud.size()), com, yawRad, densityOfTakes(takesAs));
    killProfBody_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - kp3).count();
    // -- ...AND IT LEAVES WITH WHATEVER IT WAS THROWN AT -----------------
    //
    // (user 2026-09-15: "have the life pop up more upon death. its not
    // really noticable".)
    //
    // THE VELOCITY WAS BEING DISCARDED. These two lines were `(void)vel;
    // (void)spin;` -- correct for the caller this function was written for,
    // and only for that one. A swing's chip is deliberately given no throw
    // at all ("NO THROW, NO SPIN, NO NUDGE CLEAR" -- see the note at the
    // swing's own spawnDebris), so dropping the arguments cost that path
    // nothing and nobody noticed.
    //
    // shatterFlyer SHARES THIS FUNCTION AND DOES WANT A LAUNCH. So the
    // corpse's pop has never once been applied: the burst velocity was
    // computed, passed down, and thrown away here. Raising it from v1's
    // 0.6-1.0 m/s to 1.9-2.9 and then to 3.8-5.1 changed nothing either
    // time, which is exactly what "its not really noticable" was reporting
    // -- the pieces were only ever coming apart and falling, and the small
    // rise a test could see was the birth-lift, not a throw.
    //
    // GUARDED ON ZERO rather than made a parameter, so the chip keeps its
    // no-throw by saying what it means -- it passes a zero vector -- and no
    // caller has to opt in to being obeyed.
    if (d.phys >= 0 && (vel.x != 0.0f || vel.y != 0.0f || vel.z != 0.0f ||
                        spin.x != 0.0f || spin.y != 0.0f || spin.z != 0.0f))
        ph.setVelocity(d.phys, vel, spin);
    {
        // A golden-angle turn per slot, so neighbours lean differently.
        const float wa = float(slot) * 2.39996323f;
        d.wobbleAxis = Vec3{std::cos(wa), 0.35f, std::sin(wa)};
        const float wl = sqrtf(d.wobbleAxis.x * d.wobbleAxis.x + 0.1225f +
                               d.wobbleAxis.z * d.wobbleAxis.z);
        d.wobbleAxis = Vec3{d.wobbleAxis.x / wl, d.wobbleAxis.y / wl, d.wobbleAxis.z / wl};
    }
    // ...AND IT KEEPS ITS OWN VOXELS, so a tool can hit the chip where the
    // chip actually is. The trimmed volume, whose corner is originOff --
    // the same frame the mesh and the hull are in. See Debris::vox.
    d.vox = std::move(trimmed);
    d.vsx = tx;
    d.vsy = ty;
    d.vsz = tz;
    d.takesAs = takesAs;
    d.pos = com;
    d.quat[0] = 0.0f;
    d.quat[1] = std::sin(yawRad * 0.5f);
    d.quat[2] = 0.0f;
    d.quat[3] = std::cos(yawRad * 0.5f);
    // ...AND THE STONE AROUND IT BECOMES SOMETHING TO FALL AGAINST.
    //
    // WHICH KIND OF WINDOW DEPENDS ON HOW BIG IT IS -- see kLongBodyM. A
    // chip takes the fixed 3.2 m cube; anything longer than that cube's own
    // half-span takes a window cut to its bounds, the way a felled tree
    // does, because a body wider than its collider has no floor at its ends.
    d.longBody = 2.0f * maxf(d.halfM[0], maxf(d.halfM[1], d.halfM[2])) > kLongBodyM;
    // ...UNLESS IT IS A PIECE OF A CORPSE, which joins the one window cut for the
    // whole body (see shatterFlyer) -- or, with nothing near to stand on, none
    const auto corpseWin = pieceWindow_ >= 0 ? winShared_.find(pieceWindow_) : winShared_.end();
    if (pieceWindow_ == -2) {
        d.window = -1;
        d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};
    } else if (corpseWin != winShared_.end()) {
        ++winRefs_[pieceWindow_];
        d.window = pieceWindow_;
        d.winLo = corpseWin->second.lo;
        d.winHi = corpseWin->second.hi;
    } else if (d.longBody) {
        d.winLo = Vec3{com.x - d.halfM[0] - kStaticPadM, com.y - d.halfM[1] - kStaticPadM,
                       com.z - d.halfM[2] - kStaticPadM};
        d.winHi = Vec3{com.x + d.halfM[0] + kStaticPadM, com.y + d.halfM[1] + kStaticPadM,
                       com.z + d.halfM[2] + kStaticPadM};
        d.window = buildSolidWindow(ph, d.winLo, d.winHi, d.felled, /*reachGround=*/true, &d.winLo);
    } else {
        d.window = buildWindow(ph, com);
        // A CUBE -- and spawnPiece sets fields one at a time, so say so
        // rather than inherit a box from the slot's last occupant.
        d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};
    }
    d.winCentre = com;
    debrisDirty_ = true;
    return slot;
}

void World::modelBoxes(const std::vector<uint8_t> &vol, int sx, int sy, int sz,
                           const ModelCollider *trunk, std::vector<VoxBox> *out) {
    out->clear();
    if (vol.empty() || sx <= 0 || sy <= 0 || sz <= 0) return;
    const int q = maxi(1, int(kStaticCellM / VOXEL_M + 0.5f));
    const int nx = (sx + q - 1) / q, ny = (sy + q - 1) / q, nz = (sz + q - 1) / q;
    const int need = trunk ? maxi(1, int(float(q * q * q) * kStaticFillFrac)) : 1;
    // A STANDING TREE IS ITS TRUNK, exactly as a falling one is -- see
    // kFellFillFrac, which is the same argument from the other side. The
    // first version of this gave the canopy to the solver on a fill
    // fraction alone and MEASURED two felled pines in three hanging up at
    // 26 and 30 degrees, caught on a neighbour's needles. What stops a
    // falling log is another trunk.
    float bcx = 0.0f, bcz = 0.0f, bhx = 0.0f, bhz = 0.0f;
    if (trunk) {
        bcx = float(sx) * VOXEL_M * 0.5f + trunk->baseCX;
        bcz = float(sz) * VOXEL_M * 0.5f + trunk->baseCZ;
        bhx = maxf(kTrunkPadM, float(trunk->baseX) * VOXEL_M * 0.5f + kTrunkPadM);
        bhz = maxf(kTrunkPadM, float(trunk->baseZ) * VOXEL_M * 0.5f + kTrunkPadM);
    }
    greedyBoxes(
        nx, ny, nz, Vec3{0.0f, 0.0f, 0.0f}, kStaticCellM,
        [&](int i, int j, int k) {
            if (trunk) {
                const float mx = (float(i) + 0.5f) * kStaticCellM;
                const float mz = (float(k) + 0.5f) * kStaticCellM;
                if (fabsf(mx - bcx) > bhx || fabsf(mz - bcz) > bhz) return false;
            }
            int n = 0;
            for (int b = 0; b < q; ++b)
                for (int c = 0; c < q; ++c)
                    for (int e = 0; e < q; ++e) {
                        const int x = i * q + e, y = j * q + b, z = k * q + c;
                        if (x >= sx || y >= sy || z >= sz) continue;
                        if (vol[size_t(x) + size_t(z) * size_t(sx) +
                                size_t(y) * size_t(sx) * size_t(sz)] != mat::AIR)
                            if (++n >= need) return true;
                    }
            return false;
        },
        out, kStaticMaxBoxes);
}

auto World::boxesFor(const Solid &s) -> const std::vector<VoxBox> & {
    static const std::vector<VoxBox> none;
    if (s.modelKind < 0) return none;
    const ModelTemplate &t = templateFor(s.modelKind, s.modelIndex);
    if (t.volume.empty()) return none;
    const auto dit = damaged_.find({s.ownerChunk, int(s.decorSlot)});
    if (dit != damaged_.end()) {
        Damaged &dm = dit->second;
        if (dm.boxSeq != dm.seq) {
            modelBoxes(dm.vol, t.sx, t.sy, t.sz, s.modelKind == 0 ? &t.col : nullptr,
                       &dm.boxes);
            dm.boxSeq = dm.seq;
        }
        return dm.boxes;
    }
    if (!t.staticBuilt) {
        modelBoxes(t.volume, t.sx, t.sy, t.sz, s.modelKind == 0 ? &t.col : nullptr,
                   &t.staticBoxes);
        t.staticBuilt = true;
    }
    return t.staticBoxes;
}

bool World::stumpBox(const Solid &sl, VoxBox *out) const {
    const ModelTemplate &t = templateFor(sl.modelKind, sl.modelIndex);
    if (t.volume.empty() || t.sx <= 0 || t.sy <= 0 || t.sz <= 0) return false;
    const auto dit = damaged_.find({sl.ownerChunk, int(sl.decorSlot)});
    const std::vector<uint8_t> &vol = dit != damaged_.end() ? dit->second.vol : t.volume;
    const int sx = t.sx, sy = t.sy, sz = t.sz;
    if (vol.size() != size_t(sx) * size_t(sy) * size_t(sz)) return false;
    const float bcx = float(sx) * VOXEL_M * 0.5f + t.col.baseCX;
    const float bcz = float(sz) * VOXEL_M * 0.5f + t.col.baseCZ;
    const float bhx = float(t.col.baseX) * VOXEL_M * 0.5f + kTrunkPadM;
    const float bhz = float(t.col.baseZ) * VOXEL_M * 0.5f + kTrunkPadM;
    const int i0 = maxi(0, int(std::floor((bcx - bhx) / VOXEL_M)));
    const int i1 = mini(sx - 1, int(std::ceil((bcx + bhx) / VOXEL_M)) - 1);
    const int k0 = maxi(0, int(std::floor((bcz - bhz) / VOXEL_M)));
    const int k1 = mini(sz - 1, int(std::ceil((bcz + bhz) / VOXEL_M)) - 1);
    if (i0 > i1 || k0 > k1) return false;
    auto at = [&](int x, int y, int z) {
        return vol[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)] != mat::AIR;
    };
    int top = -1, bot = sy;
    for (int y = 0; y < sy; ++y)
        for (int z = k0; z <= k1; ++z)
            for (int x = i0; x <= i1; ++x)
                if (at(x, y, z)) {
                    top = maxi(top, y);
                    bot = mini(bot, y);
                    z = k1 + 1;
                    break;
                }
    if (top < 0) return false;
    int x0 = INT_MAX, x1 = INT_MIN, z0 = INT_MAX, z1 = INT_MIN;
    for (int y = maxi(bot, top - 2); y <= top; ++y)
        for (int z = k0; z <= k1; ++z)
            for (int x = i0; x <= i1; ++x)
                if (at(x, y, z)) {
                    x0 = mini(x0, x), x1 = maxi(x1, x);
                    z0 = mini(z0, z), z1 = maxi(z1, z);
                }
    if (x0 > x1) return false;
    const float lx0 = (float(x0) + 0.5f) * VOXEL_M, lx1 = (float(x1) + 0.5f) * VOXEL_M;
    const float lz0 = (float(z0) + 0.5f) * VOXEL_M, lz1 = (float(z1) + 0.5f) * VOXEL_M;
    const float ly0 = float(bot) * VOXEL_M - 0.3f, ly1 = float(top + 1) * VOXEL_M - kStumpGapM;
    if (ly1 <= ly0) return false;
    solidWorldSpace(sl, 0.5f * (lx0 + lx1), 0.5f * (lz0 + lz1), &out->cx, &out->cz);
    const bool swap = (sl.yaw & 1) != 0;
    const float hx = maxf(0.5f * VOXEL_M, 0.5f * (lx1 - lx0)), hz = maxf(0.5f * VOXEL_M, 0.5f * (lz1 - lz0));
    out->hx = swap ? hz : hx;
    out->hz = swap ? hx : hz;
    out->cy = sl.baseY + 0.5f * (ly0 + ly1);
    out->hy = 0.5f * (ly1 - ly0);
    return true;
}

int World::buildSolidWindow(Physics &ph, const Vec3 &loIn, const Vec3 &hi, bool skipTrees,
                         bool reachGround, Vec3 *loOut,
                         bool skipStumps, long long skipChunk, int skipSlot, bool skipGround) {
    if (!ph.available()) return -1;
    static const bool wprof = std::getenv("V2_DEBRIS_PROF") != nullptr;
    const auto wT0 = std::chrono::steady_clock::now();
    double wNear = 0.0, wModels = 0.0, wGround = 0.0;
    size_t wBoxModel = 0;
    Vec3 lo = loIn;
    if (reachGround && !level_) {
        TerrainMemo memo;
        const int i0 = int(std::floor(lo.x / VOXEL_M)), i1 = int(std::floor(hi.x / VOXEL_M));
        const int j0 = int(std::floor(lo.z / VOXEL_M)), j1 = int(std::floor(hi.z / VOXEL_M));
        int low = INT_MAX, high = INT_MIN;
        for (int j = j0; j <= j1; j += kFellGroundStep)
            for (int i = i0; i <= i1; i += kFellGroundStep) {
                const int top = bodyTerrainTopAt(i, j, memo);
                low = mini(low, top);
                high = maxi(high, top);
            }
        if (low != INT_MAX) {
            // A floor box is kFellGroundThickM deep under its top; the
            // bottom has to reach below that or the filter drops it.
            const float floorY = float(low + 1) * VOXEL_M - kFellGroundThickM - 0.5f;
            // ...within reason: a piece forty metres over a ravine gets a
            // new window as it falls, the ordinary way. MEASURED TO THE
            // NEAREST GROUND, the highest in the footprint, and extended to
            // the lowest: on a steep birch slope (14 m of relief across a
            // 14 m window) the lowest ground was 31 m under pieces that
            // were 16 m over the nearest, and the reach refused them all.
            const float nearY = float(high + 1) * VOXEL_M;
            if (floorY < lo.y && lo.y - nearY < kWinGroundReachM) lo.y = floorY;
        }
    }
    // -- ...AND THE LEVEL'S FLOOR, REACHED FOR AND LAID FIRST -------------------------------------------------------------
    //
    // (user 2026-12-18, fps.bat: "a tree fell through the map" -- and the run's steps went 20 -> 360 ms after it, until
    //  PhysX faulted in a worker thread.)
    //
    // THE REACH ABOVE IS THE TERRAIN'S, and in the level nothing took a window down to the floor. A level tree shot
    // through high on its trunk (the TDM's rounds cut it anywhere) had a window ending kStaticPadM under its butt, with no
    // floor in it; it got one only when a rebuild's pad happened to reach the floor -- as the tree was already arriving.
    // The greybox's floors are ONE VOXEL thick, so a static slab handed to the solver under a body already moving into it
    // was passed straight through: it fell for good, the CCD sweeps grew with its speed and every step cost more.
    //
    // So, as for the terrain: the floor under the footprint (the first solid voxel down each column from the window's top,
    // sampled every kFellGroundStep), the window taken down to the lowest of it within kWinGroundReachM, and a box per run
    // of equal floor at least kLevelFloorMinM thick, laid BEFORE everything else below -- the tiled level fills top down to
    // kStaticMaxBoxes, and the floor is its last row, the first thing a dense map's walls and crowns crowd out.
    std::vector<VoxBox> levelFloor;
    if (reachGround && level_ && !levelVol_.empty()) {
        constexpr float kLevelFloorMinM = 0.5f;
        const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
        const int step = kFellGroundStep;
        const int i0 = maxi(0, int(std::floor((lo.x - kLevelAtX) / VOXEL_M)));
        const int i1 = mini(SX - 1, int(std::floor((hi.x - kLevelAtX) / VOXEL_M)));
        const int k0 = maxi(0, int(std::floor((lo.z - kLevelAtZ) / VOXEL_M)));
        const int k1 = mini(SZ - 1, int(std::floor((hi.z - kLevelAtZ) / VOXEL_M)));
        const int yTop = mini(SY - 1, int(std::floor((hi.y - kLevelAtY) / VOXEL_M)));
        const int yLow = maxi(0, int(std::floor((lo.y - kWinGroundReachM - kLevelAtY) / VOXEL_M)));
        // (the floor's top voxel in a column, -1 for none; `depth` its solid run, up to a metre)
        const auto floorAt = [&](int x, int z, int *depth) {
            for (int y = yTop; y >= yLow; --y) {
                if (levelVol_.get(x, y, z) == mat::AIR) continue;
                int d = 1;
                while (d < 10 && y - d >= 0 && levelVol_.get(x, y - d, z) != mat::AIR) ++d;
                *depth = d;
                return y;
            }
            return -1;
        };
        if (i0 <= i1 && k0 <= k1 && yTop >= yLow) {
            int lowY = INT_MAX, highY = INT_MIN;
            for (int k = k0; k <= k1; k += step) {
                int runX = i0, runY = -2, runD = 0;
                for (int i = i0; i <= i1 + step; i += step) {
                    int d = 0;
                    const int y = i <= i1 ? floorAt(i, k, &d) : -2;
                    if (i <= i1 && y >= 0) lowY = mini(lowY, y), highY = maxi(highY, y);
                    if (y == runY && d == runD) continue;
                    if (runY >= 0) {
                        const float thick = maxf(kLevelFloorMinM, float(runD) * VOXEL_M);
                        VoxBox b;
                        const float x0 = kLevelAtX + float(runX) * VOXEL_M, x1 = kLevelAtX + float(mini(i, i1 + 1)) * VOXEL_M;
                        b.cx = 0.5f * (x0 + x1);
                        b.hx = 0.5f * (x1 - x0);
                        b.cz = kLevelAtZ + (float(k) + 0.5f * float(step)) * VOXEL_M;
                        b.hz = 0.5f * float(step) * VOXEL_M;
                        b.cy = kLevelAtY + float(runY + 1) * VOXEL_M - 0.5f * thick;
                        b.hy = 0.5f * thick;
                        levelFloor.push_back(b);
                    }
                    runX = i, runY = y, runD = d;
                }
            }
            // THE WINDOW DOWN TO IT: the tiled level below is sampled over [lo, hi] too, so the floor's own voxels count
            if (lowY != INT_MAX) {
                const float floorY = kLevelAtY + float(lowY + 1) * VOXEL_M - kFellGroundThickM - 0.5f;
                const float nearY = kLevelAtY + float(highY + 1) * VOXEL_M;
                if (floorY < lo.y && lo.y - nearY < kWinGroundReachM) lo.y = floorY;
            }
        }
    }
    if (loOut) *loOut = lo;
    const Vec3 c{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    const float reach = 0.5f * maxf(hi.x - lo.x, hi.z - lo.z) + 24.0f;
    const auto wT1 = std::chrono::steady_clock::now();
    collidersNear(c, reach, &winSolids_);
    streamSolidsNear(c, reach, &winSolids_);   // the streamed wood too -- see appendStreamTreeBoxes
    wNear = msSince(wT1);
    const auto wT2 = std::chrono::steady_clock::now();
    winTreesCut_ = 0;
    winTreesIn_ = 0;
    winBoxes_.clear();
    winCrown_.clear();
    winTreeTrunk_.clear();
    // (the level's floor first -- see above: nothing below can crowd it out of the cap)
    for (const VoxBox &b : levelFloor) {
        if (winBoxes_.size() >= kStaticMaxBoxes) break;
        winBoxes_.push_back(b);
    }
    for (const Solid &sl : winSolids_) {
        if (sl.ownerChunk == kStreamTreeOwner) {   // its own voxels, or its trunk -- see the rule in world.h
            bool ownStumpOff = false;   // (a hinged tree's own stump -- see joltOwnStumpOff_)
            for (const auto &hs : joltOwnStumpOff_) ownStumpOff = ownStumpOff || hs.second == int(sl.decorSlot);
            if (ownStumpOff) continue;
            // (a raw falling tree's window: an untouched tree is its whole shape -- appendCrownBoxes -- not its column too)
            if (winCrownBody_ >= 0 && !sl.vol && !sl.standable && !sl.toolOnly) appendCrownBoxes(sl, lo, hi);
            else appendStreamTreeBoxes(sl, lo, hi);
            if (winBoxes_.size() >= kStaticMaxBoxes) break;
            continue;
        }
        if (!sl.vol || sl.hx <= 0.0f) continue;
        // modelKind 0 IS A TREE -- the same test fellTree uses for isTree.
        // A STUMP IS A PENDING ENTRY IN stumpQueue_: the part of a felled
        // tree still standing in the ground until its trunk comes apart.
        bool stump = false;
        if (sl.modelKind == 0 && skipStumps)
            for (const PendingStump &q : stumpQueue_)
                if (q.chunk == sl.ownerChunk && q.slot == int(sl.decorSlot)) {
                    stump = true;
                    break;
                }
        // (A stump is NOT kept in a felled trunk's window. Tried
        //  2026-09-22 for "the top half of the tree clips through the
        //  bottom trunk": --fell-test's `stump` column measured 0 of the
        //  trunk's voxels inside its stump through the whole fall WITHOUT
        //  it, and WITH it an oak hinged on the stump and was only 24
        //  degrees over at 4.5 s against 89 -- it would come apart standing.
        //  debrisInStump is the measure to use before trying it again.)
        // -- ...SO IT IS KEPT AS ONE EXACT BOX (user 2026-09-29: "when I cut
        //    down a tree, the top part of the tree clips through the bottom
        //    part of the tree. prevent this from happening. they should
        //    have hitboxes in relation to one another") ------------------
        // What hinged the oak in 2026-09-22 was not the stump but its
        // COLLIDER: a standing tree's boxes are 0.4 m cells at 15 % fill
        // padded kTrunkPadM wide, so the cell the cut ran through still
        // counted and the "stump" stood up to 0.4 m over the cut and 0.2 m
        // past the bark -- the top was born wedged in it. Left out instead,
        // the top dropped onto nothing and fell THROUGH its stump (--fell-test
        // V2_FELL_BIGGEST: 357 voxels inside it at 0.5 s). stumpBox is the
        // cut face itself, a hair under it: the top lands on it, hinges on
        // its edge and goes over. See stumpBox.
        if (skipTrees && sl.modelKind == 0 && skipSlot >= 0 && sl.ownerChunk == skipChunk &&
            int(sl.decorSlot) == skipSlot) {
            VoxBox w;
            if (stumpBox(sl, &w) && w.cx + w.hx >= lo.x && w.cx - w.hx <= hi.x && w.cy + w.hy >= lo.y &&
                w.cy - w.hy <= hi.y && w.cz + w.hz >= lo.z && w.cz - w.hz <= hi.z)
                winBoxes_.push_back(w);
            continue;
        }
        // -- ...AND THE NEIGHBOURS' TRUNKS STAY IN (user 2026-09-29: "when the
        //    tree fells, dont let it clip through other trees. make them have
        //    hitboxes in relation to each other") ---------------------------
        // A standing tree's boxes are its TRUNK column only (see modelBoxes:
        // "what stops a falling log is another trunk"), so keeping them costs
        // none of the crown snags that took the trees out of this window: the
        // falling tree meets the other trunks and leans on or rolls off them,
        // and passes through their needles. V2_FELL_SKIPTREES=1 is the old
        // "every other tree out", for an A/B.
        static const bool kSkipAllTrees = std::getenv("V2_FELL_SKIPTREES") != nullptr;
        if (skipTrees && sl.modelKind == 0 && kSkipAllTrees) { ++winTreesCut_; continue; }
        static const char *skipK = std::getenv("V2_FELL_SKIPKIND");   // test: "89" leaves kinds 8 and 9 out
        if (skipTrees && skipK && sl.modelKind >= 0 && sl.modelKind <= 9 &&
            std::strchr(skipK, char('0' + sl.modelKind)))
            continue;
        if (skipTrees && std::getenv("V2_FELL_WHY") && sl.baseY <= hi.y && sl.top >= lo.y)
            std::printf("  window   kind %d at (%.1f, %.1f) base %.2f top %.2f\n", int(sl.modelKind),
                        double(sl.cx), double(sl.cz), double(sl.baseY), double(sl.top));
        if (skipStumps && stump) continue;
        if (skipSlot >= 0 && sl.ownerChunk == skipChunk && int(sl.decorSlot) == skipSlot)
            continue;   // its own stump -- see the note above the signature
        if (sl.modelKind == 0) ++winTreesIn_;
        if (sl.baseY > hi.y || sl.top < lo.y) continue;
        const std::vector<VoxBox> &mb = boxesFor(sl);
        const bool swap = (sl.yaw & 1) != 0;
        for (const VoxBox &b : mb) {
            VoxBox w;
            solidWorldSpace(sl, b.cx, b.cz, &w.cx, &w.cz);
            w.cy = sl.baseY + b.cy;
            w.hx = swap ? b.hz : b.hx;
            w.hz = swap ? b.hx : b.hz;
            w.hy = b.hy;
            if (w.cx + w.hx < lo.x || w.cx - w.hx > hi.x) continue;
            if (w.cy + w.hy < lo.y || w.cy - w.hy > hi.y) continue;
            if (w.cz + w.hz < lo.z || w.cz - w.hz > hi.z) continue;
            winBoxes_.push_back(w);
            if (winBoxes_.size() >= kStaticMaxBoxes) break;
        }
        if (winBoxes_.size() >= kStaticMaxBoxes) break;
    }
    // -- THE LEVEL, AND IT HAS TO BE SAMPLED RATHER THAN LOOKED UP ------
    //
    // (user 2026-09-18: "when things become rigid bodies on nuketown, they
    //  fall endlessly and glitch out on the floor".)
    //
    // buildWindow has pushed the level into its solid list since chips were
    // first cut out of the map; THIS function never did, because the only
    // thing routed through it was a felled tree and there are no trees in
    // the level. So anything long cut loose in there got a collider made of
    // the models near it (none) and the TERRAIN (640 m below): no floor.
    //
    // AND PUSHING IT INTO winSolids_ ABOVE DOES NOTHING, which is worth
    // recording because it looks like it should work and it is silent. The
    // loop over winSolids_ turns each one into boxes through boxesFor, and
    // boxesFor returns an EMPTY list for anything whose modelKind is < 0 --
    // it decomposes MODEL TEMPLATES. levelSolid never sets modelKind, so
    // the level is not a model and has no template to decompose. The level
    // is reached the way buildWindow reaches it: sampled through
    // solidAtWorld over a grid, exactly as the walk samples it.
    // A VOXEL SOLID (the level, a [B] house) SAMPLED OVER A BOX OF THE WINDOW, IN kLevelWinCells TILES, TOP DOWN, until
    // winBoxes_ reaches `cap` (2026-11-08 -- see the house block below for what one clamped pass from the bottom let fall
    // through). True when it stopped at the cap.
    static const bool kClampOld = std::getenv("V2_WIN_CLAMP_OLD") != nullptr;   // (A/B: the bottom tile only, as before)
    auto tileBoxes = [&](const Solid &so, const Vec3 &o, int NX, int NY, int NZ, size_t cap) {
        if (kClampOld) NX = mini(NX, kLevelWinCells), NY = mini(NY, kLevelWinCells), NZ = mini(NZ, kLevelWinCells);
        std::vector<VoxBox> tBoxes;
        for (int ty = (NY - 1) / kLevelWinCells; ty >= 0; --ty)
            for (int tz = 0; tz * kLevelWinCells < NZ; ++tz)
                for (int tx = 0; tx * kLevelWinCells < NX; ++tx) {
                    const Vec3 to{o.x + float(tx * kLevelWinCells) * VOXEL_M, o.y + float(ty * kLevelWinCells) * VOXEL_M,
                                  o.z + float(tz * kLevelWinCells) * VOXEL_M};
                    tBoxes.clear();
                    greedyBoxes(
                        mini(kLevelWinCells, NX - tx * kLevelWinCells), mini(kLevelWinCells, NY - ty * kLevelWinCells),
                        mini(kLevelWinCells, NZ - tz * kLevelWinCells), to, VOXEL_M,
                        [&](int i, int j, int k) {
                            return solidAtWorld(so, to.x + (float(i) + 0.5f) * VOXEL_M, to.y + (float(j) + 0.5f) * VOXEL_M,
                                                to.z + (float(k) + 0.5f) * VOXEL_M, VOXEL_M);
                        },
                        &tBoxes, kStaticMaxBoxes);
                    for (const VoxBox &tb : tBoxes) {
                        if (winBoxes_.size() >= cap) return true;
                        winBoxes_.push_back(tb);
                    }
                }
        return false;
    };
    if (level_) {
        Solid lv;
        // (the whole window now, tiled -- it was clamped to kLevelWinCells a side from `lo`)
        if (levelSolid(&lv) && tileBoxes(lv, lo, maxi(1, int((hi.x - lo.x) / VOXEL_M)), maxi(1, int((hi.y - lo.y) / VOXEL_M)),
                                         maxi(1, int((hi.z - lo.z) / VOXEL_M)), kStaticMaxBoxes)) {
            // ...SAID WHEN IT IS CUT SHORT, as a building's is below: its lowest part is what was left out
            static int told = 0;
            if (told++ < 5)
                std::printf("window: the level's boxes cut short at %zu (%zu of them its floor, laid first) over %.1f x %.1f x %.1f m\n",
                            kStaticMaxBoxes, levelFloor.size(), double(hi.x - lo.x), double(hi.y - lo.y), double(hi.z - lo.z));
        }
    }
    // -- ...AND A [B] HOUSE, SAMPLED THE SAME WAY (user 2026-10-30: "when taking chunks out of the cabin, the chunks fall
    //    and clip through") -- a building from VoxelTerrain::bodyFloorSolids (Solid::interior) has no template for
    //    boxesFor either: its voxels inside this window, cell for cell
    if (!level_ && terrain.bodyFloorSolids) {
        std::vector<Solid> extra;
        terrain.bodyFloorSolids(c, reach, &extra);
        for (const Solid &hs : extra) {
            if (!hs.interior || !hasVol(hs) || hs.baseY > hi.y || hs.top < lo.y) continue;
            const Vec3 a{maxf(lo.x, hs.tx), maxf(lo.y, hs.baseY), maxf(lo.z, hs.tz)};
            const Vec3 b{minf(hi.x, hs.tx + float(hs.msx) * VOXEL_M), minf(hi.y, hs.top), minf(hi.z, hs.tz + float(hs.msz) * VOXEL_M)};
            if (b.x <= a.x || b.y <= a.y || b.z <= a.z) continue;
            const Vec3 o{std::floor(a.x / VOXEL_M) * VOXEL_M, std::floor(a.y / VOXEL_M) * VOXEL_M, std::floor(a.z / VOXEL_M) * VOXEL_M};
            const int NX = maxi(1, int(std::ceil((b.x - o.x) / VOXEL_M)));
            const int NY = maxi(1, int(std::ceil((b.y - o.y) / VOXEL_M)));
            const int NZ = maxi(1, int(std::ceil((b.z - o.z) / VOXEL_M)));
            // THE WHOLE OF IT, IN TILES, TOP DOWN (user 2026-11-08: "when I seperated the roof of the cabin from the rest of
            // the cabin... it just fell right though the cabin and landed on the ground"): this used to be ONE greedy pass
            // clamped to kLevelWinCells (9.6 m) a side FROM THE WINDOW'S BOTTOM -- and a falling body's window reaches down
            // to the ground (reachGround), so the 29-row roof off the 26 m lookout had only the tower's lowest 9.6 m (its
            // open legs) to land on: every floor under it was missing. Now every kLevelWinCells tile of the overlap, the
            // highest first (what a falling piece meets first), and the houses stop kHouseBoxReserve short of the cap so
            // the ground under them still gets its boxes below.
            constexpr size_t kHouseBoxReserve = 1500;
            const size_t houseCap = kStaticMaxBoxes - kHouseBoxReserve;
            const bool full = tileBoxes(hs, o, NX, NY, NZ, houseCap);
            if (full) {
                static int told = 0;
                if (told++ < 5)
                    std::printf("window: a building's boxes cut short at %zu (of %zu) -- its lowest part left out of this body's window\n",
                                houseCap, kStaticMaxBoxes);
            }
        }
    }

    // -- ...AND THE GROUND, WHICH WAS NEVER IN HERE AT ALL --------------
    //
    // (user 2026-09-17: "I cut down a tree and it fell right through the
    //  terrain.")
    //
    // collidersNear GATHERS MODELS. Trunks, boulders, decor -- every solid
    // in the world EXCEPT the world. So the collider a felled tree was
    // handed described the other trees around it and nothing to land on,
    // and a felled tree is deliberately excluded from the terrain clamp in
    // updateDebris (its half height is thirteen metres, and clamping a
    // body's ORIGIN by that holds it in the sky). Between the two it had
    // no floor of any kind -- only the last-resort rescue below, which
    // fires when the whole trunk is already under the world.
    //
    // IT WORKED BY ACCIDENT, WHICH IS WHY IT IS INTERMITTENT. The player
    // carries a 64 m ground patch (kGroundPatchCols), a separate static
    // actor that a falling body does collide with -- so a tree felled at
    // your feet rests on it and --fell-test reports 0% of its voxels under
    // the ground. Walk away and the patch re-centres on YOU: the tree is
    // outside it, has nothing beneath it, and sinks.
    //
    // SAMPLED, MERGED ALONG X, AND ONLY AS DEEP AS IT NEEDS TO BE. One
    // box per run of equal-height columns, a metre thick -- enough to stop
    // anything resting on it and not so deep that a body already buried is
    // trapped under a slab.
    wModels = msSince(wT2);
    wBoxModel = winBoxes_.size();
    const auto wT3 = std::chrono::steady_clock::now();
    const size_t groundBox0 = winBoxes_.size();
    int topLo = INT_MAX, topHi = INT_MIN;
    // ON JOLT WITH THE VOXEL GROUND UP, the solver already has the ground at 10 cm, everywhere near -- ForestApp::
    // joltGroundTiles -- so a window is only the trees, stones and buildings beside it (voxel-native collision)
    if (ph.onJolt() && onVoxelGround(lo.x, lo.z, hi.x, hi.z)) skipGround = true;
    if (!skipGround) {   // (skipGround: the solver's height-field patch is the ground there -- the car, 2026-11-19)
        TerrainMemo memo;
        const int i0 = int(std::floor(lo.x / VOXEL_M));
        const int i1 = int(std::floor(hi.x / VOXEL_M));
        const int j0 = int(std::floor(lo.z / VOXEL_M));
        const int j1 = int(std::floor(hi.z / VOXEL_M));
        const int step = kFellGroundStep;
        // `thickM`: how far down the box reaches -- a metre, or (a column on a face) down to its lowest neighbour
        const auto pushFloor = [&](float x0, float x1, float cz, float hz, int top, float thickM = kFellGroundThickM) {
            const float surf = float(top + 1) * VOXEL_M;
            VoxBox b;
            b.cx = 0.5f * (x0 + x1);
            b.hx = 0.5f * (x1 - x0);
            b.cz = cz;
            b.hz = hz;
            b.cy = surf - 0.5f * thickM;
            b.hy = 0.5f * thickM;
            if (b.cy + b.hy >= lo.y && b.cy - b.hy <= hi.y) winBoxes_.push_back(b);
        };
        // -- WHERE A BOULDER STANDS, THE FLOOR IS LAID COLUMN BY COLUMN (user 2026-10-13: "clean up the physics on the
        //    rocks") ----------------------------------------------------------------------------------------------------
        // A box is its sample's top over `step` x `step` columns. Beside a boulder the ground hugs its sides higher than
        // the boulder's ground line (the lidar's lump, a slope it is sunk into), so a sample just past its outline laid
        // a box up to 0.4 m into the stone -- and a rock's cut-off top was born on it, lifted and tipped. A square
        // holding any boulder column (VoxelTerrain::underBoulder) is laid at 10 cm instead, each column at its own
        // body ground: the floor stops exactly at the rock's outline. Everywhere else, the coarse boxes as before.
        // ...AND OVER THE WHOLE RING THE SOLVER'S HEIGHT FIELD STEPPED DOWN FROM (World::groundPatch drops a sample
        // within a step of a boulder): a coarse box there was a floor only where it happened to be sampled, and a meat
        // piece rolled into the ring fell through to the ground line, over and over (the floor backstop catching it)
        // ...AND WHEREVER THE GROUND IS NOT FLAT (user 2026-10-18: "the chunks mined in the stone are still falling
        // through" -- a steep granite face): a coarse box stands at its sample's top over the whole square, so on a
        // slope it rose out of the columns downhill of that sample by up to step x the grade -- a chunk the pick cut
        // from the face was born INSIDE a box, shoved out of it, out through its underside, and had nothing under it
        // after that. A square whose 16 columns are not all one height is laid column by column, the floor the voxels
        // are; flat ground keeps its coarse boxes.
        const auto stepped = [&](int i, int j) {
            const int t0 = bodyTerrainTopAt(i, j, memo);
            for (int b2 = 0; b2 < step; ++b2)
                for (int a2 = 0; a2 < step; ++a2)
                    if (bodyTerrainTopAt(i + a2, j + b2, memo) != t0) return true;
            return false;
        };
        // (the `stepped` squares -- laid column by column wherever the ground was not flat -- were TRIED HERE on 2026-10-18
        //  and are OFF: a felled tree's window is metres across, so on uneven ground it filled with up to kStaticMaxBoxes
        //  10 cm boxes, and the fall measured 19 ms on its frame (13 of it this window), the 712 pieces' release 14 ms and
        //  38 frames over 16.7 ms -- against 9 ms, 2 ms and 5 coarse. A CHIP's floor is exact in its own cube window
        //  (buildWindow); this window's coarse floor is enough for a log. V2_WIN_FINE_SOLID=1 puts it back, to measure.)
        static const bool kFineSolid = std::getenv("V2_WIN_FINE_SOLID") != nullptr;
        const auto fineSquare = [&](int i, int j) {
            if (kFineSolid && stepped(i, j)) return true;
            if (terrain.boulderBaseNear) return terrain.boulderBaseNear(i + step / 2, j + step / 2, step + step / 2) != INT_MAX;
            if (!terrain.underBoulder) return false;
            for (int b2 = 0; b2 < step; ++b2)
                for (int a2 = 0; a2 < step; ++a2)
                    if (terrain.underBoulder(i + a2, j + b2)) return true;
            return false;
        };
        for (int j = j0; j <= j1 && winBoxes_.size() < kStaticMaxBoxes; j += step) {
            int runStart = i0;
            int runTop = INT_MIN;
            for (int i = i0; i <= i1 + step; i += step) {
                if (i <= i1 && fineSquare(i, j)) {
                    if (runTop != INT_MIN) pushFloor(float(runStart) * VOXEL_M, float(i) * VOXEL_M,
                                                     (float(j) + 0.5f * float(step)) * VOXEL_M, 0.5f * float(step) * VOXEL_M, runTop);
                    for (int jj = j; jj < j + step; ++jj) {
                        int s0 = i, st = bodyTerrainTopAt(i, jj, memo);
                        for (int ii = i + 1; ii <= i + step; ++ii) {
                            const int t = ii < i + step ? bodyTerrainTopAt(ii, jj, memo) : INT_MIN;
                            if (t == st) continue;
                            topLo = mini(topLo, st), topHi = maxi(topHi, st);
                            // A WALL, NOT A SHELF (user 2026-10-18, a steep granite face: "the stone here is still falling
                            // through"): a metre-deep box at a column's top left a gap under it wherever the column
                            // beside it stood more than a metre lower -- the face of a cliff was a stack of shelves, and a
                            // chunk lying against it slid in under one and was gone. Down to the lowest top beside the run
                            // (and a voxel more), so the face is solid all the way to the ground below it.
                            int low = st;
                            for (int cc = s0; cc < ii; ++cc) {
                                low = mini(low, bodyTerrainTopAt(cc, jj - 1, memo));
                                low = mini(low, bodyTerrainTopAt(cc, jj + 1, memo));
                            }
                            low = mini(low, mini(bodyTerrainTopAt(s0 - 1, jj, memo), bodyTerrainTopAt(ii, jj, memo)));
                            const float thick = maxf(kFellGroundThickM, float(st - low + 1) * VOXEL_M);
                            pushFloor(float(s0) * VOXEL_M, float(ii) * VOXEL_M, (float(jj) + 0.5f) * VOXEL_M, 0.5f * VOXEL_M, st, thick);
                            s0 = ii, st = t;
                        }
                    }
                    runTop = INT_MIN;
                    runStart = i + step;
                    if (winBoxes_.size() >= kStaticMaxBoxes) break;
                    continue;
                }
                const int top = (i <= i1) ? bodyTerrainTopAt(i, j, memo) : INT_MIN;
                if (i <= i1) { topLo = mini(topLo, top); topHi = maxi(topHi, top); }
                if (top == runTop) continue;
                // One box over [runStart, i), a metre deep.
                if (runTop != INT_MIN)
                    pushFloor(float(runStart) * VOXEL_M, float(i) * VOXEL_M, (float(j) + 0.5f * float(step)) * VOXEL_M,
                              0.5f * float(step) * VOXEL_M, runTop);
                if (winBoxes_.size() >= kStaticMaxBoxes) break;
                runStart = i;
                runTop = top;
            }
        }
    }
    // A WINDOW WITH NO GROUND IN IT SAYS SO -- a body given one falls
    // through the world. (Found by "the birch trees are getting hung in
    // the air": a felled birch was handed 0 boxes and went through.)
    if (winBoxes_.size() == groundBox0 && !level_ && !skipGround) {
        static int told = 0;
        if (told++ < 8) {
            std::printf("  window   NO GROUND: y %.2f..%.2f, terrain tops %.2f..%.2f m "
                        "over %.1f x %.1f m\n",
                        double(lo.y), double(hi.y), double(topLo) * VOXEL_M,
                        double(topHi + 1) * VOXEL_M, double(hi.x - lo.x),
                        double(hi.z - lo.z));
            std::fflush(stdout);
        }
    }
    wGround = msSince(wT3);
    // THE NEIGHBOURS' CROWNS LAST (appendCrownBoxes), soft, and none the falling tree is already in
    int softFrom = -1, trunkFrom = -1;
    if (winCrownBody_ >= 0 && (!winCrown_.empty() || !winTreeTrunk_.empty())) {
        int inside = 0;
        trunkFrom = int(winBoxes_.size());
        for (const VoxBox &w : winTreeTrunk_) {
            if (winBoxes_.size() >= kStaticMaxBoxes) break;
            if (ph.boxHitsBody(winCrownBody_, w)) { ++inside; continue; }
            winBoxes_.push_back(w);
        }
        softFrom = int(winBoxes_.size());
        for (const VoxBox &w : winCrown_) {
            if (winBoxes_.size() >= kStaticMaxBoxes) break;
            if (ph.boxHitsBody(winCrownBody_, w)) { ++inside; continue; }
            winBoxes_.push_back(w);
        }
        static const bool kWhyC = std::getenv("V2_FELL_WHY") != nullptr;
        if (kWhyC)
            std::printf("  window   crowns: %zu trunk + %zu branch boxes of the standing trees round it, %d left out (it is in "
                        "them), %d + %d in%c", winTreeTrunk_.size(), winCrown_.size(), inside, softFrom - trunkFrom,
                        int(winBoxes_.size()) - softFrom, 10);
        if (softFrom == trunkFrom) trunkFrom = -1;
        if (int(winBoxes_.size()) == softFrom) softFrom = -1;
    }
    if (winBoxes_.empty()) return -1;
    const auto wT4 = std::chrono::steady_clock::now();
    const int wId = ph.addStaticBoxes(winBoxes_.data(), int(winBoxes_.size()), /*holdsTrees=*/!skipTrees, softFrom, trunkFrom);
    if (wprof && msSince(wT0) > 3.0)
        std::printf("  wprof    window %.1f x %.1f x %.1f m: %.1f ms  (near %.1f: %zu solids  models %.1f: %zu boxes  "
                    "ground %.1f: %zu boxes  physx %.1f)\n",
                    double(hi.x - lo.x), double(hi.y - lo.y), double(hi.z - lo.z), msSince(wT0), wNear,
                    winSolids_.size(), wModels, wBoxModel, wGround, winBoxes_.size() - wBoxModel, msSince(wT4));
    return wId;
}

int World::debrisInLevel(int slot) const {
    if (slot < 0 || slot >= kDebrisInstances || levelVol_.empty()) return 0;
    const Debris &d = debris_[slot];
    if (!d.live || d.vox.empty()) return 0;
    const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
    float m[9];
    quatMat3(d.quat, m);
    int inside = 0;
    for (int y = 0; y < d.vsy; ++y)
        for (int z = 0; z < d.vsz; ++z)
            for (int x = 0; x < d.vsx; ++x) {
                if (d.vox[size_t(x) + size_t(z) * size_t(d.vsx) +
                          size_t(y) * size_t(d.vsx) * size_t(d.vsz)] == mat::AIR)
                    continue;
                // The voxel's centre in the body's own frame, from the
                // trimmed volume's corner -- the same originOff the mesh
                // and the hull are measured from.
                const float bx = d.originOff.x + (float(x) + 0.5f) * VOXEL_M;
                const float by = d.originOff.y + (float(y) + 0.5f) * VOXEL_M;
                const float bz = d.originOff.z + (float(z) + 0.5f) * VOXEL_M;
                const float wx = m[0] * bx + m[1] * by + m[2] * bz + d.pos.x;
                const float wy = m[3] * bx + m[4] * by + m[5] * bz + d.pos.y;
                const float wz = m[6] * bx + m[7] * by + m[8] * bz + d.pos.z;
                const int lx = int((wx - kLevelAtX) / VOXEL_M);
                const int ly = int((wy - kLevelAtY) / VOXEL_M);
                const int lz = int((wz - kLevelAtZ) / VOXEL_M);
                if (lx < 0 || ly < 0 || lz < 0 || lx >= SX || ly >= SY || lz >= SZ) continue;
                if (levelVol_[size_t(lx) + size_t(lz) * size_t(SX) +
                              size_t(ly) * size_t(SX) * size_t(SZ)] != mat::AIR)
                    ++inside;
            }
    return inside;
}

void World::levelPenetration(int *bodies, int *voxelsInside, int *worst, int *worstSlot,
                          Vec3 *worstAt, int *worstVox,
                          bool *worstFelled, int *worstDims) const {
    int b = 0, v = 0, w = 0, ws = -1;
    for (int i = 0; i < kDebrisInstances; ++i) {
        if (!debris_[i].live) continue;
        ++b;
        const int n = debrisInLevel(i);
        v += n;
        if (n > w) {
            w = n;
            ws = i;
        }
    }
    if (bodies) *bodies = b;
    if (voxelsInside) *voxelsInside = v;
    if (worst) *worst = w;
    if (worstSlot) *worstSlot = ws;
    if (ws >= 0) {
        if (worstAt) *worstAt = debris_[ws].pos;
        if (worstVox) *worstVox = debris_[ws].voxels;
        if (worstDims) {
            worstDims[0] = debris_[ws].vsx;
            worstDims[1] = debris_[ws].vsy;
            worstDims[2] = debris_[ws].vsz;
        }
        if (worstFelled) *worstFelled = debris_[ws].scenery || debris_[ws].felled;
    }
}

int World::debrisInStump(int slot) {
    if (slot < 0 || slot >= kDebrisInstances) return 0;
    const Debris &d = debris_[slot];
    if (!d.live || d.vox.empty()) return 0;
    collidersNear(d.pos, 60.0f, &underSolids_);
    std::vector<const Solid *> stumps;
    for (const Solid &sl : underSolids_) {
        if (!sl.vol || sl.modelKind != 0) continue;
        for (const PendingStump &q : stumpQueue_)
            if (q.chunk == sl.ownerChunk && q.slot == int(sl.decorSlot)) {
                stumps.push_back(&sl);
                break;
            }
    }
    // ...and a WORKED STREAMED TREE's own voxels -- the felled top's stump among them
    // (user 2026-10-11: "when the tree tilts, it first clips through the bottom trunk")
    std::vector<Solid> streamed;
    streamSolidsNear(d.pos, 40.0f, &streamed);
    for (const Solid &sl : streamed)
        if (sl.vol && !sl.standable && !sl.toolOnly) stumps.push_back(&sl);   // (a boulder is no stump, nor a bush)
    if (stumps.empty()) return 0;
    float m[9];
    quatMat3(d.quat, m);
    int inside = 0;
    if (d.voxIx && d.voxIxOf == d.vox.data()) {   // its wood list, not the 3 M-voxel box
        const size_t pl = size_t(d.vsx) * size_t(d.vsz);
        for (const uint32_t vi : *d.voxIx) {
            if (d.vox[vi] == mat::AIR) continue;
            const int y = int(vi / pl), r = int(vi - size_t(y) * pl), z = r / d.vsx, x = r - z * d.vsx;
            const float lx = d.originOff.x + (float(x) + 0.5f) * VOXEL_M;
            const float ly = d.originOff.y + (float(y) + 0.5f) * VOXEL_M;
            const float lz = d.originOff.z + (float(z) + 0.5f) * VOXEL_M;
            const float wx = m[0] * lx + m[1] * ly + m[2] * lz + d.pos.x;
            const float wy = m[3] * lx + m[4] * ly + m[5] * lz + d.pos.y;
            const float wz = m[6] * lx + m[7] * ly + m[8] * lz + d.pos.z;
            for (const Solid *sl : stumps)
                if (solidAtWorld(*sl, wx, wy, wz, VOXEL_M)) { ++inside; break; }
        }
        return inside;
    }
    for (int y = 0; y < d.vsy; ++y)
        for (int z = 0; z < d.vsz; ++z)
            for (int x = 0; x < d.vsx; ++x) {
                if (d.vox[size_t(x) + size_t(z) * size_t(d.vsx) +
                          size_t(y) * size_t(d.vsx) * size_t(d.vsz)] == mat::AIR)
                    continue;
                const float lx = d.originOff.x + (float(x) + 0.5f) * VOXEL_M;
                const float ly = d.originOff.y + (float(y) + 0.5f) * VOXEL_M;
                const float lz = d.originOff.z + (float(z) + 0.5f) * VOXEL_M;
                const float wx = m[0] * lx + m[1] * ly + m[2] * lz + d.pos.x;
                const float wy = m[3] * lx + m[4] * ly + m[5] * lz + d.pos.y;
                const float wz = m[6] * lx + m[7] * ly + m[8] * lz + d.pos.z;
                for (const Solid *sl : stumps)
                    if (solidAtWorld(*sl, wx, wy, wz, VOXEL_M)) { ++inside; break; }
            }
    return inside;
}

int World::debrisInRock(int slot, Solid rock, int *total) {
    if (total) *total = 0;
    if (slot < 0 || slot >= kDebrisInstances) return 0;
    const Debris &d = debris_[slot];
    if (!d.live || d.vox.empty()) return 0;
    decorateStreamSolid(rock);   // its stone as it is now, the bite in it
    if (!rock.vol) return 0;
    float m[9];
    quatMat3(d.quat, m);
    int inside = 0, n = 0;
    for (int y = 0; y < d.vsy; ++y)
        for (int z = 0; z < d.vsz; ++z)
            for (int x = 0; x < d.vsx; ++x) {
                if (d.vox[size_t(x) + size_t(z) * size_t(d.vsx) + size_t(y) * size_t(d.vsx) * size_t(d.vsz)] == mat::AIR) continue;
                ++n;
                const float lx = d.originOff.x + (float(x) + 0.5f) * VOXEL_M;
                const float ly = d.originOff.y + (float(y) + 0.5f) * VOXEL_M;
                const float lz = d.originOff.z + (float(z) + 0.5f) * VOXEL_M;
                const float wx = m[0] * lx + m[1] * ly + m[2] * lz + d.pos.x;
                const float wy = m[3] * lx + m[4] * ly + m[5] * lz + d.pos.y;
                const float wz = m[6] * lx + m[7] * ly + m[8] * lz + d.pos.z;
                if (solidAtWorld(rock, wx, wy, wz, VOXEL_M)) ++inside;
            }
    if (total) *total = n;
    return inside;
}

int World::debrisClip(int slot) {
    if (slot < 0 || slot >= kDebrisInstances) return 0;
    Debris &d = debris_[slot];
    if (!d.live || d.boxes.empty()) return 0;
    collidersNear(d.pos, 60.0f, &underSolids_);
    // The body's rotation, as a matrix, from its quaternion.
    float m[9];
    quatMat3(d.quat, m);
    int inside = 0;
    for (const VoxBox &b : d.boxes) {
        const float wx = m[0] * b.cx + m[1] * b.cy + m[2] * b.cz + d.pos.x;
        const float wy = m[3] * b.cx + m[4] * b.cy + m[5] * b.cz + d.pos.y;
        const float wz = m[6] * b.cx + m[7] * b.cy + m[8] * b.cz + d.pos.z;
        for (const Solid &sl : underSolids_) {
            if (!sl.vol) continue;
            if (solidAtWorld(sl, wx, wy, wz, VOXEL_M)) {
                ++inside;
                break;
            }
        }
    }
    return inside;
}

auto World::debrisSink(int slot, const std::function<float(float, float)> &terrainAt) const -> Sink {
    Sink r;
    if (slot < 0 || slot >= kDebrisInstances || !terrainAt) return r;
    const Debris &d = debris_[slot];
    if (!d.live || d.vox.empty()) return r;
    float m[9];
    quatMat3(d.quat, m);
    for (int y = 0; y < d.vsy; ++y)
        for (int z = 0; z < d.vsz; ++z)
            for (int x = 0; x < d.vsx; ++x) {
                if (d.vox[size_t(x) + size_t(z) * size_t(d.vsx) +
                          size_t(y) * size_t(d.vsx) * size_t(d.vsz)] == mat::AIR)
                    continue;
                ++r.solid;
                const float lx = d.originOff.x + (float(x) + 0.5f) * VOXEL_M;
                const float ly = d.originOff.y + (float(y) + 0.5f) * VOXEL_M;
                const float lz = d.originOff.z + (float(z) + 0.5f) * VOXEL_M;
                const float wx = d.pos.x + m[0] * lx + m[1] * ly + m[2] * lz;
                const float wy = d.pos.y + m[3] * lx + m[4] * ly + m[5] * lz;
                const float wz = d.pos.z + m[6] * lx + m[7] * ly + m[8] * lz;
                const float g = terrainAt(wx, wz);
                if (wy >= g) continue;
                ++r.under;
                if (g - wy > r.worst) {
                    r.worst = g - wy;
                    r.worstAt[0] = wx;
                    r.worstAt[1] = wy;
                    r.worstAt[2] = wz;
                }
            }
    return r;
}

int World::stepFloatWatch(Physics &ph, double nowMs) {
    (void)ph, (void)nowMs;
    // THE SEAM (2026-10-09): nothing was dug, so nothing can float -- the terrain went
    return 0;
}

bool World::modelSolidProfile(const Solid &s, float cutY, int *total, int *atCut, int *row) {
    if (s.modelKind < 0 || !s.vol) return false;
    const ModelTemplate &t = templateFor(s.modelKind, s.modelIndex);
    if (t.volume.empty()) return false;
    const auto dit = damaged_.find({s.ownerChunk, int(s.decorSlot)});
    const std::vector<uint8_t> &vol = (dit == damaged_.end()) ? t.volume : dit->second.vol;
    const int ry = mini(t.sy - 1, maxi(0, int((cutY - s.baseY) / VOXEL_M)));
    int tot = 0, cut = 0;
    for (int y = 0; y < t.sy; ++y)
        for (int z = 0; z < t.sz; ++z)
            for (int x = 0; x < t.sx; ++x)
                if (vol[size_t(x) + size_t(z) * size_t(t.sx) +
                        size_t(y) * size_t(t.sx) * size_t(t.sz)] != mat::AIR) {
                    ++tot;
                    if (y == ry) ++cut;
                }
    if (total) *total = tot;
    if (atCut) *atCut = cut;
    if (row) *row = ry;
    return true;
}

auto World::fineLooseReport(const std::vector<uint8_t> &vol, int sx, int sy, int sz) -> LooseReport {
    LooseReport r;
    if (vol.empty()) return r;
    auto at = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz);
    };
    std::vector<uint8_t> seen(vol.size(), 0);
    std::vector<int> st;
    // ---- 1. everything the ground can reach, from the model's own floor
    for (int z = 0; z < sz; ++z)
        for (int x = 0; x < sx; ++x) {
            const size_t i = at(x, 0, z);
            if (vol[i] == mat::AIR || seen[i]) continue;
            seen[i] = 1;
            st.push_back(int(i));
        }
    static const int off[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                  {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    auto flood = [&](long *count) {
        while (!st.empty()) {
            const int p = st.back();
            st.pop_back();
            if (count) ++*count;
            const int x = p % sx, z = (p / sx) % sz, y = p / (sx * sz);
            for (const int *o : off) {
                const int a = x + o[0], b = y + o[1], c = z + o[2];
                if (a < 0 || b < 0 || c < 0 || a >= sx || b >= sy || c >= sz) continue;
                const size_t q = at(a, b, c);
                if (vol[q] == mat::AIR || seen[q]) continue;
                seen[q] = 1;
                st.push_back(int(q));
            }
        }
    };
    flood(nullptr);
    // ---- 2. ...and every island the ground could not, one at a time
    for (size_t i = 0; i < vol.size(); ++i) {
        if (vol[i] == mat::AIR || seen[i]) continue;
        seen[i] = 1;
        st.push_back(int(i));
        long n = 0;
        flood(&n);
        r.voxels += n;
        ++r.pieces;
        if (n > r.largest) r.largest = n;
        if (n >= kFloatPieceVox) {
            ++r.chunky;
            r.chunkyVox += n;
        }
    }
    return r;
}

size_t World::fineLoose(const std::vector<uint8_t> &vol, int sx, int sy, int sz) {
    if (vol.empty()) return 0;
    auto at = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz);
    };
    size_t solid = 0;
    for (uint8_t v : vol)
        if (v != mat::AIR) ++solid;
    if (!solid) return 0;
    std::vector<uint8_t> seen(vol.size(), 0);
    std::vector<int> st;
    for (int z = 0; z < sz; ++z)
        for (int x = 0; x < sx; ++x) {
            const size_t i = at(x, 0, z);
            if (vol[i] == mat::AIR || seen[i]) continue;
            seen[i] = 1;
            st.push_back(int(i));
        }
    size_t reached = st.size();
    static const int off[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                  {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    while (!st.empty()) {
        const int p = st.back();
        st.pop_back();
        const int x = p % sx, z = (p / sx) % sz, y = p / (sx * sz);
        for (const int *o : off) {
            const int a = x + o[0], b = y + o[1], c = z + o[2];
            if (a < 0 || b < 0 || c < 0 || a >= sx || b >= sy || c >= sz) continue;
            const size_t q = at(a, b, c);
            if (vol[q] == mat::AIR || seen[q]) continue;
            seen[q] = 1;
            ++reached;
            st.push_back(int(q));
        }
    }
    return solid - reached;
}

void World::streamSolidsNear(const Vec3 &c, float reach, std::vector<Solid> *out, bool plants) {
    if (!streamTrees.solidsNear) return;
    const size_t n0 = out->size();
    streamTrees.solidsNear(c, reach, out);
    // ...THE BUSHES AND MUSHROOMS LAST (user 2026-10-19: "all the fixes that you made on chunking on the terrain stone, I
    // need you to make for the bushes, and mushrooms. the chunks are falling through again"): a chip off a bush fell
    // into the bush -- /chiptest shrub, 11 of 16 lay inside its leaves -- because no window held it. Now it is in every
    // body's, as a boulder is: a bitten one's carved voxels, an untouched one its kind's pristine voxels. Last, so a
    // window that runs out of boxes (kStaticMaxBoxes) drops plant leaves before any trunk or stone.
    if (plants && streamTrees.plantsNear) streamTrees.plantsNear(c, reach, out);
    for (size_t q = n0; q < out->size(); ++q) {
        Solid &so = (*out)[q];
        decorateStreamSolid(so);
        if (!so.vol && so.toolOnly) pristineStreamSolid(so);
    }
}

void World::appendCrownBoxes(const Solid &sl0, const Vec3 &lo, const Vec3 &hi) {
    Solid sl = sl0;
    decorateSwingTree(sl);   // (its kind's pristine voxels -- made once a kind, streamTreePristine_)
    if (!sl.vol || sl.msx <= 0 || sl.msz <= 0 || sl.vsy <= 0) return;
    const int kind = int(sl0.modelIndex);
    auto it = crownBoxes_.find(kind);
    if (it == crownBoxes_.end()) {
        std::vector<VoxBox> mb;
        const int sx = sl.msx, sy = sl.vsy, sz = sl.msz, C = kCrownCellVox;
        const int nx = (sx + C - 1) / C, ny = (sy + C - 1) / C, nz = (sz + C - 1) / C;
        std::vector<uint16_t> cnt(size_t(nx) * size_t(ny) * size_t(nz), 0);
        for (int y = 0; y < sy; ++y)
            for (int z = 0; z < sz; ++z)
                for (int x = 0; x < sx; ++x)
                    if (sl.vol[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)] != mat::AIR)
                        ++cnt[size_t(x / C) + size_t(z / C) * size_t(nx) + size_t(y / C) * size_t(nx) * size_t(nz)];
        const int need = maxi(1, int(kStaticFillFrac * float(C * C * C)));
        greedyBoxes(nx, ny, nz, Vec3{0.0f, 0.0f, 0.0f}, float(C) * VOXEL_M,
                    [&](int i, int j, int k) { return int(cnt[size_t(i) + size_t(k) * size_t(nx) + size_t(j) * size_t(nx) * size_t(nz)]) >= need; },
                    &mb, 3000);
        static const bool kWhy = std::getenv("V2_FELL_WHY") != nullptr;
        if (kWhy) std::printf("  window   crown boxes for kind %d: %zu (%d x %d x %d model)%c", kind, mb.size(), sx, sy, sz, 10);
        it = crownBoxes_.emplace(kind, std::move(mb)).first;
    }
    const bool swap = (sl.yaw & 1) != 0;
    for (const VoxBox &b : it->second) {
        VoxBox w;
        solidWorldSpace(sl, b.cx, b.cz, &w.cx, &w.cz);
        w.cy = sl.baseY + b.cy;
        w.hx = swap ? b.hz : b.hx;
        w.hz = swap ? b.hx : b.hz;
        w.hy = b.hy;
        if (w.cx + w.hx < lo.x || w.cx - w.hx > hi.x || w.cy + w.hy < lo.y || w.cy - w.hy > hi.y || w.cz + w.hz < lo.z ||
            w.cz - w.hz > hi.z)
            continue;
        // ITS TRUNK OR ITS BRANCHES: a box over the trunk's own disc (sl0's centre and radius -- trunksNear) is the trunk
        // -- one past kRigidTrunkR: a sapling's or a pole's stem bends and snaps under a falling tree, as a limb does
        constexpr float kRigidTrunkR = 0.15f;
        const float tr = sl0.hx + 0.3f, ddx = w.cx - sl0.cx, ddz = w.cz - sl0.cz;
        const bool trunk = sl0.hx >= kRigidTrunkR && ddx * ddx + ddz * ddz <= tr * tr && w.hx <= tr && w.hz <= tr;
        (trunk ? winTreeTrunk_ : winCrown_).push_back(w);
    }
}

void World::appendStreamTreeBoxes(const Solid &sl, const Vec3 &lo, const Vec3 &hi) {
    auto keep = [&](const VoxBox &w) {
        if (winBoxes_.size() >= kStaticMaxBoxes) return;
        if (w.cx + w.hx < lo.x || w.cx - w.hx > hi.x) return;
        if (w.cy + w.hy < lo.y || w.cy - w.hy > hi.y) return;
        if (w.cz + w.hz < lo.z || w.cz - w.hz > hi.z) return;
        winBoxes_.push_back(w);
    };
    if (!sl.vol || sl.msx <= 0 || sl.msz <= 0 || sl.vsy <= 0) {
        // UNTOUCHED: its trunk column, base to the top trunksNear gives it -- a plant with no voxels to hand gives
        // nothing (its whole box would be a solid block round the leaves)
        if (sl.toolOnly || sl.hx <= 0.0f || sl.top <= sl.baseY) return;
        VoxBox w;
        w.cx = sl.cx, w.cz = sl.cz;
        w.hx = sl.hx, w.hz = sl.hz;   // (a boulder's is not square)
        w.cy = 0.5f * (sl.baseY + sl.top);
        w.hy = 0.5f * (sl.top - sl.baseY);
        keep(w);
        return;
    }
    // WORKED: its own voxels, 10 cm boxes over the part of it inside the window -- wood only; a boulder
    // (standable -- rocksNear) all of its stone, moss and all
    float px[4], pz[4];
    solidModelSpace(sl, lo.x, lo.z, &px[0], &pz[0]);
    solidModelSpace(sl, hi.x, lo.z, &px[1], &pz[1]);
    solidModelSpace(sl, lo.x, hi.z, &px[2], &pz[2]);
    solidModelSpace(sl, hi.x, hi.z, &px[3], &pz[3]);
    float mx0 = px[0], mx1 = px[0], mz0 = pz[0], mz1 = pz[0];
    for (int q = 1; q < 4; ++q) mx0 = minf(mx0, px[q]), mx1 = maxf(mx1, px[q]), mz0 = minf(mz0, pz[q]), mz1 = maxf(mz1, pz[q]);
    const int sx = sl.msx, sz = sl.msz, sy = sl.vsy;
    const int x0 = maxi(0, int(std::floor(mx0 / VOXEL_M))), x1 = mini(sx - 1, int(std::floor(mx1 / VOXEL_M)));
    const int z0 = maxi(0, int(std::floor(mz0 / VOXEL_M))), z1 = mini(sz - 1, int(std::floor(mz1 / VOXEL_M)));
    const int y0 = maxi(0, int(std::floor((lo.y - sl.baseY) / VOXEL_M))), y1 = mini(sy - 1, int(std::floor((hi.y - sl.baseY) / VOXEL_M)));
    if (x0 > x1 || z0 > z1 || y0 > y1) return;
    std::vector<VoxBox> mb;
    greedyBoxes(
        x1 - x0 + 1, y1 - y0 + 1, z1 - z0 + 1, Vec3{float(x0) * VOXEL_M, float(y0) * VOXEL_M, float(z0) * VOXEL_M}, VOXEL_M,
        [&](int i, int j, int k) {
            const uint8_t v = sl.vol[size_t(x0 + i) + size_t(z0 + k) * size_t(sx) + size_t(y0 + j) * size_t(sx) * size_t(sz)];
            return v != mat::AIR && (sl.standable || sl.toolOnly || !palette.isFoliage(v));   // (a bush IS its leaves)
        },
        &mb, kStaticMaxBoxes);
    const bool swap = (sl.yaw & 1) != 0;
    const size_t before = winBoxes_.size();
    for (const VoxBox &b : mb) {
        VoxBox w;
        solidWorldSpace(sl, b.cx, b.cz, &w.cx, &w.cz);
        w.cy = sl.baseY + b.cy;
        w.hx = swap ? b.hz : b.hx;
        w.hz = swap ? b.hx : b.hz;
        w.hy = b.hy;
        keep(w);
    }
    static const bool kWhy = std::getenv("V2_FELL_WHY") != nullptr;
    if (kWhy)
        std::printf("  window   worked tree (slot %d): model rows %d..%d of %d, %zu wood boxes, %zu kept%c", int(sl.decorSlot), y0,
                    y1, sy, mb.size(), winBoxes_.size() - before, 10);
}

int World::buildWindow(Physics &ph, const Vec3 &centre) {
    if (!ph.available()) return -1;
    const float span = 0.5f * float(kWindowCells) * VOXEL_M;
    const Vec3 o{std::floor((centre.x - span) / VOXEL_M) * VOXEL_M,
                 std::floor((centre.y - span) / VOXEL_M) * VOXEL_M,
                 std::floor((centre.z - span) / VOXEL_M) * VOXEL_M};
    // GENEROUSLY, AND THEN STRICTLY. A boulder twenty metres across can
    // have its centre well outside a three-metre window and still fill it,
    // so the search is wide -- and then every model is tested against the
    // window's actual box, because the sampling lambda below asks each
    // survivor 32,768 times. Without this filter a clearing with forty bits
    // of scenery in it costs a million voxel lookups per blow.
    collidersNear(centre, 40.0f, &winSolids_);
    // ...AND THE STREAMED WOOD: a chip off a tree lands in that tree's own voxels (a worked tree is
    // decorated with them -- streamSolidsNear); an untouched one has none to sample and is left out
    streamSolidsNear(centre, 12.0f, &winSolids_);
    // ...AND WHAT ELSE THE WALK STANDS ON -- the mushrooms, the woods' and a cave's (VoxelTerrain::bodyFloorSolids): a chip
    // fell through every cap, which only has its column tops (sampled by solidAtWorldAny below)
    if (terrain.bodyFloorSolids && !level_) terrain.bodyFloorSolids(centre, 12.0f, &winSolids_);
    // THE LEVEL IS NOT IN A CHUNK, so collidersNear cannot find it -- the
    // same gap App::walkWorld fills by hand for the walk. Without this a
    // chip shot out of a wall in the level has nothing under it and falls
    // the whole 640 m to a wood it is not even in. See levelSolid.
    if (level_) {
        Solid lv;
        if (levelSolid(&lv)) winSolids_.push_back(lv);
    }
    const float wx1 = o.x + span * 2.0f, wy1 = o.y + span * 2.0f, wz1 = o.z + span * 2.0f;
    winNear_.clear();
    for (const Solid &sl : winSolids_) {
        if ((!sl.vol && !sl.col) || sl.hx <= 0.0f) continue;   // (voxels, or a mushroom's column tops)
        if (sl.baseY > wy1 || sl.top < o.y) continue;
        // The model's own box, put into the world. A quarter turn takes a
        // box to a box, so its two opposite corners are the whole answer.
        float ax = 0.0f, az = 0.0f, bx = 0.0f, bz = 0.0f;
        solidWorldSpace(sl, 0.0f, 0.0f, &ax, &az);
        solidWorldSpace(sl, float(sl.msx) * VOXEL_M, float(sl.msz) * VOXEL_M, &bx, &bz);
        const float mx0 = minf(ax, bx), mx1 = maxf(ax, bx);
        const float mz0 = minf(az, bz), mz1 = maxf(az, bz);
        if (mx1 < o.x || mx0 > wx1 || mz1 < o.z || mz0 > wz1) continue;
        winNear_.push_back(&sl);
    }
    winBoxes_.clear();
    if (!winNear_.empty()) {
        const bool fit = greedyBoxes(
            kWindowCells, kWindowCells, kWindowCells, o, VOXEL_M,
            [&](int i, int j, int k) {
                const float x = o.x + (float(i) + 0.5f) * VOXEL_M;
                const float y = o.y + (float(j) + 0.5f) * VOXEL_M;
                const float z = o.z + (float(k) + 0.5f) * VOXEL_M;
                for (const Solid *sl : winNear_)
                    if (solidAtWorldAny(*sl, x, y, z, VOXEL_M)) return true;
                return false;
            },
            &winBoxes_);
        (void)fit;   // over budget is still a usable collider, just a partial one
    }
    // -- ...AND THE GROUND, ALWAYS, VOXEL FOR VOXEL (user 2026-10-18: "the stone chunks in the terrain are not behaving
    //    properly. make them match the same chunking mechanics as the trees" + "give the chunks hitboxes, whatever you
    //    need to do") -------------------------------------------------------------------------------------------------
    // A chip's cube held the MODELS near it -- the rock or trunk it came off is a model, so a chip of one landed on the
    // voxels it was cut from -- and the ground only in two corners: within a step of a boulder, and past the solver's
    // height-field patch. Everywhere else its only ground was that height field, one sample every kFellGroundStep
    // voxels: on a steep face it cuts metres through the stepped stone, and a chunk the pick cut from the terrain sank
    // into the rock or, kept off it (Physics::markGroundChip), had no ground at all -- `/stonego report`: window -1,
    // falling. Now every cube gets the ground's own columns: one box per run of equal tops along x, at the top, and as
    // deep as the lowest column beside the run (a metre at least) -- so a cliff is a wall, not a stack of shelves. It
    // stands in for both corner cases it replaces (the ring round a boulder, the open ground past the patch).
    static const bool kNoFineCube = std::getenv("V2_WIN_NO_FINE_CUBE") != nullptr;   // an A/B switch (2026-10-18)
    if (!level_ && terrain.bodyGroundTopVox && !kNoFineCube) {
        TerrainMemo memo;
        const int oi = int(std::floor(o.x / VOXEL_M + 0.5f)), oj = int(std::floor(o.z / VOXEL_M + 0.5f));
        constexpr int W = kWindowCells + 2;   // a column of margin all round, for the neighbours
        std::vector<int> tops(size_t(W) * size_t(W));
        const int cyVox = int(std::floor(centre.y / VOXEL_M));   // (in a cave, the floor under the body -- bodyCaveTopVox)
        for (int k = -1; k <= kWindowCells; ++k)
            for (int i = -1; i <= kWindowCells; ++i)
                tops[size_t(i + 1) + size_t(k + 1) * size_t(W)] = bodyTerrainTopAt(oi + i, oj + k, memo, cyVox);
        const auto topAtC = [&](int i, int k) { return tops[size_t(i + 1) + size_t(k + 1) * size_t(W)]; };
        for (int k = 0; k < kWindowCells && winBoxes_.size() < kStaticMaxBoxes; ++k) {
            int s0 = 0;
            for (int i = 1; i <= kWindowCells; ++i) {
                if (i < kWindowCells && topAtC(i, k) == topAtC(s0, k)) continue;
                const int st = topAtC(s0, k);
                int low = mini(topAtC(s0 - 1, k), topAtC(i, k));
                for (int c = s0; c < i; ++c) low = mini(low, mini(topAtC(c, k - 1), topAtC(c, k + 1)));
                low = mini(low, st);
                const float thick = maxf(kFellGroundThickM, float(st - low + 1) * VOXEL_M);
                VoxBox b;
                b.cx = o.x + 0.5f * float(s0 + i) * VOXEL_M;
                b.hx = 0.5f * float(i - s0) * VOXEL_M;
                b.cz = o.z + (float(k) + 0.5f) * VOXEL_M;
                b.hz = 0.5f * VOXEL_M;
                b.cy = float(st + 1) * VOXEL_M - 0.5f * thick;
                b.hy = 0.5f * thick;
                if (b.cy + b.hy >= o.y - kFellGroundThickM && b.cy - b.hy <= wy1 && winBoxes_.size() < kStaticMaxBoxes)
                    winBoxes_.push_back(b);
                s0 = i;
            }
        }
    }
    if (winBoxes_.empty()) return -1;
    return ph.addStaticBoxes(winBoxes_.data(), int(winBoxes_.size()));
}

}  // namespace v2
