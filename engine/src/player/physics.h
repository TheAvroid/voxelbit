// ---------------------------------------------------------------------------
// physics.h -- NVIDIA PhysX 5: the simulation under the wood.
//
// WHAT IT REPLACES. v2 inherited scene/collide.h, which resolves the player
// against the voxel field directly: sample the height under the capsule, push
// it out, done. That is exact, it is fast, and for a person walking on terrain
// it is genuinely hard to beat -- which is why it is still here and still the
// default.
//
// What it cannot do is anything ELSE moving. A rock that falls, a branch that
// is knocked loose, a body that tumbles down a slope: all of that needs a
// solver with contacts and constraints, and writing one is not a weekend. So
// PhysX comes in beside the existing collision rather than on top of it, and
// the two are switched between rather than blended -- see `enabled`.
//
// ---------------------------------------------------------------------------
// CPU ONLY, AND ON PURPOSE.
//
// PhysX has a GPU solver, and this build does not include it. The GPU build
// pulls in its own CUDA toolchain and a long list of architectures, and what
// the wood needs is a character controller and some rigid bodies -- work that
// is nowhere near the scale where GPU rigid bodies pay for themselves. The
// preset that builds it is in build_physx.bat and says the same thing.
//
// ---------------------------------------------------------------------------
// THE TERRAIN IS A HEIGHT FIELD, WHICH IS THE WHOLE REASON THIS FITS.
//
// A general triangle mesh of the resident wood would be 91 million triangles
// and PhysX would have to cook a BVH over it, which is neither fast nor
// necessary. But v2's ground IS a height field by construction -- one height
// per column, from a pure function -- and PxHeightFieldGeometry is exactly that
// primitive: a regular grid of samples, no cooking, and a collision query that
// is two lookups and a lerp.
//
// The trees and rocks are not height fields, and they are not represented here
// at all yet. Walking into a trunk is still collide.h's job.
// ---------------------------------------------------------------------------
#pragma once

#include <chrono>   // the solver step timer -- see step()
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#if V2_HAS_PHYSX
#include <PxPhysicsAPI.h>
#include <characterkinematic/PxCapsuleController.h>
#include <characterkinematic/PxControllerManager.h>
#endif

#include "core/vecmath.h"
#include "voxel/voxbox.h"
#include "player/joltworld.h"   // (V2_JOLT=1 -- physics.bat: the same scene on Jolt)

#include <cstdlib>
#include <cstring>
#include <functional>

namespace v2 {

// A tuning knob: the float in environment variable `name`, else `fallback`.
inline float envOr(const char *name, float fallback) {
    const char *e = std::getenv(name);
    return e ? float(std::atof(e)) : fallback;
}

#if V2_HAS_PHYSX
// ---------------------------------------------------------------------------
// A PIECE COLLIDES WITH EVERYTHING, INCLUDING THE ROCK IT CAME OUT OF.
//
// This used to do the opposite, and the note that stood here explained at
// length why the pair had to be suppressed: the rock's collider was a convex
// hull, a hull cannot have a dent, and a piece born in the bite was therefore
// born inside solid stone and ground down through it. Suppressing the pair was
// the least bad way to live with a shape that was not the rock.
//
// The shape is the rock now -- scene/voxbox.h, a window of boxes merged off the
// damaged instance's own voxels, with the hole really in it -- so there is
// nothing left to suppress and the piece is simply a body among bodies. What
// this shader still does is ask for CCD on everything dynamic: a 30 cm chip
// falling off a 20 m boulder passes through more than its own thickness in a
// frame, and a discrete solver would let it through the face it should have
// bounced off.
// ---------------------------------------------------------------------------
//
// -- ...EXCEPT A FALLING TREE AND SOMEBODY ELSE'S WINDOW OF TREES ------------
//
// (user 2026-09-28: "the swamp trees dont seem to fall over properly when
// felled".) Every loose body carries a static WINDOW -- its own copy of the
// scenery round it -- and every window is a static actor in the one scene, so
// every body collides with every window. A falling tree's own window leaves
// the trees out (see World::buildSolidWindow's skipTrees), but the chips its
// blows knocked off, lying at its foot, carry windows made while it stood:
// its own trunk and stump, its neighbours' crowns. It stood on those, 0.8 m
// over the real ground, and could not be turned. word2 says what a shape is
// (1 a window, 2 a falling tree) and a window's word3 whether it holds trees;
// that pair, and only that pair, does not touch.
inline bool v2FelledVsTrees(const physx::PxFilterData &f, const physx::PxFilterData &w) {
    return f.word2 == 2u && w.word2 == 1u && w.word3 == 1u;
}

// -- ...AND A CHUNK OF THE TERRAIN AND THE GROUND PATCH (user 2026-10-18: "the stone here is still falling through"
// -- a near-vertical granite face) --------------------------------------------------------------------------------
// The patch is a height field sampled every kGroundPatchStep voxels; on a cliff the columns jump two metres between
// two samples, so its surface cuts straight through the stepped stone, metres off the face, and everything under it is
// solid to the solver. A chunk the pick cut from the face was caught between that slab and its window's true voxel
// floor and squeezed down into the rock (measured: 0.7, 1.4, 2.5, 3.3 m under the face over two seconds). A chunk of
// the ground (word2 4, markGroundChip) takes its floor from its window alone -- the voxels as they are -- and never
// meets the patch (word2 3). The world's backstop (updateDebris) still catches anything that ends up under it.
inline bool v2PatchVsGroundChip(const physx::PxFilterData &a, const physx::PxFilterData &b) {
    return a.word2 == 4u && b.word2 == 3u;
}
// THE CAR (word2 5) NEVER MEETS THE PLAYER'S COARSE PATCH (word2 3, a 0.4 m field 10-20 cm under the true ground): it has
// its own fine ground (word2 6, setCarGround -- user 2026-11-20, "do A": the car on the real ground)
inline bool v2CarVsPatch(const physx::PxFilterData &a, const physx::PxFilterData &b) {
    return a.word2 == 5u && b.word2 == 3u;
}

// BRANCHES BREAK (V2_RAW_PHYSICS, physics.bat -- user 2026-11-28: "make sure the felled trees hit other trees and break
// when hitting other object"): word1 says what a tree's shape is -- 1 a standing tree's branches (a raw felled tree's
// window, World::appendCrownBoxes), 2 a falling tree's crown, 3 a standing tree's trunk. A pair with a standing tree's
// branches in it, or a falling crown on a trunk, is a limb taking the blow: its contacts can push no harder than a limb
// holds before it snaps (Physics::kBranchBreakN a contact -- the solver's own impulse cap, PxContactModifyCallback). Trunk
// on trunk stays rigid: that is a tree hung up, as one is
inline bool v2BranchPair(const physx::PxFilterData &a, const physx::PxFilterData &b) {
    return a.word1 == 1u || b.word1 == 1u || (a.word1 == 2u && b.word1 == 3u) || (a.word1 == 3u && b.word1 == 2u);
}

inline physx::PxFilterFlags v2LooseFilter(physx::PxFilterObjectAttributes a0, physx::PxFilterData f0,
                                          physx::PxFilterObjectAttributes a1, physx::PxFilterData f1,
                                          physx::PxPairFlags &pairFlags, const void *, physx::PxU32) {
    pairFlags = physx::PxPairFlag::eCONTACT_DEFAULT;
    if (v2FelledVsTrees(f0, f1) || v2FelledVsTrees(f1, f0)) return physx::PxFilterFlag::eSUPPRESS;
    if (v2PatchVsGroundChip(f0, f1) || v2PatchVsGroundChip(f1, f0)) return physx::PxFilterFlag::eSUPPRESS;
    if (v2CarVsPatch(f0, f1) || v2CarVsPatch(f1, f0)) return physx::PxFilterFlag::eSUPPRESS;
    if (physx::PxFilterObjectIsKinematic(a0) && physx::PxFilterObjectIsKinematic(a1))
        return physx::PxFilterFlag::eSUPPRESS;
    pairFlags |= physx::PxPairFlag::eDETECT_CCD_CONTACT;
    if (v2BranchPair(f0, f1)) pairFlags |= physx::PxPairFlag::eMODIFY_CONTACTS;
    return physx::PxFilterFlag::eDEFAULT;
}
#endif

class Physics {
  public:
    // Off by default. It is the newest moving part in the engine and it changes
    // how the PLAYER moves, which is the one thing a person notices instantly.
    // ON. There is no longer a switch for this: PhysX comes up with the engine
    // or it does not come up at all, and which of those happened is in the
    // startup line rather than in a setting anybody has to find.
    bool enabled = true;

    // Metres. The capsule the player is, and the step it can walk up without
    // jumping -- a voxel is 10 cm, so a step height below that would catch on
    // the lattice the ground is made of.
    float radius = 0.35f;
    float height = 1.3f;
    float stepOffset = 0.35f;
    float slopeLimitDeg = 55.0f;

    bool init();

    // -----------------------------------------------------------------------
    // THE GROUND, AS A HEIGHT FIELD.
    //
    // The header above says why this fits: v2's terrain IS one height per
    // column from a pure function, which is exactly PxHeightFieldGeometry's
    // primitive -- a regular grid, no BVH to cook, and a query that is two
    // lookups and a lerp. A general mesh of the resident wood would be 91
    // million triangles.
    //
    // A PATCH, NOT THE WORLD. It follows the player and is rebuilt when they
    // leave it, because what needs contacts is whatever is falling near them:
    // a chip off a rock lives about a second, and a felled tree lands beside
    // the person who felled it. Sized in COLUMNS.
    // -----------------------------------------------------------------------
    // `stepVox` is how many world voxels lie between two samples. It exists
    // because a FELLED TREE is twenty-six metres long: a patch at one sample
    // per voxel is sixteen metres across for 25,600 samples, so the crown end
    // of a falling pine swings straight off the edge of it and the tree drops
    // through the world. Sampling every fourth column covers sixty-four metres
    // for the SAME number of samples -- and because the patch is four times
    // wider, the player leaves it four times less often, so the rebuild that
    // was the reason to keep it small happens less than it used to.
    //
    // Nothing walks on this. The player's own ground is answered on the CPU by
    // Player::groundInfo against the voxel columns; this height field exists
    // only for the loose bodies, and a chip is happy on 40 cm samples of a
    // surface that was smooth to begin with.
    bool setGroundPatch(const int16_t *heightVox, int n, int i0, int j0, float voxelM,
                        int stepVox = 1);

    // Still inside the patch, with a margin so it is rebuilt before anything
    // can fall off the edge of it.
    bool groundCovers(float wx, float wz, float voxelM, float marginM) const {
        if (groundN_ <= 0) return false;
        const float axisM = voxelM * float(groundStep_);
        const float x0 = float(groundI0_) * voxelM, z0 = float(groundJ0_) * voxelM;
        const float x1 = x0 + float(groundN_ - 1) * axisM;
        const float z1 = z0 + float(groundN_ - 1) * axisM;
        return wx > x0 + marginM && wx < x1 - marginM && wz > z0 + marginM && wz < z1 - marginM;
    }

    // -----------------------------------------------------------------------
    // A THING THAT BROKE OFF. Returns a handle, or -1.
    //
    // A BOX, NOT THE VOXELS. What detaches is a lump a few voxels across, and
    // a convex hull of its shell would cost a cook per chip to describe a
    // shape nobody can tell from its own bounding box while it tumbles. The
    // felled trunk is the one case where the difference would show, and a
    // trunk IS a box lying down.
    // -----------------------------------------------------------------------
    int addBox(const Vec3 &centre, const Vec3 &half, const Vec3 &vel, const Vec3 &spin,
               float density = 900.0f, bool kinematic = false, float yawRad = 0.0f,
               int ignoreStatic = -1);

    // Where it is now: a position and a quaternion (x, y, z, w).
    bool poseOf(int h, Vec3 *p, float *quat) const {
        if (jolt_) return jolt_->poseOf(h, p, quat);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
        (void)h; (void)p; (void)quat;
        return false;
#else
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return false;
        const physx::PxTransform t = bodies_[size_t(h)]->getGlobalPose();
        if (p) *p = Vec3{t.p.x, t.p.y, t.p.z};
        if (quat) { quat[0] = t.q.x; quat[1] = t.q.y; quat[2] = t.q.z; quat[3] = t.q.w; }
        return true;
#endif
    }

    // THE ABSORB TAKES THE BODY OVER. Once a chunk is on its way to the player
    // the simulation has nothing further to say about it -- it is on a curve,
    // not in a fall -- so it goes kinematic and is driven by hand.
    // HANDED TO THE SOLVER. The other direction: a body that was being
    // driven by hand stops being, and takes the motion it had as its own.
    void makeDynamic(int h, const Vec3 &vel, const Vec3 &spin) {
        if (jolt_) { jolt_->makeDynamic(h, vel, spin); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        a->setRigidBodyFlag(physx::PxRigidBodyFlag::eKINEMATIC, false);
        a->setLinearVelocity(physx::PxVec3(vel.x, vel.y, vel.z));
        a->setAngularVelocity(physx::PxVec3(spin.x, spin.y, spin.z));
        a->wakeUp();
#else
        (void)h; (void)vel; (void)spin;
#endif
    }

    void makeKinematic(int h) {
        if (jolt_) { jolt_->makeKinematic(h); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        // CCD OFF FIRST: PhysX refuses it on a kinematic body and says so on
        // stderr every time -- one line per frozen piece. See setKinematic.
        bodies_[size_t(h)]->setRigidBodyFlag(physx::PxRigidBodyFlag::eENABLE_CCD, false);
        bodies_[size_t(h)]->setRigidBodyFlag(physx::PxRigidBodyFlag::eKINEMATIC, true);
#else
        (void)h;
#endif
    }

    // -----------------------------------------------------------------------
    // PUT A BODY SOMEWHERE, NOW.
    //
    // (user 2026-09-22: "it looks like the tree goes back in time and then
    //  breaks".)
    //
    // NOT setPose BELOW, and the difference is the whole reason this exists:
    // that one sets a KINEMATIC TARGET, which is a request the solver
    // interpolates towards over the next step and which a body outside the
    // simulation never receives at all. This is a teleport -- the pose is the
    // pose the moment it returns -- and it works on a body that has been taken
    // out with setSimulated(false), which is exactly when the shatter needs it.
    void placeAt(int h, const Vec3 &p, const float *quat) {
        if (jolt_) { jolt_->placeAt(h, p, quat); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        const physx::PxQuat q = quat ? physx::PxQuat(quat[0], quat[1], quat[2], quat[3])
                                     : physx::PxQuat(physx::PxIdentity);
        bodies_[size_t(h)]->setGlobalPose(physx::PxTransform(physx::PxVec3(p.x, p.y, p.z), q));
#else
        (void)h; (void)p; (void)quat;
#endif
    }

    void setPose(int h, const Vec3 &p, const float *quat);

    // KEEP A BODY ABOVE A SURFACE THE SOLVER CANNOT SEE.
    //
    // The height field is a PATCH around the player, and the only things in the
    // scene are it and the loose bodies -- the boulders and the trunks are not
    // collision geometry here. So a chip carved off the top of a rock has
    // nothing under it and falls through the stone, and one thrown past the
    // edge of the patch falls through the world.
    //
    // The engine already answers "what is the surface under this point" exactly,
    // for the player, including the voxel column of any standable model. This
    // holds a body to that answer. It is a backstop and not a contact: the
    // solver still owns the tumble, this only refuses to let it end up
    // somewhere there is no floor.
    void clampAbove(int h, float minCentreY);

    // -----------------------------------------------------------------------
    // A PLACED MODEL, AS SOMETHING THINGS BOUNCE OFF.
    //
    // A boulder's colTop is the height of every one of its voxel columns --
    // which is a height field, and the SAME surface the player is already
    // collided against. So it goes in as one, no cooking, and the two cannot
    // disagree about where the stone is.
    //
    // THE FIELD IS SHARED, THE ACTOR IS NOT. Twenty-five placements of a rock
    // are one PxHeightField and twenty-five static actors, exactly as they are
    // one BLAS and twenty-five instances. Keyed on the colTop pointer, so a
    // DAMAGED instance -- which owns a private colTop -- correctly gets its own
    // field rather than the pristine one.
    //
    // A height field is solid all the way down, which is what we want: a chip
    // cannot tunnel in from the side and end up inside the stone.
    // -----------------------------------------------------------------------
    int addStaticHeightField(const int16_t *colTop, int sx, int sz, float voxelM,
                             const Vec3 &origin, float yawRad);

    // -----------------------------------------------------------------------
    // A PLACED MODEL AS A CONVEX, WHICH IS WHAT REAL BODIES NEED.
    //
    // A height field is a SURFACE. PhysX generates contacts against it, so a
    // body a little under it is pushed out and a body well under it is not --
    // and a chip cut from the middle of a boulder's face starts well under it.
    // That is why every attempt to let the solver own a chip ended with the
    // chip inside the stone.
    //
    // A convex has no inside/outside problem: depenetration pushes a body out
    // along the nearest face however deep it starts, so a piece born in the
    // rock it was cut from simply comes out. That is the whole reason to pay
    // for a cook.
    //
    // THE HULL IS BUILT FROM colTop, subsampled. Every column that has
    // anything in it contributes its top and its base; PhysX takes the hull of
    // that cloud. A boulder is roughly convex to begin with, so the hull is
    // close, and the 255-vertex limit is why the columns are strided rather
    // than all handed over.
    // -----------------------------------------------------------------------
    int addStaticConvex(const int16_t *colTop, int sx, int sz, float voxelM, const Vec3 &origin,
                        float yawRad);

    // -----------------------------------------------------------------------
    // A WINDOW OF STONE, AS BOXES.
    //
    // The collider that finally has the hole in it. scene/voxbox.h merges a few
    // metres cube of the DAMAGED model's own voxels into boxes -- exactly the
    // solid cells, no more and no less, verified cell by cell in scratch's
    // window_probe -- and they all go on one static actor.
    //
    // NO COOKING. Boxes are the one shape PhysX takes as-is, which is what
    // makes this affordable on the frame a blow lands: a couple of hundred
    // shapes created, no BVH built, no mesh cleaned. The actor sits at the
    // origin and every box carries its own world centre as a local pose, so
    // there is no transform to get wrong.
    // -----------------------------------------------------------------------
    // A WINDOW -- see v2FelledVsTrees for the tag and `holdsTrees`.
    // softFrom >= 0: the boxes from that index on wear the crown's compliant contact (softCrownMaterial -- a standing
    // tree's crown in a raw felled tree's window, World::appendCrownBoxes). PhysX only; Jolt's are all stone
    // trunkFrom >= 0: the boxes from there (to softFrom) are a standing tree's trunk (word1 3 -- v2BranchPair)
    int addStaticBoxes(const VoxBox *boxes, int n, bool holdsTrees = true, int softFrom = -1, int trunkFrom = -1);
    // is body h's own shape inside this box already? (a scene overlap, dynamic shapes only)
    bool boxHitsBody(int h, const VoxBox &b) const {
        if (jolt_) return false;
#if !V2_HAS_PHYSX
        (void)h; (void)b;
        return false;
#else
        if (!ready_ || !scene_ || h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return false;
        physx::PxOverlapHit buf[64];
        physx::PxOverlapBuffer hits(buf, 64);
        physx::PxQueryFilterData fd;
        fd.flags = physx::PxQueryFlag::eDYNAMIC | physx::PxQueryFlag::eNO_BLOCK;
        scene_->overlap(physx::PxBoxGeometry(b.hx, b.hy, b.hz), physx::PxTransform(physx::PxVec3(b.cx, b.cy, b.cz)), hits, fd);
        for (physx::PxU32 k = 0; k < hits.getNbTouches(); ++k)
            if (hits.getTouch(k).actor == bodies_[size_t(h)]) return true;
        return hits.getNbTouches() >= 64;   // (a full buffer: say yes -- leaving a box out is the safe side)
#endif
    }

    // -----------------------------------------------------------------------
    // THE CHUNK ITSELF, AS THE SHAPE IT ACTUALLY IS.
    //
    // A convex hull cooked from the piece's own voxel corners. A box would
    // tumble like a box -- flat faces, hard stops, a die rolling -- and a bite
    // is a rough ball, so the hull of its corners rolls and settles the way a
    // stone does. Cooking a few hundred points is well under a tenth of a
    // millisecond; this is not the cook that was ever expensive.
    //
    // Points come in RELATIVE TO THE CENTRE OF MASS, so the hull is centred on
    // the body's origin and the inertia PhysX computes is about the right axis.
    // A piece rotating about a point that is not its middle is the difference
    // between tumbling and orbiting.
    // -----------------------------------------------------------------------
    int addChunkBody(const Vec3 *pts, int n, const Vec3 &centre, float yawRad, float density);

    // -----------------------------------------------------------------------
    // A WHOLE TREE, AS SOMETHING THAT CAN FALL OVER.
    //
    // A DYNAMIC COMPOUND OF BOXES, and the reason it is not a convex hull is
    // the shape of a tree: the hull of a pine is a fat cone, so a felled one
    // would come to rest balanced on its canopy with the trunk in the air. The
    // boxes are the tree's own voxels, coarsened until the count is affordable
    // -- see World::fellTree -- so it topples about its butt, lands along its
    // length, and lies there the way a felled tree does.
    //
    // THE BOXES ARE IN THE MODEL'S OWN FRAME, with the actor standing at the
    // model's origin corner wearing the model's quarter turn. That is exactly
    // the frame the drawn mesh is in, so the shape the solver holds and the
    // tree you can see are the same object and no offset has to be kept in step.
    //
    // updateMassAndInertia works the mass frame out from the shapes themselves,
    // which is what makes the fall look right: a tree is nearly all trunk and
    // the inertia of a twenty-six metre lever is what sets how slowly it goes
    // over.
    // -----------------------------------------------------------------------
    // `quat`, WHEN GIVEN, REPLACES THE YAW -- and it is what a body BORN OUT OF
    // ANOTHER ONE needs. A tree is felled standing, so a quarter turn describes
    // it completely; a log chopped in half is lying wherever it came to rest,
    // and the two halves have to be born wearing the rotation the solver had
    // already given their parent or they snap upright on the frame they part.
    // xyzw, matching World::Debris::quat and Physics::poseOf.
    // (piece: a shatter piece / loose part -- World::makeLooseBody -- its own solver iterations, kPieceIters; the whole
    //  felled trunk keeps 16 / 8)
    int addCompoundBody(const VoxBox *boxes, int n, const Vec3 &origin, float yawRad,
                        float density, const float *quat = nullptr, int crownFrom = -1, float crownDensity = 0.0f,
                        bool piece = false);

    // RAISE A BODY BY dy, KEEPING ITS TURN. The backstop for something too
    // long to be described by one clamp -- see the note in World::updateDebris
    // on why a felled tree needs its own floor.
    void nudgeUp(int h, float dy) {
        if (jolt_) { jolt_->nudgeUp(h, dy); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)] || dy <= 0.0f) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        physx::PxTransform t = a->getGlobalPose();
        t.p.y += dy;
        a->setGlobalPose(t);
        if (!(a->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC)) {
            physx::PxVec3 v = a->getLinearVelocity();
            if (v.y < 0.0f) v.y = 0.0f;
            a->setLinearVelocity(v);
        }
#else
        (void)h; (void)dy;
#endif
    }

    // WHAT IT WEIGHS, SAID OUTRIGHT RATHER THAN DERIVED FROM ITS SHAPE.
    //
    // updateMassAndInertia takes the mass from the VOLUME OF THE SHAPES, which
    // for a tree is badly wrong twice over: the collider is coarsened, so it is
    // several times the volume of the wood, and the wood itself is a canopy
    // that is mostly air being treated as solid timber. Measured on the real
    // models, that came out at 128 to 297 tonnes for a pine. This sets the mass
    // to what a tree actually weighs and lets the inertia be scaled to match,
    // so the shape still says how it turns and only the scale is corrected.
    void setBodyMass(int h, float kg) {
        if (jolt_) { jolt_->setBodyMass(h, kg); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)] || kg <= 0.0f) return;
        physx::PxRigidBodyExt::setMassAndUpdateInertia(*bodies_[size_t(h)], kg);
#else
        (void)h; (void)kg;
#endif
    }

    // A NUDGE OFF THE STUMP, and the only force this feature applies.
    //
    // A severed trunk standing exactly upright is in equilibrium and PhysX will
    // quite correctly leave it standing there for ever. A real one goes over
    // because the cut is deeper on one side and the remaining fibres hinge --
    // it falls AWAY from the axe. This is that hinge, as a small angular
    // velocity about the cut. Everything after it is gravity.
    // -----------------------------------------------------------------------
    // DEAD STOP: no spin, no drift, still falling under gravity from here.
    //
    // For the moment a trunk is severed. v1 does exactly this and says why:
    //
    //     b.omega[0] = b.omega[1] = b.omega[2] = 0;  // the drive owns the
    //                                                // rotation from here
    //     b.vel[0] = b.vel[2] = 0;                   // ...and straight down
    //                                                // onto the cut face
    //
    // A piece born with a shove leaves its own cut sideways, which is the one
    // thing a cut trunk must not do.
    // -----------------------------------------------------------------------
    // GIVE A BODY THE MOTION OF THE ONE IT CAME OUT OF.
    //
    // The other half of the note on addCompoundBody's quat. A log cut in two
    // while it is still rolling has to keep rolling, or the cut reads as the
    // world stopping for a moment -- and a piece born at rest inside a moving
    // parent is a piece the solver has to push out of the way.
    void setVelocity(int h, const Vec3 &lin, const Vec3 &ang) {
        if (jolt_) { jolt_->setVelocity(h, lin, ang); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        if (a->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC) return;
        a->setLinearVelocity(physx::PxVec3(lin.x, lin.y, lin.z));
        a->setAngularVelocity(physx::PxVec3(ang.x, ang.y, ang.z));
        a->wakeUp();
#else
        (void)h; (void)lin; (void)ang;
#endif
    }

    // -- HELD EXACTLY WHERE IT IS, AND NOT FALLING ----------------------
    //
    // (user 2026-09-20: "when the tree breaks into chunks, work on making it a
    //  smooth and clean transition from the falling tree to chunks".)
    //
    // A shatter builds its pieces over several frames and keeps them UNSEEN
    // behind the standing tree (see World::revealShatter). They were still
    // being SIMULATED the whole time, so by the reveal the early ones had
    // fallen a few centimetres and turned slightly, and the frame where the
    // tree and its chunks overlap showed the two a little out of register --
    // which is the shudder at the changeover.
    //
    // Kinematic is the exact state wanted: the body keeps its pose, ignores
    // gravity and contacts, and costs the solver nothing. Everything is
    // released together on the reveal frame, which is also what stops the
    // whole set resolving its own interpenetration in one impulse.
    // -----------------------------------------------------------------------
    // LET A SETTLED PIECE GO TO SLEEP -- and not one moment before.
    //
    // (user 2026-09-21: "when cutting down a tree my screen started lagging".)
    //
    // addChunkBody sets setSleepThreshold(0) so a piece NEVER sleeps, and the
    // comment there is right about why: "a chip is collected half a second
    // after it comes loose, and a body that falls asleep in that time sits
    // frozen for the rest of it". That reasoning is about ONE chip in the first
    // half-second of its life.
    //
    // IT WAS BEING APPLIED TO FOUR HUNDRED AND FORTY-EIGHT OF THEM FOR A FULL
    // MINUTE. A felled tree may now take kFellSlotsShare = 448 slots, so a
    // single cut hands PhysX that many permanently-awake CCD bodies with 8/4
    // solver iterations, and they stay awake lying still on the ground until
    // kFelledLifeMs retires them. That is the lag, and none of it is motion
    // anybody can see.
    //
    // So the threshold is raised LATER instead of at birth: World::updateDebris
    // calls this once a piece is past the age at which it was going to be
    // picked up mid-wobble. A sleeping body still wakes on contact, so a piece
    // you walk into or land on behaves exactly as before.
    void allowSleep(int h, float threshold) {
        if (jolt_) { jolt_->allowSleep(h, threshold); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        bodies_[size_t(h)]->setSleepThreshold(threshold);
#else
        (void)h;
        (void)threshold;
#endif
    }

    // -----------------------------------------------------------------------
    // OUT OF THE SIMULATION ALTOGETHER, without leaving the scene.
    //
    // (user 2026-09-22: "it also shakes as whole tree right before breaking
    //  into chunks".)
    //
    // KINEMATIC IS NOT ABSENT. A kinematic body does not fall, which is what
    // the shatter wanted -- but it still has shapes and it still PUSHES what
    // it overlaps. A felled tree's pieces are born exactly where that tree's
    // own voxels are, a few every frame, so the tree spent the whole drain
    // rolling around inside four hundred colliders it had just given birth to,
    // being shoved out of every one of them. That is the shake.
    //
    // eDISABLE_SIMULATION is the flag that means what was wanted: the actor
    // keeps its pose and can be moved and queried, and it generates no contacts
    // and is not solved. PhysX supports it on PxRigidStatic and PxRigidDynamic,
    // which is what every body here is.
    // Wake a sleeping dynamic body -- its world just changed under it. A
    // kinematic one has nothing to wake.
    void wake(int h) {
        if (jolt_) { jolt_->wake(h); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        if (a->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC) return;
        if (a->getActorFlags() & physx::PxActorFlag::eDISABLE_SIMULATION) return;
        a->wakeUp();
#else
        (void)h;
#endif
    }

    void setSimulated(int h, bool on) {
        if (jolt_) { jolt_->setSimulated(h, on); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        if (!on) pxRemoveHinges(h);   // (a joint cannot hold a body that is out of the scene)
        bodies_[size_t(h)]->setActorFlag(physx::PxActorFlag::eDISABLE_SIMULATION, !on);
#else
        (void)h;
        (void)on;
#endif
    }

    void setKinematic(int h, bool on);

    void stopBody(int h) {
        if (jolt_) { jolt_->stopBody(h); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        a->setAngularVelocity(physx::PxVec3(0.0f, 0.0f, 0.0f));
        a->setLinearVelocity(physx::PxVec3(0.0f, 0.0f, 0.0f));
        a->wakeUp();
#else
        (void)h;
#endif
    }

    // ...AND THE SAME THING ADDED RATHER THAN SET. nudgeSpin below REPLACES
    // the angular velocity, which is right for a one-shot hinge and wrong for
    // anything applied every frame: setting it each tick pins the rate instead
    // of building it, and the body can never go over faster than the constant.
    // See kFellLeanAcc.
    void addSpin(int h, const Vec3 &axis, float radPerSec) {
        if (jolt_) { jolt_->addSpin(h, axis, radPerSec); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        const physx::PxVec3 w = a->getAngularVelocity();
        a->setAngularVelocity(physx::PxVec3(w.x + axis.x * radPerSec, w.y + axis.y * radPerSec,
                                            w.z + axis.z * radPerSec));
        a->wakeUp();
#else
        (void)h; (void)axis; (void)radPerSec;
#endif
    }

    // -----------------------------------------------------------------------
    // TURN IT ABOUT ITS FOOT, NOT ITS MIDDLE.
    //
    // An angular velocity alone turns a body about its centre of mass. For a
    // felled tree whose collider carries its crown -- a swamp tree's dense
    // leaves put the centre ten metres up -- that swings the BUTT sideways
    // across the ground, friction takes it back, and the tree stands there at
    // half a degree however hard it is pushed (user 2026-09-28: "the swamp
    // trees dont seem to fall over properly"). A hinge turns about the foot:
    // the same spin, plus the velocity that spin gives the centre of mass
    // about `pivot` -- so the foot stays where it is and the top goes over.
    // `add` true adds it to what the body is doing; false replaces it.
    // -----------------------------------------------------------------------
    void spinAbout(int h, const Vec3 &axis, float radPerSec, const Vec3 &pivot, bool add) {
        if (jolt_) { jolt_->spinAbout(h, axis, radPerSec, pivot, add); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        const physx::PxVec3 c = a->getGlobalPose().transform(a->getCMassLocalPose().p);
        const physx::PxVec3 dw(axis.x * radPerSec, axis.y * radPerSec, axis.z * radPerSec);
        const physx::PxVec3 dv = dw.cross(c - physx::PxVec3(pivot.x, pivot.y, pivot.z));
        if (add) {
            a->setAngularVelocity(a->getAngularVelocity() + dw);
            a->setLinearVelocity(a->getLinearVelocity() + dv);
        } else {
            a->setAngularVelocity(dw);
            a->setLinearVelocity(physx::PxVec3(dv.x, minf(0.0f, a->getLinearVelocity().y) + dv.y, dv.z));
        }
        a->wakeUp();
#else
        (void)h; (void)axis; (void)radPerSec; (void)pivot; (void)add;
#endif
    }

    // THIS BODY IS A CHUNK OF THE TERRAIN -- see v2PatchVsGroundChip: its window is its floor, the patch is not
    void markGroundChip(int h) {
        if (jolt_) { jolt_->markGroundChip(h); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        const physx::PxU32 n = a->getNbShapes();
        std::vector<physx::PxShape *> sh(n);
        a->getShapes(sh.data(), n);
        for (physx::PxShape *s : sh) {
            physx::PxFilterData f = s->getSimulationFilterData();
            f.word2 = 4u;
            s->setSimulationFilterData(f);
        }
        if (a->getScene()) scene_->resetFiltering(*a);
#else
        (void)h;
#endif
    }
    // THIS BODY IS A FALLING TREE -- see v2FelledVsTrees.
    void markFelled(int h, bool on) {
        if (jolt_) { jolt_->markFelled(h, on); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        const physx::PxU32 n = a->getNbShapes();
        std::vector<physx::PxShape *> sh(n);
        a->getShapes(sh.data(), n);
        for (physx::PxShape *s : sh) {
            physx::PxFilterData f = s->getSimulationFilterData();
            f.word2 = on ? 2u : 0u;
            s->setSimulationFilterData(f);
        }
        if (a->getScene()) scene_->resetFiltering(*a);
#else
        (void)h; (void)on;
#endif
    }

    void nudgeSpin(int h, const Vec3 &axis, float radPerSec) {
        if (jolt_) { jolt_->nudgeSpin(h, axis, radPerSec); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        a->setAngularVelocity(physx::PxVec3(axis.x * radPerSec, axis.y * radPerSec,
                                            axis.z * radPerSec));
        a->wakeUp();
#else
        (void)h; (void)axis; (void)radPerSec;
#endif
    }

    // -----------------------------------------------------------------------
    // WHERE THE BODY ACTUALLY IS, as opposed to where its origin is.
    //
    // The two are the same thing for a chip, whose actor sits at its centre of
    // mass, and they are nowhere near each other for a felled tree, whose
    // origin is the model's corner -- metres below the wood and, once the tree
    // is lying down, metres to one side of it as well. A floor test written
    // against the origin is the reason a tree that had landed perfectly kept
    // being hoisted back into the air.
    //
    // This is the shapes' own world bounds, which is what any question about
    // "is it under the ground" has to be asked of.
    // -----------------------------------------------------------------------
    bool boundsOf(int h, Vec3 *lo, Vec3 *hi) const {
        if (jolt_) return jolt_->boundsOf(h, lo, hi);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
        (void)h; (void)lo; (void)hi;
        return false;
#else
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return false;
        const physx::PxBounds3 b = bodies_[size_t(h)]->getWorldBounds();
        if (b.isEmpty()) return false;
        if (lo) *lo = Vec3{b.minimum.x, b.minimum.y, b.minimum.z};
        if (hi) *hi = Vec3{b.maximum.x, b.maximum.y, b.maximum.z};
        return true;
#endif
    }

    // ...and lift it bodily by this much, keeping its attitude. Used only by
    // the backstop below the world -- see World::updateDebris.
    void liftBy(int h, float dy) {
        if (jolt_) { jolt_->liftBy(h, dy); return; }   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
        (void)h; (void)dy;
#else
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        physx::PxTransform t = a->getGlobalPose();
        t.p.y += dy;
        a->setGlobalPose(t);
        if (a->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC) return;
        physx::PxVec3 v = a->getLinearVelocity();
        if (v.y < 0.0f) v.y = 0.0f;
        a->setLinearVelocity(v);
        // A body that has just been caught by the floor of the world has no
        // business still spinning at the rate that took it through.
        physx::PxVec3 w = a->getAngularVelocity();
        a->setAngularVelocity(w * 0.3f);
#endif
    }

    // -- WHERE A BODY IS TURNING ABOUT ------------------------------------
    //
    // (user 2026-09-22: "if the felled object is moving even after the 5
    //  seconds, have the broken chunks move with the momentum of the pre
    //  existing full body tree".)
    //
    // THE LINEAR VELOCITY PhysX REPORTS IS THE CENTRE OF MASS's, not the
    // origin's, and a rolling trunk's pieces each want v + w x r measured from
    // THAT point. Without it the cross product is taken about the model's base
    // corner, which for a 26 m tree is metres away from where it is actually
    // turning -- so the far pieces would be flung and the near ones dragged.
    //
    // The actor's own mass pose, transformed to world. Nothing else in the
    // engine needed this, which is why it was not here.
    bool centreOfMass(int h, Vec3 *out) const {
        if (jolt_) return jolt_->centreOfMass(h, out);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
        (void)h; (void)out;
        return false;
#else
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return false;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        const physx::PxVec3 c = a->getGlobalPose().transform(a->getCMassLocalPose().p);
        if (out) *out = Vec3{c.x, c.y, c.z};
        return true;
#endif
    }

    // ITS ANGULAR DAMPING (World::updateDebris: a body turning in place is braked -- PhysX's default solver has no
    // torsional friction, so one spinning on a contact point otherwise turns for as long as the damping allows)
    void setAngularDamping(int h, float damping) {
        if (jolt_) { jolt_->setAngularDamping(h, damping); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        bodies_[size_t(h)]->setAngularDamping(damping);
#else
        (void)h, (void)damping;
#endif
    }
    static float defaultAngularDamping() { return envOr("V2_BODY_ADAMP", 0.05f); }   // addCompoundBody's

    // A DIAGNOSTIC (/rockcut report): 1 asleep, 2 kinematic, 4 gravity off; -1 no such body
    int stateOf(int h) const {
        if (jolt_) return jolt_->stateOf(h);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
        (void)h;
        return -1;
#else
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return -1;
        const physx::PxRigidDynamic *a = bodies_[size_t(h)];
        return (a->isSleeping() ? 1 : 0) | ((a->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC) ? 2 : 0) |
               ((a->getActorFlags() & physx::PxActorFlag::eDISABLE_GRAVITY) ? 4 : 0);
#endif
    }

    // What it is doing right now, for the hand-over to the absorb.
    bool velocityOf(int h, Vec3 *lin, Vec3 *ang) const {
        if (jolt_) return jolt_->velocityOf(h, lin, ang);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
        (void)h; (void)lin; (void)ang;
        return false;
#else
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return false;
        const physx::PxVec3 v = bodies_[size_t(h)]->getLinearVelocity();
        const physx::PxVec3 w = bodies_[size_t(h)]->getAngularVelocity();
        if (lin) *lin = Vec3{v.x, v.y, v.z};
        if (ang) *ang = Vec3{w.x, w.y, w.z};
        return true;
#endif
    }

    // `wakeTouching` is PhysX's wakeOnLostTouch: whether a body resting on
    // this static is woken when it goes. False only for a like-for-like swap
    // -- see World::applyThaws, which wakes what a change really reaches.
    void removeStatic(int h, bool wakeTouching = true) {
        if (jolt_) { jolt_->removeStatic(h, wakeTouching); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= statics_.size() || !statics_[size_t(h)]) return;
        scene_->removeActor(*statics_[size_t(h)], wakeTouching);
        statics_[size_t(h)]->release();
        statics_[size_t(h)] = nullptr;
#else
        (void)h;
#endif
    }

    void releaseBody(int h) {
        if (jolt_) { jolt_->releaseBody(h); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        pxRemoveHinges(h);   // (its hinge first -- see pxAddHinge)
        scene_->removeActor(*bodies_[size_t(h)]);
        bodies_[size_t(h)]->release();
        bodies_[size_t(h)] = nullptr;
#else
        (void)h;
#endif
    }

    // How many model hulls were asked for and how many cooked. If these
    // disagree the cook is failing, and nothing is stopping a falling chip.
    int convexMade() const { return convexMade_; }
    int convexTried() const { return convexTried_; }

    // WHICH STATIC ACTORS reach into this sphere, by the id addStatic* gave
    // them (-1 for one this wrapper does not hold, e.g. the ground patch).
    void staticsNear(const Vec3 &at, float r, std::vector<int> *ids) const;

    // IS THERE ANYTHING SOLID HERE AT ALL? Asked of the scene itself, because
    // every other way of answering it has been an assumption.
    int overlapCount(const Vec3 &at, float r) const {
        if (jolt_) return jolt_->overlapCount(at, r);   // (V2_JOLT: player/joltworld.h)
#if !V2_HAS_PHYSX
        (void)at; (void)r;
        return -1;
#else
        if (!ready_ || !scene_) return -1;
        physx::PxOverlapBuffer hit;
        physx::PxQueryFilterData fd;
        fd.flags = physx::PxQueryFlag::eSTATIC;
        const bool any = scene_->overlap(physx::PxSphereGeometry(r),
                                         physx::PxTransform(physx::PxVec3(at.x, at.y, at.z)), hit,
                                         fd);
        return any ? int(hit.getNbAnyHits()) : 0;
#endif
    }

    // WHAT IS UNDER THIS POINT, and what KIND of thing is it. The overlap
    // count could not tell a boulder from the ground patch, and that is
    // exactly the distinction that matters: 4 = convex (a rock), 5 = height
    // field (the ground). Returns the geometry type, or -1 for nothing.
    int typeBelow(const Vec3 &at, float maxDist, float *dist) const;

    // -- WHAT IS BODY `self` RESTING ON? --------------------------------------
    //
    // Straight down from `from` (the body's own middle), ignoring the body
    // itself: 1 if the first thing within maxDist is a STATIC, 3 if it is a
    // kinematic body (a frozen piece), 2 if it is something still being
    // simulated, 0 if there is nothing. 1 and 3 are both fixed. World::updateDebris freezes a settled piece only on a 1: a
    // piece frozen on top of one that is still free to slide away would be left
    // hanging in the air when it did.
    int supportBelow(int self, const Vec3 &from, float maxDist) const;
    // A DIAGNOSTIC (/rockcut report): every shape a ray down from `from` meets within maxDist, printed -- its distance,
    // static or dynamic, box or height field, and the shape's world bounds
    void printBelow(int self, const Vec3 &from, float maxDist) const;
    // ...and every OTHER shape within `pad` of any of a body's own shapes (what it is touching), up to `maxLines`
    void printTouching(int self, float pad, int maxLines) const;

    // The id addStaticConvex gave this actor, for a body that must ignore it.
    int staticIdOf(int h) const { return h; }

    int liveStatics() const {
        if (jolt_) return jolt_->liveStatics();   // (V2_JOLT: player/joltworld.h)
        int k = 0;
#if V2_HAS_PHYSX
        for (auto *a : statics_)
            if (a) ++k;
#endif
        return k;
    }

    // ANY BODY WITHIN r (on the ground plane) OF `at` -- the ground patch's question (hitch watch 2026-12-01: the patch was
    // re-sampled round a flying player because a resting chip lay somewhere in the world). Jolt: any body at all (no walk)
    bool anyBodyWithin(const Vec3 &at, float r) const {
        if (jolt_) return jolt_->liveBodies() > 0;
#if V2_HAS_PHYSX
        for (auto *b : bodies_) {
            if (!b) continue;
            const physx::PxVec3 p = b->getGlobalPose().p;
            const float dx = p.x - at.x, dz = p.z - at.z;
            if (dx * dx + dz * dz <= r * r) return true;
        }
#else
        (void)at, (void)r;
#endif
        return false;
    }

    int liveBodies() const {
        if (jolt_) return jolt_->liveBodies();   // (V2_JOLT: player/joltworld.h)
        int k = 0;
#if V2_HAS_PHYSX
        for (auto *b : bodies_)
            if (b) ++k;
#endif
        return k;
    }

    // -- A FELLED TRUNK DOES NOT BOUNCE ------------------------------------
    //
    // (user 2026-09-27: "can you also make the trees 'weigh' more? when they
    //  get chopped and fall over, they bounce around. this shouldnt really
    //  happen.")
    //
    // MASS IS NOT WHAT BOUNCES A RIGID BODY -- restitution and the contact
    // solver's depenetration are, and a heavier body rebounds exactly as high.
    // Timber's own restitution was already 0 but averaged with the ground's
    // 0.1 (see the combine mode on timber_), and a long compound landing on
    // its crown is pushed back out of the height field hard enough to hop.
    //
    // SO A TIMBER BODY MAY NOT RISE FASTER THAN kTimberMaxRise. A toppling
    // tree's centre of mass only ever goes DOWN, and so does a log rolling to
    // rest, so upward speed on one is a bounce by definition. What is kept: the
    // fall, the roll, the slide -- everything but the rebound. Kinematic
    // (held, absorbing) and sleeping bodies are left alone.
    static constexpr float kTimberMaxRise = 0.35f;   // m/s
    // -- A FALLING TREE AT HALF THE SCENE'S GRAVITY (user 2026-09-29: "can you
    //    decrease the gravity on the trees falling in half? they fall too heavy
    //    now") --------------------------------------------------------------
    // The scene is 20 m/s^2 for everything (see the note at its creation, the
    // player's own number); a timber body is pushed back up by half of it before
    // every step, so a trunk falls at 10 while chips, rocks and the player keep
    // 20. An ACCELERATION force: PhysX clears it after the step, and mass does
    // not come into it.
    // ...AND OFF AGAIN (user 2026-09-29, later: "restore the tree felling to its
    // natural values ... it also seems to glide"): timber falls at the scene's
    // gravity like everything else. V2_TIMBER_LIFT=<m/s^2> brings the lift back.
    // -- ...AND THEN AT EARTH'S (user 2026-09-29, later: "the trees are falling
    //    too fast") -- the scene's 20 is twice a real 9.81, which a jump wants
    //    and a falling pine does not. Lifted by 10.2 it falls at 9.8; the glide
    //    the half-gravity try had came from the light damping, which stays at
    //    the original 0.55 / 0.10.
    static float timberLift() {
        // RAW since 2026-09-30 (see addCompoundBody): no lift -- a trunk falls
        // at the scene's gravity like every other body.
        static const float v = envOr("V2_TIMBER_LIFT", 0.0f);
        return v;
    }
    // -- WHAT A BODY IS MADE OF, kept on the actor itself (userData, as the
    //    float's bits) so a reused slot can never read a stale one.
    static void tagDensity(physx::PxRigidDynamic *a, float rho) {
        uint32_t bits = 0;
        std::memcpy(&bits, &rho, 4);
        a->userData = reinterpret_cast<void *>(uintptr_t(bits));
    }
    static float densityOf(const physx::PxRigidDynamic *a) {
        const uint32_t bits = uint32_t(reinterpret_cast<uintptr_t>(a->userData));
        float rho = 0.0f;
        std::memcpy(&rho, &bits, 4);
        return rho > 1.0f ? rho : 900.0f;
    }
    // THE WATERLINE at (x, z), or anything very low for none -- set by the app
    // (VoxelTerrain::waterSurfaceAt). Buoyancy asks it; see airAndWater.
    std::function<float(float, float)> waterY;
    // ONCE A SOLVER STEP, BEFORE IT (h: the step, s): the car's wheels -- ForestApp::carRbStep pushes its springs and tyres
    // into its body every 60th of a second the solver runs, so they are as steady as the solver at any frame rate
    std::function<void(float)> preStep;

    // A PUSH AT A POINT (an impulse, N s, at a world point) -- the car's wheels on its body. Wakes it
    void impulseAt(int h, const Vec3 &J, const Vec3 &at) {
        if (jolt_) { jolt_->impulseAt(h, J, at); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        if (a->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC) return;
        physx::PxRigidBodyExt::addForceAtPos(*a, physx::PxVec3(J.x, J.y, J.z), physx::PxVec3(at.x, at.y, at.z),
                                             physx::PxForceMode::eIMPULSE, true);
#else
        (void)h; (void)J; (void)at;
#endif
    }
    // THE CAR'S OWN GROUND (user 2026-11-20, "do A"): a height field of n x n samples `spacing` m apart from local (x0, z0),
    // heights in local metres -- the TRUE surface under the car, fine enough for its body to land, roll and rest on (the
    // player's patch is 0.4 m and sits under the voxel tops). One at a time; set again to move it. word2 6
    bool setCarGround(const float *heightY, int n, float x0, float z0, float spacing);
    void clearCarGround();
    // A BODY'S MASS (its inertia re-derived from its shapes -- the centre of mass is set after, tuneVehicle) and the word2
    // of its shapes' filter (5: the car -- v2CarVsPatch)
    void setMass(int h, float kg);
    void setBodyWord2(int h, uint32_t w);
#if V2_HAS_PHYSX
    // THE SDK AND A BODY ITSELF, for the car's Vehicle SDK (player/pxcar.cpp -- it drives the body in place, 2026-11-20)
    physx::PxPhysics *sdk() const { return physics_; }
    physx::PxRigidDynamic *rawBody(int h) const {
        return (h < 0 || size_t(h) >= bodies_.size()) ? nullptr : bodies_[size_t(h)];
    }
#endif
    // A LEAN, AS ITS WEIGHT (physics.bat raw felling, user 2026-11-28: "2" -- a tree's lean): the body's centre of mass moved
    // sideways by tan(angle) x its height over the body's origin (the tree's foot), toward world (dx, dz). Its shape and pose
    // stay as they are -- a leaning tree carries its weight off its stump; the solver does the rest. PhysX only (the raw
    // felling's engine); returns the offset (m) or 0
    float leanMass(int h, float dx, float dz, float angleRad) {
        if (jolt_) return 0.0f;
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return 0.0f;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        const float dl = std::sqrt(dx * dx + dz * dz);
        if (dl < 1e-4f) return 0.0f;
        physx::PxTransform cm = a->getCMassLocalPose();
        const float off = std::tan(angleRad) * std::max(0.0f, cm.p.y);
        const physx::PxVec3 local = a->getGlobalPose().q.rotateInv(physx::PxVec3(dx / dl * off, 0.0f, dz / dl * off));
        cm.p += local;
        a->setCMassLocalPose(cm);
        return off;
#else
        (void)h; (void)dx; (void)dz; (void)angleRad;
        return 0.0f;
#endif
    }
    float massOf(int h) const {
        if (jolt_) return jolt_->massOf(h);   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return 0.0f;
        return bodies_[size_t(h)]->getMass();
#else
        (void)h;
        return 0.0f;
#endif
    }
    // A VEHICLE'S BODY (the car, 2026-11-19): its weight low (`comLocal`, from the box's middle), pushed out of what it is
    // driven into at a car's pace not a chip's (`depenMs`), continuous collision so a fast one does not pass through a
    // trunk between steps, and never put to sleep under its own wheels' pushes
    void tuneVehicle(int h, const Vec3 &comLocal, float depenMs) {
        if (jolt_) { jolt_->tuneVehicle(h, comLocal, depenMs); return; }   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (h < 0 || size_t(h) >= bodies_.size() || !bodies_[size_t(h)]) return;
        physx::PxRigidDynamic *a = bodies_[size_t(h)];
        a->setCMassLocalPose(physx::PxTransform(physx::PxVec3(comLocal.x, comLocal.y, comLocal.z)));
        a->setMaxDepenetrationVelocity(depenMs);
        a->setRigidBodyFlag(physx::PxRigidBodyFlag::eENABLE_CCD, true);
        a->setSleepThreshold(0.0f);
        a->setAngularDamping(0.05f);
        a->setLinearDamping(0.0f);
        a->setSolverIterationCounts(8, 2);
#else
        (void)h; (void)comLocal; (void)depenMs;
#endif
    }
    // ...AND THE CURRENT there (m/s; false: still water) -- a river carries what floats on it (user 2026-11-15)
    std::function<bool(float, float, float *, float *)> waterFlow;
    // -- WATER, EVERY STEP (user 2026-09-30 -- core/physrules.h) ------------
    // No air drag: the user kept buoyancy only. The part of the body under
    // the waterline is buoyed by
    // rho_water / rho_body of gravity -- wood floats, stone and flesh sink --
    // and dragged by water, a thousand times thicker than air; its spin is
    // damped the same way. The submerged part is read off the body's box.
    void airAndWater(float h);
    void liftTimber() {
        if (jolt_) return;   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (timberLift() <= 0.0f) return;
        for (physx::PxRigidDynamic *a : bodies_) {
            if (!a || a->isSleeping()) continue;
            if (a->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC) continue;
            physx::PxShape *sh = nullptr;
            if (a->getShapes(&sh, 1) != 1 || !sh) continue;
            physx::PxMaterial *m = nullptr;
            if (sh->getMaterials(&m, 1) != 1 || m != timber_) continue;
            a->addForce(physx::PxVec3(0.0f, timberLift(), 0.0f), physx::PxForceMode::eACCELERATION, false);
        }
#endif
    }
    void settleTimber() {
        if (jolt_) return;   // (V2_JOLT: player/joltworld.h)
        // (nor under V2_RAW_PHYSICS -- physics.bat, user 2026-11-28 "I want raw physics": a bounce is a bounce)
        static const bool kRaw = std::getenv("V2_RAW_PHYSICS") && std::atoi(std::getenv("V2_RAW_PHYSICS")) == 1;
        if (kRaw) return;
#if V2_HAS_PHYSX
        for (physx::PxRigidDynamic *a : bodies_) {
            if (!a || a->isSleeping()) continue;
            if (a->getRigidBodyFlags() & physx::PxRigidBodyFlag::eKINEMATIC) continue;
            physx::PxShape *sh = nullptr;
            if (a->getShapes(&sh, 1) != 1 || !sh) continue;
            physx::PxMaterial *m = nullptr;
            if (sh->getMaterials(&m, 1) != 1 || m != timber_) continue;
            physx::PxVec3 v = a->getLinearVelocity();
            if (v.y > kTimberMaxRise) {
                v.y = kTimberMaxRise;
                a->setLinearVelocity(v, false);
            }
        }
#endif
    }

    // FIXED STEP, ACCUMULATED. A solver fed a variable dt gives answers that
    // change with the frame rate, and the only thing worse than a chip that
    // tumbles oddly is one that tumbles differently on two machines.
    void step(float dt);

    // WHAT THE LAST SOLVER STEP COST, and the worst since launch -- see the
    // note in step(). kStepLoudMs is "a whole frame at 60 fps and then some":
    // below it a step is doing its job, above it something has been handed a
    // pile it was not expecting.
    static constexpr double kStepLoudMs = 20.0;
    static constexpr double kCheapStepMs = 2.0;   // under this, a frame's backlog is caught up on (up to 8 steps -- step())
    double stepMs() const { return stepMs_; }
    // EVERY step's cost, summed, and every loud one counted -- uncapped, unlike
    // the printed lines, which stop at forty and so cannot say how long a
    // freeze really was. --fell-test reads these either side of a break.
    double stepSumMs() const { return stepSumMs_; }
    int stepLoudAll() const { return stepLoudAll_; }
    // HOW MANY BODIES THE SOLVER IS STILL WORKING ON -- a pile that never
    // goes to sleep costs a pile's worth every step, for ever.
    int activeDynamics() const {
        if (jolt_) return jolt_->activeDynamics();   // (V2_JOLT: player/joltworld.h)
#if V2_HAS_PHYSX
        if (!scene_) return 0;
        physx::PxSimulationStatistics st;
        scene_->getSimulationStatistics(st);
        return int(st.nbActiveDynamicBodies);
#else
        return 0;
#endif
    }
    double worstStepMs() const { return worstStepMs_; }
    void resetWorstStep() { worstStepMs_ = 0.0; }

    bool available() const { return ready_; }
    bool onJolt() const { return jolt_ != nullptr; }   // (V2_JOLT)
    // -- JOLT ONLY (physics.bat; on PhysX each is a no-op: -1 / false / 0) -- see player/joltworld.h ------------------------
    // the felled tree's tearing hinge (raw felling) and the 10 cm voxel ground tiles (voxel-native collision)
    // ...AND ON PHYSX TOO SINCE 2026-12-08 (user: "the chunks are still flying in the air" -> "a hinge that tears" -> "yea
    // do 1"): a revolute joint to the world, free only the way it falls, torn as Jolt's is -- see pxAddHinge (physics.cpp)
    int addHinge(int h, const Vec3 &pivot, const Vec3 &axis, float minRad, float maxRad, float breakN, float breakRad) {
        return jolt_ ? jolt_->addHinge(h, pivot, axis, minRad, maxRad, breakN, breakRad)
                     : pxAddHinge(h, pivot, axis, minRad, maxRad, breakN, breakRad);
    }
    void removeHinges(int h) {
        if (jolt_) jolt_->removeHinges(h);
        else pxRemoveHinges(h);
    }
    int liveHinges() const { return jolt_ ? jolt_->liveHinges() : pxLiveHinges(); }
    // (PhysX's, physics.cpp: the joints live in a fixed table there, not in a member -- blink-safe)
    int pxAddHinge(int h, const Vec3 &pivot, const Vec3 &axis, float minRad, float maxRad, float breakN, float breakRad);
    void pxRemoveHinges(int h);
    int pxLiveHinges() const;
    void pxTearHinges();   // (after each step: the wood that carried more than it holds, or bent past its limit)
    bool addGlue(int a, int b, float breakN, float breakNm) { return jolt_ ? jolt_->addGlue(a, b, breakN, breakNm) : false; }
    int liveGlue() const { return jolt_ ? jolt_->liveGlue() : 0; }
    int takeGlueTorn() { return jolt_ ? jolt_->takeGlueTorn() : 0; }
    bool setGroundTile(int64_t key, const int16_t *heightVox, int n, int i0, int j0, float voxelM) {
        return jolt_ ? jolt_->setGroundTile(key, heightVox, n, i0, j0, voxelM) : false;
    }
    void removeGroundTile(int64_t key) { if (jolt_) jolt_->removeGroundTile(key); }
    void clearGroundTiles() { if (jolt_) jolt_->clearGroundTiles(); }
    int groundTiles() const { return jolt_ ? jolt_->groundTiles() : 0; }
    bool active() const { return ready_ && enabled; }
    const std::string &status() const { return status_; }

    void shutdown();

    ~Physics() { shutdown(); }

  private:
#if V2_HAS_PHYSX
    physx::PxDefaultAllocator allocator_;
    physx::PxDefaultErrorCallback errors_;
    physx::PxFoundation *foundation_ = nullptr;
    physx::PxPhysics *physics_ = nullptr;
    physx::PxDefaultCpuDispatcher *dispatcher_ = nullptr;
    physx::PxScene *scene_ = nullptr;
    physx::PxMaterial *material_ = nullptr;
    physx::PxMaterial *stone_ = nullptr;
    physx::PxMaterial *timber_ = nullptr;
    physx::PxControllerManager *controllers_ = nullptr;
    physx::PxController *controller_ = nullptr;
    physx::PxRigidStatic *groundActor_ = nullptr;
    physx::PxRigidStatic *carGround_ = nullptr;   // (setCarGround)
    std::vector<physx::PxRigidStatic *> statics_;
    std::vector<physx::PxRigidDynamic *> bodies_;
#endif
    int convexMade_ = 0, convexTried_ = 0;
    int groundI0_ = 0, groundJ0_ = 0, groundN_ = 0, groundStep_ = 1;
    float acc_ = 0.0f;
    double stepMs_ = 0.0, worstStepMs_ = 0.0, loudMs_ = 0.0, stepSumMs_ = 0.0;
    int stepLoudAll_ = 0;
    int loudN_ = 0, loudLeft_ = 40;
    bool ready_ = false;
    std::string status_ = "not initialised";
    // V2_JOLT=1 (physics.bat ONLY, user 2026-11-26: "put it exclusively on physics.bat"): the whole scene on Jolt
    // (player/joltworld.h) -- every call above answered there first; null = PhysX as ever
    JoltWorld *jolt_ = nullptr;
    void stepJolt(float dt);
};

}  // namespace v2
