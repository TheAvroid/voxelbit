// =====================================================================================================================
// THE CAR ON NVIDIA'S VEHICLE SDK (user 2026-11-20: "can you find a library for car physics and handling we can use" ->
// "switch the car to physX vehcile SDK"): PhysX 5's Vehicle2 (physx/include/vehicle, PhysXVehicle_static_64 -- BSD-3, the
// PhysX licence already in license.txt) drives the car's own rigid body (carRb_, the same box in the same scene that meets
// the trees, the boulders and the houses): an engine with a torque curve, a clutch, a five-speed automatic gearbox, a
// four-wheel-drive differential, Ackermann steering, springs and dampers with anti-roll bars, and a tyre model whose grip
// falls off as it slides. Vehicle2 also applies gravity to the body itself (the actor's own is switched off while it drives).
//
// WHAT IT STANDS ON is OURS: the ground is not in the PhysX scene (carRbWindow -- 0.4 m floor boxes stopped the car dead),
// so the wheels do not ray-cast the scene. A road-geometry component of our own asks the game for the ground under each
// wheel (ForestApp::carGroundY -- the voxels, the road's surface, a bridge's deck) and hands Vehicle2 the plane there.
//
// Kept apart from app_car.cpp so the Vehicle SDK's headers stay out of the app's. Built only with PhysX (V2_HAS_PHYSX).
// =====================================================================================================================
#pragma once

#include <functional>

namespace physx {
class PxPhysics;
class PxRigidDynamic;
}

namespace v2 {

// The car, in its body's frame (metres from its centre of mass: x to the right, y up, z toward the BACK -- the nose is -z)
struct PxCarSpec {
    float hub[4][3] = {};          // each wheel's middle, the car standing on level ground
    bool front[4] = {};            // the steered pair
    float wheelR = 0.35f;
    float accel = 8.5f;            // m/s^2 from a standstill in first, full throttle
    float top = 42.0f;             // m/s flat out in top gear
    float reverseTop = 9.0f, reverseAccel = 4.0f;
    float brake = 16.0f;           // m/s^2 the brakes can give (the tyres' grip permitting)
    float mu = 1.0f;               // the road's friction under the tyres
    float steerMax = 0.55f;        // rad, the front wheels' full lock
    float gravity = 9.81f;
};

// One step's hands on it
struct PxCarIn {
    float throttle = 0.0f;         // 0..1
    float brake = 0.0f;            // 0..1, all four
    float handbrake = 0.0f;        // 0..1, the rear pair (locks them)
    float steer = 0.0f;            // rad, + to the LEFT (the game's c.steer)
    int dir = 1;                   // 1 drive (the automatic box), -1 reverse
    float torqueMul = 1.0f, topMul = 1.0f;   // the boost: x3 pull, x1.6 top
};

struct PxCarOut {
    bool on[4] = {};               // each wheel on the ground
    float jounce[4] = {};          // m its spring is in
    float slipLong[4] = {}, slipLat[4] = {};
    int nOn = 0;
    int gear = 0;                  // 0 reverse, 1 neutral, 2.. first..
    float engineOmega = 0.0f;      // rad/s
};

// The ground under (x, z) found downward from yFrom: its height (NaN: none)
using PxCarGround = std::function<float(float x, float z, float yFrom)>;

class PxCar {
  public:
    PxCar() = default;
    ~PxCar();
    PxCar(const PxCar &) = delete;
    PxCar &operator=(const PxCar &) = delete;

    // On `body` (dynamic, its centre of mass already placed -- Physics::tuneVehicle): false if the SDK refused the numbers
    bool start(physx::PxPhysics &sdk, physx::PxRigidDynamic &body, const PxCarSpec &spec);
    void stop();                   // (the body's own gravity back on)
    bool on() const { return impl_ != nullptr; }

    // ONE SOLVER STEP (Physics::preStep, before the scene's simulate): reads the body, runs the vehicle, writes its
    // velocities back for the solver to move it and meet what it meets
    void step(float dt, const PxCarIn &in, const PxCarGround &ground, PxCarOut *out);

    // Its wheels (and the engine with them) turning at `speed` m/s along the nose -- after the body was thrown to a speed
    // from outside (the boost's kick) or stopped (/reset), so the tyres do not fight the change
    void wheelsTo(float speed);
    // The body's own gravity on while the vehicle is not stepping it (an AI swapped in, a level open)
    void idle();

  private:
    struct Impl;
    Impl *impl_ = nullptr;
};

}  // namespace v2
