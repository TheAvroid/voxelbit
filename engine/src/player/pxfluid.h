#pragma once
// ---------------------------------------------------------------------------
// pxfluid.h -- PHYSX 5'S PARTICLE FLUID: A SPLASH AS REAL WATER.
//
// (user 2026-11-27 late: "restore the water. add physx 5 particle fluids" -> "also start on the particle fluids" ->
// "then show me a video of it".)
//
// The lakes stay as they are (the clip's water and WaveWorks' waves -- see render/waveworks.h). What this adds is the
// water that LEAVES them: where something comes down through a surface -- a chunk, a log, the player, a fish -- a
// column of water is thrown up as position-based-fluid particles (PxPBDParticleSystem, Macklin & Mueller's PBF: density
// constraints, surface tension, cohesion, vorticity) and from then on nothing about it is scripted: it rises, breaks
// into drops under its own surface tension, falls under the one gravity (core/physrules.h kGravity), runs off the
// ground patch the rest of the physics stands on (the same heightfield, shared -- Physics::groundActor), and where a
// particle comes back down through a lake's surface it has rejoined the lake and is taken out.
//
// GPU ONLY, AND ITS OWN SCENE. PhysX runs particle systems on CUDA alone (PhysXGpu_64.dll, built by
// build_physx_gpu.bat into external/physx-gpu); the main scene stays the CPU scene it has always been -- the player's
// controller, every felled tree, the car -- so nothing there changes. No CUDA device (an AMD card, a driver too old):
// no fluid, and the old spray (Particles::splash) is all there is.
//
// DRAWN as one 10 cm pale voxel a particle in the flyer band's kFluidSlots (world.h), kMaskCamOnly like the smoke trail.
//
// V2_FLUID=0: off. V2_FLUID_TEST="x z every_s": a splash there every so many seconds (the before/after takes).
// ---------------------------------------------------------------------------
#include <functional>
#include <string>
#include <vector>

#include <cstdint>

#include "core/vecmath.h"

namespace physx {
class PxPhysics;
class PxFoundation;
class PxRigidStatic;
}  // namespace physx

namespace v2 {

class World;

class PxFluid {
  public:
    static constexpr int kMax = 1024;            // particles alive at once (= kFluidSlots)
    static constexpr float kSpacing = 0.10f;     // a particle a voxel
    static constexpr float kStep = 1.0f / 60.0f;
    static constexpr float kLifeS = 8.0f;        // ...and never longer than this

    // the SDK and its foundation (Physics::sdk / foundation); false and status() says why when there is no fluid
    bool init(physx::PxPhysics *sdk, physx::PxFoundation *foundation);
    bool ready() const { return ready_; }
    const std::string &status() const { return status_; }

    // THE GROUND: the main scene's ground patch actor, copied in (its heightfield shared) whenever its version moves
    void syncGround(physx::PxRigidStatic *ground, int version);

    // A SPLASH: `at` on the water's surface, `energy` 0..1 (a chip ~0.15, the player ~0.5, a log ~1). Returns the particles made.
    int splash(const Vec3 &at, float energy, double nowS);

    // ONE FRAME: collects the step launched last frame if the GPU has finished it (else keeps the last positions), reads it
    // back, takes out what fell back into the water, puts in the waiting splashes, and launches the next step (dt, held to
    // 1/240..1/40 s).
    // surfaceAt(x, z) is the water's surface there, or NaN where there is none.
    void step(float dt, double nowS, const std::function<float(float, float)> &surfaceAt);
    // ...and draws it (model: a one-voxel flyer model -- Particles::tearModel)
    void publish(World &world, int model) const;

    int live() const { return int(pos_.size()); }
    double stepMs() const { return stepMs_; }
    void shutdown();
    ~PxFluid() { shutdown(); }

  private:
    struct Impl;
    Impl *impl_ = nullptr;
    bool ready_ = false;
    std::string status_ = "not initialised";
    std::vector<Vec3> pos_, vel_;   // the host's copy, after the last step
    std::vector<double> born_;
    // NEVER WAITED FOR (a 38 ms frame the first take, fetchResults(true) behind the path tracer on the same GPU): a step is
    // launched at the end of one frame and collected at the next if it is done (fetchResults(false)); a splash made while
    // one is in flight waits here and goes in between steps -- the buffer is never touched under a running simulate
    bool running_ = false;
    std::vector<Vec3> pendPos_, pendVel_;
    std::vector<double> pendBorn_;
    void applyPending();
    float acc_ = 0.0f;
    double stepMs_ = 0.0;
    int groundVer_ = -1;
    uint32_t seed_ = 0x9E3779B9u;
    float rnd() {
        seed_ ^= seed_ << 13, seed_ ^= seed_ >> 17, seed_ ^= seed_ << 5;
        return float(seed_ & 0xFFFFFFu) / float(0x1000000);
    }
};

}  // namespace v2
