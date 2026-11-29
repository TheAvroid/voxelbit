// ---------------------------------------------------------------------------
// joltworld.h -- the same scene as player/physics.h, on Jolt Physics instead of PhysX.
//
// (user 2026-11-26: "I want to have better physics... what if we switched to jolt?" -> "so we slowly move to jolt in
// steps?" -> "go ahead with everything and put it exclusively on physics.bat")
//
// V2_JOLT=1 (set by physics.bat ONLY) makes Physics::init bring this up in place of the PhysX scene, and every Physics
// call is answered here: the same handles, the same bodies (boxes, convex chunks, box compounds), the same statics (the
// ground patch, a model's height field or hull, a window of boxes), the same rules (the felled tree never meets a window
// of trees, a terrain chunk never meets the patch), the same fixed 60 Hz step and the same water. Everything else in the
// game asks Physics and cannot tell which engine answered. Unset, this file is never touched.
//
// No Jolt header here: only physics.h's own types, so the engine does not compile Jolt's headers in every file.
// Jolt itself is in engine/external/jolt (MIT, v5.7.0), built by engine/cmake/jolt.
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/vecmath.h"
#include "voxel/voxbox.h"

namespace v2 {

class JoltWorld {
  public:
    JoltWorld();
    ~JoltWorld();
    bool init(std::string *status);
    void shutdown();

    // -- statics (see Physics for every one) ---------------------------------------------------------------------------
    bool setGroundPatch(const int16_t *heightVox, int n, int i0, int j0, float voxelM, int stepVox);
    bool setCarGround(const float *heightY, int n, float x0, float z0, float spacing);
    void clearCarGround();
    int addStaticHeightField(const int16_t *colTop, int sx, int sz, float voxelM, const Vec3 &origin, float yawRad);
    int addStaticConvex(const int16_t *colTop, int sx, int sz, float voxelM, const Vec3 &origin, float yawRad);
    int addStaticBoxes(const VoxBox *boxes, int n, bool holdsTrees);
    void removeStatic(int h, bool wakeTouching);
    int liveStatics() const;

    // -- bodies ----------------------------------------------------------------------------------------------------------
    int addBox(const Vec3 &centre, const Vec3 &half, const Vec3 &vel, const Vec3 &spin, float density, bool kinematic,
               float yawRad, int ignoreStatic);
    int addChunkBody(const Vec3 *pts, int n, const Vec3 &centre, float yawRad, float density);
    int addCompoundBody(const VoxBox *boxes, int n, const Vec3 &origin, float yawRad, float density, const float *quat,
                        int crownFrom = -1, float crownDensity = 0.0f);   // (boxes from crownFrom on at crownDensity)
    void releaseBody(int h);
    int liveBodies() const;

    bool poseOf(int h, Vec3 *p, float *quat) const;
    void placeAt(int h, const Vec3 &p, const float *quat);
    void setPose(int h, const Vec3 &p, const float *quat);
    void clampAbove(int h, float minCentreY);
    void nudgeUp(int h, float dy);
    void liftBy(int h, float dy);
    bool boundsOf(int h, Vec3 *lo, Vec3 *hi) const;
    bool centreOfMass(int h, Vec3 *out) const;
    bool velocityOf(int h, Vec3 *lin, Vec3 *ang) const;
    void setVelocity(int h, const Vec3 &lin, const Vec3 &ang);
    void stopBody(int h);
    void addSpin(int h, const Vec3 &axis, float radPerSec);
    void nudgeSpin(int h, const Vec3 &axis, float radPerSec);
    void spinAbout(int h, const Vec3 &axis, float radPerSec, const Vec3 &pivot, bool add);
    void impulseAt(int h, const Vec3 &J, const Vec3 &at);

    void makeDynamic(int h, const Vec3 &vel, const Vec3 &spin);
    void makeKinematic(int h);
    void setKinematic(int h, bool on);
    void setSimulated(int h, bool on);
    void allowSleep(int h, float threshold);
    void wake(int h);
    void setAngularDamping(int h, float damping);
    void setBodyMass(int h, float kg);   // (= setMass: the mass said outright, the inertia scaled with it)
    float massOf(int h) const;
    void markGroundChip(int h);
    void markFelled(int h, bool on);
    void setBodyWord2(int h, uint32_t w);
    void tuneVehicle(int h, const Vec3 &comLocal, float depenMs);
    int stateOf(int h) const;

    // -- queries ---------------------------------------------------------------------------------------------------------
    void staticsNear(const Vec3 &at, float r, std::vector<int> *ids) const;
    int overlapCount(const Vec3 &at, float r) const;
    // what a ray straight down meets first among the statics: 0 box, 1 convex, 2 height field, 3 mesh; -1 nothing
    int shapeKindBelow(const Vec3 &at, float maxDist, float *dist) const;
    int supportBelow(int self, const Vec3 &from, float maxDist) const;
    void printBelow(int self, const Vec3 &from, float maxDist) const;
    void printTouching(int self, float pad, int maxLines) const;

    // -- joints ----------------------------------------------------------------------------------------------------------
    // A FELLED TREE'S HINGE (raw felling on Jolt -- user 2026-11-26: "take the tree off of the tilt and put it on the
    // universal jolt physics engine" / "nothing is scripted, everything is raw physics"): body `h` hinged to the world at
    // `pivot` about `axis`, turning only within [minRad, maxRad] (+ = the way it falls). The wood TEARS -- the joint is
    // removed -- when it carries more than `breakN` newtons or has bent past `breakRad`. Returns an id, -1 none
    int addHinge(int h, const Vec3 &pivot, const Vec3 &axis, float minRad, float maxRad, float breakN, float breakRad);
    void removeHinges(int h);   // (any on `h`, and its glue: it is being released, frozen or taken out)
    int liveHinges() const;
    // THE WOOD BETWEEN TWO PIECES (user 2026-11-26: the tree "breaks too completely" -- "its instant"): a fallen tree's
    // pieces are born GLUED to their neighbours by a fixed joint that tears past `breakN` newtons or `breakNm` newton-metres
    // -- so it breaks where it is loaded (where it hits, where it bends) and stays a log where it is not. False if not made
    bool addGlue(int a, int b, float breakN, float breakNm);
    int liveGlue() const;
    int takeGlueTorn();   // joints torn since last asked

    // -- THE VOXEL GROUND (voxel-native collision -- user 2026-11-26): the ground as 10 cm height tiles straight off the
    // world's own voxel columns, in place of the 0.4 m patch. `key` is the caller's; heights in VOXELS (column tops),
    // n x n samples one voxel apart from local voxel (i0, j0). Set again to rebuild one, remove to drop it
    bool setGroundTile(int64_t key, const int16_t *heightVox, int n, int i0, int j0, float voxelM);
    void removeGroundTile(int64_t key);
    void clearGroundTiles();
    int groundTiles() const;

    // -- the step --------------------------------------------------------------------------------------------------------
    void airAndWater(float h, const std::function<float(float, float)> &waterY,
                     const std::function<bool(float, float, float *, float *)> &waterFlow);
    void simulate(float h);
    int activeDynamics() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> m_;
};

}  // namespace v2
