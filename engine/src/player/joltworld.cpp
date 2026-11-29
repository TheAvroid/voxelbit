// ---------------------------------------------------------------------------
// joltworld.cpp -- Physics's scene on Jolt (V2_JOLT=1, physics.bat only). Read player/joltworld.h first, and
// player/physics.h / physics.cpp for what every call means: this file does the same things with Jolt's words.
//
// WHAT MAPS TO WHAT
//   PxRigidDynamic / PxRigidStatic   one Jolt body each, by the same int handle (statics and bodies counted apart)
//   PxBoxGeometry, PxConvexMesh      BoxShape, ConvexHullShape (the hull built from the same points)
//   a compound of box shapes         StaticCompoundShape of BoxShapes (Jolt puts the centre of mass where the boxes
//                                    say, and the body's position stays the model's corner, as PhysX's actor did)
//   PxHeightField                    HeightFieldShape, square and padded (Jolt's needs n a multiple of its block);
//                                    a model's empty column is a hole (cNoCollisionValue), as PhysX's eHOLE
//   the filter shader's word2 rules  OBJECT LAYERS: a felled tree's layer never meets a window-of-trees layer, a
//                                    terrain chunk's never meets the patch's, the car's never meets the patch's
//   ignoreStatic (a chip and its rock) a GroupFilter: the chip's sub-group is the rock's group
//   eDISABLE_SIMULATION              the body taken out of the system (kept, still posed and queried) and put back
//   eKINEMATIC                       EMotionType::Kinematic (every moving body may switch: mAllowDynamicOrKinematic)
//   eENABLE_CCD                      EMotionQuality::LinearCast
//   setSleepThreshold(0)             SetAllowSleeping(false) -- Jolt's threshold is the system's, not a body's
//   materials (friction/restitution) on each body; friction combined as PhysX does (the mean), restitution by the
//                                    LOWER of the two (timber's eMIN, and nothing here is meant to bounce)
// ---------------------------------------------------------------------------
#include "player/joltworld.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <unordered_set>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <thread>

#include "core/physrules.h"

namespace v2 {

namespace {

using namespace JPH;

// -- THE LAYERS -- the PhysX filter's word2 rules (physics.h: v2FelledVsTrees, v2PatchVsGroundChip, v2CarVsPatch) -----
namespace L {
constexpr ObjectLayer kStatic = 0;      // a window without trees, a model's hull or height field
constexpr ObjectLayer kTreeWin = 1;     // a window that holds trees (word3 1)
constexpr ObjectLayer kPatch = 2;       // the ground patch (word2 3)
constexpr ObjectLayer kCarGround = 3;   // the car's own ground (word2 6)
constexpr ObjectLayer kMoving = 4;      // any loose body
constexpr ObjectLayer kFelled = 5;      // a falling tree (word2 2)
constexpr ObjectLayer kGroundChip = 6;  // a chunk of the terrain (word2 4)
constexpr ObjectLayer kCar = 7;         // the car (word2 5)
constexpr ObjectLayer kCount = 8;
inline bool isStatic(ObjectLayer l) { return l < kMoving; }
}  // namespace L

namespace BPL {
constexpr BroadPhaseLayer kNonMoving(0);
constexpr BroadPhaseLayer kMoving(1);
constexpr uint32 kCount = 2;
}  // namespace BPL

class BpLayers final : public BroadPhaseLayerInterface {
  public:
    uint GetNumBroadPhaseLayers() const override { return BPL::kCount; }
    BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer l) const override { return L::isStatic(l) ? BPL::kNonMoving : BPL::kMoving; }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char *GetBroadPhaseLayerName(BroadPhaseLayer l) const override { return l == BPL::kNonMoving ? "static" : "moving"; }
#endif
};

class ObjVsBp final : public ObjectVsBroadPhaseLayerFilter {
  public:
    bool ShouldCollide(ObjectLayer l, BroadPhaseLayer bp) const override {
        return L::isStatic(l) ? bp == BPL::kMoving : true;
    }
};

class ObjPairs final : public ObjectLayerPairFilter {
  public:
    bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override {
        if (L::isStatic(a) && L::isStatic(b)) return false;
        if (L::isStatic(a)) std::swap(a, b);   // a moves
        if (a == L::kFelled && b == L::kTreeWin) return false;      // v2FelledVsTrees
        if (a == L::kGroundChip && b == L::kPatch) return false;    // v2PatchVsGroundChip
        if (a == L::kCar && b == L::kPatch) return false;           // v2CarVsPatch
        return true;
    }
};

// A chip and the rock it came out of (Physics::addBox's ignoreStatic): the rock's group id is its static handle + 1, the
// chip's sub-group the same number
// The user data on every Jolt body: what it is in OUR handles (bit 63 = a static; the low bits the handle)
constexpr uint64 kStaticBit = uint64(1) << 63;

// TWO GLUED PIECES DO NOT COLLIDE WITH EACH OTHER (JoltWorld::addGlue): they are one piece of wood until the joint tears.
// Their boxes meet and overlap a little, so contact pushed them apart while the joint held them -- a fight that never
// ended: 627 of 684 pieces awake at 15 s (--fell-test 11-26), the solver at 125 ms a second. Read on the solver's
// threads during the step; the set only changes between steps.
class GlueContacts final : public ContactListener {
  public:
    const std::unordered_set<uint64> *pairs = nullptr;
    static uint64 key(const BodyID &a, const BodyID &b) {
        uint32 x = a.GetIndexAndSequenceNumber(), y = b.GetIndexAndSequenceNumber();
        if (x > y) std::swap(x, y);
        return (uint64(x) << 32) | uint64(y);
    }
    ValidateResult OnContactValidate(const Body &b1, const Body &b2, RVec3Arg, const CollideShapeResult &) override {
        if (pairs && !pairs->empty() && pairs->count(key(b1.GetID(), b2.GetID())))
            return ValidateResult::RejectAllContactsForThisBodyPair;
        return ValidateResult::AcceptAllContactsForThisBodyPair;
    }
};

class IgnoreRock final : public GroupFilter {
  public:
    bool CanCollide(const CollisionGroup &a, const CollisionGroup &b) const override {
        const CollisionGroup::SubGroupID ia = a.GetSubGroupID(), ib = b.GetSubGroupID();
        if (ia != CollisionGroup::cInvalidSubGroup && ia != 0 && ia == b.GetGroupID()) return false;
        if (ib != CollisionGroup::cInvalidSubGroup && ib != 0 && ib == a.GetGroupID()) return false;
        return true;
    }
};

// friction: the mean (PhysX's eAVERAGE); restitution: the lower (timber's eMIN, and nothing here should bounce)
float combineFriction(const Body &a, const SubShapeID &, const Body &b, const SubShapeID &) {
    return 0.5f * (a.GetFriction() + b.GetFriction());
}
float combineRestitution(const Body &a, const SubShapeID &, const Body &b, const SubShapeID &) {
    return std::min(a.GetRestitution(), b.GetRestitution());
}

struct Mat {
    float friction, restitution;
};
// PhysX's three, by their DYNAMIC friction (Jolt has one): the default (0.6/0.5, 0.1), stone (0.85/0.72, 0.03),
// timber (0.75/0.62, 0)
constexpr Mat kPlain{0.5f, 0.1f};
constexpr Mat kStone{0.72f, 0.03f};
constexpr Mat kTimber{0.62f, 0.0f};

inline JPH::Vec3 jv(const v2::Vec3 &v) { return JPH::Vec3(v.x, v.y, v.z); }
inline v2::Vec3 vv(JPH::Vec3Arg v) { return v2::Vec3{v.GetX(), v.GetY(), v.GetZ()}; }
inline JPH::Quat jq(const float *q, float yawRad) {
    return q ? JPH::Quat(q[0], q[1], q[2], q[3]).Normalized() : JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yawRad);
}

void traceImpl(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char buf[1024];
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    std::printf("jolt: %s\n", buf);
}
#ifdef JPH_ENABLE_ASSERTS
bool assertImpl(const char *expr, const char *msg, const char *file, uint line) {
    std::printf("jolt: ASSERT %s (%s) at %s:%u\n", expr, msg ? msg : "", file, line);
    std::fflush(stdout);
    return false;   // (carry on -- a release game does not break into a debugger)
}
#endif

// (kStaticBit is above GlueContacts, which reads it)
constexpr uint64 kPatchTag = uint64(0xFFFFFFF0);   // the ground patch / car ground (no handle)

}  // namespace

struct JoltWorld::Impl {
    std::unique_ptr<TempAllocatorImpl> temp;
    std::unique_ptr<JobSystemThreadPool> jobs;
    BpLayers bpLayers;
    ObjVsBp objVsBp;
    ObjPairs objPairs;
    std::unique_ptr<PhysicsSystem> sys;
    Ref<IgnoreRock> ignoreRock;
    GlueContacts glueContacts;
    std::unordered_set<uint64> gluedPairs;   // (GlueContacts::key of every live glue joint)

    struct Rec {
        BodyID id;
        float density = 900.0f;
        bool simulated = true;
        bool kinematic = false;
        ObjectLayer layer = L::kMoving;
        // A KINEMATIC TARGET, PhysX's way (setPose): reached on the NEXT step and then still. Jolt's MoveKinematic is a
        // velocity that stays on the body -- a felled tree's scripted tilt kept turning after its last target (the tree
        // rose back into a fan of branches before its chunks, user 2026-11-26 "it glitches"), and two substeps in one
        // frame went twice as far. So the target waits here, is driven over exactly one step, and the body is stopped
        // after it; what it moved at is kept for velocityOf (PhysX reports a kinematic body's implied velocity)
        bool hasTarget = false;
        RVec3 targetPos;
        JPH::Quat targetRot = JPH::Quat::sIdentity();
        JPH::Vec3 kinLin = JPH::Vec3::sZero(), kinAng = JPH::Vec3::sZero();
    };
    struct SRec {
        BodyID id;
        int kind = 0;   // 0 box, 1 convex, 2 height field
    };
    std::vector<Rec> bodies;    // invalid id = free slot
    std::vector<SRec> statics;
    BodyID patch, carGround;
    struct Hinge {
        Ref<HingeConstraint> c;
        int body = -1;
        float breakN = 0.0f, breakRad = 0.0f;
        int id = 0;
    };
    std::vector<Hinge> hinges;
    int nextHinge = 1;
    // THE WOOD BETWEEN TWO PIECES (addGlue): a fixed joint that tears past breakN newtons / breakNm newton-metres
    struct Glue {
        Ref<FixedConstraint> c;
        int a = -1, b = -1;
        float breakN = 0.0f, breakNm = 0.0f;
        float stillS = 0.0f;   // how long both ends have lain still (see the cure in simulate)
        uint64 key = 0;        // GlueContacts::key (gluedPairs)
        float ageS = 0.0f;     // seconds since it was made (it lasts kGlueLifeS -- see simulate)
    };
    std::vector<Glue> glue;
    int glueTorn = 0;
    std::map<int64_t, BodyID> groundTiles;   // the voxel ground (setGroundTile)

    BodyInterface &bi() { return sys->GetBodyInterface(); }
    const BodyInterface &bi() const { return sys->GetBodyInterface(); }
    const Rec *rec(int h) const { return (h >= 0 && size_t(h) < bodies.size() && !bodies[size_t(h)].id.IsInvalid()) ? &bodies[size_t(h)] : nullptr; }
    Rec *rec(int h) { return (h >= 0 && size_t(h) < bodies.size() && !bodies[size_t(h)].id.IsInvalid()) ? &bodies[size_t(h)] : nullptr; }

    int slotBody(const Rec &r) {
        for (size_t k = 0; k < bodies.size(); ++k)
            if (bodies[k].id.IsInvalid()) { bodies[k] = r; return int(k); }
        bodies.push_back(r);
        return int(bodies.size()) - 1;
    }
    int slotStatic(const SRec &r) {
        for (size_t k = 0; k < statics.size(); ++k)
            if (statics[k].id.IsInvalid()) { statics[k] = r; return int(k); }
        statics.push_back(r);
        return int(statics.size()) - 1;
    }

    // A LOOSE BODY from a made shape: dynamic (or kinematic), may switch between the two, continuous collision
    int addMoving(const ShapeRefC &shape, RVec3Arg pos, QuatArg rot, float density, const Mat &m, bool kinematic, float sleepOk,
                  float angDamp, float linDamp, float maxW, uint vSteps, uint pSteps, uint32 ignoreRockId) {
        BodyCreationSettings s(shape, pos, rot, kinematic ? EMotionType::Kinematic : EMotionType::Dynamic, L::kMoving);
        s.mAllowDynamicOrKinematic = true;
        s.mMotionQuality = kinematic ? EMotionQuality::Discrete : EMotionQuality::LinearCast;
        s.mFriction = m.friction;
        s.mRestitution = m.restitution;
        s.mAllowSleeping = sleepOk > 0.0f;
        s.mAngularDamping = angDamp;
        s.mLinearDamping = linDamp;
        s.mMaxAngularVelocity = maxW;
        s.mNumVelocityStepsOverride = vSteps;
        s.mNumPositionStepsOverride = pSteps;
        if (ignoreRockId) s.mCollisionGroup = CollisionGroup(ignoreRock, CollisionGroup::cInvalidGroup, ignoreRockId);
        Body *b = bi().CreateBody(s);
        if (!b) return -1;
        Rec r;
        r.id = b->GetID();
        r.density = density;
        r.kinematic = kinematic;
        const int h = slotBody(r);
        b->SetUserData(uint64(h));
        bi().AddBody(r.id, EActivation::Activate);
        return h;
    }
    int addStaticBody(const ShapeRefC &shape, RVec3Arg pos, QuatArg rot, ObjectLayer layer, const Mat &m, int kind,
                      uint32 rockGroup) {
        BodyCreationSettings s(shape, pos, rot, EMotionType::Static, layer);
        s.mFriction = m.friction;
        s.mRestitution = m.restitution;
        Body *b = bi().CreateBody(s);
        if (!b) return -1;
        SRec r;
        r.id = b->GetID();
        r.kind = kind;
        const int h = slotStatic(r);
        if (rockGroup) b->SetCollisionGroup(CollisionGroup(nullptr, CollisionGroup::GroupID(h + 1), CollisionGroup::cInvalidSubGroup));
        b->SetUserData(kStaticBit | uint64(h));
        bi().AddBody(r.id, EActivation::DontActivate);
        return h;
    }
    void dropBody(BodyID &id) {
        if (id.IsInvalid()) return;
        if (bi().IsAdded(id)) bi().RemoveBody(id);
        bi().DestroyBody(id);
        id = BodyID();
    }

    // A HEIGHT FIELD, square, padded with holes to a power of two (Jolt's: n / block a power of two, block 2..8)
    static ShapeRefC heightField(const std::vector<float> &h, int nx, int nz, float axisX, float axisZ) {
        int n = 4;
        while (n < std::max(nx, nz)) n <<= 1;
        std::vector<float> s(size_t(n) * size_t(n), HeightFieldShapeConstants::cNoCollisionValue);
        for (int z = 0; z < nz; ++z)
            for (int x = 0; x < nx; ++x) s[size_t(z) * size_t(n) + size_t(x)] = h[size_t(z) * size_t(nx) + size_t(x)];
        HeightFieldShapeSettings hs(s.data(), JPH::Vec3::sZero(), JPH::Vec3(axisX, 1.0f, axisZ), uint32(n));
        hs.mBlockSize = 4;
        ShapeSettings::ShapeResult r = hs.Create();
        if (r.HasError()) {
            std::printf("jolt: height field %d x %d failed -- %s\n", nx, nz, r.GetError().c_str());
            return nullptr;
        }
        return r.Get();
    }
    static ShapeRefC box(const v2::Vec3 &half, float density) {
        const JPH::Vec3 h(std::max(half.x, 0.02f), std::max(half.y, 0.02f), std::max(half.z, 0.02f));
        const float cr = std::min(0.05f, 0.5f * h.ReduceMin());
        BoxShapeSettings bs(h, cr);
        bs.mDensity = density;
        ShapeSettings::ShapeResult r = bs.Create();
        return r.HasError() ? nullptr : r.Get();
    }
};

JoltWorld::JoltWorld() : m_(std::make_unique<Impl>()) {}
JoltWorld::~JoltWorld() { shutdown(); }

bool JoltWorld::init(std::string *status) {
    static bool registered = false;
    if (!registered) {
        RegisterDefaultAllocator();
        Trace = traceImpl;
        JPH_IF_ENABLE_ASSERTS(AssertFailed = assertImpl;)
        Factory::sInstance = new Factory();
        RegisterTypes();
        registered = true;
    }
    Impl &m = *m_;
    m.temp = std::make_unique<TempAllocatorImpl>(64u * 1024u * 1024u);
    // THE SAME THREADS AS THE PhysX SCENE HAD (Physics::init): a quarter of the machine's, 2 to 6; V2_PHYS_THREADS
    const unsigned hw = std::thread::hardware_concurrency();
    unsigned n = std::min(6u, std::max(2u, hw / 4u));
    if (const char *e = std::getenv("V2_PHYS_THREADS")) n = unsigned(std::max(1, std::atoi(e)));
    m.jobs = std::make_unique<JobSystemThreadPool>(cMaxPhysicsJobs, cMaxPhysicsBarriers, int(n));
    m.sys = std::make_unique<PhysicsSystem>();
    m.sys->Init(65536, 0, 65536, 65536, m.bpLayers, m.objVsBp, m.objPairs);
    m.sys->SetGravity(JPH::Vec3(0.0f, -kGravity, 0.0f));
    m.sys->SetCombineFriction(combineFriction);
    m.sys->SetCombineRestitution(combineRestitution);
    m.ignoreRock = new IgnoreRock();
    m.glueContacts.pairs = &m.gluedPairs;
    m.sys->SetContactListener(&m.glueContacts);
    if (status) {
        char b[160];
        std::snprintf(b, sizeof b, "Jolt Physics %d.%d.%d, CPU, %u worker threads (V2_JOLT)", JPH_VERSION_MAJOR, JPH_VERSION_MINOR,
                      JPH_VERSION_PATCH, n);
        *status = b;
    }
    return true;
}

void JoltWorld::shutdown() {
    Impl &m = *m_;
    if (!m.sys) return;
    for (Impl::Hinge &hg : m.hinges) m.sys->RemoveConstraint(hg.c);
    m.hinges.clear();
    for (Impl::Glue &g : m.glue) m.sys->RemoveConstraint(g.c);
    m.glue.clear();
    m.gluedPairs.clear();
    m.sys->SetContactListener(nullptr);
    for (auto &kv : m.groundTiles) m.dropBody(kv.second);
    m.groundTiles.clear();
    for (Impl::Rec &r : m.bodies) m.dropBody(r.id);
    for (Impl::SRec &s : m.statics) m.dropBody(s.id);
    m.dropBody(m.patch);
    m.dropBody(m.carGround);
    m.bodies.clear(), m.statics.clear();
    m.sys.reset();
    m.jobs.reset();
    m.temp.reset();
}

// -- statics ----------------------------------------------------------------------------------------------------------------

bool JoltWorld::setGroundPatch(const int16_t *heightVox, int n, int i0, int j0, float voxelM, int stepVox) {
    Impl &m = *m_;
    if (!m.sys || !heightVox || n <= 1) return false;
    // THE VOXEL GROUND IS THE GROUND once it is up (setGroundTile): no 0.4 m patch under it as well
    if (!m.groundTiles.empty()) {
        m.dropBody(m.patch);
        return true;
    }
    std::vector<float> h(size_t(n) * size_t(n));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) h[size_t(j) * size_t(n) + size_t(i)] = float(heightVox[size_t(i) + size_t(j) * size_t(n)]) * voxelM;
    const float axisM = voxelM * float(stepVox < 1 ? 1 : stepVox);
    ShapeRefC s = Impl::heightField(h, n, n, axisM, axisM);
    if (!s) return false;
    m.dropBody(m.patch);
    BodyCreationSettings bs(s, RVec3(float(i0) * voxelM, 0.0f, float(j0) * voxelM), JPH::Quat::sIdentity(), EMotionType::Static, L::kPatch);
    bs.mFriction = kPlain.friction, bs.mRestitution = kPlain.restitution;
    Body *b = m.bi().CreateBody(bs);
    if (!b) return false;
    b->SetUserData(kStaticBit | kPatchTag);
    m.patch = b->GetID();
    m.bi().AddBody(m.patch, EActivation::DontActivate);
    return true;
}

bool JoltWorld::setCarGround(const float *heightY, int n, float x0, float z0, float spacing) {
    Impl &m = *m_;
    if (!m.sys || !heightY || n <= 1) return false;
    std::vector<float> h(size_t(n) * size_t(n));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const float y = heightY[size_t(i) + size_t(j) * size_t(n)];
            h[size_t(j) * size_t(n) + size_t(i)] = std::isfinite(y) ? y : HeightFieldShapeConstants::cNoCollisionValue;
        }
    ShapeRefC s = Impl::heightField(h, n, n, spacing, spacing);
    if (!s) return false;
    clearCarGround();
    BodyCreationSettings bs(s, RVec3(x0, 0.0f, z0), JPH::Quat::sIdentity(), EMotionType::Static, L::kCarGround);
    bs.mFriction = kPlain.friction, bs.mRestitution = kPlain.restitution;
    Body *b = m.bi().CreateBody(bs);
    if (!b) return false;
    b->SetUserData(kStaticBit | kPatchTag);
    m.carGround = b->GetID();
    m.bi().AddBody(m.carGround, EActivation::DontActivate);
    return true;
}

void JoltWorld::clearCarGround() { if (m_->sys) m_->dropBody(m_->carGround); }

int JoltWorld::addStaticHeightField(const int16_t *colTop, int sx, int sz, float voxelM, const Vec3 &origin, float yawRad) {
    Impl &m = *m_;
    if (!m.sys || !colTop || sx <= 1 || sz <= 1) return -1;
    std::vector<float> h(size_t(sx) * size_t(sz));
    int solid = 0;
    for (int z = 0; z < sz; ++z)
        for (int x = 0; x < sx; ++x) {
            const int16_t c = colTop[size_t(x) + size_t(z) * size_t(sx)];
            h[size_t(z) * size_t(sx) + size_t(x)] = c > 0 ? float(c) * voxelM : HeightFieldShapeConstants::cNoCollisionValue;
            solid += c > 0;
        }
    if (!solid) return -1;
    ShapeRefC s = Impl::heightField(h, sx, sz, voxelM, voxelM);
    if (!s) return -1;
    return m.addStaticBody(s, RVec3(origin.x, origin.y, origin.z), jq(nullptr, yawRad), L::kStatic, kPlain, 2, 0);
}

int JoltWorld::addStaticConvex(const int16_t *colTop, int sx, int sz, float voxelM, const Vec3 &origin, float yawRad) {
    Impl &m = *m_;
    if (!m.sys || !colTop || sx <= 1 || sz <= 1) return -1;
    const int stride = (sx > sz ? sx : sz) / 64 + 1;   // (Physics::addStaticConvex's feed)
    Array<JPH::Vec3> pts;
    for (int z = 0; z < sz; z += stride)
        for (int x = 0; x < sx; x += stride) {
            const int c = int(colTop[size_t(x) + size_t(z) * size_t(sx)]);
            if (c <= 0) continue;
            pts.push_back(JPH::Vec3(float(x) * voxelM, float(c) * voxelM, float(z) * voxelM));
            pts.push_back(JPH::Vec3(float(x) * voxelM, 0.0f, float(z) * voxelM));
        }
    if (pts.size() < 8) return -1;
    ConvexHullShapeSettings hs(pts, 0.0f);
    ShapeSettings::ShapeResult r = hs.Create();
    if (r.HasError()) return -1;
    return m.addStaticBody(r.Get(), RVec3(origin.x, origin.y, origin.z), jq(nullptr, yawRad), L::kStatic, kPlain, 1, 1);
}

int JoltWorld::addStaticBoxes(const VoxBox *boxes, int n, bool holdsTrees) {
    Impl &m = *m_;
    if (!m.sys || !boxes || n <= 0) return -1;
    StaticCompoundShapeSettings cs;
    int added = 0;
    for (int k = 0; k < n; ++k) {
        const VoxBox &b = boxes[k];
        if (b.hx <= 0.0f || b.hy <= 0.0f || b.hz <= 0.0f) continue;
        const JPH::Vec3 h(std::max(b.hx, 0.005f), std::max(b.hy, 0.005f), std::max(b.hz, 0.005f));
        cs.AddShape(JPH::Vec3(b.cx, b.cy, b.cz), JPH::Quat::sIdentity(), new BoxShapeSettings(h, std::min(0.02f, 0.5f * h.ReduceMin())));
        ++added;
    }
    if (!added) return -1;
    ShapeSettings::ShapeResult r = cs.Create();
    if (r.HasError()) {
        std::printf("jolt: a window of %d boxes failed -- %s\n", added, r.GetError().c_str());
        return -1;
    }
    return m.addStaticBody(r.Get(), RVec3::sZero(), JPH::Quat::sIdentity(), holdsTrees ? L::kTreeWin : L::kStatic, kStone, 0, 0);
}

void JoltWorld::removeStatic(int h, bool wakeTouching) {
    Impl &m = *m_;
    if (!m.sys || h < 0 || size_t(h) >= m.statics.size() || m.statics[size_t(h)].id.IsInvalid()) return;
    BodyID &id = m.statics[size_t(h)].id;
    // PhysX's wakeOnLostTouch: what rested on it wakes (Jolt does not do this by itself)
    if (wakeTouching) {
        AABox bounds = m.bi().GetTransformedShape(id).GetWorldSpaceBounds();
        bounds.ExpandBy(JPH::Vec3::sReplicate(0.1f));
        m.dropBody(id);
        m.bi().ActivateBodiesInAABox(bounds, DefaultBroadPhaseLayerFilter(m.objVsBp, L::kMoving), DefaultObjectLayerFilter(m.objPairs, L::kMoving));
        return;
    }
    m.dropBody(id);
}

int JoltWorld::liveStatics() const {
    int k = 0;
    for (const Impl::SRec &s : m_->statics) k += !s.id.IsInvalid();
    return k;
}

// -- bodies -----------------------------------------------------------------------------------------------------------------

int JoltWorld::addBox(const Vec3 &centre, const Vec3 &half, const Vec3 &vel, const Vec3 &spin, float density, bool kinematic,
                      float yawRad, int ignoreStatic) {
    Impl &m = *m_;
    if (!m.sys) return -1;
    ShapeRefC s = Impl::box(half, density);
    if (!s) return -1;
    const int h = m.addMoving(s, RVec3(centre.x, centre.y, centre.z), jq(nullptr, yawRad), density, kPlain, kinematic, 0.05f, 0.05f,
                              0.0f, 100.0f, 0, 0, ignoreStatic >= 0 ? uint32(ignoreStatic + 1) : 0u);
    if (h >= 0 && !kinematic) m.bi().SetLinearAndAngularVelocity(m.bodies[size_t(h)].id, jv(vel), jv(spin));
    return h;
}

int JoltWorld::addChunkBody(const Vec3 *pts, int n, const Vec3 &centre, float yawRad, float density) {
    Impl &m = *m_;
    if (!m.sys || !pts || n < 8) return -1;
    Array<JPH::Vec3> cloud;
    cloud.reserve(size_t(n));
    for (int k = 0; k < n; ++k) cloud.push_back(jv(pts[k]));
    ConvexHullShapeSettings hs(cloud, 0.01f);
    hs.mDensity = density;
    ShapeSettings::ShapeResult r = hs.Create();
    ShapeRefC s;
    if (!r.HasError()) s = r.Get();
    else {   // (a flat cloud has no hull: its box)
        JPH::AABox b;
        for (const JPH::Vec3 &p : cloud) b.Encapsulate(p);
        const JPH::Vec3 e = b.GetExtent();
        s = Impl::box(Vec3{e.GetX(), e.GetY(), e.GetZ()}, density);
        if (!s) return -1;
    }
    // (Physics::addChunkBody: never asleep, barely damped, 8/4 iterations)
    return m.addMoving(s, RVec3(centre.x, centre.y, centre.z), jq(nullptr, yawRad), density, kStone, false, 0.0f, 0.02f, 0.01f,
                       100.0f, 8, 4, 0);
}

int JoltWorld::addCompoundBody(const VoxBox *boxes, int n, const Vec3 &origin, float yawRad, float density, const float *quat,
                                int crownFrom, float crownDensity) {
    Impl &m = *m_;
    if (!m.sys || !boxes || n <= 0) return -1;
    StaticCompoundShapeSettings cs;
    int added = 0;
    for (int k = 0; k < n; ++k) {
        const VoxBox &b = boxes[k];
        if (b.hx <= 0.0f || b.hy <= 0.0f || b.hz <= 0.0f) continue;
        const JPH::Vec3 h(std::max(b.hx, 0.01f), std::max(b.hy, 0.01f), std::max(b.hz, 0.01f));
        BoxShapeSettings *bs = new BoxShapeSettings(h, std::min(0.05f, 0.5f * h.ReduceMin()));
        bs->mDensity = (crownFrom >= 0 && k >= crownFrom && crownDensity > 0.0f) ? crownDensity : density;
        cs.AddShape(JPH::Vec3(b.cx, b.cy, b.cz), JPH::Quat::sIdentity(), bs);
        ++added;
    }
    if (!added) return -1;
    ShapeSettings::ShapeResult r = cs.Create();
    if (r.HasError()) return -1;
    // (Physics::addCompoundBody: the raw defaults -- V2_BODY_ADAMP / LDAMP / MAXW as there, 16/8 iterations)
    static const float kAngDamp = std::getenv("V2_BODY_ADAMP") ? float(std::atof(std::getenv("V2_BODY_ADAMP"))) : 0.05f;
    static const float kLinDamp = std::getenv("V2_BODY_LDAMP") ? float(std::atof(std::getenv("V2_BODY_LDAMP"))) : 0.0f;
    static const float kMaxW = std::getenv("V2_BODY_MAXW") ? float(std::atof(std::getenv("V2_BODY_MAXW"))) : 100.0f;
    return m.addMoving(r.Get(), RVec3(origin.x, origin.y, origin.z), jq(quat, yawRad), density, kTimber, false, 0.05f, kAngDamp,
                       kLinDamp, kMaxW, 16, 8, 0);
}

void JoltWorld::releaseBody(int h) {
    Impl::Rec *r = m_->rec(h);
    if (!r) return;
    removeHinges(h);
    // WHAT RESTED ON IT WAKES (user 2026-11-26: "when the chunks start dissapearing.... chunks float... make it where the
    // chunks react to the chunks dissapearing and settle/fall down"): PhysX's removeActor wakes the bodies touching the
    // one taken away; Jolt leaves a sleeping pile asleep in the air. So its neighbours are woken first -- and fall
    const bool wasIn = m_->bi().IsAdded(r->id);
    AABox bounds;
    if (wasIn) {
        bounds = m_->bi().GetTransformedShape(r->id).GetWorldSpaceBounds();
        bounds.ExpandBy(JPH::Vec3::sReplicate(0.15f));
    }
    m_->dropBody(r->id);
    if (wasIn)
        m_->bi().ActivateBodiesInAABox(bounds, DefaultBroadPhaseLayerFilter(m_->objVsBp, L::kMoving),
                                       DefaultObjectLayerFilter(m_->objPairs, L::kMoving));
}

int JoltWorld::liveBodies() const {
    int k = 0;
    for (const Impl::Rec &r : m_->bodies) k += !r.id.IsInvalid();
    return k;
}

bool JoltWorld::poseOf(int h, Vec3 *p, float *quat) const {
    const Impl::Rec *r = m_->rec(h);
    if (!r) return false;
    RVec3 pos;
    JPH::Quat q;
    m_->bi().GetPositionAndRotation(r->id, pos, q);
    if (p) *p = Vec3{float(pos.GetX()), float(pos.GetY()), float(pos.GetZ())};
    if (quat) quat[0] = q.GetX(), quat[1] = q.GetY(), quat[2] = q.GetZ(), quat[3] = q.GetW();
    return true;
}

void JoltWorld::placeAt(int h, const Vec3 &p, const float *quat) {
    Impl::Rec *r = m_->rec(h);
    if (!r) return;
    r->hasTarget = false;   // (a teleport is where it is now -- no target still to drive it somewhere else)
    m_->bi().SetPositionAndRotation(r->id, RVec3(p.x, p.y, p.z), quat ? jq(quat, 0.0f) : JPH::Quat::sIdentity(), EActivation::DontActivate);
}

void JoltWorld::setPose(int h, const Vec3 &p, const float *quat) {
    Impl::Rec *r = m_->rec(h);
    if (!r) return;
    const JPH::Quat q = quat ? jq(quat, 0.0f) : JPH::Quat::sIdentity();
    // (Physics::setPose: a target only for a kinematic body being simulated -- driven over the next step, see Rec::hasTarget;
    //  otherwise a teleport)
    if (r->simulated && r->kinematic) {
        r->hasTarget = true, r->targetPos = RVec3(p.x, p.y, p.z), r->targetRot = q;
        m_->bi().ActivateBody(r->id);
    } else {
        r->hasTarget = false;
        m_->bi().SetPositionAndRotation(r->id, RVec3(p.x, p.y, p.z), q, EActivation::DontActivate);
    }
}

void JoltWorld::clampAbove(int h, float minCentreY) {
    Impl::Rec *r = m_->rec(h);
    if (!r) return;
    BodyInterface &bi = m_->bi();
    RVec3 p = bi.GetPosition(r->id);
    if (p.GetY() >= minCentreY) return;
    p.SetY(minCentreY);
    bi.SetPosition(r->id, p, EActivation::DontActivate);
    if (!r->kinematic) {
        JPH::Vec3 v = bi.GetLinearVelocity(r->id);
        if (v.GetY() < 0.0f) v.SetY(0.0f);
        v.SetX(v.GetX() * 0.6f), v.SetZ(v.GetZ() * 0.6f);
        bi.SetLinearVelocity(r->id, v);
    }
}

void JoltWorld::nudgeUp(int h, float dy) {
    Impl::Rec *r = m_->rec(h);
    if (!r || dy <= 0.0f) return;
    BodyInterface &bi = m_->bi();
    bi.SetPosition(r->id, bi.GetPosition(r->id) + RVec3(0.0f, dy, 0.0f), EActivation::DontActivate);
    if (!r->kinematic) {
        JPH::Vec3 v = bi.GetLinearVelocity(r->id);
        if (v.GetY() < 0.0f) v.SetY(0.0f), bi.SetLinearVelocity(r->id, v);
    }
}

void JoltWorld::liftBy(int h, float dy) {
    Impl::Rec *r = m_->rec(h);
    if (!r) return;
    BodyInterface &bi = m_->bi();
    bi.SetPosition(r->id, bi.GetPosition(r->id) + RVec3(0.0f, dy, 0.0f), EActivation::DontActivate);
    if (r->kinematic) return;
    JPH::Vec3 v = bi.GetLinearVelocity(r->id);
    if (v.GetY() < 0.0f) v.SetY(0.0f);
    bi.SetLinearAndAngularVelocity(r->id, v, bi.GetAngularVelocity(r->id) * 0.3f);
}

bool JoltWorld::boundsOf(int h, Vec3 *lo, Vec3 *hi) const {
    const Impl::Rec *r = m_->rec(h);
    if (!r) return false;
    const AABox b = m_->bi().GetTransformedShape(r->id).GetWorldSpaceBounds();
    if (!b.IsValid()) return false;
    if (lo) *lo = vv(b.mMin);
    if (hi) *hi = vv(b.mMax);
    return true;
}

bool JoltWorld::centreOfMass(int h, Vec3 *out) const {
    const Impl::Rec *r = m_->rec(h);
    if (!r) return false;
    const RVec3 c = m_->bi().GetCenterOfMassPosition(r->id);
    if (out) *out = Vec3{float(c.GetX()), float(c.GetY()), float(c.GetZ())};
    return true;
}

bool JoltWorld::velocityOf(int h, Vec3 *lin, Vec3 *ang) const {
    const Impl::Rec *r = m_->rec(h);
    if (!r) return false;
    if (r->kinematic) {   // (what its last target moved it at -- Rec::hasTarget)
        if (lin) *lin = vv(r->kinLin);
        if (ang) *ang = vv(r->kinAng);
        return true;
    }
    if (lin) *lin = vv(m_->bi().GetLinearVelocity(r->id));
    if (ang) *ang = vv(m_->bi().GetAngularVelocity(r->id));
    return true;
}

void JoltWorld::setVelocity(int h, const Vec3 &lin, const Vec3 &ang) {
    Impl::Rec *r = m_->rec(h);
    if (!r || r->kinematic) return;
    m_->bi().SetLinearAndAngularVelocity(r->id, jv(lin), jv(ang));
    if (r->simulated) m_->bi().ActivateBody(r->id);
}

void JoltWorld::stopBody(int h) {
    Impl::Rec *r = m_->rec(h);
    if (!r || r->kinematic) return;
    m_->bi().SetLinearAndAngularVelocity(r->id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
    if (r->simulated) m_->bi().ActivateBody(r->id);
}

void JoltWorld::addSpin(int h, const Vec3 &axis, float radPerSec) {
    Impl::Rec *r = m_->rec(h);
    if (!r || r->kinematic) return;
    BodyInterface &bi = m_->bi();
    bi.SetAngularVelocity(r->id, bi.GetAngularVelocity(r->id) + jv(axis) * radPerSec);
    if (r->simulated) bi.ActivateBody(r->id);
}

void JoltWorld::nudgeSpin(int h, const Vec3 &axis, float radPerSec) {
    Impl::Rec *r = m_->rec(h);
    if (!r || r->kinematic) return;
    m_->bi().SetAngularVelocity(r->id, jv(axis) * radPerSec);
    if (r->simulated) m_->bi().ActivateBody(r->id);
}

void JoltWorld::spinAbout(int h, const Vec3 &axis, float radPerSec, const Vec3 &pivot, bool add) {
    Impl::Rec *r = m_->rec(h);
    if (!r || r->kinematic) return;
    BodyInterface &bi = m_->bi();
    const RVec3 c = bi.GetCenterOfMassPosition(r->id);
    const JPH::Vec3 dw = jv(axis) * radPerSec;
    const JPH::Vec3 dv = dw.Cross(JPH::Vec3(float(c.GetX()) - pivot.x, float(c.GetY()) - pivot.y, float(c.GetZ()) - pivot.z));
    if (add) bi.SetLinearAndAngularVelocity(r->id, bi.GetLinearVelocity(r->id) + dv, bi.GetAngularVelocity(r->id) + dw);
    else bi.SetLinearAndAngularVelocity(r->id, JPH::Vec3(dv.GetX(), std::min(0.0f, bi.GetLinearVelocity(r->id).GetY()) + dv.GetY(), dv.GetZ()), dw);
    if (r->simulated) bi.ActivateBody(r->id);
}

void JoltWorld::impulseAt(int h, const Vec3 &J, const Vec3 &at) {
    Impl::Rec *r = m_->rec(h);
    if (!r || r->kinematic || !r->simulated) return;
    m_->bi().AddImpulse(r->id, jv(J), RVec3(at.x, at.y, at.z));
}

void JoltWorld::makeDynamic(int h, const Vec3 &vel, const Vec3 &spin) {
    Impl::Rec *r = m_->rec(h);
    if (!r) return;
    BodyInterface &bi = m_->bi();
    r->kinematic = false;
    r->hasTarget = false, r->kinLin = r->kinAng = JPH::Vec3::sZero();
    bi.SetMotionType(r->id, EMotionType::Dynamic, r->simulated ? EActivation::Activate : EActivation::DontActivate);
    bi.SetMotionQuality(r->id, EMotionQuality::LinearCast);
    bi.SetLinearAndAngularVelocity(r->id, jv(vel), jv(spin));
}

void JoltWorld::makeKinematic(int h) { setKinematic(h, true); }

void JoltWorld::setKinematic(int h, bool on) {
    Impl::Rec *r = m_->rec(h);
    if (!r) return;
    BodyInterface &bi = m_->bi();
    r->kinematic = on;
    r->hasTarget = false, r->kinLin = r->kinAng = JPH::Vec3::sZero();
    if (on) removeHinges(h);   // (held by hand now: no joint)
    if (on) {
        bi.SetMotionQuality(r->id, EMotionQuality::Discrete);
        bi.SetMotionType(r->id, EMotionType::Kinematic, EActivation::DontActivate);
        // A FROZEN PIECE IS ASLEEP (PhysX: a kinematic actor is not an active dynamic). Jolt keeps a kinematic body active
        // until it is put to sleep, and one that may not sleep (a chunk, addChunkBody) never is -- 170 of 700 pieces
        // counted awake at 15 s in the first --fell-test A/B. Zeroed and put down; MoveKinematic wakes it again
        bi.SetLinearAndAngularVelocity(r->id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
        if (r->simulated) bi.DeactivateBody(r->id);
    } else {
        bi.SetMotionType(r->id, EMotionType::Dynamic, r->simulated ? EActivation::Activate : EActivation::DontActivate);
        bi.SetMotionQuality(r->id, EMotionQuality::LinearCast);
    }
}

void JoltWorld::setSimulated(int h, bool on) {
    Impl::Rec *r = m_->rec(h);
    if (!r || r->simulated == on) return;
    if (!on) removeHinges(h);   // (a joint cannot hold a body that is out of the system)
    r->simulated = on;
    if (on) m_->bi().AddBody(r->id, r->kinematic ? EActivation::DontActivate : EActivation::Activate);
    else m_->bi().RemoveBody(r->id);
}

void JoltWorld::allowSleep(int h, float threshold) {
    Impl::Rec *r = m_->rec(h);
    if (!r) return;
    BodyLockWrite lock(m_->sys->GetBodyLockInterface(), r->id);
    if (lock.Succeeded()) lock.GetBody().SetAllowSleeping(threshold > 0.0f);
}

void JoltWorld::wake(int h) {
    Impl::Rec *r = m_->rec(h);
    if (!r || r->kinematic || !r->simulated) return;
    m_->bi().ActivateBody(r->id);
}

void JoltWorld::setAngularDamping(int h, float damping) {
    Impl::Rec *r = m_->rec(h);
    if (!r) return;
    BodyLockWrite lock(m_->sys->GetBodyLockInterface(), r->id);
    if (lock.Succeeded() && lock.GetBody().GetMotionPropertiesUnchecked()) lock.GetBody().GetMotionPropertiesUnchecked()->SetAngularDamping(std::max(0.0f, damping));
}

void JoltWorld::setBodyMass(int h, float kg) {
    Impl::Rec *r = m_->rec(h);
    if (!r || kg <= 0.0f) return;
    BodyLockWrite lock(m_->sys->GetBodyLockInterface(), r->id);
    if (lock.Succeeded() && lock.GetBody().GetMotionPropertiesUnchecked()) lock.GetBody().GetMotionPropertiesUnchecked()->ScaleToMass(kg);
}

float JoltWorld::massOf(int h) const {
    const Impl::Rec *r = m_->rec(h);
    if (!r) return 0.0f;
    BodyLockRead lock(m_->sys->GetBodyLockInterface(), r->id);
    if (!lock.Succeeded() || !lock.GetBody().GetMotionPropertiesUnchecked()) return 0.0f;
    const float inv = lock.GetBody().GetMotionPropertiesUnchecked()->GetInverseMassUnchecked();
    return inv > 0.0f ? 1.0f / inv : 0.0f;
}

void JoltWorld::setBodyWord2(int h, uint32_t w) {
    Impl::Rec *r = m_->rec(h);
    if (!r) return;
    const ObjectLayer l = w == 2u ? L::kFelled : w == 4u ? L::kGroundChip : w == 5u ? L::kCar : L::kMoving;
    if (l == r->layer) return;
    r->layer = l;
    m_->bi().SetObjectLayer(r->id, l);
}
void JoltWorld::markGroundChip(int h) { setBodyWord2(h, 4u); }
void JoltWorld::markFelled(int h, bool on) { setBodyWord2(h, on ? 2u : 0u); }

void JoltWorld::tuneVehicle(int h, const Vec3 &comLocal, float depenMs) {
    (void)comLocal, (void)depenMs;   // (Jolt keeps the shape's own centre; the car rides PhysX's Vehicle SDK -- not here)
    Impl::Rec *r = m_->rec(h);
    if (!r) return;
    BodyLockWrite lock(m_->sys->GetBodyLockInterface(), r->id);
    if (!lock.Succeeded()) return;
    Body &b = lock.GetBody();
    b.SetAllowSleeping(false);
    if (MotionProperties *mp = b.GetMotionPropertiesUnchecked()) {
        mp->SetAngularDamping(0.05f), mp->SetLinearDamping(0.0f);
        mp->SetNumVelocityStepsOverride(8), mp->SetNumPositionStepsOverride(2);
    }
}

int JoltWorld::stateOf(int h) const {
    const Impl::Rec *r = m_->rec(h);
    if (!r) return -1;
    BodyLockRead lock(m_->sys->GetBodyLockInterface(), r->id);
    if (!lock.Succeeded()) return -1;
    const Body &b = lock.GetBody();
    const MotionProperties *mp = b.GetMotionPropertiesUnchecked();
    return ((r->simulated && !r->kinematic && !b.IsActive()) ? 1 : 0) | (r->kinematic ? 2 : 0) |
           ((mp && mp->GetGravityFactor() == 0.0f) ? 4 : 0);
}

// -- queries ----------------------------------------------------------------------------------------------------------------

namespace {
class StaticsOnly final : public ObjectLayerFilter {
  public:
    bool ShouldCollide(ObjectLayer l) const override { return L::isStatic(l); }
};
class NotBody final : public BodyFilter {
  public:
    explicit NotBody(BodyID id) : id_(id) {}
    bool ShouldCollide(const BodyID &id) const override { return id != id_; }
  private:
    BodyID id_;
};
}  // namespace

void JoltWorld::staticsNear(const Vec3 &at, float r, std::vector<int> *ids) const {
    ids->clear();
    const Impl &m = *m_;
    if (!m.sys) return;
    SphereShape sphere(std::max(r, 0.01f));
    AllHitCollisionCollector<CollideShapeCollector> hits;
    StaticsOnly so;
    m.sys->GetNarrowPhaseQuery().CollideShape(&sphere, JPH::Vec3::sOne(), RMat44::sTranslation(RVec3(at.x, at.y, at.z)),
                                              CollideShapeSettings(), RVec3::sZero(), hits, {}, so);
    std::vector<BodyID> seen;
    for (const CollideShapeResult &h : hits.mHits) {
        if (std::find(seen.begin(), seen.end(), h.mBodyID2) != seen.end()) continue;
        seen.push_back(h.mBodyID2);
        const uint64 u = m.bi().GetUserData(h.mBodyID2);
        ids->push_back((u & kStaticBit) && (u & ~kStaticBit) != kPatchTag ? int(u & ~kStaticBit) : -1);
    }
}

int JoltWorld::overlapCount(const Vec3 &at, float r) const {
    std::vector<int> ids;
    if (!m_->sys) return -1;
    staticsNear(at, r, &ids);
    return int(ids.size());
}

int JoltWorld::shapeKindBelow(const Vec3 &at, float maxDist, float *dist) const {
    const Impl &m = *m_;
    if (!m.sys) return -1;
    RRayCast ray(RVec3(at.x, at.y, at.z), JPH::Vec3(0.0f, -maxDist, 0.0f));
    RayCastResult hit;
    StaticsOnly so;
    if (!m.sys->GetNarrowPhaseQuery().CastRay(ray, hit, {}, so)) return -1;
    if (dist) *dist = hit.mFraction * maxDist;
    BodyLockRead lock(m.sys->GetBodyLockInterface(), hit.mBodyID);
    if (!lock.Succeeded()) return -1;
    SubShapeID rest;
    const Shape *leaf = lock.GetBody().GetShape()->GetLeafShape(hit.mSubShapeID2, rest);
    const EShapeSubType t = leaf ? leaf->GetSubType() : EShapeSubType::Box;
    return t == EShapeSubType::ConvexHull ? 1 : t == EShapeSubType::HeightField ? 2 : t == EShapeSubType::Mesh ? 3 : 0;
}

int JoltWorld::supportBelow(int self, const Vec3 &from, float maxDist) const {
    const Impl &m = *m_;
    if (!m.sys) return 0;
    const Impl::Rec *me = m.rec(self);
    RRayCast ray(RVec3(from.x, from.y, from.z), JPH::Vec3(0.0f, -maxDist, 0.0f));
    RayCastResult hit;
    NotBody nb(me ? me->id : BodyID());
    if (!m.sys->GetNarrowPhaseQuery().CastRay(ray, hit, {}, {}, nb)) return 0;
    const uint64 u = m.bi().GetUserData(hit.mBodyID);
    if (u & kStaticBit) return 1;
    const Impl::Rec *o = m.rec(int(u));
    return (o && o->kinematic) ? 3 : 2;
}

void JoltWorld::printBelow(int self, const Vec3 &from, float maxDist) const {
    const Impl &m = *m_;
    if (!m.sys) return;
    const Impl::Rec *me = m.rec(self);
    RRayCast ray(RVec3(from.x, from.y, from.z), JPH::Vec3(0.0f, -maxDist, 0.0f));
    AllHitCollisionCollector<CastRayCollector> hits;
    m.sys->GetNarrowPhaseQuery().CastRay(ray, RayCastSettings(), hits);
    hits.Sort();
    for (const RayCastResult &h : hits.mHits) {
        const uint64 u = m.bi().GetUserData(h.mBodyID);
        const AABox b = m.bi().GetTransformedShape(h.mBodyID).GetWorldSpaceBounds();
        std::printf("    below (%.2f %.2f %.2f): %.3f m  %s  body y %.2f..%.2f [jolt]%c", double(from.x), double(from.y), double(from.z),
                    double(h.mFraction * maxDist), (me && h.mBodyID == me->id) ? "ITSELF" : (u & kStaticBit) ? "static" : "dynamic",
                    double(b.mMin.GetY()), double(b.mMax.GetY()), 10);
    }
}

void JoltWorld::printTouching(int self, float pad, int maxLines) const {
    const Impl &m = *m_;
    const Impl::Rec *me = m.rec(self);
    if (!m.sys || !me) return;
    AABox b = m.bi().GetTransformedShape(me->id).GetWorldSpaceBounds();
    b.ExpandBy(JPH::Vec3::sReplicate(pad));
    AllHitCollisionCollector<CollideShapeBodyCollector> hits;
    m.sys->GetBroadPhaseQuery().CollideAABox(b, hits);
    int lines = 0;
    for (const BodyID &id : hits.mHits) {
        if (id == me->id || lines >= maxLines) continue;
        const AABox o = m.bi().GetTransformedShape(id).GetWorldSpaceBounds();
        std::printf("    touching: %s, bounds (%.2f %.2f %.2f)..(%.2f %.2f %.2f) [jolt]%c", (m.bi().GetUserData(id) & kStaticBit) ? "static" : "dynamic",
                    double(o.mMin.GetX()), double(o.mMin.GetY()), double(o.mMin.GetZ()), double(o.mMax.GetX()), double(o.mMax.GetY()),
                    double(o.mMax.GetZ()), 10);
        ++lines;
    }
    if (!lines) std::printf("    touching: NOTHING within %.2f m [jolt]%c", double(pad), 10);
}

// -- joints -----------------------------------------------------------------------------------------------------------------

int JoltWorld::addHinge(int h, const Vec3 &pivot, const Vec3 &axis, float minRad, float maxRad, float breakN, float breakRad) {
    Impl &m = *m_;
    Impl::Rec *r = m.rec(h);
    if (!m.sys || !r || !r->simulated) return -1;
    JPH::Vec3 a = jv(axis);
    if (a.LengthSq() < 1e-8f) return -1;
    a = a.Normalized();
    // the normal: any axis square to the hinge (up, unless the hinge is vertical)
    JPH::Vec3 nrm = std::fabs(a.GetY()) < 0.9f ? JPH::Vec3::sAxisY() : JPH::Vec3::sAxisX();
    nrm = (nrm - a * a.Dot(nrm)).Normalized();
    HingeConstraintSettings s;
    s.mSpace = EConstraintSpace::WorldSpace;
    s.mPoint1 = s.mPoint2 = RVec3(pivot.x, pivot.y, pivot.z);
    s.mHingeAxis1 = s.mHingeAxis2 = a;
    s.mNormalAxis1 = s.mNormalAxis2 = nrm;
    s.mLimitsMin = std::clamp(minRad, -JPH_PI, 0.0f);
    s.mLimitsMax = std::clamp(maxRad, 0.0f, JPH_PI);
    BodyLockWrite lock(m.sys->GetBodyLockInterface(), r->id);
    if (!lock.Succeeded()) return -1;
    lock.GetBody().SetAllowSleeping(false);   // (a hinged tree never sleeps standing -- see the tear, which lets it again)
    Ref<HingeConstraint> c = static_cast<HingeConstraint *>(s.Create(Body::sFixedToWorld, lock.GetBody()));
    lock.ReleaseLock();
    if (!c) return -1;
    m.sys->AddConstraint(c);
    m.bi().ActivateBody(r->id);
    Impl::Hinge hg;
    hg.c = c, hg.body = h, hg.breakN = breakN, hg.breakRad = breakRad, hg.id = m.nextHinge++;
    m.hinges.push_back(hg);
    return hg.id;
}

void JoltWorld::removeHinges(int h) {
    Impl &m = *m_;
    if (!m.sys) return;
    for (size_t k = 0; k < m.hinges.size();) {
        if (m.hinges[k].body == h) {
            m.sys->RemoveConstraint(m.hinges[k].c);
            m.hinges.erase(m.hinges.begin() + ptrdiff_t(k));
        } else {
            ++k;
        }
    }
    // ...and the wood that holds it to its neighbours (addGlue): it is being released, frozen or taken by hand
    for (size_t k = 0; k < m.glue.size();) {
        if (m.glue[k].a == h || m.glue[k].b == h) {
            m.sys->RemoveConstraint(m.glue[k].c);
            m.gluedPairs.erase(m.glue[k].key);
            m.glue[k] = std::move(m.glue.back());
            m.glue.pop_back();
        } else {
            ++k;
        }
    }
}

int JoltWorld::liveHinges() const { return int(m_->hinges.size()); }

bool JoltWorld::addGlue(int a, int b, float breakN, float breakNm) {
    Impl &m = *m_;
    Impl::Rec *ra = m.rec(a), *rb = m.rec(b);
    if (!m.sys || !ra || !rb || a == b || !ra->simulated || !rb->simulated || ra->kinematic || rb->kinematic) return false;
    FixedConstraintSettings s;
    s.mSpace = EConstraintSpace::WorldSpace;
    s.mAutoDetectPoint = true;   // (between the two centres of mass, as they lie now)
    // (solved harder than a contact: a pile of joints at the default steps never stopped buzzing -- 705 of 749 pieces
    //  awake at 10 s on the first --fell-test, the solver at 120 ms a second)
    s.mNumVelocityStepsOverride = 20;
    s.mNumPositionStepsOverride = 6;
    BodyID ids[2] = {ra->id, rb->id};
    BodyLockMultiWrite lock(m.sys->GetBodyLockInterface(), ids, 2);
    Body *ba = lock.GetBody(0), *bb = lock.GetBody(1);
    if (!ba || !bb) return false;
    Ref<FixedConstraint> c = static_cast<FixedConstraint *>(s.Create(*ba, *bb));
    if (!c) return false;
    m.sys->AddConstraint(c);
    Impl::Glue g;
    g.c = c.GetPtr(), g.a = a, g.b = b, g.breakN = breakN, g.breakNm = breakNm;
    g.key = GlueContacts::key(ra->id, rb->id);
    m.gluedPairs.insert(g.key);
    m.glue.push_back(std::move(g));
    return true;
}

int JoltWorld::liveGlue() const { return int(m_->glue.size()); }


int JoltWorld::takeGlueTorn() {
    const int n = m_->glueTorn;
    m_->glueTorn = 0;
    return n;
}

// -- the voxel ground -------------------------------------------------------------------------------------------------------

bool JoltWorld::setGroundTile(int64_t key, const int16_t *heightVox, int n, int i0, int j0, float voxelM) {
    Impl &m = *m_;
    if (!m.sys || !heightVox || n <= 1) return false;
    std::vector<float> h(size_t(n) * size_t(n));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int16_t v = heightVox[size_t(i) + size_t(j) * size_t(n)];
            // (a column top in voxels -> its top face in metres; INT16_MIN-ish = no ground there: a hole)
            h[size_t(j) * size_t(n) + size_t(i)] = v <= -32000 ? HeightFieldShapeConstants::cNoCollisionValue : float(int(v) + 1) * voxelM;
        }
    ShapeRefC s = Impl::heightField(h, n, n, voxelM, voxelM);
    if (!s) return false;
    removeGroundTile(key);
    // sample (i, j) stands over the MIDDLE of column (i0 + i, j0 + j)
    BodyCreationSettings bs(s, RVec3((float(i0) + 0.5f) * voxelM, 0.0f, (float(j0) + 0.5f) * voxelM), JPH::Quat::sIdentity(),
                            EMotionType::Static, L::kStatic);
    bs.mFriction = kPlain.friction, bs.mRestitution = kPlain.restitution;
    Body *b = m.bi().CreateBody(bs);
    if (!b) return false;
    b->SetUserData(kStaticBit | kPatchTag);
    m.groundTiles[key] = b->GetID();
    m.bi().AddBody(b->GetID(), EActivation::DontActivate);
    // (what lies on the old ground over this tile wakes, to settle on the new one -- a dig under a resting log)
    AABox box(JPH::Vec3(float(i0) * voxelM, -1e4f, float(j0) * voxelM), JPH::Vec3(float(i0 + n) * voxelM, 1e4f, float(j0 + n) * voxelM));
    m.bi().ActivateBodiesInAABox(box, DefaultBroadPhaseLayerFilter(m.objVsBp, L::kMoving), DefaultObjectLayerFilter(m.objPairs, L::kMoving));
    return true;
}

void JoltWorld::removeGroundTile(int64_t key) {
    Impl &m = *m_;
    auto it = m.groundTiles.find(key);
    if (it == m.groundTiles.end()) return;
    m.dropBody(it->second);
    m.groundTiles.erase(it);
}

void JoltWorld::clearGroundTiles() {
    Impl &m = *m_;
    for (auto &kv : m.groundTiles) m.dropBody(kv.second);
    m.groundTiles.clear();
}

int JoltWorld::groundTiles() const { return int(m_->groundTiles.size()); }

// -- the step ---------------------------------------------------------------------------------------------------------------

void JoltWorld::airAndWater(float h, const std::function<float(float, float)> &waterY,
                            const std::function<bool(float, float, float *, float *)> &waterFlow) {
    Impl &m = *m_;
    if (!m.sys || !waterY) return;
    static int flowTick = 0;
    const bool askFlow = waterFlow && (++flowTick % 4) == 0;
    BodyInterface &bi = m.bi();
    for (const Impl::Rec &r : m.bodies) {
        if (r.id.IsInvalid() || r.kinematic || !r.simulated) continue;
        const bool asleep = !bi.IsActive(r.id);
        if (asleep && !askFlow) continue;
        const AABox b = bi.GetTransformedShape(r.id).GetWorldSpaceBounds();
        const JPH::Vec3 c = b.GetCenter();
        const float wy = waterY(c.GetX(), c.GetZ());
        const float hgt = b.mMax.GetY() - b.mMin.GetY();
        float sub = 0.0f;
        if (wy > b.mMin.GetY() && hgt > 1e-4f) sub = std::min(1.0f, (wy - b.mMin.GetY()) / hgt);
        if (sub <= 0.0f) continue;
        JPH::Vec3 flow = JPH::Vec3::sZero();
        if (waterFlow) {
            float fx = 0.0f, fz = 0.0f;
            if (waterFlow(c.GetX(), c.GetZ(), &fx, &fz)) flow = JPH::Vec3(fx, 0.0f, fz);
        }
        if (asleep) {
            if (flow.LengthSq() < 0.04f) continue;
            bi.ActivateBody(r.id);
        }
        const float mass = massOf(int(&r - m.bodies.data()));
        if (mass <= 0.0f) continue;
        const JPH::Vec3 v = bi.GetLinearVelocity(r.id) - flow;
        const float sp = v.Length();
        const float k = waterDragK(mass, r.density) * sub;
        JPH::Vec3 acc = -v * std::min(k * sp, 1.0f / h);
        acc.SetY(acc.GetY() + kGravity * (kWaterDensity / r.density) * sub);
        bi.SetAngularVelocity(r.id, bi.GetAngularVelocity(r.id) * std::exp(-4.0f * sub * h));
        bi.AddForce(r.id, acc * mass);
    }
}

void JoltWorld::simulate(float h) {
    Impl &m = *m_;
    if (!m.sys) return;
    BodyInterface &bi = m.bi();
    // the kinematic targets: each driven over exactly this step (Rec::hasTarget)
    std::vector<Impl::Rec *> driven;
    for (Impl::Rec &r : m.bodies) {
        if (r.id.IsInvalid() || !r.kinematic || !r.simulated) continue;
        if (r.hasTarget) {
            bi.MoveKinematic(r.id, r.targetPos, r.targetRot, h);
            r.kinLin = bi.GetLinearVelocity(r.id), r.kinAng = bi.GetAngularVelocity(r.id);
            r.hasTarget = false;
            driven.push_back(&r);
        }
    }
    m.sys->Update(h, 1, m.temp.get(), m.jobs.get());
    // ...and STILL after it, as a PhysX kinematic actor is once its target is reached
    for (Impl::Rec *r : driven) bi.SetLinearAndAngularVelocity(r->id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
    // THE WOOD TEARS: a hinge that carried more than it can (its positional lambda is an impulse over the step) or has
    // bent past its limit is removed, and the trunk goes on free
    for (size_t k = 0; k < m.hinges.size();) {
        Impl::Hinge &hg = m.hinges[k];
        const float force = hg.c->GetTotalLambdaPosition().Length() / h;
        const float ang = hg.c->GetCurrentAngle();
        // (the pull only counts once it is ~20 degrees over: standing, the strip carries the whole trunk -- 5x its weight
        //  on the first step, measured on phys1's 121 t pine -- and a real hinge holds that; what tears it is the fall)
        if ((force > hg.breakN && ang > 0.35f) || ang > hg.breakRad) {
            std::printf("jolt: hinge %d (body %d) tore at %.0f degrees, %.0f kN on it (holds %.0f kN)\n", hg.id, hg.body,
                        double(ang * 57.29578f), double(force * 0.001f), double(hg.breakN * 0.001f));
            std::fflush(stdout);
            m.sys->RemoveConstraint(hg.c);
            if (const Impl::Rec *hr = m.rec(hg.body)) {   // (free now: it may sleep where it comes to rest)
                BodyLockWrite bl(m.sys->GetBodyLockInterface(), hr->id);
                if (bl.Succeeded()) bl.GetBody().SetAllowSleeping(true);
            }
            m.hinges.erase(m.hinges.begin() + ptrdiff_t(k));
        } else {
            ++k;
        }
    }
    // (V2_GLUE_WHY=1: every 2 s, how fast the glued pieces and the rest of the awake ones really move)
    static const bool glueWhy = std::getenv("V2_GLUE_WHY") != nullptr;
    static int glueWhyTick = 0;
    if (glueWhy && !m.glue.empty() && ++glueWhyTick % 120 == 0) {
        BodyInterface &wbi = m.bi();
        float gMax = 0.0f, gSum = 0.0f, gwMax = 0.0f, oMax = 0.0f;
        int gN = 0, oN = 0, still = 0;
        std::unordered_set<int> glued;
        for (const Impl::Glue &g : m.glue) glued.insert(g.a), glued.insert(g.b);
        for (int hb : glued) {
            const Impl::Rec *r = m.rec(hb);
            if (!r || !wbi.IsActive(r->id)) continue;
            const float v = wbi.GetLinearVelocity(r->id).Length(), w = wbi.GetAngularVelocity(r->id).Length();
            gMax = std::max(gMax, v), gwMax = std::max(gwMax, w), gSum += v, ++gN;
        }
        for (const Impl::Rec &r : m.bodies) {
            if (r.id.IsInvalid() || !r.simulated || r.kinematic || !wbi.IsActive(r.id)) continue;
            const float v = wbi.GetLinearVelocity(r.id).Length();
            oMax = std::max(oMax, v), ++oN, still += v < 0.03f;
        }
        int maxStill = 0;
        for (const Impl::Glue &g : m.glue) maxStill = std::max(maxStill, int(g.stillS * 10.0f));
        std::printf("jolt: gluewhy %zu joints; glued awake %d, speed mean %.3f max %.3f m/s, spin max %.3f; all awake %d (%d under 3 cm/s), "
                    "fastest %.3f m/s; longest still %.1f s\n", m.glue.size(), gN, gN ? double(gSum / float(gN)) : 0.0, double(gMax),
                    double(gwMax), oN, still, double(oMax), maxStill / 10.0);
    }
    // ...AND THE WOOD BETWEEN PIECES TEARS WHERE IT IS LOADED (addGlue): a fallen tree's pieces are born glued to their
    // neighbours, and the joints that carry more than the wood holds -- the crown that hits first and hardest, a log
    // bent over a rock -- go; what is not loaded stays a log. Torn pieces wake their pair
    for (size_t k = 0; k < m.glue.size();) {
        Impl::Glue &g = m.glue[k];
        const float force = g.c->GetTotalLambdaPosition().Length() / h;
        const float torque = g.c->GetTotalLambdaRotation().Length() / h;
        // ...AND ONCE BOTH ENDS HAVE LAIN STILL 1.5 s IT HAS NOTHING LEFT TO DO: it goes, unseen, so the pile can sleep --
        // a pile with joints in it never did (--fell-test 11-26: 667 of 702 pieces awake at 15 s, the solver at 130 ms a
        // second, with only ~200 joints left in it). A log lying still is the same log without them
        bool cured = false;
        {
            const Impl::Rec *ra = m.rec(g.a), *rb = m.rec(g.b);
            BodyInterface &gbi = m.bi();
            const bool still = ra && rb && gbi.GetLinearVelocity(ra->id).LengthSq() < 0.01f && gbi.GetLinearVelocity(rb->id).LengthSq() < 0.01f &&
                               gbi.GetAngularVelocity(ra->id).LengthSq() < 0.04f && gbi.GetAngularVelocity(rb->id).LengthSq() < 0.04f;
            g.stillS = still ? g.stillS + h : 0.0f;
            // ...AND NONE OUTLIVES THE FALL: the glue is what the IMPACT tears (crown to pieces, trunk landing whole),
            // and that is over in 2-3 s. Chains of glued pieces left after it swung like flails -- 2-7 m/s at 5-15 s,
            // never still, so never cured (V2_GLUE_WHY, --fell-test 11-26) -- so at kGlueLifeS what still holds lets go,
            // and the pile settles as a loose one does. V2_JOLT_GLUE_S
            static const float lifeS = [] {
                const char *e = std::getenv("V2_JOLT_GLUE_S");
                return e ? float(std::atof(e)) : 4.0f;
            }();
            g.ageS += h;
            cured = g.stillS > 1.5f || g.ageS > lifeS;
        }
        if (force > g.breakN || torque > g.breakNm || cured) {
            m.sys->RemoveConstraint(g.c);
            m.gluedPairs.erase(g.key);
            if (!cured) ++m.glueTorn;
            g = std::move(m.glue.back());
            m.glue.pop_back();
        } else {
            ++k;
        }
    }
}

int JoltWorld::activeDynamics() const {
    // (PhysX's nbActiveDynamicBodies: the DYNAMIC ones -- Jolt's active list holds the moving kinematic ones too)
    if (!m_->sys) return 0;
    BodyIDVector ids;
    m_->sys->GetActiveBodies(EBodyType::RigidBody, ids);
    int n = 0;
    for (const BodyID &id : ids) n += m_->bi().GetMotionType(id) == EMotionType::Dynamic;
    return n;
}

}  // namespace v2
