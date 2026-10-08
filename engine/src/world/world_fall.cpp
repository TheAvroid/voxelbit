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
                         bool skipStumps, long long skipChunk, int skipSlot) {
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
                const int top = terrainTopAt(i, j, memo);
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
    if (loOut) *loOut = lo;
    const Vec3 c{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    const float reach = 0.5f * maxf(hi.x - lo.x, hi.z - lo.z) + 24.0f;
    const auto wT1 = std::chrono::steady_clock::now();
    collidersNear(c, reach, &winSolids_);
    wNear = msSince(wT1);
    const auto wT2 = std::chrono::steady_clock::now();
    winTreesCut_ = 0;
    winTreesIn_ = 0;
    winBoxes_.clear();
    for (const Solid &sl : winSolids_) {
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
    if (level_) {
        Solid lv;
        if (levelSolid(&lv)) {
            // The window in cells, capped so a long body cannot ask for a
            // sample count that stalls the frame it spawns on.
            const int nx = mini(kLevelWinCells, maxi(1, int((hi.x - lo.x) / VOXEL_M)));
            const int ny = mini(kLevelWinCells, maxi(1, int((hi.y - lo.y) / VOXEL_M)));
            const int nz = mini(kLevelWinCells, maxi(1, int((hi.z - lo.z) / VOXEL_M)));
            std::vector<VoxBox> lvBoxes;
            greedyBoxes(
                nx, ny, nz, lo, VOXEL_M,
                [&](int i, int j, int k) {
                    return solidAtWorld(lv, lo.x + (float(i) + 0.5f) * VOXEL_M,
                                        lo.y + (float(j) + 0.5f) * VOXEL_M,
                                        lo.z + (float(k) + 0.5f) * VOXEL_M, VOXEL_M);
                },
                &lvBoxes, kStaticMaxBoxes);
            for (const VoxBox &b : lvBoxes) {
                if (winBoxes_.size() >= kStaticMaxBoxes) break;
                winBoxes_.push_back(b);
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
    {
        TerrainMemo memo;
        const int i0 = int(std::floor(lo.x / VOXEL_M));
        const int i1 = int(std::floor(hi.x / VOXEL_M));
        const int j0 = int(std::floor(lo.z / VOXEL_M));
        const int j1 = int(std::floor(hi.z / VOXEL_M));
        const int step = kFellGroundStep;
        for (int j = j0; j <= j1 && winBoxes_.size() < kStaticMaxBoxes; j += step) {
            int runStart = i0;
            int runTop = INT_MIN;
            for (int i = i0; i <= i1 + step; i += step) {
                const int top = (i <= i1) ? terrainTopAt(i, j, memo) : INT_MIN;
                if (i <= i1) { topLo = mini(topLo, top); topHi = maxi(topHi, top); }
                if (top == runTop) continue;
                if (runTop != INT_MIN) {
                    // One box over [runStart, i), a metre deep.
                    const float x0 = float(runStart) * VOXEL_M;
                    const float x1 = float(i) * VOXEL_M;
                    const float surf = float(runTop + 1) * VOXEL_M;
                    VoxBox b;
                    b.cx = 0.5f * (x0 + x1);
                    b.hx = 0.5f * (x1 - x0);
                    b.cz = (float(j) + 0.5f * float(step)) * VOXEL_M;
                    b.hz = 0.5f * float(step) * VOXEL_M;
                    b.cy = surf - 0.5f * kFellGroundThickM;
                    b.hy = 0.5f * kFellGroundThickM;
                    if (b.cy + b.hy >= lo.y && b.cy - b.hy <= hi.y)
                        winBoxes_.push_back(b);
                    if (winBoxes_.size() >= kStaticMaxBoxes) break;
                }
                runStart = i;
                runTop = top;
            }
        }
    }
    // A WINDOW WITH NO GROUND IN IT SAYS SO -- a body given one falls
    // through the world. (Found by "the birch trees are getting hung in
    // the air": a felled birch was handed 0 boxes and went through.)
    if (winBoxes_.size() == groundBox0 && !level_) {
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
    if (winBoxes_.empty()) return -1;
    const auto wT4 = std::chrono::steady_clock::now();
    const int wId = ph.addStaticBoxes(winBoxes_.data(), int(winBoxes_.size()), /*holdsTrees=*/!skipTrees);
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
    if (stumps.empty()) return 0;
    float m[9];
    quatMat3(d.quat, m);
    int inside = 0;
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
    floatNowMs_ = nowMs;
    if (!fJob_.live && !fQueue_.empty()) {
        // THE OLDEST ONE THAT HAS SETTLED. Not simply the front: a region
        // somebody is still digging in keeps having its time pushed out,
        // and the ones behind it must not be stuck waiting for it.
        size_t pick = fQueue_.size();
        for (size_t i = 0; i < fQueue_.size(); ++i)
            if (nowMs >= fQueue_[i].readyMs) {
                pick = i;
                break;
            }
        if (pick == fQueue_.size()) return 0;   // all of them still warm
        const long long key = fQueue_[pick].key;
        fQueue_.erase(fQueue_.begin() + long(pick));
        beginFloatJob(key);
    }
    if (!fJob_.live) return 0;
    switch (fJob_.phase) {
        case 0: return stepFloatSample();
        case 1: return stepFloatFlood();
        case 3: return stepFloatDrop(ph, nowMs);
        default: return stepFloatHarvest(ph, nowMs);
    }
}

void World::beginFloatJob(long long key) {
    auto un21 = [](long long v) {
        v &= 0x1FFFFF;
        return int(v >= 0x100000 ? v - 0x200000 : v);
    };
    const int gi = un21(key), gj = un21(key >> 21), gy = un21(key >> 42);
    const int n = kFloatRegionVox;
    // CENTRED ON THE EDIT, not on a fixed lattice: a piece that straddled a
    // lattice boundary would be cut in half by the region and both halves
    // would touch a wall, which is the one answer that is always "attached".
    fJob_ = FloatJob{};
    fJob_.n = n;
    fJob_.i0 = gi * kFloatDedupeVox + kFloatDedupeVox / 2 - n / 2;
    fJob_.j0 = gj * kFloatDedupeVox + kFloatDedupeVox / 2 - n / 2;
    fJob_.y0 = gy * kFloatDedupeVox + kFloatDedupeVox / 2 - n / 2;
    // NOTHING HAS BEEN DUG HERE, so there is nothing this could have cut
    // loose -- see floatRegionHasEdits. Dropped before the sample, which is
    // the expensive part.
    if (!floatRegionHasEdits(fJob_.i0, fJob_.j0, n)) {
        fJob_ = FloatJob{};
        fJobKey_ = -1;
        return;
    }
    fJob_.sol.assign(size_t(n) * size_t(n) * size_t(n), 0);
    fJob_.seen.assign(fJob_.sol.size(), 0);
    fJob_.live = true;
    fJob_.phase = 0;
    fJob_.cur = 0;
    fJobKey_ = key;
}

int World::stepFloatSample() {
    const int n = fJob_.n;
    const int end = mini(n * n, fJob_.cur + kFloatSampleCols);
    std::shared_ptr<const ChunkEdits> ceCache[4];
    long long ceKey[4] = {0, 0, 0, 0};
    int ceN = 0;
    auto editsAt = [&](int wi, int wj) -> const ChunkEdits * {
        const int cx = floorDiv(wi, CHUNK_VOX), cz = floorDiv(wj, CHUNK_VOX);
        const long long k = chunkKey(cx, cz);
        for (int e = 0; e < ceN; ++e)
            if (ceKey[e] == k) return ceCache[e].get();
        if (ceN < 4) {
            ceKey[ceN] = k;
            ceCache[ceN] = mesher_.edits.get(cx, cz);
            return ceCache[ceN++].get();
        }
        return mesher_.edits.get(cx, cz).get();
    };
    for (; fJob_.cur < end; ++fJob_.cur) {
        const int a = fJob_.cur % n, c = fJob_.cur / n;
        const int wi = fJob_.i0 + a, wj = fJob_.j0 + c;
        const int h = terrain.heightVox(wi, wj, fJob_.memo);
        // The rows of this column that anybody has edited, or an empty
        // span. Outside it the generator's answer is the whole answer.
        int e0 = 1, e1 = 0;
        const ChunkEdits *ce = editsAt(wi, wj);
        if (ce) {
            const auto it = ce->col.find(ChunkEdits::ckey(wi, wj));
            if (it != ce->col.end()) {
                e0 = it->second.first;
                e1 = it->second.second - 1;
            }
        }
        for (int b = 0; b < n; ++b) {
            const int wy = fJob_.y0 + b;
            if (wy > h) {
                // ...unless somebody PUT something up here. The hoe is the
                // first writer that adds rather than removes and there will
                // be others, so an edited row above the surface is asked
                // rather than assumed empty.
                if (wy < e0 || wy > e1 || !ce) continue;
                uint8_t m = mat::AIR;
                if (!ce->voxel(wi, wj, wy, &m) || m == mat::AIR) continue;
            } else if (wy >= e0 && wy <= e1 && ce) {
                uint8_t m = mat::AIR;
                if (ce->voxel(wi, wj, wy, &m) && m == mat::AIR) continue;
            }
            fJob_.sol[fIx(a, b, c)] = 1;
            ++fJob_.solid;
        }
    }
    if (fJob_.cur < n * n) return 0;
    // ---- seed: THE FLOOR, AND ONLY THE FLOOR --------------------------
    //
    // TWO FLOODS, NOT ONE, AND THE FIRST VERSION MERGED THEM AND WENT
    // BLIND. It seeded the floor AND all four walls together, reasoning
    // that anything leaving the region might be held from outside it and
    // so must not be judged. That reasoning is right and the implementation
    // of it was not: a seeded voxel is a REACHED voxel, so a piece touching
    // a wall never appeared as a component at all -- it could not be
    // dropped, and it could not be noticed either. MEASURED: at two spawns
    // in four the 26,000-voxel lid was invisible, 24 regions found nothing,
    // and the watch reported a clean sweep over a hillside hanging in the
    // air.
    //
    // So the floor is flooded on its own first. What it reaches is GROUND,
    // full stop. See stepFloatFlood for the second pass, which is where
    // the walls come in.
    //
    // THE CEILING IS NEVER A SEED, in either pass. A voxel at the top of
    // the region hanging over a hole is exactly what this is looking for,
    // and seeding it would declare it supported by the sky.
    fJob_.st.clear();
    for (int c = 0; c < n; ++c)
        for (int a = 0; a < n; ++a) {
            const size_t q = fIx(a, 0, c);
            if (!fJob_.sol[q] || fJob_.seen[q]) continue;
            fJob_.seen[q] = kFloatGrounded;
            fJob_.st.push_back(int(q));
        }
    // -- NO GROUND ON THE FLOOR MEANS THIS LOOK CANNOT JUDGE ANYTHING ---
    //
    // (user 2026-09-17: "theres missing terrain in the sand banks now".)
    //
    // THIS IS HOW A BACKSTOP AGAINST FLOATING GROUND DELETES GROUND. With
    // no seed on the region floor nothing is ever marked grounded, so pass
    // one finds nothing, and any mass that also happens not to touch a side
    // wall -- a mound smaller than the region, sitting on ground that falls
    // away below the floor row -- comes out of pass two unmarked. Unmarked
    // is the verdict "floating", and the harvest carves it. A sand bank is
    // exactly that shape.
    //
    // The honest answer is that a region with no floor has no reference to
    // measure against, and "I cannot tell" must never carve. Abandoned, not
    // deferred: re-centring would build a region with the same floor.
    if (fJob_.st.empty()) {
        ++fStat_.refused;
        fJob_ = FloatJob{};
        fJobKey_ = -1;
        return 0;
    }
    fJob_.phase = 1;
    fJob_.wallPass = false;
    return 0;
}

int World::stepFloatFlood() {
    const int n = fJob_.n;
    static const int off[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                  {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    const uint8_t mark = fJob_.wallPass ? kFloatOutside : kFloatGrounded;
    int budget = kFloatFloodCells;
    while (!fJob_.st.empty() && budget-- > 0) {
        const int p = fJob_.st.back();
        fJob_.st.pop_back();
        const int a = p % n, c = (p / n) % n, b = p / (n * n);
        for (const int *o : off) {
            const int x = a + o[0], y = b + o[1], z = c + o[2];
            if (x < 0 || y < 0 || z < 0 || x >= n || y >= n || z >= n) continue;
            const size_t q = fIx(x, y, z);
            if (!fJob_.sol[q] || fJob_.seen[q]) continue;
            fJob_.seen[q] = mark;
            fJob_.st.push_back(int(q));
        }
    }
    if (!fJob_.st.empty()) return 0;
    if (!fJob_.wallPass) {
        // ---- and now the walls, over what the ground could not reach ---
        fJob_.wallPass = true;
        for (int b = 0; b < n; ++b)
            for (int a = 0; a < n; ++a) {
                for (int c : {0, n - 1}) {
                    const size_t q = fIx(a, b, c);
                    if (!fJob_.sol[q] || fJob_.seen[q]) continue;
                    fJob_.seen[q] = kFloatOutside;
                    fJob_.st.push_back(int(q));
                }
            }
        for (int b = 0; b < n; ++b)
            for (int c = 0; c < n; ++c) {
                for (int a : {0, n - 1}) {
                    const size_t q = fIx(a, b, c);
                    if (!fJob_.sol[q] || fJob_.seen[q]) continue;
                    fJob_.seen[q] = kFloatOutside;
                    fJob_.st.push_back(int(q));
                }
            }
        if (!fJob_.st.empty()) return 0;
    }
    fJob_.phase = 2;
    fJob_.cur = 0;
    return 0;
}

int World::stepFloatHarvest(Physics &ph, double nowMs) {
    const int n = fJob_.n;
    const size_t total = fJob_.sol.size();
    static const int off[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                  {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    int spawned = 0;
    while (size_t(fJob_.cur) < total) {
        const size_t q0 = size_t(fJob_.cur);
        if (!fJob_.sol[q0] || fJob_.seen[q0]) {
            ++fJob_.cur;
            continue;
        }
        // ONE COMPONENT, WHOLE. Gathered in one go rather than across
        // frames: it has to be carved and spawned as a unit, and a piece
        // half of which has fallen is worse than either answer.
        std::vector<int> comp;
        fJob_.seen[q0] = 1;
        fJob_.st.clear();
        fJob_.st.push_back(int(q0));
        int lo[3] = {n, n, n}, hi[3] = {-1, -1, -1};
        while (!fJob_.st.empty()) {
            const int p = fJob_.st.back();
            fJob_.st.pop_back();
            comp.push_back(p);
            const int a = p % n, c = (p / n) % n, b = p / (n * n);
            if (a < lo[0]) lo[0] = a;
            if (b < lo[1]) lo[1] = b;
            if (c < lo[2]) lo[2] = c;
            if (a > hi[0]) hi[0] = a;
            if (b > hi[1]) hi[1] = b;
            if (c > hi[2]) hi[2] = c;
            for (const int *o : off) {
                const int x = a + o[0], y = b + o[1], z = c + o[2];
                if (x < 0 || y < 0 || z < 0 || x >= n || y >= n || z >= n) continue;
                const size_t q = fIx(x, y, z);
                if (!fJob_.sol[q] || fJob_.seen[q]) continue;
                fJob_.seen[q] = 1;
                fJob_.st.push_back(int(q));
            }
        }
        ++fJob_.cur;
        const int made = stageFloatPiece(comp, lo, hi);
        if (made > 0) {
            fJob_.phase = 3;   // and the dice go one per step from here
            return spawned;
        }
        if (!made) {
            // IT DID NOT FIT. Put the region back and stop: the piece is
            // still standing and still disconnected, and the next pass
            // over a drained debris pool will take it. Re-queued by its
            // own centre so the second look is at least as good as this
            // one -- and only if that is a different cell, or this is a
            // loop. (fJobKey_ is cleared when the job ends, so the mark
            // has to happen before that.)
            double sx = 0, sy = 0, sz = 0;
            for (int q : comp) {
                sx += double(q % n);
                sz += double((q / n) % n);
                sy += double(q / (n * n));
            }
            const double inv = 1.0 / double(comp.size());
            const Vec3 mid{(float(fJob_.i0) + float(sx * inv)) * VOXEL_M,
                           (float(fJob_.y0) + float(sy * inv)) * VOXEL_M,
                           (float(fJob_.j0) + float(sz * inv)) * VOXEL_M};
            const long long here = fJobKey_;
            fJobKey_ = -1;              // so the dedupe does not refuse it
            markFloatDirty(mid);
            fJobKey_ = here;
            ++fStat_.refused;
            return spawned;
        }
        if (++fPieces_ >= kFloatPiecesPerStep) {
            fPieces_ = 0;
            return spawned;   // the rest of this region next frame
        }
    }
    // ---- ...AND THE ONES THIS REGION COULD NOT ANSWER FOR -------------
    //
    // Marked kFloatOutside by the wall pass: not grounded in here, but
    // touching the edge, so something just outside may be holding them.
    // Each gets ONE second look centred on itself.
    //
    // THE MEASURED CASE IS EXACTLY THIS. The lid is freed by a ring cut
    // and every blow of that ring is four metres from the lid's centre, so
    // the region a ring blow queues is four metres off and the lid runs
    // out of it on the far side. Centred on the piece it fits with room to
    // spare and the second look answers properly -- at two spawns in four
    // this is the only thing that finds it at all.
    //
    // IT TERMINATES. A re-centre must land in a DIFFERENT dedupe cell from
    // the one being looked at: the same cell would build the same region
    // and reach the same answer, so re-queueing it is a loop. A piece too
    // big to ever fit therefore stops after one hop and is left standing,
    // which is the safe direction, and fStat_.deferred says it happened
    // rather than hiding it.
    {
        std::vector<uint8_t> done(fJob_.seen.size(), 0);
        int hops = 0;
        for (size_t i = 0; i < fJob_.sol.size() && hops < kFloatRecentreMax; ++i) {
            if (fJob_.seen[i] != kFloatOutside || done[i]) continue;
            std::vector<int> comp;
            done[i] = 1;
            fJob_.st.clear();
            fJob_.st.push_back(int(i));
            // nb, not off: stepFloatHarvest already has an `off` in scope
            // and /WX turns the shadow into an error.
            static const int nb[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                         {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
            double sx = 0, sy = 0, sz = 0;
            while (!fJob_.st.empty()) {
                const int p = fJob_.st.back();
                fJob_.st.pop_back();
                comp.push_back(p);
                const int a = p % n, c = (p / n) % n, b = p / (n * n);
                sx += double(a);
                sz += double(c);
                sy += double(b);
                for (const int *o : nb) {
                    const int x = a + o[0], y = b + o[1], z = c + o[2];
                    if (x < 0 || y < 0 || z < 0 || x >= n || y >= n || z >= n) continue;
                    const size_t q = fIx(x, y, z);
                    if (fJob_.seen[q] != kFloatOutside || done[q]) continue;
                    done[q] = 1;
                    fJob_.st.push_back(int(q));
                }
            }
            const double inv = 1.0 / double(comp.size());
            const Vec3 mid{(float(fJob_.i0) + float(sx * inv)) * VOXEL_M,
                           (float(fJob_.y0) + float(sy * inv)) * VOXEL_M,
                           (float(fJob_.j0) + float(sz * inv)) * VOXEL_M};
            if (floatKeyOf(mid) == fJobKey_) continue;   // the same question
            ++fStat_.deferred;
            ++hops;
            markFloatDirty(mid);
        }
    }
    ++fStat_.jobsDone;
    fJob_ = FloatJob{};
    fJobKey_ = -1;
    return spawned;
}

int World::stageFloatPiece(const std::vector<int> &comp, const int lo[3], const int hi[3]) {
    const int n = fJob_.n;
    if (comp.empty()) return 0;
    const int dn = kFloatDiceVox;
    const int cx0 = lo[0] / dn, cx1 = hi[0] / dn;
    const int cy0 = lo[1] / dn, cy1 = hi[1] / dn;
    const int cz0 = lo[2] / dn, cz1 = hi[2] / dn;
    const int wx = cx1 - cx0 + 1, wy = cy1 - cy0 + 1, wz = cz1 - cz0 + 1;
    if (wx * wy * wz > kFloatDicePerPiece) {
        ++fStat_.tooBig;
        return 0;
    }
    std::vector<std::vector<int>> buck(size_t(wx) * size_t(wy) * size_t(wz));
    for (int q : comp) {
        const int a = q % n, c = (q / n) % n, b = q / (n * n);
        buck[size_t(a / dn - cx0) + size_t(b / dn - cy0) * size_t(wx) +
             size_t(c / dn - cz0) * size_t(wx) * size_t(wy)]
            .push_back(q);
    }
    int need = 0;
    for (const auto &v : buck)
        if (!v.empty()) ++need;
    // ---- ALL OF A PIECE OR NONE OF IT -------------------------------
    //
    // See kFloatDicePerPiece. The slots are counted before anything is
    // spawned or carved, because half a piece leaving the world is the
    // vanishing bug this whole rule exists to answer -- and it was rebuilt
    // from scratch inside this very function once already.
    if (need > kFloatDicePerPiece || need > debrisFree()) {
        if (need > kFloatDicePerPiece) ++fStat_.tooBig;
        return 0;
    }
    fJob_.comp = comp;
    fJob_.dice.clear();
    fJob_.diceAt.clear();
    for (int cz = 0; cz < wz; ++cz)
        for (int cy = 0; cy < wy; ++cy)
            for (int cx = 0; cx < wx; ++cx) {
                auto &v = buck[size_t(cx) + size_t(cy) * size_t(wx) +
                               size_t(cz) * size_t(wx) * size_t(wy)];
                if (v.empty()) continue;
                fJob_.dice.push_back(std::move(v));
                fJob_.diceAt.push_back((cx0 + cx) | ((cy0 + cy) << 10) | ((cz0 + cz) << 20));
            }
    fJob_.diceCur = 0;
    fJob_.diceMade = 0;
    fJob_.diceVox = 0;
    return need;
}

int World::stepFloatDrop(Physics &ph, double nowMs) {
    const int n = fJob_.n, dn = kFloatDiceVox;
    if (fJob_.diceCur < fJob_.dice.size()) {
        const std::vector<int> &cell = fJob_.dice[fJob_.diceCur];
        const int packed = fJob_.diceAt[fJob_.diceCur];
        const int cx = packed & 0x3FF, cy = (packed >> 10) & 0x3FF, cz = (packed >> 20) & 0x3FF;
        ++fJob_.diceCur;
        if (fJob_.piece.size() != size_t(dn) * size_t(dn) * size_t(dn))
            fJob_.piece.assign(size_t(dn) * size_t(dn) * size_t(dn), mat::AIR);
        std::fill(fJob_.piece.begin(), fJob_.piece.end(), mat::AIR);
        int nvox = 0;
        for (int q : cell) {
            const int a = q % n, c = (q / n) % n, b = q / (n * n);
            const int wi = fJob_.i0 + a, wj = fJob_.j0 + c, wy = fJob_.y0 + b;
            // THE MATERIAL COMES FROM THE GENERATOR, SAMPLED BEFORE THE
            // CARVE -- exactly as dropTerrainHangers and the spoil do it.
            // After the carve every one of these is air and the body would
            // be invisible.
            const int h = terrain.heightVox(wi, wj, fJob_.memo);
            const uint8_t top = terrain.topMaterial(wi, wj, h);
            const uint8_t m = terrain.materialAt(wi, wj, wy, h, top);
            if (m == mat::AIR) continue;
            // meshVolume's layout is x + z*n + y*n*n.
            fJob_.piece[size_t(a - cx * dn) + size_t(c - cz * dn) * size_t(dn) +
                        size_t(b - cy * dn) * size_t(dn) * size_t(dn)] = m;
            ++nvox;
        }
        if (!nvox) return 0;
        const Vec3 centre{(float(fJob_.i0 + cx * dn) + float(dn) * 0.5f) * VOXEL_M,
                          (float(fJob_.y0 + cy * dn) + float(dn) * 0.5f) * VOXEL_M,
                          (float(fJob_.j0 + cz * dn) + float(dn) * 0.5f) * VOXEL_M};
        const Vec3 still{0.0f, 0.0f, 0.0f};
        const auto ts = std::chrono::steady_clock::now();
        // severed=false: the dice job IS the break -- see Debris::severed.
        const int sl = spawnDebris(ph, fJob_.piece, dn, centre, still, still, nowMs, 0.0f,
                                   nullptr, uint8_t(kDebrisStone), kAbsorbAnywhere, 0,
                                   /*severed=*/false);
        fStat_.spawnMs +=
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts)
                .count();
        if (sl >= 0) {
            ++fJob_.diceMade;
            fJob_.diceVox += nvox;
        }
        return sl >= 0 ? 1 : 0;
    }
    // ---- every dice is a body now, so the ground goes ------------------
    //
    // ONE CARVE FOR THE WHOLE PIECE. EditStore::carve is copy-on-write --
    // it rebuilds the chunk's whole edit map per call -- which is right for
    // a tool bite of one or two voxels and quadratic for twenty-six
    // thousand. MEASURED at 95 SECONDS before this used carveCells, which
    // takes the lock once, copies once per chunk, and hands back the chunks
    // to re-mesh so the request is made once each rather than once a voxel.
    if (fJob_.diceMade > 0) {
        std::vector<std::array<int, 3>> cells;
        cells.reserve(fJob_.comp.size());
        for (int q : fJob_.comp) {
            const int a = q % n, c = (q / n) % n, b = q / (n * n);
            cells.push_back({fJob_.i0 + a, fJob_.j0 + c, fJob_.y0 + b});
        }
        for (const auto &t : mesher_.edits.carveCells(cells)) {
            const long long k = chunkKey(t.first, t.second);
            if (!chunks_.count(k)) continue;
            requested_.insert(k);
            mesher_.request(t.first, t.second);
        }
        ++fStat_.piecesDropped;
        fStat_.bodies += fJob_.diceMade;
        fStat_.voxelsDropped += fJob_.diceVox;
        if (long(fJob_.comp.size()) > fStat_.biggest) fStat_.biggest = long(fJob_.comp.size());
    }
    fJob_.comp.clear();
    fJob_.dice.clear();
    fJob_.diceAt.clear();
    fJob_.phase = 2;   // back to looking for the next piece in this region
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
        if (!sl.vol || sl.hx <= 0.0f) continue;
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
    if (winNear_.empty()) return -1;

    const bool fit = greedyBoxes(
        kWindowCells, kWindowCells, kWindowCells, o, VOXEL_M,
        [&](int i, int j, int k) {
            const float x = o.x + (float(i) + 0.5f) * VOXEL_M;
            const float y = o.y + (float(j) + 0.5f) * VOXEL_M;
            const float z = o.z + (float(k) + 0.5f) * VOXEL_M;
            for (const Solid *sl : winNear_)
                if (solidAtWorld(*sl, x, y, z, VOXEL_M)) return true;
            return false;
        },
        &winBoxes_);
    (void)fit;   // over budget is still a usable collider, just a partial one
    if (winBoxes_.empty()) return -1;
    return ph.addStaticBoxes(winBoxes_.data(), int(winBoxes_.size()));
}

}  // namespace v2
