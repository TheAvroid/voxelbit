// joltworld_stub.cpp -- GENERATED from player/joltworld.h (the engine built without external/jolt: V2_JOLT says
// so and Physics stays on PhysX). Every call does nothing. Regenerate when joltworld.h changes.
#include "player/joltworld.h"

namespace v2 {

struct JoltWorld::Impl {};
JoltWorld::JoltWorld() {}
JoltWorld::~JoltWorld() {}
bool JoltWorld::init(std::string *status) {
    if (status) *status = "built without Jolt (no engine/external/jolt)";
    return false;
}
void JoltWorld::shutdown() {}
bool JoltWorld::setGroundPatch(const int16_t * /*heightVox*/, int /*n*/, int /*i0*/, int /*j0*/, float /*voxelM*/, int /*stepVox*/) { return false; }
bool JoltWorld::setCarGround(const float * /*heightY*/, int /*n*/, float /*x0*/, float /*z0*/, float /*spacing*/) { return false; }
void JoltWorld::clearCarGround() { }
int JoltWorld::addStaticHeightField(const int16_t * /*colTop*/, int /*sx*/, int /*sz*/, float /*voxelM*/, const Vec3 &/*origin*/, float /*yawRad*/) { return -1; }
int JoltWorld::addStaticConvex(const int16_t * /*colTop*/, int /*sx*/, int /*sz*/, float /*voxelM*/, const Vec3 &/*origin*/, float /*yawRad*/) { return -1; }
int JoltWorld::addStaticBoxes(const VoxBox * /*boxes*/, int /*n*/, bool /*holdsTrees*/) { return -1; }
void JoltWorld::removeStatic(int /*h*/, bool /*wakeTouching*/) { }
int JoltWorld::liveStatics() const { return 0; }
int JoltWorld::addBox(const Vec3 &/*centre*/, const Vec3 &/*half*/, const Vec3 &/*vel*/, const Vec3 &/*spin*/, float /*density*/, bool /*kinematic*/, float /*yawRad*/, int /*ignoreStatic*/) { return -1; }
int JoltWorld::addChunkBody(const Vec3 * /*pts*/, int /*n*/, const Vec3 &/*centre*/, float /*yawRad*/, float /*density*/) { return -1; }
int JoltWorld::addCompoundBody(const VoxBox * /*boxes*/, int /*n*/, const Vec3 &/*origin*/, float /*yawRad*/, float /*density*/, const float * /*quat*/, int, float) { return -1; }
void JoltWorld::releaseBody(int /*h*/) { }
int JoltWorld::liveBodies() const { return 0; }
bool JoltWorld::poseOf(int /*h*/, Vec3 * /*p*/, float * /*quat*/) const { return false; }
void JoltWorld::placeAt(int /*h*/, const Vec3 &/*p*/, const float * /*quat*/) { }
void JoltWorld::setPose(int /*h*/, const Vec3 &/*p*/, const float * /*quat*/) { }
void JoltWorld::clampAbove(int /*h*/, float /*minCentreY*/) { }
void JoltWorld::nudgeUp(int /*h*/, float /*dy*/) { }
void JoltWorld::liftBy(int /*h*/, float /*dy*/) { }
bool JoltWorld::boundsOf(int /*h*/, Vec3 * /*lo*/, Vec3 * /*hi*/) const { return false; }
bool JoltWorld::centreOfMass(int /*h*/, Vec3 * /*out*/) const { return false; }
bool JoltWorld::velocityOf(int /*h*/, Vec3 * /*lin*/, Vec3 * /*ang*/) const { return false; }
void JoltWorld::setVelocity(int /*h*/, const Vec3 &/*lin*/, const Vec3 &/*ang*/) { }
void JoltWorld::stopBody(int /*h*/) { }
void JoltWorld::addSpin(int /*h*/, const Vec3 &/*axis*/, float /*radPerSec*/) { }
void JoltWorld::nudgeSpin(int /*h*/, const Vec3 &/*axis*/, float /*radPerSec*/) { }
void JoltWorld::spinAbout(int /*h*/, const Vec3 &/*axis*/, float /*radPerSec*/, const Vec3 &/*pivot*/, bool /*add*/) { }
void JoltWorld::impulseAt(int /*h*/, const Vec3 &/*J*/, const Vec3 &/*at*/) { }
void JoltWorld::makeDynamic(int /*h*/, const Vec3 &/*vel*/, const Vec3 &/*spin*/) { }
void JoltWorld::makeKinematic(int /*h*/) { }
void JoltWorld::setKinematic(int /*h*/, bool /*on*/) { }
void JoltWorld::setSimulated(int /*h*/, bool /*on*/) { }
void JoltWorld::allowSleep(int /*h*/, float /*threshold*/) { }
void JoltWorld::wake(int /*h*/) { }
void JoltWorld::setAngularDamping(int /*h*/, float /*damping*/) { }
void JoltWorld::setBodyMass(int /*h*/, float /*kg*/) { }
float JoltWorld::massOf(int /*h*/) const { return 0.0f; }
void JoltWorld::markGroundChip(int /*h*/) { }
void JoltWorld::markFelled(int /*h*/, bool /*on*/) { }
void JoltWorld::setBodyWord2(int /*h*/, uint32_t /*w*/) { }
void JoltWorld::tuneVehicle(int /*h*/, const Vec3 &/*comLocal*/, float /*depenMs*/) { }
int JoltWorld::stateOf(int /*h*/) const { return -1; }
void JoltWorld::staticsNear(const Vec3 &/*at*/, float /*r*/, std::vector<int> * /*ids*/) const { }
int JoltWorld::overlapCount(const Vec3 &/*at*/, float /*r*/) const { return 0; }
int JoltWorld::shapeKindBelow(const Vec3 &/*at*/, float /*maxDist*/, float * /*dist*/) const { return -1; }
int JoltWorld::supportBelow(int /*self*/, const Vec3 &/*from*/, float /*maxDist*/) const { return 0; }
void JoltWorld::printBelow(int /*self*/, const Vec3 &/*from*/, float /*maxDist*/) const { }
void JoltWorld::printTouching(int /*self*/, float /*pad*/, int /*maxLines*/) const { }
int JoltWorld::addHinge(int /*h*/, const Vec3 &/*pivot*/, const Vec3 &/*axis*/, float /*minRad*/, float /*maxRad*/, float /*breakN*/, float /*breakRad*/) { return -1; }
void JoltWorld::removeHinges(int /*h*/) { }
int JoltWorld::liveHinges() const { return 0; }
bool JoltWorld::addGlue(int /*a*/, int /*b*/, float /*breakN*/, float /*breakNm*/) { return false; }
int JoltWorld::liveGlue() const { return 0; }
int JoltWorld::takeGlueTorn() { return 0; }
bool JoltWorld::setGroundTile(int64_t /*key*/, const int16_t * /*heightVox*/, int /*n*/, int /*i0*/, int /*j0*/, float /*voxelM*/) { return false; }
void JoltWorld::removeGroundTile(int64_t /*key*/) { }
void JoltWorld::clearGroundTiles() { }
int JoltWorld::groundTiles() const { return 0; }
void JoltWorld::airAndWater(float /*h*/, const std::function<float(/*float*/, float)> &/*waterY*/, const std::function<bool(/*float*/, /*float*/, float *, float *)> &/*waterFlow*/) { }
void JoltWorld::simulate(float /*h*/) { }
int JoltWorld::activeDynamics() const { return 0; }

}  // namespace v2
