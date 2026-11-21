// THE CAR ON NVIDIA'S VEHICLE SDK -- see pxcar.h. The component wiring follows PhysX's own snippetvehiclecommon
// (EngineDriveVehicle on PhysXActorVehicle on BaseVehicle, BSD-3, NVIDIA), with its scene-query road geometry swapped for
// ours (Road, below) and its numbers made from the game's car instead of read from JSON.
#include "pxcar.h"

#if V2_HAS_PHYSX
#include <PxPhysicsAPI.h>
#include <vehicle/PxVehicleAPI.h>

#include <algorithm>
#include <cmath>

using namespace physx;

namespace v2 {

namespace {
// The body's frame (pxcar.h): the nose is -z, the LEFT is -x, up is +y -- lng = lat x vrt, a proper rotation
PxVehicleFrame carFrame() {
    PxVehicleFrame f;
    f.lngAxis = PxVehicleAxes::eNegZ;
    f.latAxis = PxVehicleAxes::eNegX;
    f.vrtAxis = PxVehicleAxes::ePosY;
    return f;
}
constexpr float kTravelM = 0.25f;     // each spring's whole travel, droop to bump
constexpr float kRestJounceM = 0.10f; // ...and how far in it stands under the car's weight
constexpr float kDampRatio = 0.65f;
constexpr float kAntiRoll = 1.1f;     // each axle's bar, a share of a spring's stiffness (0.6 until 2026-11-20 "do A": it leans less, rolls less)
constexpr float kFinal = 4.0f;        // the final drive
constexpr float kGears[5] = {3.0f, 2.0f, 1.45f, 1.1f, 0.9f};
}  // namespace

struct PxCar::Impl final
    : public PxVehiclePhysXActorBeginComponent,
      public PxVehicleEngineDriveCommandResponseComponent,
      public PxVehicleFourWheelDriveDifferentialStateComponent,
      public PxVehicleEngineDriveActuationStateComponent,
      public PxVehicleSuspensionComponent,
      public PxVehicleTireComponent,
      public PxVehiclePhysXConstraintComponent,
      public PxVehicleEngineDrivetrainComponent,
      public PxVehicleRigidBodyComponent,
      public PxVehicleWheelComponent,
      public PxVehiclePhysXActorEndComponent {
    // -- THE GROUND UNDER EACH WHEEL: ours, not the scene's (pxcar.h) ------------------------------------------------
    struct Road final : public PxVehicleComponent {
        Impl *v = nullptr;
        bool update(const PxReal, const PxVehicleSimulationContext &) override {
            v->roadUpdate();
            return true;
        }
    } road;

    // -- PARAMETERS ---------------------------------------------------------------------------------------------------
    PxVehicleAxleDescription axle;
    PxVehicleSuspensionStateCalculationParams suspCalc;
    PxVehicleBrakeCommandResponseParams brakeResp[2];   // [0] the brakes, [1] the hand brake
    PxVehicleSteerCommandResponseParams steerResp;
    PxVehicleAckermannParams ackermann[1];
    PxVehicleSuspensionParams susp[4];
    PxVehicleSuspensionComplianceParams compliance[4];
    PxVehicleSuspensionForceParams suspForce[4];
    PxVehicleAntiRollForceParams antiRoll[2];
    PxVehicleTireForceParams tire[4];
    PxVehicleWheelParams wheel[4];
    PxVehicleRigidBodyParams body;
    PxVehicleAutoboxParams autobox;
    PxVehicleClutchCommandResponseParams clutchResp;
    PxVehicleEngineParams engine;
    PxVehicleGearboxParams gearbox;
    PxVehicleFourWheelDriveDifferentialParams diff;
    PxVehicleClutchParams clutch;
    PxVehiclePhysXSuspensionLimitConstraintParams suspLimit[4];
    PxTransform wheelShapePose[4];
    float baseTorque = 0.0f, baseMaxOmega = 0.0f, reverseThrottle = 1.0f, mu = 1.0f;

    // -- STATE ----------------------------------------------------------------------------------------------------------
    PxReal brakeState[4] = {}, steerState[4] = {};
    PxVehicleWheelActuationState actuation[4];
    PxVehicleRoadGeometryState roadGeom[4];
    PxVehicleSuspensionState suspState[4];
    PxVehicleSuspensionComplianceState complianceState[4];
    PxVehicleSuspensionForce suspForceState[4];
    PxVehicleAntiRollTorque antiRollTorque;
    PxVehicleTireGripState grip[4];
    PxVehicleTireDirectionState tireDir[4];
    PxVehicleTireSpeedState tireSpeed[4];
    PxVehicleTireSlipState tireSlip[4];
    PxVehicleTireCamberAngleState camber[4];
    PxVehicleTireStickyState sticky[4];
    PxVehicleTireForce tireForce[4];
    PxVehicleWheelRigidBody1dState wheelBody[4];
    PxVehicleWheelLocalPose wheelPose[4];
    PxVehicleRigidBodyState bodyState;
    PxVehicleEngineDriveThrottleCommandResponseState throttleState;
    PxVehicleAutoboxState autoboxState;
    PxVehicleClutchCommandResponseState clutchState;
    PxVehicleDifferentialState diffState;
    PxVehicleWheelConstraintGroupState constraintGroups;
    PxVehicleEngineState engineState;
    PxVehicleGearboxState gearState;
    PxVehicleClutchSlipState clutchSlip;

    PxVehicleCommandState cmd;
    PxVehicleEngineDriveTransmissionCommandState trans;
    PxVehiclePhysXActor actor;
    PxVehiclePhysXSteerState physxSteer;
    PxVehiclePhysXConstraints constraints;
    PxVehicleComponentSequence seq;
    PxU8 substeps = 0;
    PxVehiclePhysXSimulationContext ctx;
    const PxCarGround *ground = nullptr;

    void roadUpdate() {
        const PxVec3 up = bodyState.pose.q.rotate(PxVec3(0.0f, 1.0f, 0.0f));
        for (PxU32 i = 0; i < 4; ++i) {
            PxVehicleRoadGeometryState &r = roadGeom[i];
            r.setToDefault();
            if (!ground || up.y < 0.3f) continue;   // (on its side or its roof: its wheels touch nothing)
            const PxVec3 at = bodyState.pose.transform(susp[i].suspensionAttachment.p);
            float g = (*ground)(at.x, at.z, at.y + 0.3f);
            // ...AND JUST AHEAD AND BEHIND THE HUB (user 2026-11-20: "let the car traverse the terrain easier... it hits walls
            // when it shouldnt"): the ground under the tyre's front and back edge too, the highest taken -- a wheel meets a
            // 10 cm step as it reaches it and rides up it, as a round tyre does, not when its hub is already over it
            {
                PxVec3 fw = bodyState.pose.q.rotate(PxVec3(0.0f, 0.0f, -1.0f));
                fw.y = 0.0f;
                const float l = fw.magnitude();
                if (l > 1e-3f) {
                    fw *= 0.8f * wheel[i].radius / l;
                    for (const float sgn : {1.0f, -1.0f}) {
                        const float e = (*ground)(at.x + fw.x * sgn, at.z + fw.z * sgn, at.y + 0.3f);
                        if (std::isfinite(e) && (!std::isfinite(g) || e > g)) g = e;
                    }
                }
            }
            if (!std::isfinite(g) || at.y - g > kTravelM + wheel[i].radius + 1.0f) continue;
            // (its slope from four samples 35 cm round it -- the old wheels' own)
            const float gx0 = (*ground)(at.x - 0.35f, at.z, g + 0.6f), gx1 = (*ground)(at.x + 0.35f, at.z, g + 0.6f);
            const float gz0 = (*ground)(at.x, at.z - 0.35f, g + 0.6f), gz1 = (*ground)(at.x, at.z + 0.35f, g + 0.6f);
            PxVec3 n(0.0f, 1.0f, 0.0f);
            if (std::isfinite(gx0) && std::isfinite(gx1) && std::isfinite(gz0) && std::isfinite(gz1))
                n = PxVec3(-(gx1 - gx0) / 0.7f, 1.0f, -(gz1 - gz0) / 0.7f).getNormalized();
            r.plane = PxPlane(PxVec3(at.x, g, at.z), n);
            r.friction = mu;
            r.velocity = PxVec3(0.0f);
            r.hitState = true;
        }
    }

    void sequence() {
        seq.add(static_cast<PxVehiclePhysXActorBeginComponent *>(this));
        seq.add(static_cast<PxVehicleEngineDriveCommandResponseComponent *>(this));
        seq.add(static_cast<PxVehicleFourWheelDriveDifferentialStateComponent *>(this));
        seq.add(static_cast<PxVehicleEngineDriveActuationStateComponent *>(this));
        seq.add(&road);
        substeps = seq.beginSubstepGroup(4);   // (springs, tyres and wheels at 240 Hz under the solver's 60)
        seq.add(static_cast<PxVehicleSuspensionComponent *>(this));
        seq.add(static_cast<PxVehicleTireComponent *>(this));
        seq.add(static_cast<PxVehiclePhysXConstraintComponent *>(this));
        seq.add(static_cast<PxVehicleEngineDrivetrainComponent *>(this));
        seq.add(static_cast<PxVehicleRigidBodyComponent *>(this));
        seq.endSubstepGroup();
        seq.add(static_cast<PxVehicleWheelComponent *>(this));
        seq.add(static_cast<PxVehiclePhysXActorEndComponent *>(this));
    }

    // -- THE COMPONENTS' DATA (as snippetvehiclecommon's) ----------------------------------------------------------------
    void getDataForPhysXActorBeginComponent(const PxVehicleAxleDescription *&axleDescription, const PxVehicleCommandState *&commands,
                                            const PxVehicleEngineDriveTransmissionCommandState *&transmissionCommands,
                                            const PxVehicleGearboxParams *&gearParams, const PxVehicleGearboxState *&gearStateOut,
                                            const PxVehicleEngineParams *&engineParams, PxVehiclePhysXActor *&physxActor,
                                            PxVehiclePhysXSteerState *&physxSteerState, PxVehiclePhysXConstraints *&physxConstraints,
                                            PxVehicleRigidBodyState *&rigidBodyState,
                                            PxVehicleArrayData<PxVehicleWheelRigidBody1dState> &wheelRigidBody1dStates,
                                            PxVehicleEngineState *&engineStateOut) override {
        axleDescription = &axle;
        commands = &cmd;
        transmissionCommands = &trans;
        gearParams = &gearbox;
        gearStateOut = &gearState;
        engineParams = &engine;
        physxActor = &actor;
        physxSteerState = &physxSteer;
        physxConstraints = &constraints;
        rigidBodyState = &bodyState;
        wheelRigidBody1dStates.setData(wheelBody);
        engineStateOut = &engineState;
    }
    void getDataForPhysXActorEndComponent(const PxVehicleAxleDescription *&axleDescription, const PxVehicleRigidBodyState *&rigidBodyState,
                                          PxVehicleArrayData<const PxVehicleWheelParams> &wheelParams,
                                          PxVehicleArrayData<const PxTransform> &wheelShapeLocalPoses,
                                          PxVehicleArrayData<const PxVehicleWheelRigidBody1dState> &wheelRigidBody1dStates,
                                          PxVehicleArrayData<const PxVehicleWheelLocalPose> &wheelLocalPoses,
                                          const PxVehicleGearboxState *&gearStateOut, const PxReal *&throttle,
                                          PxVehiclePhysXActor *&physxActor) override {
        axleDescription = &axle;
        rigidBodyState = &bodyState;
        wheelParams.setData(wheel);
        wheelShapeLocalPoses.setData(wheelShapePose);
        wheelRigidBody1dStates.setData(wheelBody);
        wheelLocalPoses.setData(wheelPose);
        gearStateOut = &gearState;
        throttle = &cmd.throttle;
        physxActor = &actor;
    }
    void getDataForPhysXConstraintComponent(const PxVehicleAxleDescription *&axleDescription, const PxVehicleRigidBodyState *&rigidBodyState,
                                            PxVehicleArrayData<const PxVehicleSuspensionParams> &suspensionParams,
                                            PxVehicleArrayData<const PxVehiclePhysXSuspensionLimitConstraintParams> &suspensionLimitParams,
                                            PxVehicleArrayData<const PxVehicleSuspensionState> &suspensionStates,
                                            PxVehicleArrayData<const PxVehicleSuspensionComplianceState> &suspensionComplianceStates,
                                            PxVehicleArrayData<const PxVehicleRoadGeometryState> &wheelRoadGeomStates,
                                            PxVehicleArrayData<const PxVehicleTireDirectionState> &tireDirectionStates,
                                            PxVehicleArrayData<const PxVehicleTireStickyState> &tireStickyStates,
                                            PxVehiclePhysXConstraints *&constraintsOut) override {
        axleDescription = &axle;
        rigidBodyState = &bodyState;
        suspensionParams.setData(susp);
        suspensionLimitParams.setData(suspLimit);
        suspensionStates.setData(suspState);
        suspensionComplianceStates.setData(complianceState);
        wheelRoadGeomStates.setData(roadGeom);
        tireDirectionStates.setData(tireDir);
        tireStickyStates.setData(sticky);
        constraintsOut = &constraints;
    }
    void getDataForEngineDriveCommandResponseComponent(
        const PxVehicleAxleDescription *&axleDescription,
        PxVehicleSizedArrayData<const PxVehicleBrakeCommandResponseParams> &brakeResponseParams,
        const PxVehicleSteerCommandResponseParams *&steerResponseParams,
        PxVehicleSizedArrayData<const PxVehicleAckermannParams> &ackermannParams, const PxVehicleGearboxParams *&gearboxParams,
        const PxVehicleClutchCommandResponseParams *&clutchResponseParams, const PxVehicleEngineParams *&engineParams,
        const PxVehicleRigidBodyState *&rigidBodyState, const PxVehicleEngineState *&engineStateOut,
        const PxVehicleAutoboxParams *&autoboxParams, const PxVehicleCommandState *&commands,
        const PxVehicleEngineDriveTransmissionCommandState *&transmissionCommands, PxVehicleArrayData<PxReal> &brakeResponseStates,
        PxVehicleEngineDriveThrottleCommandResponseState *&throttleResponseState, PxVehicleArrayData<PxReal> &steerResponseStates,
        PxVehicleGearboxState *&gearboxResponseState, PxVehicleClutchCommandResponseState *&clutchResponseState,
        PxVehicleAutoboxState *&autoboxStateOut) override {
        axleDescription = &axle;
        brakeResponseParams.setDataAndCount(brakeResp, 2);
        steerResponseParams = &steerResp;
        ackermannParams.setDataAndCount(ackermann, 1);
        gearboxParams = &gearbox;
        clutchResponseParams = &clutchResp;
        engineParams = &engine;
        rigidBodyState = &bodyState;
        engineStateOut = &engineState;
        autoboxParams = &autobox;
        commands = &cmd;
        transmissionCommands = &trans;
        brakeResponseStates.setData(brakeState);
        throttleResponseState = &throttleState;
        steerResponseStates.setData(steerState);
        gearboxResponseState = &gearState;
        clutchResponseState = &clutchState;
        autoboxStateOut = &autoboxState;
    }
    void getDataForFourWheelDriveDifferentialStateComponent(const PxVehicleAxleDescription *&axleDescription,
                                                            const PxVehicleFourWheelDriveDifferentialParams *&differentialParams,
                                                            PxVehicleArrayData<const PxVehicleWheelRigidBody1dState> &wheelRigidbody1dStates,
                                                            PxVehicleDifferentialState *&differentialState,
                                                            PxVehicleWheelConstraintGroupState *&wheelConstraintGroups) override {
        axleDescription = &axle;
        differentialParams = &diff;
        wheelRigidbody1dStates.setData(wheelBody);
        differentialState = &diffState;
        wheelConstraintGroups = &constraintGroups;
    }
    void getDataForEngineDriveActuationStateComponent(const PxVehicleAxleDescription *&axleDescription,
                                                      const PxVehicleGearboxParams *&gearboxParams,
                                                      PxVehicleArrayData<const PxReal> &brakeResponseStates,
                                                      const PxVehicleEngineDriveThrottleCommandResponseState *&throttleResponseState,
                                                      const PxVehicleGearboxState *&gearboxState,
                                                      const PxVehicleDifferentialState *&differentialState,
                                                      const PxVehicleClutchCommandResponseState *&clutchResponseState,
                                                      PxVehicleArrayData<PxVehicleWheelActuationState> &actuationStates) override {
        axleDescription = &axle;
        gearboxParams = &gearbox;
        brakeResponseStates.setData(brakeState);
        throttleResponseState = &throttleState;
        gearboxState = &gearState;
        differentialState = &diffState;
        clutchResponseState = &clutchState;
        actuationStates.setData(actuation);
    }
    void getDataForEngineDrivetrainComponent(
        const PxVehicleAxleDescription *&axleDescription, PxVehicleArrayData<const PxVehicleWheelParams> &wheelParams,
        const PxVehicleEngineParams *&engineParams, const PxVehicleClutchParams *&clutchParams,
        const PxVehicleGearboxParams *&gearboxParams, PxVehicleArrayData<const PxReal> &brakeResponseStates,
        PxVehicleArrayData<const PxVehicleWheelActuationState> &actuationStates, PxVehicleArrayData<const PxVehicleTireForce> &tireForces,
        const PxVehicleEngineDriveThrottleCommandResponseState *&throttleResponseState,
        const PxVehicleClutchCommandResponseState *&clutchResponseState, const PxVehicleDifferentialState *&differentialState,
        const PxVehicleWheelConstraintGroupState *&constraintGroupState, PxVehicleArrayData<PxVehicleWheelRigidBody1dState> &wheelRigidBody1dStates,
        PxVehicleEngineState *&engineStateOut, PxVehicleGearboxState *&gearboxState, PxVehicleClutchSlipState *&clutchStateOut) override {
        axleDescription = &axle;
        wheelParams.setData(wheel);
        engineParams = &engine;
        clutchParams = &clutch;
        gearboxParams = &gearbox;
        brakeResponseStates.setData(brakeState);
        actuationStates.setData(actuation);
        tireForces.setData(tireForce);
        throttleResponseState = &throttleState;
        clutchResponseState = &clutchState;
        differentialState = &diffState;
        constraintGroupState = nullptr;   // (a tank's -- not this)
        wheelRigidBody1dStates.setData(wheelBody);
        engineStateOut = &engineState;
        gearboxState = &gearState;
        clutchStateOut = &clutchSlip;
    }
    void getDataForRigidBodyComponent(const PxVehicleAxleDescription *&axleDescription, const PxVehicleRigidBodyParams *&rigidBodyParams,
                                      PxVehicleArrayData<const PxVehicleSuspensionForce> &suspensionForces,
                                      PxVehicleArrayData<const PxVehicleTireForce> &tireForces,
                                      const PxVehicleAntiRollTorque *&antiRollTorqueOut, PxVehicleRigidBodyState *&rigidBodyState) override {
        axleDescription = &axle;
        rigidBodyParams = &body;
        suspensionForces.setData(suspForceState);
        tireForces.setData(tireForce);
        antiRollTorqueOut = &antiRollTorque;
        rigidBodyState = &bodyState;
    }
    void getDataForSuspensionComponent(
        const PxVehicleAxleDescription *&axleDescription, const PxVehicleRigidBodyParams *&rigidBodyParams,
        const PxVehicleSuspensionStateCalculationParams *&suspensionStateCalculationParams, PxVehicleArrayData<const PxReal> &steerResponseStates,
        const PxVehicleRigidBodyState *&rigidBodyState, PxVehicleArrayData<const PxVehicleWheelParams> &wheelParams,
        PxVehicleArrayData<const PxVehicleSuspensionParams> &suspensionParams,
        PxVehicleArrayData<const PxVehicleSuspensionComplianceParams> &suspensionComplianceParams,
        PxVehicleArrayData<const PxVehicleSuspensionForceParams> &suspensionForceParams,
        PxVehicleSizedArrayData<const PxVehicleAntiRollForceParams> &antiRollForceParams,
        PxVehicleArrayData<const PxVehicleRoadGeometryState> &wheelRoadGeomStates, PxVehicleArrayData<PxVehicleSuspensionState> &suspensionStates,
        PxVehicleArrayData<PxVehicleSuspensionComplianceState> &suspensionComplianceStates,
        PxVehicleArrayData<PxVehicleSuspensionForce> &suspensionForces, PxVehicleAntiRollTorque *&antiRollTorqueOut) override {
        axleDescription = &axle;
        rigidBodyParams = &body;
        suspensionStateCalculationParams = &suspCalc;
        steerResponseStates.setData(steerState);
        rigidBodyState = &bodyState;
        wheelParams.setData(wheel);
        suspensionParams.setData(susp);
        suspensionComplianceParams.setData(compliance);
        suspensionForceParams.setData(suspForce);
        antiRollForceParams.setDataAndCount(antiRoll, 2);
        wheelRoadGeomStates.setData(roadGeom);
        suspensionStates.setData(suspState);
        suspensionComplianceStates.setData(complianceState);
        suspensionForces.setData(suspForceState);
        antiRollTorqueOut = &antiRollTorque;
    }
    void getDataForTireComponent(
        const PxVehicleAxleDescription *&axleDescription, PxVehicleArrayData<const PxReal> &steerResponseStates,
        const PxVehicleRigidBodyState *&rigidBodyState, PxVehicleArrayData<const PxVehicleWheelActuationState> &actuationStates,
        PxVehicleArrayData<const PxVehicleWheelParams> &wheelParams, PxVehicleArrayData<const PxVehicleSuspensionParams> &suspensionParams,
        PxVehicleArrayData<const PxVehicleTireForceParams> &tireForceParams, PxVehicleArrayData<const PxVehicleRoadGeometryState> &roadGeomStates,
        PxVehicleArrayData<const PxVehicleSuspensionState> &suspensionStates,
        PxVehicleArrayData<const PxVehicleSuspensionComplianceState> &suspensionComplianceStates,
        PxVehicleArrayData<const PxVehicleSuspensionForce> &suspensionForces,
        PxVehicleArrayData<const PxVehicleWheelRigidBody1dState> &wheelRigidBody1DStates, PxVehicleArrayData<PxVehicleTireGripState> &tireGripStates,
        PxVehicleArrayData<PxVehicleTireDirectionState> &tireDirectionStates, PxVehicleArrayData<PxVehicleTireSpeedState> &tireSpeedStates,
        PxVehicleArrayData<PxVehicleTireSlipState> &tireSlipStates, PxVehicleArrayData<PxVehicleTireCamberAngleState> &tireCamberAngleStates,
        PxVehicleArrayData<PxVehicleTireStickyState> &tireStickyStates, PxVehicleArrayData<PxVehicleTireForce> &tireForces) override {
        axleDescription = &axle;
        steerResponseStates.setData(steerState);
        rigidBodyState = &bodyState;
        actuationStates.setData(actuation);
        wheelParams.setData(wheel);
        suspensionParams.setData(susp);
        tireForceParams.setData(tire);
        roadGeomStates.setData(roadGeom);
        suspensionStates.setData(suspState);
        suspensionComplianceStates.setData(complianceState);
        suspensionForces.setData(suspForceState);
        wheelRigidBody1DStates.setData(wheelBody);
        tireGripStates.setData(grip);
        tireDirectionStates.setData(tireDir);
        tireSpeedStates.setData(tireSpeed);
        tireSlipStates.setData(tireSlip);
        tireCamberAngleStates.setData(camber);
        tireStickyStates.setData(sticky);
        tireForces.setData(tireForce);
    }
    void getDataForWheelComponent(const PxVehicleAxleDescription *&axleDescription, PxVehicleArrayData<const PxReal> &steerResponseStates,
                                  PxVehicleArrayData<const PxVehicleWheelParams> &wheelParams,
                                  PxVehicleArrayData<const PxVehicleSuspensionParams> &suspensionParams,
                                  PxVehicleArrayData<const PxVehicleWheelActuationState> &actuationStates,
                                  PxVehicleArrayData<const PxVehicleSuspensionState> &suspensionStates,
                                  PxVehicleArrayData<const PxVehicleSuspensionComplianceState> &suspensionComplianceStates,
                                  PxVehicleArrayData<const PxVehicleTireSpeedState> &tireSpeedStates,
                                  PxVehicleArrayData<PxVehicleWheelRigidBody1dState> &wheelRigidBody1dStates,
                                  PxVehicleArrayData<PxVehicleWheelLocalPose> &wheelLocalPoses) override {
        axleDescription = &axle;
        steerResponseStates.setData(steerState);
        wheelParams.setData(wheel);
        suspensionParams.setData(susp);
        actuationStates.setData(actuation);
        suspensionStates.setData(suspState);
        suspensionComplianceStates.setData(complianceState);
        tireSpeedStates.setData(tireSpeed);
        wheelRigidBody1dStates.setData(wheelBody);
        wheelLocalPoses.setData(wheelPose);
    }
};

PxCar::~PxCar() { stop(); }

bool PxCar::start(PxPhysics &sdk, PxRigidDynamic &rb, const PxCarSpec &s) {
    stop();
    static bool inited = false;
    if (!inited) inited = PxInitVehicleExtension(PxGetFoundation());
    Impl *v = new Impl();
    v->road.v = v;
    const float g = s.gravity;
    const float m = rb.getMass();
    const PxVec3 moi = rb.getMassSpaceInertiaTensor();
    const float r = s.wheelR;

    // THE WHEELS: front pair first (axle 0), the rear (axle 1); each pair right then left
    PxU32 fr = 0, fl = 1, rr = 2, rl = 3;
    {
        int f[4], b[4], nf = 0, nb = 0;
        for (int i = 0; i < 4; ++i) {
            if (s.front[i]) f[nf++] = i;
            else b[nb++] = i;
        }
        if (nf != 2 || nb != 2) {   // (not a car's two and two)
            delete v;
            return false;
        }
        fr = PxU32(s.hub[f[0]][0] >= s.hub[f[1]][0] ? f[0] : f[1]), fl = PxU32(fr == PxU32(f[0]) ? f[1] : f[0]);
        rr = PxU32(s.hub[b[0]][0] >= s.hub[b[1]][0] ? b[0] : b[1]), rl = PxU32(rr == PxU32(b[0]) ? b[1] : b[0]);
    }
    v->axle.setToDefault();
    const PxU32 front[2] = {fr, fl}, rear[2] = {rr, rl};
    v->axle.addAxle(2, front);
    v->axle.addAxle(2, rear);
    v->ctx.setToDefault();
    v->ctx.frame = carFrame();
    v->ctx.gravity = PxVec3(0.0f, -g, 0.0f);
    v->ctx.physxActorUpdateMode = PxVehiclePhysXActorUpdateMode::eAPPLY_VELOCITY;
    v->ctx.physxScene = rb.getScene();

    v->body.mass = m;
    v->body.moi = moi;

    // SPRINGS: each wheel's share of the weight, its spring in kRestJounceM under it, damped at kDampRatio
    PxVec3 at[4];
    for (int i = 0; i < 4; ++i) at[i] = PxVec3(s.hub[i][0], s.hub[i][1], s.hub[i][2]);
    PxReal sprung[4];
    if (!PxVehicleComputeSprungMasses(4, at, m, PxVehicleAxes::eNegY, sprung))
        for (float &x : sprung) x = 0.25f * m;
    v->suspCalc.suspensionJounceCalculationType = PxVehicleSuspensionJounceCalculationType::eRAYCAST;
    v->suspCalc.limitSuspensionExpansionVelocity = false;
    float kAxle[2] = {0.0f, 0.0f};
    for (int i = 0; i < 4; ++i) {
        PxVehicleWheelParams &w = v->wheel[i];
        w.radius = r;
        w.halfWidth = r * 0.45f;
        w.mass = std::max(20.0f, 0.01f * m);
        w.moi = 0.5f * w.mass * r * r;
        w.dampingRate = 0.25f * w.moi / 1.17f;
        PxVehicleSuspensionParams &sp = v->susp[i];
        sp.suspensionAttachment = PxTransform(at[i] + PxVec3(0.0f, kTravelM - kRestJounceM, 0.0f));   // (the wheel at full bump)
        sp.suspensionTravelDir = PxVec3(0.0f, -1.0f, 0.0f);
        sp.suspensionTravelDist = kTravelM;
        sp.wheelAttachment = PxTransform(PxIdentity);
        PxVehicleSuspensionComplianceParams &c = v->compliance[i];
        c.wheelToeAngle.clear(), c.wheelCamberAngle.clear(), c.suspForceAppPoint.clear(), c.tireForceAppPoint.clear();
        c.wheelToeAngle.addPair(0.0f, 0.0f);
        c.wheelCamberAngle.addPair(0.0f, 0.0f);
        c.suspForceAppPoint.addPair(0.0f, PxVec3(0.0f, -(kTravelM - kRestJounceM), 0.0f));   // (at the hub)
        c.tireForceAppPoint.addPair(0.0f, PxVec3(0.0f, -(kTravelM - kRestJounceM), 0.0f));
        PxVehicleSuspensionForceParams &f = v->suspForce[i];
        f.sprungMass = sprung[i];
        f.stiffness = sprung[i] * g / kRestJounceM;
        f.damping = 2.0f * kDampRatio * std::sqrt(f.stiffness * sprung[i]);
        kAxle[(PxU32(i) == fr || PxU32(i) == fl) ? 0 : 1] += 0.5f * f.stiffness;
        // TYRES: stiff as PhysX's own example per newton of the weight on them; their grip the road's friction, flat over slip
        const float load = (sprung[i] + w.mass) * g;
        PxVehicleTireForceParams &t = v->tire[i];
        t.restLoad = load;
        t.longStiff = 5.0f * load;
        t.latStiffX = 0.01f;
        t.latStiffY = 21.0f * load;
        t.camberStiff = 0.0f;
        t.frictionVsSlip[0][0] = 0.0f, t.frictionVsSlip[0][1] = 1.0f;
        t.frictionVsSlip[1][0] = 0.1f, t.frictionVsSlip[1][1] = 1.0f;
        t.frictionVsSlip[2][0] = 1.0f, t.frictionVsSlip[2][1] = 0.85f;   // (sliding grips a little less: a drift holds, a spin is a spin)
        t.loadFilter[0][0] = 0.0f, t.loadFilter[0][1] = 0.2308f;
        t.loadFilter[1][0] = 3.0f, t.loadFilter[1][1] = 3.0f;
        v->suspLimit[i].restitution = 0.0f;
        v->suspLimit[i].directionForSuspensionLimitConstraint = PxVehiclePhysXSuspensionLimitConstraintParams::eROAD_GEOMETRY_NORMAL;
        v->wheelShapePose[i] = PxTransform(PxIdentity);
    }
    // ANTI-ROLL BARS, front and rear
    v->antiRoll[0].wheel0 = fl, v->antiRoll[0].wheel1 = fr, v->antiRoll[0].stiffness = kAntiRoll * kAxle[0];
    v->antiRoll[1].wheel0 = rl, v->antiRoll[1].wheel1 = rr, v->antiRoll[1].stiffness = kAntiRoll * kAxle[1];

    // BRAKES (all four), THE HAND BRAKE (the rear pair), THE STEERING (the front pair, Ackermann-true)
    for (int k = 0; k < 2; ++k) {
        v->brakeResp[k].nonlinearResponse.clear();
        for (float &x : v->brakeResp[k].wheelResponseMultipliers) x = 0.0f;
    }
    v->steerResp.nonlinearResponse.clear();
    for (float &x : v->steerResp.wheelResponseMultipliers) x = 0.0f;
    v->brakeResp[0].maxResponse = 1.2f * m * s.brake * r * 0.25f;
    v->brakeResp[1].maxResponse = 2.0f * m * g * r;
    for (int i = 0; i < 4; ++i) v->brakeResp[0].wheelResponseMultipliers[i] = 1.0f;
    v->brakeResp[1].wheelResponseMultipliers[rr] = v->brakeResp[1].wheelResponseMultipliers[rl] = 1.0f;
    v->steerResp.maxResponse = s.steerMax;
    v->steerResp.wheelResponseMultipliers[fr] = v->steerResp.wheelResponseMultipliers[fl] = 1.0f;
    v->ackermann[0].wheelIds[0] = fr;   // (negative along the lateral axis -- the left is +lat: the right wheel)
    v->ackermann[0].wheelIds[1] = fl;
    v->ackermann[0].wheelBase = std::fabs(0.5f * (at[fr].z + at[fl].z) - 0.5f * (at[rr].z + at[rl].z));
    v->ackermann[0].trackWidth = std::fabs(at[fr].x - at[fl].x);
    v->ackermann[0].strength = 1.0f;

    // THE ENGINE AND ITS BOX: first gear pulls `accel` from a standstill, top gear at the redline is `top`
    const float maxOmega = s.top * kGears[4] * kFinal / r;
    const float torque = m * s.accel * r / (kGears[0] * kFinal);
    v->engine.torqueCurve.clear();
    v->engine.torqueCurve.addPair(0.0f, 0.8f);
    v->engine.torqueCurve.addPair(0.33f, 1.0f);
    v->engine.torqueCurve.addPair(0.85f, 1.0f);
    v->engine.torqueCurve.addPair(1.0f, 0.3f);
    const float tScale = torque / 500.0f;   // (PhysX's example engine is 500 N m: its inertia and dampings scaled with it)
    v->engine.moi = std::max(0.2f, tScale);
    v->engine.peakTorque = torque;
    v->engine.idleOmega = 0.0f;
    v->engine.maxOmega = maxOmega;
    v->engine.dampingRateFullThrottle = 0.15f * v->engine.moi;
    v->engine.dampingRateZeroThrottleClutchEngaged = 2.0f * v->engine.moi;
    v->engine.dampingRateZeroThrottleClutchDisengaged = 0.35f * v->engine.moi;
    v->baseTorque = torque, v->baseMaxOmega = maxOmega;
    // (REVERSE PULLS reverseAccel AT FULL THROTTLE -- a tall reverse at part throttle bogged: the engine's own damping, scaled
    //  with it, ate the torque at ~500 rpm and the car sat with its wheels turning. Its top, reverseTop, is the game's to hold)
    const float revRatio = -std::max(0.8f, kGears[0] * s.reverseAccel / std::max(0.1f, s.accel));
    v->reverseThrottle = 1.0f;
    v->gearbox.neutralGear = 1;
    v->gearbox.ratios[0] = revRatio;
    v->gearbox.ratios[1] = 0.0f;
    for (int k = 0; k < 5; ++k) v->gearbox.ratios[2 + k] = kGears[k];
    v->gearbox.nbRatios = 7;
    v->gearbox.finalRatio = kFinal;
    v->gearbox.switchTime = 0.25f;
    for (PxU32 k = 0; k < PxVehicleGearboxParams::eMAX_NB_GEARS; ++k) v->autobox.upRatios[k] = 0.82f, v->autobox.downRatios[k] = 0.45f;
    v->autobox.upRatios[1] = 0.15f;   // (neutral: into first at once)
    v->autobox.latency = 0.6f;
    v->clutchResp.maxResponse = std::max(10.0f, 10.0f * tScale);
    v->clutch.accuracyMode = PxVehicleClutchAccuracyMode::eBEST_POSSIBLE;
    v->clutch.estimateIterations = 5;
    // ALL FOUR DRIVEN (a 10 cm world's ground is steps and loose stone: a two-wheel-drive car spun its rear on every one)
    for (PxU32 i = 0; i < PxVehicleLimits::eMAX_NB_WHEELS; ++i) v->diff.torqueRatios[i] = 0.0f, v->diff.aveWheelSpeedRatios[i] = 0.0f;
    for (int i = 0; i < 4; ++i) v->diff.torqueRatios[i] = 0.25f, v->diff.aveWheelSpeedRatios[i] = 0.25f;
    v->diff.frontWheelIds[0] = fl, v->diff.frontWheelIds[1] = fr;
    v->diff.rearWheelIds[0] = rl, v->diff.rearWheelIds[1] = rr;
    v->diff.frontBias = v->diff.rearBias = v->diff.centerBias = 1.3f;
    v->diff.frontTarget = v->diff.rearTarget = v->diff.centerTarget = 1.29f;
    v->diff.rate = 10.0f;
    v->mu = s.mu;

    // STATE
    for (int i = 0; i < 4; ++i) {
        v->actuation[i].setToDefault(), v->roadGeom[i].setToDefault(), v->suspState[i].setToDefault();
        v->complianceState[i].setToDefault(), v->suspForceState[i].setToDefault(), v->grip[i].setToDefault();
        v->tireDir[i].setToDefault(), v->tireSpeed[i].setToDefault(), v->tireSlip[i].setToDefault();
        v->camber[i].setToDefault(), v->sticky[i].setToDefault(), v->tireForce[i].setToDefault();
        v->wheelBody[i].setToDefault(), v->wheelPose[i].setToDefault();
    }
    v->antiRollTorque.setToDefault();
    v->bodyState.setToDefault();
    v->throttleState.setToDefault(), v->autoboxState.setToDefault(), v->clutchState.setToDefault();
    v->diffState.setToDefault(), v->constraintGroups.setToDefault(), v->engineState.setToDefault();
    v->gearState.setToDefault(), v->clutchSlip.setToDefault();
    v->gearState.currentGear = v->gearState.targetGear = 2;   // (in first)
    v->cmd.setToDefault();
    v->cmd.nbBrakes = 2;
    v->trans.setToDefault();
    v->trans.targetGear = PxVehicleEngineDriveTransmissionCommandState::eAUTOMATIC_GEAR;

    bool ok = v->axle.isValid() && v->suspCalc.isValid() && v->steerResp.isValid(v->axle) && v->ackermann[0].isValid(v->axle) &&
              v->body.isValid() && v->engine.isValid() && v->gearbox.isValid() && v->autobox.isValid(v->gearbox) &&
              v->clutch.isValid() && v->clutchResp.isValid() && v->diff.isValid(v->axle);
    for (int i = 0; i < 4 && ok; ++i)
        ok = v->susp[i].isValid() && v->compliance[i].isValid() && v->suspForce[i].isValid() && v->tire[i].isValid() &&
             v->wheel[i].isValid();
    if (!ok) {
        delete v;
        return false;
    }
    // THE BODY: the game's own box, Vehicle2's gravity on it from now on
    v->actor.setToDefault();
    v->actor.rigidBody = &rb;
    v->physxSteer.setToDefault();
    v->constraints.setToDefault();
    PxVehicleConstraintsCreate(v->axle, sdk, rb, v->constraints);
    rb.setActorFlag(PxActorFlag::eDISABLE_GRAVITY, true);
    v->sequence();
    impl_ = v;
    return true;
}

void PxCar::stop() {
    if (!impl_) return;
    PxVehicleConstraintsDestroy(impl_->constraints);
    if (impl_->actor.rigidBody) impl_->actor.rigidBody->setActorFlag(PxActorFlag::eDISABLE_GRAVITY, false);
    delete impl_;
    impl_ = nullptr;
}

void PxCar::idle() {
    if (impl_ && impl_->actor.rigidBody) impl_->actor.rigidBody->setActorFlag(PxActorFlag::eDISABLE_GRAVITY, false);
}

void PxCar::wheelsTo(float speed) {
    if (!impl_) return;
    Impl &v = *impl_;
    for (int i = 0; i < 4; ++i) v.wheelBody[i].rotationSpeed = speed / v.wheel[i].radius;
    const PxU32 g = v.gearState.currentGear;
    const float ratio = g < v.gearbox.nbRatios ? v.gearbox.ratios[g] * v.gearbox.finalRatio : 0.0f;
    v.engineState.rotationSpeed = std::clamp(std::fabs(speed / v.wheel[0].radius * ratio), 0.0f, v.engine.maxOmega);
}

void PxCar::step(float dt, const PxCarIn &in, const PxCarGround &ground, PxCarOut *out) {
    if (!impl_) return;
    Impl &v = *impl_;
    v.actor.rigidBody->setActorFlag(PxActorFlag::eDISABLE_GRAVITY, true);
    v.ground = &ground;
    v.engine.peakTorque = v.baseTorque * std::max(0.1f, in.torqueMul);
    v.engine.maxOmega = v.baseMaxOmega * std::max(0.5f, in.topMul);
    v.cmd.throttle = std::clamp(in.throttle, 0.0f, 1.0f) * (in.dir < 0 ? v.reverseThrottle : 1.0f);
    v.cmd.brakes[0] = std::clamp(in.brake, 0.0f, 1.0f);
    v.cmd.brakes[1] = std::clamp(in.handbrake, 0.0f, 1.0f);
    v.cmd.nbBrakes = 2;
    v.cmd.steer = v.steerResp.maxResponse > 0.0f ? std::clamp(in.steer / v.steerResp.maxResponse, -1.0f, 1.0f) : 0.0f;
    v.trans.clutch = 0.0f;
    v.trans.targetGear = in.dir < 0 ? 0u : PxU32(PxVehicleEngineDriveTransmissionCommandState::eAUTOMATIC_GEAR);
    v.seq.update(dt, v.ctx);
    v.ground = nullptr;
    if (out) {
        *out = PxCarOut();
        for (int i = 0; i < 4; ++i) {
            out->on[i] = v.roadGeom[i].hitState && PxVehicleIsWheelOnGround(v.suspState[i]);
            out->jounce[i] = v.suspState[i].jounce;
            out->slipLong[i] = v.tireSlip[i].slips[PxVehicleTireDirectionModes::eLONGITUDINAL];
            out->slipLat[i] = v.tireSlip[i].slips[PxVehicleTireDirectionModes::eLATERAL];
            out->nOn += out->on[i] ? 1 : 0;
        }
        out->gear = int(v.gearState.currentGear);
        out->engineOmega = v.engineState.rotationSpeed;
    }
}

}  // namespace v2

#else   // no PhysX: nothing drives it (carRbWanted is false without physics)

namespace v2 {
PxCar::~PxCar() {}
bool PxCar::start(physx::PxPhysics &, physx::PxRigidDynamic &, const PxCarSpec &) { return false; }
void PxCar::stop() {}
void PxCar::idle() {}
void PxCar::wheelsTo(float) {}
void PxCar::step(float, const PxCarIn &, const PxCarGround &, PxCarOut *) {}
}  // namespace v2

#endif
