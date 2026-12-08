// ---------------------------------------------------------------------------
// physics.cpp -- the BODIES of Physics's longer methods.
//
// Declared in player/physics.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "player/physics.h"

#include <algorithm>
#include <cmath>

namespace v2 {

#if V2_HAS_PHYSX
// A LIMB SNAPS (v2BranchPair): every contact of a branch pair capped at kBranchBreakN over the step -- what a limb a
// hand or two thick holds sideways before it goes (green softwood ~50 MPa in bending: a 10 cm limb ~5 kN m, ~1.5 kN at
// a few metres out -- spread over the 2-4 points PhysX gives a box's contact: 600 N a point). V2_BRANCH_N tunes it. Called on PhysX's worker threads; it only writes the pairs it is handed
struct BranchBreak : physx::PxContactModifyCallback {
    float maxImpulse = 0.0f;   // (N s a contact, this step)
    void onContactModify(physx::PxContactModifyPair *const pairs, physx::PxU32 count) override {
        const float m = maxImpulse;
        for (physx::PxU32 p = 0; p < count; ++p)
            for (physx::PxU32 i = 0; i < pairs[p].contacts.size(); ++i) pairs[p].contacts.setMaxImpulse(i, m);
    }
};
static BranchBreak gBranchBreak;
#endif

bool Physics::init() {
    // V2_JOLT=1 (physics.bat ONLY): the scene on Jolt -- player/joltworld.h. PhysX is not brought up at all
    if (const char *e = std::getenv("V2_JOLT"); e && e[0] == '1') {
        jolt_ = new JoltWorld();
        if (jolt_->init(&status_)) {
            ready_ = true;
            std::printf("v2: physics on JOLT -- %s\n", status_.c_str());
            return true;
        }
        delete jolt_;
        jolt_ = nullptr;
        std::printf("v2: V2_JOLT asked for but Jolt did not come up -- PhysX as ever\n");
    }
#if !V2_HAS_PHYSX
    status_ = "built without PhysX";
    return false;
#else
    foundation_ = PxCreateFoundation(PX_PHYSICS_VERSION, allocator_, errors_);
    if (!foundation_) {
        status_ = "PxCreateFoundation failed";
        return false;
    }
    // No PVD: it is a debugger connection over a socket, and this build
    // does not include the runtime for it (see build_physx.bat).
    physics_ = PxCreatePhysics(PX_PHYSICS_VERSION, *foundation_, physx::PxTolerancesScale(),
                               false, nullptr);
    if (!physics_) {
        status_ = "PxCreatePhysics failed";
        return false;
    }

    physx::PxSceneDesc desc(physics_->getTolerancesScale());
    // -------------------------------------------------------------------
    // 20, NOT 9.81, AND THE REST OF THE ENGINE IS WHY.
    //
    // Player::gravity is 20 m/s^2 and has been since it was ported -- v1's
    // GRAVITY of 200 voxels, with its own note: "Real gravity makes a jump
    // feel like a moon". Everything the player feels is tuned around that
    // number. The SOLVER was left at Earth's, so a felled tree fell at half
    // the rate the man watching it does.
    //
    // v1 hit this exact complaint from the other side and recorded it:
    // "the trees seem to have space like gravity" / "make it more
    // realistic", and its fix was to stop scaling gravity down for the
    // falling trunk. Ours was never scaled -- it was simply a different
    // gravity from the game's -- and it reads the same way: a severed trunk
    // that hangs.
    // -------------------------------------------------------------------
    // ...AND NOW kGravity, REAL (user 2026-09-30) -- see core/physrules.h.
    desc.gravity = physx::PxVec3(0.0f, -kGravity, 0.0f);
    // TWO WORKER THREADS, not as many as the machine has. The chunk mesher
    // already owns a pool and is the thing actually competing for cores;
    // handing PhysX a thread per core would have the two fighting over the
    // same frame, and a character controller is not the load that needs it.
    // ...UP TO SIX SINCE 2026-11-15 (the streaming core -- "Physics budget"): the chunk mesher went with the terrain
    // (2026-10-09) and nothing else holds the cores on a frame; a wreck's hundred-odd bodies waking in one knot were a
    // 21-42 ms step on two threads, on the frame's own thread. A quarter of the machine's, 2 to 6. V2_CORE_OLD=1: two
    {
        static const bool kOld = std::getenv("V2_CORE_OLD") != nullptr;
        const unsigned hw = std::thread::hardware_concurrency();
        // ...UP TO TWELVE SINCE 2026-12-08 (user, a 50 m tree's 896 pieces: "keep 896, more threads"): HALF the machine's,
        // 2 to 12 -- 6 -> 12 on the 28-thread dev PC; the break's steps were 10-20 ms on six
        // (...BACK TO SIX THE SAME MORNING: the A/B -- 896 pieces, 3 runs each -- solver 1524 ms at 6 vs 1513 at 12 over the
        //  5 s after the break, worst step 42-48 ms both: one touching pile does not spread over threads)
        unsigned n = kOld ? 2u : std::min(6u, std::max(2u, hw / 4u));
        if (const char *e = std::getenv("V2_PHYS_THREADS")) n = unsigned(std::max(1, std::atoi(e)));   // (a MEASURING switch)
        dispatcher_ = physx::PxDefaultCpuDispatcherCreate(n);
    }
    desc.cpuDispatcher = dispatcher_;
    desc.filterShader = v2LooseFilter;   // see the note above it
    desc.contactModifyCallback = &gBranchBreak;   // (v2BranchPair's pairs only -- eMODIFY_CONTACTS)
    // CONTINUOUS, because the things falling here are small and the things
    // they fall past are thin. A chip is 30 cm and reaches 5 m/s inside a
    // second, which is more than a third of its own size in one 60 Hz step
    // -- discrete collision lets it pass through the lip it was resting on.
    desc.flags |= physx::PxSceneFlag::eENABLE_CCD;
    scene_ = physics_->createScene(desc);
    if (!scene_) {
        status_ = "createScene failed";
        return false;
    }

    material_ = physics_->createMaterial(0.6f, 0.5f, 0.1f);
    // STONE ON STONE, which is what makes it read as rock rather than as a
    // prop. High friction so a chip grips the face it lands on and does not
    // skate down it, and almost no restitution because granite does not
    // bounce -- a chip that bounces is the single loudest tell that a
    // physics body is not a rock.
    stone_ = physics_->createMaterial(0.85f, 0.72f, 0.03f);
    // WOOD ON EARTH. A felled trunk digs in and stays where it lands; it
    // does not skid and it certainly does not bounce.
    timber_ = physics_->createMaterial(0.75f, 0.62f, 0.0f);
    // ...AND IT MEANS IT. PhysX AVERAGES the two materials' restitution by
    // default, so timber's 0 met the ground's 0.1 as 0.05 -- a trunk
    // landing on its crown still sprang. MIN makes the log's 0 win.
    timber_->setRestitutionCombineMode(physx::PxCombineMode::eMIN);
    controllers_ = PxCreateControllerManager(*scene_);
    if (!controllers_) {
        status_ = "PxCreateControllerManager failed";
        return false;
    }

    ready_ = true;
    status_ = "scene up, CPU solver, " + std::to_string(dispatcher_ ? dispatcher_->getWorkerCount() : 0u) + " worker threads";
    return true;
#endif
}

bool Physics::setGroundPatch(const int16_t *heightVox, int n, int i0, int j0, float voxelM,
                        int stepVox) {
    if (jolt_) {   // (V2_JOLT: player/joltworld.h)
        if (!jolt_->setGroundPatch(heightVox, n, i0, j0, voxelM, stepVox)) return false;
        groundStep_ = stepVox < 1 ? 1 : stepVox, groundI0_ = i0, groundJ0_ = j0, groundN_ = n;
        return true;
    }
#if !V2_HAS_PHYSX
    (void)heightVox; (void)n; (void)i0; (void)j0; (void)voxelM; (void)stepVox;
    return false;
#else
    if (!ready_ || !heightVox || n <= 1) return false;
    std::vector<physx::PxHeightFieldSample> samples(size_t(n) * size_t(n));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            physx::PxHeightFieldSample &sm = samples[size_t(i) * size_t(n) + size_t(j)];
            sm.height = physx::PxI16(heightVox[size_t(i) + size_t(j) * size_t(n)]);
            sm.materialIndex0 = 0;
            sm.materialIndex1 = 0;
        }
    physx::PxHeightFieldDesc hd;
    hd.format = physx::PxHeightFieldFormat::eS16_TM;
    hd.nbColumns = physx::PxU32(n);
    hd.nbRows = physx::PxU32(n);
    hd.samples.data = samples.data();
    hd.samples.stride = sizeof(physx::PxHeightFieldSample);
    physx::PxHeightField *hf = PxCreateHeightField(hd, physics_->getPhysicsInsertionCallback());
    if (!hf) return false;

    if (groundActor_) {
        scene_->removeActor(*groundActor_);
        groundActor_->release();
        groundActor_ = nullptr;
    }
    // heightScale turns the int16 sample into metres; the two axis scales
    // turn a sample index into one. The heights are still voxels, so that
    // scale stays the voxel -- but a sample is now `stepVox` of them apart.
    const float axisM = voxelM * float(stepVox < 1 ? 1 : stepVox);
    const physx::PxHeightFieldGeometry geo(hf, physx::PxMeshGeometryFlags(), voxelM, axisM,
                                           axisM);
    groundActor_ = physics_->createRigidStatic(
        physx::PxTransform(physx::PxVec3(float(i0) * voxelM, 0.0f, float(j0) * voxelM)));
    groundStep_ = (stepVox < 1) ? 1 : stepVox;
    {
        // THE PATCH SAYS WHAT IT IS (word2 3) so a terrain chunk can be kept off it -- see v2PatchVsGroundChip
        physx::PxShape *gs = physx::PxRigidActorExt::createExclusiveShape(*groundActor_, geo, *material_);
        if (gs) {
            physx::PxFilterData f = gs->getSimulationFilterData();
            f.word2 = 3u;
            gs->setSimulationFilterData(f);
        }
    }
    scene_->addActor(*groundActor_);
    hf->release();   // the shape holds its own reference now
    groundI0_ = i0;
    groundJ0_ = j0;
    groundN_ = n;
    return true;
#endif
}

bool Physics::setCarGround(const float *heightY, int n, float x0, float z0, float spacing) {
    if (jolt_) return jolt_->setCarGround(heightY, n, x0, z0, spacing);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
    (void)heightY; (void)n; (void)x0; (void)z0; (void)spacing;
    return false;
#else
    if (!ready_ || !heightY || n <= 1) return false;
    float base = 1e30f;
    for (int k = 0; k < n * n; ++k)
        if (std::isfinite(heightY[k])) base = std::min(base, heightY[k]);
    if (!(base < 1e29f)) return false;
    constexpr float kScale = 0.01f;   // (1 cm steps, +-327 m of relief)
    std::vector<physx::PxHeightFieldSample> samples(size_t(n) * size_t(n));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const float y = heightY[size_t(i) + size_t(j) * size_t(n)];
            physx::PxHeightFieldSample &sm = samples[size_t(i) * size_t(n) + size_t(j)];   // (rows along x, columns along z)
            sm.height = physx::PxI16(std::clamp(std::isfinite(y) ? std::lround((y - base) / kScale) : 0L, 0L, 32767L));
            sm.materialIndex0 = 0;
            sm.materialIndex1 = 0;
        }
    physx::PxHeightFieldDesc hd;
    hd.format = physx::PxHeightFieldFormat::eS16_TM;
    hd.nbColumns = physx::PxU32(n);
    hd.nbRows = physx::PxU32(n);
    hd.samples.data = samples.data();
    hd.samples.stride = sizeof(physx::PxHeightFieldSample);
    physx::PxHeightField *hf = PxCreateHeightField(hd, physics_->getPhysicsInsertionCallback());
    if (!hf) return false;
    clearCarGround();
    const physx::PxHeightFieldGeometry geo(hf, physx::PxMeshGeometryFlags(), kScale, spacing, spacing);
    carGround_ = physics_->createRigidStatic(physx::PxTransform(physx::PxVec3(x0, base, z0)));
    if (physx::PxShape *gs = physx::PxRigidActorExt::createExclusiveShape(*carGround_, geo, *material_)) {
        physx::PxFilterData f = gs->getSimulationFilterData();
        f.word2 = 6u;
        gs->setSimulationFilterData(f);
    }
    scene_->addActor(*carGround_);
    hf->release();
    return true;
#endif
}

void Physics::clearCarGround() {
    if (jolt_) { jolt_->clearCarGround(); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
    if (carGround_) {
        if (scene_) scene_->removeActor(*carGround_);
        carGround_->release();
        carGround_ = nullptr;
    }
#endif
}

void Physics::setMass(int h, float kg) {
    if (jolt_) { jolt_->setBodyMass(h, kg); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
    if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)] || kg <= 0.0f) return;
    physx::PxRigidBodyExt::setMassAndUpdateInertia(*bodies_[size_t(h)], kg);
#else
    (void)h; (void)kg;
#endif
}

void Physics::setBodyWord2(int h, uint32_t w) {
    if (jolt_) { jolt_->setBodyWord2(h, w); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
    if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
    physx::PxRigidDynamic *a = bodies_[size_t(h)];
    physx::PxShape *sh[8];
    const physx::PxU32 n = a->getShapes(sh, 8);
    for (physx::PxU32 k = 0; k < n; ++k) {
        physx::PxFilterData f = sh[k]->getSimulationFilterData();
        f.word2 = w;
        sh[k]->setSimulationFilterData(f);
    }
#else
    (void)h; (void)w;
#endif
}

int Physics::addBox(const Vec3 &centre, const Vec3 &half, const Vec3 &vel, const Vec3 &spin,
               float density, bool kinematic, float yawRad,
               int ignoreStatic) {
    if (jolt_) return jolt_->addBox(centre, half, vel, spin, density, kinematic, yawRad, ignoreStatic);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
    (void)centre; (void)half; (void)vel; (void)spin; (void)density;
    return -1;
#else
    if (!ready_) return -1;
    // BORN ALREADY TURNED. A piece cut out of a placed model is stored in
    // that model's voxel axes, so it lines up with the hole it came from
    // only if it starts wearing the model's own quarter turn.
    physx::PxRigidDynamic *a = physics_->createRigidDynamic(
        physx::PxTransform(physx::PxVec3(centre.x, centre.y, centre.z),
                           physx::PxQuat(yawRad, physx::PxVec3(0.0f, 1.0f, 0.0f))));
    if (!a) return -1;
    const physx::PxVec3 h(half.x < 0.02f ? 0.02f : half.x, half.y < 0.02f ? 0.02f : half.y,
                          half.z < 0.02f ? 0.02f : half.z);
    physx::PxShape *bs =
        physx::PxRigidActorExt::createExclusiveShape(*a, physx::PxBoxGeometry(h), *material_);
    // The rock this came out of, so the pair is suppressed -- see
    // v2LooseFilter. Everything else it meets is collided with normally.
    if (bs && ignoreStatic >= 0)
        bs->setSimulationFilterData(
            physx::PxFilterData(0, physx::PxU32(ignoreStatic + 1), 0, 0));
    physx::PxRigidBodyExt::updateMassAndInertia(*a, density);
    tagDensity(a, density);
    if (kinematic) {
        a->setRigidBodyFlag(physx::PxRigidBodyFlag::eKINEMATIC, true);
    } else {
        a->setLinearVelocity(physx::PxVec3(vel.x, vel.y, vel.z));
        a->setAngularVelocity(physx::PxVec3(spin.x, spin.y, spin.z));
    }
    // A chip that has landed should stop looking busy; without this they
    // buzz against the height field for as long as they exist.
    a->setSleepThreshold(0.05f);
    // BORN INSIDE THE ROCK IT CAME OFF, so depenetration has real work to
    // do on the first frames. Left at its default the solver evicts the
    // piece at several metres a second, which reads as the chunk being
    // spat out. A slow push looks like it is coming loose.
    a->setMaxDepenetrationVelocity(0.6f);
    scene_->addActor(*a);
    for (size_t k = 0; k < bodies_.size(); ++k)
        if (!bodies_[k]) { bodies_[k] = a; return int(k); }
    bodies_.push_back(a);
    return int(bodies_.size()) - 1;
#endif
}

void Physics::setPose(int h, const Vec3 &p, const float *quat) {
    if (jolt_) { jolt_->setPose(h, p, quat); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
    if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
    const physx::PxQuat q = quat ? physx::PxQuat(quat[0], quat[1], quat[2], quat[3])
                                 : physx::PxQuat(physx::PxIdentity);
    physx::PxRigidDynamic *a = bodies_[size_t(h)];
    // -- A TARGET IS ONLY FOR A KINEMATIC BODY THE SOLVER IS RUNNING ------
    //
    // THIS WAS THE CRASH IN --fell-test (PhysX_64 + 0x11F1A3, "read of
    // 0xC0", five of them in v2-crash.log). A shatter piece is shown out of
    // the simulation and woken a few a frame (see World::wake_), and one the
    // player absorbed in between was driven here: setKinematicTarget on an
    // actor with eDISABLE_SIMULATION has no simulation object behind it, and
    // the release DLL does not check -- the checked build's "not allowed"
    // is compiled out, and what is left reads through a null. The same goes
    // for a body that is not kinematic. Both are TELEPORTS, which is all
    // an unsolved body can take.
    const bool disabled = a->getActorFlags() & physx::PxActorFlag::eDISABLE_SIMULATION;
    const bool kinematic = a->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC;
    const physx::PxTransform t(physx::PxVec3(p.x, p.y, p.z), q);
    if (disabled || !kinematic) a->setGlobalPose(t);
    else a->setKinematicTarget(t);
#else
    (void)h; (void)p; (void)quat;
#endif
}

void Physics::clampAbove(int h, float minCentreY) {
    if (jolt_) { jolt_->clampAbove(h, minCentreY); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
    if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
    physx::PxRigidDynamic *a = bodies_[size_t(h)];
    physx::PxTransform t = a->getGlobalPose();
    if (t.p.y >= minCentreY) return;
    t.p.y = minCentreY;
    a->setGlobalPose(t);
    if (!(a->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC)) {
        physx::PxVec3 v = a->getLinearVelocity();
        if (v.y < 0.0f) v.y = 0.0f;
        // ...and shed some of the slide, or a chip skates along the surface
        // it was just stopped by.
        v.x *= 0.6f;
        v.z *= 0.6f;
        a->setLinearVelocity(v);
    }
#else
    (void)h; (void)minCentreY;
#endif
}

int Physics::addStaticHeightField(const int16_t *colTop, int sx, int sz, float voxelM,
                             const Vec3 &origin, float yawRad) {
    if (jolt_) return jolt_->addStaticHeightField(colTop, sx, sz, voxelM, origin, yawRad);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
    (void)colTop; (void)sx; (void)sz; (void)voxelM; (void)origin; (void)yawRad;
    return -1;
#else
    if (!ready_ || !colTop || sx <= 1 || sz <= 1) return -1;
    // NOT CACHED BY POINTER, AND THAT IS THE WHOLE NOTE.
    //
    // This used to keep a PxHeightField per colTop address, so the twenty
    // five placements of one boulder shared a field. But a DAMAGED rock
    // re-measures its own colTop -- refitSolid assigns the vector, which
    // frees the old buffer -- and the cache went on holding an entry under
    // a dead address. The next allocation to land on that address brought
    // back a field of the wrong dimensions, and PhysX read off the end of
    // it. It crashed on the blow AFTER the one that broke the rock.
    //
    // Building one per actor costs a few hundred kilobytes for the handful
    // of models near the player and cannot alias anything.
    std::vector<physx::PxHeightFieldSample> samples(size_t(sx) * size_t(sz));
    int solidCols = 0;
    for (int z = 0; z < sz; ++z)
        for (int x = 0; x < sx; ++x) {
            physx::PxHeightFieldSample &sm = samples[size_t(x) * size_t(sz) + size_t(z)];
            // A column with nothing in it is a HOLE, not a floor at zero:
            // otherwise the model's bounding box becomes a slab you cannot
            // fall past.
            const int16_t h = colTop[size_t(x) + size_t(z) * size_t(sx)];
            sm.height = physx::PxI16(h);
            sm.materialIndex0 = (h > 0) ? 0 : physx::PxHeightFieldMaterial::eHOLE;
            sm.materialIndex1 = (h > 0) ? 0 : physx::PxHeightFieldMaterial::eHOLE;
            if (h > 0) ++solidCols;
        }
    // Nothing solid anywhere: not a surface, and a field of pure holes is
    // not worth an actor.
    if (solidCols == 0) return -1;

    physx::PxHeightFieldDesc hd;
    hd.format = physx::PxHeightFieldFormat::eS16_TM;
    hd.nbRows = physx::PxU32(sx);
    hd.nbColumns = physx::PxU32(sz);
    hd.samples.data = samples.data();
    hd.samples.stride = sizeof(physx::PxHeightFieldSample);
    physx::PxHeightField *hf = PxCreateHeightField(hd, physics_->getPhysicsInsertionCallback());
    if (!hf) return -1;

    const physx::PxHeightFieldGeometry geo(hf, physx::PxMeshGeometryFlags(), voxelM, voxelM,
                                           voxelM);
    physx::PxRigidStatic *a = physics_->createRigidStatic(physx::PxTransform(
        physx::PxVec3(origin.x, origin.y, origin.z),
        physx::PxQuat(yawRad, physx::PxVec3(0.0f, 1.0f, 0.0f))));
    if (!a) return -1;
    physx::PxRigidActorExt::createExclusiveShape(*a, geo, *material_);
    scene_->addActor(*a);
    hf->release();   // the shape holds its own reference now
    for (size_t k = 0; k < statics_.size(); ++k)
        if (!statics_[k]) { statics_[k] = a; return int(k); }
    statics_.push_back(a);
    return int(statics_.size()) - 1;
#endif
}

int Physics::addStaticConvex(const int16_t *colTop, int sx, int sz, float voxelM, const Vec3 &origin,
                        float yawRad) {
    if (jolt_) return jolt_->addStaticConvex(colTop, sx, sz, voxelM, origin, yawRad);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
    (void)colTop; (void)sx; (void)sz; (void)voxelM; (void)origin; (void)yawRad;
    return -1;
#else
    if (!ready_ || !colTop || sx <= 1 || sz <= 1) return -1;
    // FEED IT PLENTY. The 255-vertex limit is on the HULL PhysX computes,
    // not on the cloud it is given -- so sampling coarsely to stay under it
    // was solving a problem that does not exist, and solving it badly: a
    // boulder 198 voxels across was sampled every 19th column, a 1.9 m grid
    // over a 20 m rock, and the hull of those few points fell well inside
    // the stone near its edges. A chip cut there was born OUTSIDE the hull
    // and fell straight past it. Measured: two bites on one rock, one with
    // a static under it and one with nothing at all.
    //
    // 64 samples a side is a 30 cm grid on the biggest rock here, and PhysX
    // reduces whatever that yields to its own limit.
    const int stride = (sx > sz ? sx : sz) / 64 + 1;
    std::vector<physx::PxVec3> pts;
    pts.reserve(256);
    for (int z = 0; z < sz; z += stride)
        for (int x = 0; x < sx; x += stride) {
            const int h = int(colTop[size_t(x) + size_t(z) * size_t(sx)]);
            if (h <= 0) continue;
            pts.push_back(physx::PxVec3(float(x) * voxelM, float(h) * voxelM, float(z) * voxelM));
            pts.push_back(physx::PxVec3(float(x) * voxelM, 0.0f, float(z) * voxelM));
        }
    if (pts.size() < 8) return -1;   // nothing solid enough to be a shape
    ++convexTried_;

    physx::PxConvexMeshDesc cd;
    cd.points.count = physx::PxU32(pts.size());
    cd.points.stride = sizeof(physx::PxVec3);
    cd.points.data = pts.data();
    cd.flags = physx::PxConvexFlag::eCOMPUTE_CONVEX;
    physx::PxCookingParams cp(physics_->getTolerancesScale());
    physx::PxConvexMesh *cm =
        PxCreateConvexMesh(cp, cd, physics_->getPhysicsInsertionCallback());
    if (!cm) return -1;

    physx::PxRigidStatic *a = physics_->createRigidStatic(physx::PxTransform(
        physx::PxVec3(origin.x, origin.y, origin.z),
        physx::PxQuat(yawRad, physx::PxVec3(0.0f, 1.0f, 0.0f))));
    if (!a) { cm->release(); return -1; }
    physx::PxShape *sh = physx::PxRigidActorExt::createExclusiveShape(
        *a, physx::PxConvexMeshGeometry(cm), *material_);
    // ITS OWN ID, so a piece cut out of it can say which rock to ignore.
    // Slot+1, because zero means "not a rock" to the filter.
    const physx::PxU32 rockId = physx::PxU32(statics_.size() + 1);
    if (sh) sh->setSimulationFilterData(physx::PxFilterData(rockId, 0, 0, 0));
    scene_->addActor(*a);
    cm->release();   // the shape holds its own reference now
    ++convexMade_;
    for (size_t k = 0; k < statics_.size(); ++k)
        if (!statics_[k]) { statics_[k] = a; return int(k); }
    statics_.push_back(a);
    return int(statics_.size()) - 1;
#endif
}

#if V2_HAS_PHYSX

// A CROWN'S CONTACT (see addCompoundBody): PhysX 5's compliant spring, mass-independent, damped past critical -- a falling
// crown's own boxes and, on physics.bat, a standing crown's in a falling tree's window (addStaticBoxes softFrom)
static physx::PxMaterial *softCrownMaterial(physx::PxPhysics *px) {
    static physx::PxMaterial *m = nullptr;
    if (!m && px) {
        constexpr float kStiff = 150.0f, kDamp = 40.0f;   // (1/s^2, 1/s: ~0.13 m of give under 2 g; critical damping is ~25)
        m = px->createMaterial(0.9f, 0.8f, -kStiff);
        if (m) {
            m->setFlag(physx::PxMaterialFlag::eCOMPLIANT_ACCELERATION_SPRING, true);
            m->setDamping(kDamp);
        }
    }
    return m;
}
#endif

int Physics::addStaticBoxes(const VoxBox *boxes, int n, bool holdsTrees, int softFrom, int trunkFrom) {
    if (jolt_) return jolt_->addStaticBoxes(boxes, n, holdsTrees);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
    (void)boxes; (void)n; (void)holdsTrees; (void)softFrom; (void)trunkFrom;
    return -1;
#else
    if (!ready_ || !boxes || n <= 0) return -1;
    physx::PxRigidStatic *a = physics_->createRigidStatic(physx::PxTransform(physx::PxIdentity));
    if (!a) return -1;
    physx::PxMaterial *soft = softFrom >= 0 ? softCrownMaterial(physics_) : nullptr;
    for (int k = 0; k < n; ++k) {
        const VoxBox &b = boxes[k];
        physx::PxShape *sh = physics_->createShape(
            physx::PxBoxGeometry(b.hx, b.hy, b.hz), (soft && k >= softFrom) ? *soft : *stone_, true);
        if (!sh) continue;
        sh->setLocalPose(physx::PxTransform(physx::PxVec3(b.cx, b.cy, b.cz)));
        const physx::PxU32 tag = (soft && k >= softFrom) ? 1u : (trunkFrom >= 0 && k >= trunkFrom) ? 3u : 0u;   // (v2BranchPair)
        sh->setSimulationFilterData(physx::PxFilterData(0, tag, 1u, holdsTrees ? 1u : 0u));
        a->attachShape(*sh);
        sh->release();   // the actor holds it now
    }
    if (a->getNbShapes() == 0) { a->release(); return -1; }
    scene_->addActor(*a);
    for (size_t k = 0; k < statics_.size(); ++k)
        if (!statics_[k]) { statics_[k] = a; return int(k); }
    statics_.push_back(a);
    return int(statics_.size()) - 1;
#endif
}

int Physics::addChunkBody(const Vec3 *pts, int n, const Vec3 &centre, float yawRad, float density) {
    if (jolt_) return jolt_->addChunkBody(pts, n, centre, yawRad, density);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
    (void)pts; (void)n; (void)centre; (void)yawRad; (void)density;
    return -1;
#else
    if (!ready_ || !pts || n < 8) return -1;
    ++convexTried_;
    // NOT `cloud(size_t(n))`. That is a function declaration -- the most
    // vexing parse -- and the error it gives names the subscript below it.
    std::vector<physx::PxVec3> cloud;
    cloud.resize(size_t(n));
    for (int k = 0; k < n; ++k) cloud[size_t(k)] = physx::PxVec3(pts[k].x, pts[k].y, pts[k].z);

    physx::PxConvexMeshDesc cd;
    cd.points.count = physx::PxU32(cloud.size());
    cd.points.stride = sizeof(physx::PxVec3);
    cd.points.data = cloud.data();
    cd.flags = physx::PxConvexFlag::eCOMPUTE_CONVEX | physx::PxConvexFlag::eFAST_INERTIA_COMPUTATION;
    // A CHIP DOES NOT NEED A HUNDRED FACES. Twenty-four is enough to roll
    // convincingly and keeps both the cook and the contact generation
    // cheap; the shape is a rough ball either way.
    cd.vertexLimit = 24;
    physx::PxCookingParams cp(physics_->getTolerancesScale());
    cp.suppressTriangleMeshRemapTable = true;
    physx::PxConvexMesh *cm =
        PxCreateConvexMesh(cp, cd, physics_->getPhysicsInsertionCallback());
    if (!cm) return -1;

    // BORN ALREADY TURNED, because the hull is in the model's voxel axes
    // and the hole it has to fit is in the world's. Same quarter turn the
    // drawn mesh wears.
    physx::PxRigidDynamic *a = physics_->createRigidDynamic(
        physx::PxTransform(physx::PxVec3(centre.x, centre.y, centre.z),
                           physx::PxQuat(yawRad, physx::PxVec3(0.0f, 1.0f, 0.0f))));
    if (!a) { cm->release(); return -1; }
    physx::PxShape *sh = physx::PxRigidActorExt::createExclusiveShape(
        *a, physx::PxConvexMeshGeometry(cm), *stone_);
    cm->release();
    if (!sh) { a->release(); return -1; }
    physx::PxRigidBodyExt::updateMassAndInertia(*a, density);
    tagDensity(a, density);
    a->setRigidBodyFlag(physx::PxRigidBodyFlag::eENABLE_CCD, true);
    // IT NEVER GOES COMPLETELY STILL. A chip is collected half a second
    // after it comes loose, and a body that falls asleep in that time sits
    // frozen for the rest of it -- which is the "wobbles and then stops"
    // this used to do. Sleeping off, and barely any angular damping, so
    // what motion the fall gave it stays with it until it is picked up.
    a->setSleepThreshold(0.0f);
    a->setAngularDamping(0.02f);
    a->setLinearDamping(0.01f);
    // The piece is NOT born penetrating anything -- the window has the hole
    // in it -- so this is only a guard against a rebuilt window catching it
    // mid-fall. Slow enough that a correction reads as settling.
    a->setMaxDepenetrationVelocity(1.5f);
    a->setSolverIterationCounts(8, 4);
    scene_->addActor(*a);
    ++convexMade_;
    for (size_t k = 0; k < bodies_.size(); ++k)
        if (!bodies_[k]) { bodies_[k] = a; return int(k); }
    bodies_.push_back(a);
    return int(bodies_.size()) - 1;
#endif
}

int Physics::addCompoundBody(const VoxBox *boxes, int n, const Vec3 &origin, float yawRad,
                        float density, const float *quat, int crownFrom, float crownDensity, bool piece) {
    if (jolt_) return jolt_->addCompoundBody(boxes, n, origin, yawRad, density, quat, crownFrom, crownDensity);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
    (void)boxes; (void)n; (void)origin; (void)yawRad; (void)density; (void)quat;
    return -1;
#else
    if (!ready_ || !boxes || n <= 0) return -1;
    const physx::PxQuat rot = quat ? physx::PxQuat(quat[0], quat[1], quat[2], quat[3])
                                   : physx::PxQuat(yawRad, physx::PxVec3(0.0f, 1.0f, 0.0f));
    physx::PxRigidDynamic *a = physics_->createRigidDynamic(
        physx::PxTransform(physx::PxVec3(origin.x, origin.y, origin.z), rot));
    if (!a) return -1;
    std::vector<physx::PxReal> dens;   // (each attached shape's -- the crown's own past crownFrom, V2_RAW_PHYSICS's trees)
    dens.reserve(size_t(n));
    // A CROWN LANDS SOFT (user 2026-11-28, physics.bat: "when the tree hits the ground, it tends to fly through the air after
    // it hits. why is this and how can we prevent that"): a rigid 30 m pole landing crown-first pivots on the crown and kicks
    // its butt into the air -- what a rigid body does; a tree's crown is thousands of springy, breaking branches that take
    // the blow. So the crown's boxes wear a COMPLIANT contact (PhysX 5: restitution < 0 = a spring's stiffness, with the
    // acceleration-spring flag mass-independent, and its damping): ~kCrownGive of give, damped past critical -- the branches
    // crushing. The trunk keeps timber's rigid contact
    physx::PxMaterial *crownMat = crownFrom >= 0 ? softCrownMaterial(physics_) : nullptr;
    for (int k = 0; k < n; ++k) {
        const VoxBox &b = boxes[k];
        const bool crown = crownFrom >= 0 && k >= crownFrom && crownMat;
        physx::PxShape *sh =
            physics_->createShape(physx::PxBoxGeometry(b.hx, b.hy, b.hz), crown ? *crownMat : *timber_, true);
        if (!sh) continue;
        sh->setLocalPose(physx::PxTransform(physx::PxVec3(b.cx, b.cy, b.cz)));
        if (crown) sh->setSimulationFilterData(physx::PxFilterData(0, 2u, 0, 0));   // (a falling crown -- v2BranchPair)
        a->attachShape(*sh);
        sh->release();
        dens.push_back((crownFrom >= 0 && k >= crownFrom && crownDensity > 0.0f) ? crownDensity : density);
    }
    if (a->getNbShapes() == 0) { a->release(); return -1; }
    if (crownFrom >= 0 && crownDensity > 0.0f && dens.size() == size_t(a->getNbShapes()))
        physx::PxRigidBodyExt::updateMassAndInertia(*a, dens.data(), physx::PxU32(dens.size()));
    else
        physx::PxRigidBodyExt::updateMassAndInertia(*a, density);
    tagDensity(a, density);
    // SPECULATIVE, NOT SWEPT (user 2026-12-07, physics.bat: "tree still froze at the end before breaking" -- "the tree should
    // never freeze"). Traced: a 34 m fir lay 0.8 s at 75.6 degrees, 4.3 m up, POSE UNCHANGED, while PhysX reported it at 9 m/s
    // and 1 rad/s -- swept CCD stopping it at its time of impact every step: the sweep is linear, and a long body turning
    // about the crown it rests on always has its centre "heading into" that contact. Speculative contacts never stop a body
    // at a TOI; a trunk going 10 m/s moves 16 cm a step, under its own thickness, so the sweep bought nothing here
    a->setRigidBodyFlag(physx::PxRigidBodyFlag::eENABLE_SPECULATIVE_CCD, true);
    a->setSleepThreshold(0.05f);
    // A THUMP, NOT A CARTWHEEL. Traced landing a felled pine: the impact
    // put 12.67 rad/s into a body that had been turning at 1.5, and it
    // cartwheeled for seven seconds before it settled. A trunk is long and
    // thin, so a hard contact at one end is an enormous lever, and PhysX is
    // right about all of it -- it is just not what a tree does. Capping the
    // turn rate and damping it hard is the difference between a tree coming
    // down and a tree being thrown.
    // -- ...BUT IT KEEPS ITS MOMENTUM (user 2026-09-29: "can you add
    //    momentum to the falling trees? all rigid bodies that fall should
    //    have momentum") ---------------------------------------------------
    // 0.55 angular and 0.10 linear damping drained a fall the whole way
    // down -- a tree went over as if through syrup and stopped dead where it
    // touched -- and a 2.5 rad/s cap clipped the end of every long fall.
    // Light damping keeps what gravity gave it, so a log carries through,
    // rolls and slides on; the cap stays, higher, for the cartwheel above.
    // -- ...AND BACK AGAIN (user 2026-09-29, the same evening: "restore the
    //    tree felling to its natural values? it seems to heavy but it also
    //    seems to glide") ------------------------------------------------
    // At 0.08 / 0.01 a landed log slid and rolled on as if on ice, and with
    // the half-gravity lift below the fall itself floated. The original
    // tuning is back: 0.55 angular, 0.10 linear, 2.5 rad/s.
    // V2_BODY_ADAMP / V2_BODY_LDAMP / V2_BODY_MAXW override, for A/B runs.
    // -- ...AND NOW RAW (user 2026-09-30: "remove any multiplyers from the
    //    gravity from the tree. I want raw gravity/physics from the falling
    //    trees") -- PhysX's own defaults: no linear damping, its 0.05
    //    angular, its 100 rad/s limit. The env knobs bring any of the old
    //    tuning back for an A/B (0.55 / 0.10 / 2.5 was the last).
    static const float kAngDamp = envOr("V2_BODY_ADAMP", 0.05f);
    static const float kLinDamp = envOr("V2_BODY_LDAMP", 0.0f);
    static const float kMaxW = envOr("V2_BODY_MAXW", 100.0f);
    a->setMaxAngularVelocity(kMaxW);
    a->setAngularDamping(kAngDamp);
    a->setLinearDamping(kLinDamp);
    a->setMaxDepenetrationVelocity(1.0f);
    // MORE ITERATIONS THAN A CHIP GETS. A twenty-six metre body resting on a
    // height field along its whole length is a long chain of contacts, and
    // an under-solved one settles by shivering.
    // ...BUT A PIECE IS NOT A 26 m TRUNK (user 2026-12-08, the 896-piece break's lag: "continue" to the A/B): every shatter
    // piece got the trunk's 16 / 8 too, and a pile of 896 touching pieces paid it on 35k pairs a step. V2_PIECE_ITERS
    // "pos,vel" sets the pieces' (the A/B's switch); the trunk keeps 16 / 8.
    // 4 / 2 BY THE A/B (headless --fell-test, the 896-piece break, 3 runs each, solver ms over the 5 s after it / worst
    // step): 16/8 1509 / 43 -- 8/4 1167 / 39 -- 4/2 1025 / 33 -- 4/1 1067 / 31 -- 2/1 1052 / 31 (settles slower). The pile
    // asleep at the same 7-10 s, no FLOATING or SPAZZING in any run. Below 4/2 nothing is left to win: the rest is contacts
    static const std::pair<int, int> kPieceIters = [] {
        int p = 4, v = 2;
        if (const char *e = std::getenv("V2_PIECE_ITERS")) std::sscanf(e, "%d,%d", &p, &v);
        return std::pair<int, int>{std::clamp(p, 1, 255), std::clamp(v, 0, 255)};
    }();
    if (piece) a->setSolverIterationCounts(physx::PxU32(kPieceIters.first), physx::PxU32(kPieceIters.second));
    else a->setSolverIterationCounts(16, 8);
    scene_->addActor(*a);
    for (size_t k = 0; k < bodies_.size(); ++k)
        if (!bodies_[k]) { bodies_[k] = a; return int(k); }
    bodies_.push_back(a);
    return int(bodies_.size()) - 1;
#endif
}

void Physics::setKinematic(int h, bool on) {
    if (jolt_) { jolt_->setKinematic(h, on); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
    if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
    physx::PxRigidDynamic *a = bodies_[size_t(h)];
    // CCD AND KINEMATIC DO NOT MIX -- PhysX ignores the one and logs an
    // error for it. Off before going kinematic, back on after leaving it:
    // every dynamic body here is created with it (a chip is small and a
    // lip is thin), so "on" is what a dynamic body should return to.
    if (on) {
        pxRemoveHinges(h);   // (held by hand / at an impact now: no joint)
        a->setRigidBodyFlag(physx::PxRigidBodyFlag::eENABLE_CCD, false);
        a->setRigidBodyFlag(physx::PxRigidBodyFlag::eKINEMATIC, true);
    } else {
        a->setRigidBodyFlag(physx::PxRigidBodyFlag::eKINEMATIC, false);
        // (not a felled tree's: it is speculative, never swept -- see addCompoundBody, 2026-12-07)
        if (!(a->getRigidBodyFlags() & physx::PxRigidBodyFlag::eENABLE_SPECULATIVE_CCD))
            a->setRigidBodyFlag(physx::PxRigidBodyFlag::eENABLE_CCD, true);
        a->wakeUp();
    }
#else
    (void)h;
    (void)on;
#endif
}

// -- THE FELLED TREE'S HINGE OF WOOD, ON PHYSX (user 2026-12-08: "the chunks are still flying in the air" -> "yea do 1") --
// v2_edit_034: a 50 m tree's butt struck its own stump at 70 degrees on the way down, the blow tripled its spin (0.6 ->
// 1.9 rad/s) and the 896 pieces it broke into carried it -- the butt's thrown 30-40 m/s up. A feller leaves a strip of
// uncut wood at the front of the cut: the trunk turns on it, held to the stump, and the strip tears near the ground. So, as
// Jolt's (joltworld.cpp addHinge, 11-26): a revolute joint to the world at the strip, about the fall's axis, free only the
// way it falls; torn when it has gone over past breakRad or carries more than breakN once ~20 degrees over (standing, the
// strip carries the whole trunk -- a real hinge holds that). Nothing pushes: gravity takes it over the strip.
// THE TABLE IS A FIXED ARRAY, constant-initialised (blink: no member, no guarded static). 32 trees hinged at once at most.
namespace {
struct PxHingeRec {
#if V2_HAS_PHYSX
    physx::PxRevoluteJoint *j;
#else
    void *j;
#endif
    int body;
    float breakN, breakRad;
    int id;
};
constexpr int kPxHinges = 32;
PxHingeRec gPxHinge[kPxHinges];
int gPxHingeNext = 0;
bool gPxExtInit = false;
}  // namespace

int Physics::pxAddHinge(int h, const Vec3 &pivot, const Vec3 &axis, float minRad, float maxRad, float breakN, float breakRad) {
#if V2_HAS_PHYSX
    if (!ready_ || !physics_ || !scene_ || h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return -1;
    physx::PxRigidDynamic *b = bodies_[size_t(h)];
    if (b->getActorFlags() & physx::PxActorFlag::eDISABLE_SIMULATION) return -1;
    if (b->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC) return -1;
    const float al = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
    if (al < 1e-4f) return -1;
    int slot = -1;
    for (int k = 0; k < kPxHinges && slot < 0; ++k)
        if (!gPxHinge[k].j) slot = k;
    if (slot < 0) return -1;
    if (!gPxExtInit) gPxExtInit = PxInitExtensions(*physics_, nullptr);
    // THE JOINT'S AXIS IS ITS FRAME'S X: the shortest turn of +x onto the hinge axis
    const physx::PxVec3 a(axis.x / al, axis.y / al, axis.z / al), x(1.0f, 0.0f, 0.0f);
    const float dot = x.dot(a);
    physx::PxQuat q;
    if (dot < -0.9999f) {
        q = physx::PxQuat(physx::PxPi, physx::PxVec3(0.0f, 1.0f, 0.0f));
    } else {
        const physx::PxVec3 c = x.cross(a);
        q = physx::PxQuat(c.x, c.y, c.z, 1.0f + dot).getNormalized();
    }
    const physx::PxTransform world(physx::PxVec3(pivot.x, pivot.y, pivot.z), q);
    const physx::PxTransform local1 = b->getGlobalPose().getInverse() * world;
    physx::PxRevoluteJoint *j = physx::PxRevoluteJointCreate(*physics_, nullptr, world, b, local1);
    if (!j) return -1;
    j->setLimit(physx::PxJointAngularLimitPair(std::clamp(minRad, -physx::PxPi, 0.0f), std::clamp(maxRad, 0.0f, physx::PxPi)));
    j->setRevoluteJointFlag(physx::PxRevoluteJointFlag::eLIMIT_ENABLED, true);
    b->wakeUp();
    gPxHinge[slot] = PxHingeRec{j, h, breakN, breakRad, ++gPxHingeNext};
    return gPxHingeNext;
#else
    (void)h, (void)pivot, (void)axis, (void)minRad, (void)maxRad, (void)breakN, (void)breakRad;
    return -1;
#endif
}

void Physics::pxRemoveHinges(int h) {
#if V2_HAS_PHYSX
    for (int k = 0; k < kPxHinges; ++k)
        if (gPxHinge[k].j && gPxHinge[k].body == h) {
            gPxHinge[k].j->release();
            gPxHinge[k] = PxHingeRec{};
        }
#else
    (void)h;
#endif
}

int Physics::pxLiveHinges() const {
    int n = 0;
    for (int k = 0; k < kPxHinges; ++k) n += gPxHinge[k].j ? 1 : 0;
    return n;
}

void Physics::pxTearHinges() {
#if V2_HAS_PHYSX
    for (int k = 0; k < kPxHinges; ++k) {
        PxHingeRec &hg = gPxHinge[k];
        if (!hg.j) continue;
        physx::PxVec3 f(0.0f), t(0.0f);
        hg.j->getConstraint()->getForce(f, t);
        const float force = f.magnitude(), ang = hg.j->getAngle();
        if ((force > hg.breakN && ang > 0.35f) || ang > hg.breakRad) {
            std::printf("physx: hinge %d (body %d) tore at %.0f degrees, %.0f kN on it (holds %.0f kN)\n", hg.id, hg.body,
                        double(ang * 57.29578f), double(force * 0.001f), double(hg.breakN * 0.001f));
            std::fflush(stdout);
            hg.j->release();
            hg = PxHingeRec{};
        } else if (hg.body >= 0 && size_t(hg.body) < bodies_.size() && bodies_[size_t(hg.body)]) {
            bodies_[size_t(hg.body)]->wakeUp();   // (a hinged tree never sleeps standing -- as Jolt's)
        }
    }
#endif
}

void Physics::staticsNear(const Vec3 &at, float r, std::vector<int> *ids) const {
    if (jolt_) { jolt_->staticsNear(at, r, ids); return; }   // (V2_JOLT: player/joltworld.h)
    ids->clear();
#if V2_HAS_PHYSX
    if (!ready_ || !scene_) return;
    physx::PxOverlapHit buf[64];
    physx::PxOverlapBuffer hit(buf, 64);
    physx::PxQueryFilterData fd;
    fd.flags = physx::PxQueryFlag::eSTATIC | physx::PxQueryFlag::eNO_BLOCK;
    scene_->overlap(physx::PxSphereGeometry(r), physx::PxTransform(physx::PxVec3(at.x, at.y, at.z)), hit, fd);
    for (physx::PxU32 i = 0; i < hit.getNbTouches(); ++i) {
        int id = -1;
        for (size_t k = 0; k < statics_.size(); ++k)
            if (statics_[k] && static_cast<const physx::PxRigidActor *>(statics_[k]) == hit.getTouch(i).actor) {
                id = int(k);
                break;
            }
        ids->push_back(id);
    }
#else
    (void)at; (void)r;
#endif
}

int Physics::typeBelow(const Vec3 &at, float maxDist, float *dist) const {
    if (jolt_) {   // (V2_JOLT: player/joltworld.h)
        const int k = jolt_->shapeKindBelow(at, maxDist, dist);
#if V2_HAS_PHYSX
        return k < 0 ? -1 : int(k == 0 ? physx::PxGeometryType::eBOX : k == 1 ? physx::PxGeometryType::eCONVEXMESH
                                : k == 2 ? physx::PxGeometryType::eHEIGHTFIELD : physx::PxGeometryType::eTRIANGLEMESH);
#else
        return k;
#endif
    }
#if !V2_HAS_PHYSX
    (void)at; (void)maxDist; (void)dist;
    return -1;
#else
    if (!ready_ || !scene_) return -1;
    physx::PxRaycastBuffer hit;
    // STATICS ONLY -- otherwise this finds the loose piece the caller just
    // created, at zero distance, and reports a box.
    physx::PxQueryFilterData fd;
    fd.flags = physx::PxQueryFlag::eSTATIC;
    const bool any = scene_->raycast(physx::PxVec3(at.x, at.y, at.z),
                                     physx::PxVec3(0.0f, -1.0f, 0.0f), maxDist, hit,
                                     physx::PxHitFlags(physx::PxHitFlag::eDEFAULT), fd);
    if (!any || !hit.hasBlock) return -1;
    if (dist) *dist = hit.block.distance;
    return int(hit.block.shape ? hit.block.shape->getGeometry().getType()
                               : physx::PxGeometryType::eINVALID);
#endif
}

int Physics::supportBelow(int self, const Vec3 &from, float maxDist) const {
    if (jolt_) return jolt_->supportBelow(self, from, maxDist);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
    (void)self; (void)from; (void)maxDist;
    return 0;
#else
    if (!ready_ || !scene_) return 0;
    const physx::PxRigidActor *me =
        (self >= 0 && size_t(self) < bodies_.size()) ? bodies_[size_t(self)] : nullptr;
    physx::PxRaycastBufferN<16> buf;
    physx::PxQueryFilterData fd;
    // Every hit as a TOUCH, so the body's own shapes -- which the ray starts
    // inside -- can be stepped over rather than ending the query.
    fd.flags = physx::PxQueryFlag::eSTATIC | physx::PxQueryFlag::eDYNAMIC |
               physx::PxQueryFlag::eNO_BLOCK;
    scene_->raycast(physx::PxVec3(from.x, from.y, from.z), physx::PxVec3(0.0f, -1.0f, 0.0f),
                    maxDist, buf, physx::PxHitFlags(physx::PxHitFlag::eDEFAULT), fd);
    float best = 1e30f;
    int kind = 0;
    for (physx::PxU32 k = 0; k < buf.getNbTouches(); ++k) {
        const physx::PxRaycastHit &h = buf.getTouch(k);
        if (!h.actor || h.actor == me || h.distance >= best) continue;
        best = h.distance;
        const physx::PxRigidDynamic *dyn = h.actor->is<physx::PxRigidDynamic>();
        kind = !dyn ? 1
                    : ((dyn->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC) ? 3 : 2);
    }
    return kind;
#endif
}

void Physics::printBelow(int self, const Vec3 &from, float maxDist) const {
    if (jolt_) { jolt_->printBelow(self, from, maxDist); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
    if (!ready_ || !scene_) return;
    const physx::PxRigidActor *me = (self >= 0 && size_t(self) < bodies_.size()) ? bodies_[size_t(self)] : nullptr;
    physx::PxRaycastBufferN<32> buf;
    physx::PxQueryFilterData fd;
    fd.flags = physx::PxQueryFlag::eSTATIC | physx::PxQueryFlag::eDYNAMIC | physx::PxQueryFlag::eNO_BLOCK;
    scene_->raycast(physx::PxVec3(from.x, from.y, from.z), physx::PxVec3(0.0f, -1.0f, 0.0f), maxDist, buf,
                    physx::PxHitFlags(physx::PxHitFlag::eDEFAULT), fd);
    for (physx::PxU32 k = 0; k < buf.getNbTouches(); ++k) {
        const physx::PxRaycastHit &h = buf.getTouch(k);
        if (!h.actor) continue;
        const bool self_ = h.actor == me;
        const bool dyn = h.actor->is<physx::PxRigidDynamic>() != nullptr;
        const char *geo = "?";
        physx::PxBounds3 sb = physx::PxBounds3::empty();
        if (h.shape) {
            const physx::PxGeometryType::Enum g = h.shape->getGeometry().getType();
            geo = g == physx::PxGeometryType::eBOX ? "box" : g == physx::PxGeometryType::eHEIGHTFIELD ? "HEIGHT FIELD"
                : g == physx::PxGeometryType::eCONVEXMESH ? "convex" : g == physx::PxGeometryType::eCAPSULE ? "capsule" : "other";
            sb = physx::PxShapeExt::getWorldBounds(*h.shape, *h.actor);
        }
        std::printf("    below (%.2f %.2f %.2f): %.3f m  %s %s%s  shape y %.2f..%.2f%c", double(from.x), double(from.y), double(from.z),
                    double(h.distance), self_ ? "ITSELF" : dyn ? "dynamic" : "static", geo, "", double(sb.minimum.y),
                    double(sb.maximum.y), 10);
    }
#else
    (void)self, (void)from, (void)maxDist;
#endif
}

void Physics::printTouching(int self, float pad, int maxLines) const {
    if (jolt_) { jolt_->printTouching(self, pad, maxLines); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
    if (!ready_ || !scene_ || self < 0 || size_t(self) >= bodies_.size() || !bodies_[size_t(self)]) return;
    const physx::PxRigidDynamic *me = bodies_[size_t(self)];
    physx::PxShape *shapes[512];
    const physx::PxU32 n = me->getShapes(shapes, 512);
    int lines = 0;
    std::vector<const physx::PxShape *> seen;
    for (physx::PxU32 k = 0; k < n && lines < maxLines; ++k) {
        const physx::PxGeometryHolder g(shapes[k]->getGeometry());
        if (g.getType() != physx::PxGeometryType::eBOX) continue;
        physx::PxBoxGeometry bg = g.box();
        bg.halfExtents += physx::PxVec3(pad, pad, pad);
        const physx::PxTransform pose = physx::PxShapeExt::getGlobalPose(*shapes[k], *me);
        physx::PxOverlapBufferN<64> buf;
        physx::PxQueryFilterData fd;
        fd.flags = physx::PxQueryFlag::eSTATIC | physx::PxQueryFlag::eDYNAMIC | physx::PxQueryFlag::eNO_BLOCK;
        scene_->overlap(bg, pose, buf, fd);
        for (physx::PxU32 t = 0; t < buf.getNbTouches() && lines < maxLines; ++t) {
            const physx::PxOverlapHit &h = buf.getTouch(t);
            if (!h.actor || h.actor == me || !h.shape) continue;
            if (std::find(seen.begin(), seen.end(), h.shape) != seen.end()) continue;
            seen.push_back(h.shape);
            const physx::PxGeometryType::Enum gt = h.shape->getGeometry().getType();
            const physx::PxBounds3 sb = physx::PxShapeExt::getWorldBounds(*h.shape, *h.actor);
            std::printf("    touching: %s %s, bounds (%.2f %.2f %.2f)..(%.2f %.2f %.2f)%c",
                        h.actor->is<physx::PxRigidDynamic>() ? "dynamic" : "static",
                        gt == physx::PxGeometryType::eBOX ? "box" : gt == physx::PxGeometryType::eHEIGHTFIELD ? "HEIGHT FIELD" : "other",
                        double(sb.minimum.x), double(sb.minimum.y), double(sb.minimum.z), double(sb.maximum.x), double(sb.maximum.y),
                        double(sb.maximum.z), 10);
            ++lines;
        }
    }
    if (lines == 0) std::printf("    touching: NOTHING within %.2f m%c", double(pad), 10);
#else
    (void)self, (void)pad, (void)maxLines;
#endif
}

void Physics::airAndWater(float h) {
    if (jolt_) { jolt_->airAndWater(h, waterY, waterFlow); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
    // (the river's current, asked once a body every few steps: a sleeping log in running water is woken to be carried)
    static int flowTick = 0;
    const bool askFlow = waterFlow && (++flowTick % 4) == 0;
    for (physx::PxRigidDynamic *a : bodies_) {
        if (!a) continue;
        if (a->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC) continue;
        const bool asleep = a->isSleeping();
        if (asleep && !askFlow) continue;
        const float m = a->getMass();
        if (m <= 0.0f) continue;
        const float rho = densityOf(a);
        const physx::PxBounds3 b = a->getWorldBounds();
        float sub = 0.0f;
        const physx::PxVec3 c = b.getCenter();
        if (waterY) {
            const float wy = waterY(c.x, c.z);
            const float hgt = b.maximum.y - b.minimum.y;
            if (wy > b.minimum.y && hgt > 1e-4f) sub = std::min(1.0f, (wy - b.minimum.y) / hgt);
        }
        if (sub <= 0.0f) continue;   // in the air: gravity and nothing else
        // THE CURRENT (user 2026-11-15, "bring rivers" + "floating"): the water's drag pulls a body toward the water's own
        // velocity, not toward rest -- a log in a river goes downstream with it; still water is the old drag exactly
        physx::PxVec3 flow(0.0f);
        if (waterFlow) {
            float fx = 0.0f, fz = 0.0f;
            if (waterFlow(c.x, c.z, &fx, &fz)) flow = physx::PxVec3(fx, 0.0f, fz);
        }
        if (asleep) {
            if (flow.magnitudeSquared() < 0.04f) continue;   // (still water: let it sleep)
            a->wakeUp();
        }
        const physx::PxVec3 v = a->getLinearVelocity() - flow;
        const float sp = v.magnitude();
        const float k = waterDragK(m, rho) * sub;
        // an explicit step of k|v|v can overshoot through zero in thick
        // water; the drag is capped so it can at most stop the body
        physx::PxVec3 acc = -v * std::min(k * sp, 1.0f / h);
        if (sub > 0.0f) {
            acc.y += kGravity * (kWaterDensity / rho) * sub;
            const physx::PxVec3 w = a->getAngularVelocity();
            a->setAngularVelocity(w * std::exp(-4.0f * sub * h), false);
        }
        if (acc.magnitudeSquared() > 0.0f)
            a->addForce(acc, physx::PxForceMode::eACCELERATION, false);
    }
#else
    (void)h;
#endif
}

void Physics::step(float dt) {
    if (jolt_) { stepJolt(dt); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
    if (!ready_ || !enabled || !scene_) return;
    acc_ += (dt > 0.25f) ? 0.25f : dt;   // a long hitch is dropped, never caught up on
    const float h = 1.0f / 60.0f;
    // ...UP TO 8 WHEN THE STEPS ARE CHEAP (2026-11-01 profile, user: "pursue all 4 bullet points"): the cap below is for
    // the cascade a slow STEP starts; a slow FRAME's backlog of cheap steps (0.0-0.1 ms each, measured) was dropped too,
    // and the bodies and the life lurched -- "PHYSICS backlog dropped" all through the user's log. Caught up on now
    const int cap = stepMs_ < kCheapStepMs ? 8 : 4;
    int guard = 0;
    // ...AND A BUDGET OF TIME, NOT ONLY OF STEPS (the streaming core, 2026-11-15 -- "Physics budget"): four steps of a
    // wreck's 20-40 ms were still an 80-160 ms frame before the cap dropped the rest. Once the frame's steps have taken
    // kFrameBudgetMs no more are started: what is left is dropped as the backlog below is, and the pile settles a little
    // behind the clock for those frames. A cheap frame never meets it (8 steps of 0.1 ms). V2_CORE_OLD=1: the cap alone
    static const bool kTimeBudget = std::getenv("V2_CORE_OLD") == nullptr;
    // ...12 SINCE 2026-12-08 (user: "the chunks still dont seem to be obeying the same laws of gravity as the felled tree"):
    // a settling 896-piece pile steps at 4-5 ms; at ~22 fps a frame needs ~2.7 steps, and 8 ms let two through -- the
    // rest dropped, the pieces ~70% of real time while the one-body tree before them had all of it. 12 ms runs the three
    // (the frame ~3-4 fps dearer while a pile settles). A 30-40 ms step (the break's first second) is still one a frame
    constexpr double kFrameBudgetMs = 12.0;
    static double gPhysWallS = 0.0, gPhysDropS = 0.0;   // (the clock line below -- constant-initialised: no guard)
    double spentMs = 0.0;
    bool overBudget = false;
    // ...AND A DEAR BACKLOG TAKEN IN LONGER STEPS, NOT DROPPED (user 2026-12-08, v2_edit_031: "the tree slowed down when
    // breaking into chunks. fix this. make it smoother"): a 50 m tree's 896 pieces let go on one frame made every step
    // 10-20 ms (898 bodies, 27k pairs) against the 8 ms budget, at ~17 fps rendered -- ONE 1/60 s step a 55 ms frame, the
    // rest dropped: the pieces ran at a third of real time. When the queued 1/60 s steps cannot fit the budget, each step
    // takes up to kCatchUpH of the backlog instead -- the same cost a step, the clock kept (~85% of real time at 17 fps, all
    // of it at 20+). Raw physics still: a longer integration step, nothing pushed. A cheap frame never meets it
    // ...OFF THE SAME MORNING (08:15, the next 50 m tree): the longer steps sank ~980 pieces deeper into each other and
    // each step cost MORE -- 52 / 188 / 348 ms, the solver 4.1 s of 5 -- far worse than the drop. Left in, switched off
    constexpr float kCatchUpH = 1.0f / 20.0f;
    constexpr bool kCatchUpOn = false;
    const bool catchUp = kCatchUpOn && kTimeBudget && stepMs_ * double(acc_ / h) > kFrameBudgetMs && acc_ >= 2.0f * h;
    float hs = h;   // (this step's length)
    while (acc_ >= h && guard++ < cap) {
        hs = catchUp ? std::min(acc_, kCatchUpH) : h;
        // -- A SOLVER STEP THAT COSTS A FRAME SAYS SO ------------------
        //
        // (user 2026-09-22: "right before it breaks into chunks, it
        //  freezes for a second".)
        //
        // NOTHING ELSE CAN SEE THIS. --hitch has a `phys` column and it
        // only fills on the ordinary render path; every headless
        // diagnostic drives step() from its own loop, so the one moment
        // worth measuring -- hundreds of bodies waking into contact at
        // once -- was invisible to every instrument in the engine.
        //
        // ONE LINE, ONLY WHEN IT IS BAD, so it costs nothing to leave in.
        // The body count is printed with it because that is the whole
        // question: a slow step with forty bodies is a different fault
        // from a slow step with five hundred.
        const auto t0 = std::chrono::steady_clock::now();
        if (preStep) preStep(hs);   // (the car's wheels -- see preStep)
        liftTimber();
        airAndWater(hs);
        {   // (a limb's hold over this step -- BranchBreak)
            static const float kBranchBreakN = envOr("V2_BRANCH_N", 600.0f);
            gBranchBreak.maxImpulse = kBranchBreakN * hs;
        }
        scene_->simulate(hs);
        scene_->fetchResults(true);
        pxTearHinges();   // (the felled tree's strip of wood -- see pxAddHinge)
        // the rise clamp is off with the rest of the tuning (2026-09-30,
        // "raw physics"); V2_TIMBER_CLAMP=1 brings it back. KNOWN: without
        // it a 21 m pine landing on a slope (--spawn 3582531997
        // --fell-test) rose 18 m and flipped -- solver energy, not a fall.
        static const bool kClamp = std::getenv("V2_TIMBER_CLAMP") != nullptr;
        if (kClamp) settleTimber();
        const double ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - t0).count();
        stepMs_ = ms;
        stepSumMs_ += ms;
        if (ms > kStepLoudMs) ++stepLoudAll_;
        if (ms > worstStepMs_) worstStepMs_ = ms;
        // EVERY loud step, not only a new worst: the question is how MANY
        // of them follow a break, because that is the length of the freeze.
        // Capped so a genuinely broken scene cannot fill the log.
        if (ms > kStepLoudMs && loudLeft_ > 0) {
            --loudLeft_;
            loudMs_ += ms;
            ++loudN_;
            std::printf("v2: PHYSICS STEP %.1f ms with %d live bodies  "
                        "(%d loud steps, %.0f ms total)\n",
                        ms, liveBodies(), loudN_, loudMs_);
            // ...AND WHAT THE SOLVER WAS DOING, for the first few. A body
            // count cannot tell a contact pile from a CCD storm from a
            // broadphase full of statics; PhysX's own counters can.
            if (loudN_ <= 3) {
                physx::PxSimulationStatistics st;
                scene_->getSimulationStatistics(st);
                physx::PxU32 ccd = 0;
                for (int a = 0; a < physx::PxGeometryType::eGEOMETRY_COUNT; ++a)
                    for (int b = 0; b < physx::PxGeometryType::eGEOMETRY_COUNT; ++b)
                        ccd += st.nbCCDPairs[a][b];
                std::printf("v2:   active %u dynamic, %u static actor(s), %u box shape(s);  "
                            "pairs %u (%u touching, %u new touches), %u CCD pair(s), "
                            "%u constraint(s), %u partition(s)\n",
                            st.nbActiveDynamicBodies, st.nbStaticBodies,
                            st.nbShapes[physx::PxGeometryType::eBOX],
                            st.nbDiscreteContactPairsTotal,
                            st.nbDiscreteContactPairsWithContacts, st.nbNewTouches, ccd,
                            st.nbActiveConstraints, st.nbPartitions);
            }
            std::fflush(stdout);
        }
        acc_ -= hs;
        spentMs += ms;
        if (kTimeBudget && spentMs >= kFrameBudgetMs && acc_ >= h) {
            overBudget = true;
            break;
        }
    }
    // -- AND THE BACKLOG IS DROPPED, NOT CARRIED ---------------------
    //
    // (user 2026-09-22: "right before it breaks into chunks, it freezes
    //  for a second".)
    //
    // THE GUARD CAPPED THE SUBSTEPS AND KEPT THE REMAINDER, which is how
    // one expensive step becomes a second of them. Measured: the frame a
    // tree's 448 pieces are let go costs 20 ms in the solver alone. That
    // makes the FRAME long, so the next one accumulates more than one
    // substep, so it runs two, so it is twice as long, so the next runs
    // three, then four -- and at four it stays, because a 4 x 20 ms step
    // guarantees the next frame has another four queued. It does not
    // recover until the pile settles.
    //
    // The policy is already written one line up for a different case: "a
    // long hitch is dropped, never caught up on". A backlog IS a long
    // hitch, seen from the other end. Running the simulation slightly
    // behind real time for a few frames is invisible; running it four
    // times per frame to catch up is the freeze.
    if (guard >= cap || overBudget) {
        // SAID OUT LOUD THE FIRST FEW TIMES, because this is the difference
        // between "one slow frame" and "a second of them" and it cannot be
        // seen from outside. A run that never prints this never had the
        // cascade; one that prints it in a burst was in it.
        if (loudLeft_ > 0) {
            --loudLeft_;
            std::printf("v2: PHYSICS backlog dropped (%d substeps queued, %.1f ms each%s)\n",
                        guard, stepMs_, catchUp ? ", caught up in steps of up to 1/20 s" : "");
            std::fflush(stdout);
        }
        gPhysDropS += acc_;   // (the sim time thrown away -- the clock line below)
        acc_ = 0.0f;
    }
    // THE CLOCK, SAID EVERY 5 s IT SLIPS (2026-12-08): how much of the wall's time the bodies actually lived -- "slow
    // motion" in numbers, which loudLeft_'s first-forty cap could not show after a session's first piles
    gPhysWallS += double(dt);
    if (gPhysWallS >= 5.0) {
        if (gPhysDropS > 0.05)
            std::printf("v2: PHYSICS clock: %.2f s of sim in %.2f s (%.0f%% of real time, %.2f s dropped), last step %.1f ms\n",
                        gPhysWallS - gPhysDropS, gPhysWallS, 100.0 * (gPhysWallS - gPhysDropS) / gPhysWallS, gPhysDropS,
                        stepMs_),
                std::fflush(stdout);
        gPhysWallS = 0.0, gPhysDropS = 0.0;
    }
#else
    (void)dt;
#endif
}

// THE SAME FIXED STEP AS step() -- 60 Hz, accumulated, a long hitch dropped, up to 8 cheap steps or 4 dear ones and an
// 8 ms budget a frame, the loud steps said out loud -- on Jolt (V2_JOLT, physics.bat)
void Physics::stepJolt(float dt) {
    if (!ready_ || !enabled || !jolt_) return;
    acc_ += (dt > 0.25f) ? 0.25f : dt;
    const float h = 1.0f / 60.0f;
    const int cap = stepMs_ < kCheapStepMs ? 8 : 4;
    int guard = 0;
    double spentMs = 0.0;
    bool overBudget = false;
    while (acc_ >= h && guard++ < cap) {
        const auto t0 = std::chrono::steady_clock::now();
        if (preStep) preStep(h);
        jolt_->airAndWater(h, waterY, waterFlow);
        jolt_->simulate(h);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        stepMs_ = ms;
        stepSumMs_ += ms;
        if (ms > kStepLoudMs) ++stepLoudAll_;
        if (ms > worstStepMs_) worstStepMs_ = ms;
        if (ms > kStepLoudMs && loudLeft_ > 0) {
            --loudLeft_, loudMs_ += ms, ++loudN_;
            std::printf("v2: PHYSICS STEP %.1f ms with %d live bodies, %d active (%d loud steps, %.0f ms total) [jolt]\n", ms,
                        liveBodies(), jolt_->activeDynamics(), loudN_, loudMs_);
            std::fflush(stdout);
        }
        acc_ -= h;
        spentMs += ms;
        if (spentMs >= 8.0 && acc_ >= h) {
            overBudget = true;
            break;
        }
    }
    if (guard >= cap || overBudget) {
        if (loudLeft_ > 0) {
            --loudLeft_;
            std::printf("v2: PHYSICS backlog dropped (%d substeps queued, %.1f ms each) [jolt]\n", guard, stepMs_);
            std::fflush(stdout);
        }
        acc_ = 0.0f;
    }
}

void Physics::shutdown() {
    if (jolt_) {   // (V2_JOLT: player/joltworld.h)
        jolt_->shutdown();
        delete jolt_;
        jolt_ = nullptr;
        ready_ = false;
    }
#if V2_HAS_PHYSX
    for (auto *&b : bodies_) {
        if (b) { b->release(); b = nullptr; }
    }
    bodies_.clear();
    for (auto *&a : statics_) {
        if (a) { a->release(); a = nullptr; }
    }
    statics_.clear();
    if (groundActor_) { groundActor_->release(); groundActor_ = nullptr; }
    if (carGround_) { carGround_->release(); carGround_ = nullptr; }
    if (controller_) { controller_->release(); controller_ = nullptr; }
    if (controllers_) { controllers_->release(); controllers_ = nullptr; }
    if (scene_) { scene_->release(); scene_ = nullptr; }
    if (dispatcher_) { dispatcher_->release(); dispatcher_ = nullptr; }
    if (physics_) { physics_->release(); physics_ = nullptr; }
    if (foundation_) { foundation_->release(); foundation_ = nullptr; }
    ready_ = false;
#endif
}

}  // namespace v2
