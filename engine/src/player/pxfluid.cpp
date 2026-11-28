// ---------------------------------------------------------------------------
// pxfluid.cpp -- PhysX 5's PBD particle fluid, for the splashes. See player/pxfluid.h first.
//
// The set-up is PhysX's own SnippetPBF's (external/physx/physx/snippets/snippetpbf): a GPU scene (GPU dynamics, GPU
// broadphase, TGS), one PxPBDParticleSystem, one water PxPBDMaterial (its viscosity, surface tension, cohesion and
// vorticity as the snippet's water), the offsets from the particle spacing as the snippet derives them. The particles
// live in one PxParticleBuffer of kMax; the live ones are its first n, and the host keeps a copy of them (positions,
// velocities, birth times) in the same order -- the buffer is compacted from the host when some go back into a lake.
// ---------------------------------------------------------------------------
#include "player/pxfluid.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "core/physrules.h"
#include "world/world.h"

#if V2_HAS_PHYSX_GPU
#include <PxPhysicsAPI.h>
#include <extensions/PxCudaHelpersExt.h>
#include <gpu/PxGpu.h>
#endif

namespace v2 {

#if V2_HAS_PHYSX_GPU
using namespace physx;

struct PxFluid::Impl {
    PxPhysics *sdk = nullptr;
    PxCudaContextManager *cuda = nullptr;
    PxDefaultCpuDispatcher *dispatcher = nullptr;
    PxScene *scene = nullptr;
    PxMaterial *rigidMat = nullptr;
    PxPBDMaterial *water = nullptr;
    PxPBDParticleSystem *system = nullptr;
    PxParticleBuffer *buffer = nullptr;
    PxRigidStatic *ground = nullptr;
    PxVec4 *hostPos = nullptr, *hostVel = nullptr;   // pinned, kMax each
    PxU32 phase = 0;
    float invMass = 1.0f;
};

bool PxFluid::init(PxPhysics *sdk, PxFoundation *foundation) {
    if (const char *e = std::getenv("V2_FLUID"); e && e[0] == '0') {
        status_ = "off (V2_FLUID=0)";
        return false;
    }
    if (!sdk || !foundation) {
        status_ = "no PhysX";
        return false;
    }
    impl_ = new Impl();
    Impl &m = *impl_;
    m.sdk = sdk;
    PxCudaContextManagerDesc cd;
    m.cuda = PxCreateCudaContextManager(*foundation, cd, nullptr);
    if (!m.cuda || !m.cuda->contextIsValid()) {
        status_ = "no CUDA device -- PhysX fluids run on NVIDIA GPUs only";
        shutdown();
        return false;
    }
    PxSceneDesc sd(sdk->getTolerancesScale());
    sd.gravity = PxVec3(0.0f, -kGravity, 0.0f);   // the one gravity (core/physrules.h)
    m.dispatcher = PxDefaultCpuDispatcherCreate(1);
    sd.cpuDispatcher = m.dispatcher;
    sd.filterShader = PxDefaultSimulationFilterShader;
    sd.cudaContextManager = m.cuda;
    sd.staticStructure = PxPruningStructureType::eDYNAMIC_AABB_TREE;
    sd.flags |= PxSceneFlag::eENABLE_PCM;
    sd.flags |= PxSceneFlag::eENABLE_GPU_DYNAMICS;
    sd.broadPhaseType = PxBroadPhaseType::eGPU;
    sd.solverType = PxSolverType::eTGS;
    m.scene = sdk->createScene(sd);
    if (!m.scene) {
        status_ = "the GPU scene would not come up";
        shutdown();
        return false;
    }
    m.rigidMat = sdk->createMaterial(0.5f, 0.5f, 0.0f);
    // WATER, as SnippetPBF has it: friction, damping, adhesion, viscosity, vorticity confinement, surface tension,
    // cohesion, lift, drag
    m.water = sdk->createPBDMaterial(0.05f, 0.05f, 0.0f, 0.001f, 0.5f, 0.005f, 0.01f, 0.0f, 0.0f);
    m.water->setViscosity(0.001f);
    m.water->setSurfaceTension(0.00704f);
    m.water->setCohesion(0.0704f);
    m.water->setVorticityConfinement(10.0f);
    m.system = sdk->createPBDParticleSystem(*m.cuda, 96);
    if (!m.system) {
        status_ = "createPBDParticleSystem failed";
        shutdown();
        return false;
    }
    const float restOffset = 0.5f * kSpacing / 0.6f;
    const float fluidRest = restOffset * 0.6f;
    m.system->setRestOffset(restOffset);
    m.system->setContactOffset(restOffset + 0.01f);
    m.system->setParticleContactOffset(fluidRest / 0.6f);
    m.system->setSolidRestOffset(restOffset);
    m.system->setFluidRestOffset(fluidRest);
    m.system->setParticleFlag(PxParticleFlag::eENABLE_SPECULATIVE_CCD, false);
    m.system->setMaxLinearVelocity(restOffset * 100.0f);
    m.scene->addActor(*m.system);
    m.phase = m.system->createPhase(m.water, PxParticlePhaseFlags(PxParticlePhaseFlag::eParticlePhaseFluid |
                                                                 PxParticlePhaseFlag::eParticlePhaseSelfCollide));
    // a particle's mass: water's density over the sphere its spacing gives it (the snippet's)
    m.invMass = 1.0f / (1000.0f * 1.333f * 3.14159f * kSpacing * kSpacing * kSpacing);
    m.buffer = sdk->createParticleBuffer(PxU32(kMax), m.cuda);
    if (!m.buffer) {
        status_ = "createParticleBuffer failed";
        shutdown();
        return false;
    }
    m.hostPos = PX_EXT_PINNED_MEMORY_ALLOC(PxVec4, *m.cuda, PxU64(kMax));
    m.hostVel = PX_EXT_PINNED_MEMORY_ALLOC(PxVec4, *m.cuda, PxU64(kMax));
    {
        // every slot wears the water's phase, once
        PxU32 *ph = PX_EXT_PINNED_MEMORY_ALLOC(PxU32, *m.cuda, PxU64(kMax));
        for (int i = 0; i < kMax; ++i) ph[i] = m.phase;
        PxScopedCudaLock lock(*m.cuda);
        Ext::PxCudaHelpersExt::copyHToD(*m.cuda, m.buffer->getPhases(), ph, PxU64(kMax));
        PX_EXT_PINNED_MEMORY_FREE(*m.cuda, ph);
    }
    m.buffer->setNbActiveParticles(0);
    m.buffer->raiseFlags(PxParticleBufferFlag::eUPDATE_PHASE);
    m.system->addParticleBuffer(m.buffer);
    ready_ = true;
    char b[160];
    std::snprintf(b, sizeof(b), "PBD fluid on %s, %d particles of %.0f cm", m.cuda->getDeviceName(), kMax, kSpacing * 100.0f);
    status_ = b;
    return true;
}

void PxFluid::syncGround(PxRigidStatic *ground, int version) {
    if (!ready_ || version == groundVer_) return;
    Impl &m = *impl_;
    groundVer_ = version;
    if (m.ground) {
        m.scene->removeActor(*m.ground);
        m.ground->release();
        m.ground = nullptr;
    }
    if (!ground) return;
    // THE SAME GROUND: a static at the patch's pose wearing the patch's own heightfield (shared, refcounted by PhysX)
    m.ground = m.sdk->createRigidStatic(ground->getGlobalPose());
    PxShape *shapes[4] = {};
    const PxU32 n = ground->getShapes(shapes, 4);
    for (PxU32 i = 0; i < n; ++i)
        if (shapes[i]) PxRigidActorExt::createExclusiveShape(*m.ground, shapes[i]->getGeometry(), *m.rigidMat);
    m.scene->addActor(*m.ground);
}

int PxFluid::splash(const Vec3 &at, float energy, double nowS) {
    if (!ready_) return 0;
    Impl &m = *impl_;
    energy = std::clamp(energy, 0.0f, 1.0f);
    const int n0 = int(pos_.size());
    std::vector<Vec3> np, nv;
    // THE TWO SHAPES A DROP INTO WATER THROWS (the starting state only -- from here on it is the solver's):
    // the CROWN, a ring of water sheeted up and out round the hole, and the JET (the Worthington jet) up the middle
    // where the cavity closes. Packed at the particle spacing, so the solver starts from rest density, not a squeeze.
    const float s = kSpacing;
    const float y0 = at.y + 0.6f * s;
    const float jetR = 0.12f + 0.18f * energy, jetV = 2.2f + 3.8f * energy;
    const int jetLayers = 2 + int(5.0f * energy);
    for (int l = 0; l < jetLayers; ++l)
        for (float x = -jetR; x <= jetR + 1e-4f; x += s)
            for (float z = -jetR; z <= jetR + 1e-4f; z += s) {
                if (x * x + z * z > jetR * jetR) continue;
                np.push_back(Vec3(at.x + x, y0 + float(l) * s, at.z + z));
                const float up = jetV * (0.75f + 0.25f * float(l) / float(std::max(1, jetLayers - 1))) * (0.92f + 0.16f * rnd());
                nv.push_back(Vec3(x * 1.5f, up, z * 1.5f));
            }
    const float crownR = jetR + 0.25f + 0.45f * energy, crownOut = 0.7f + 1.4f * energy, crownUp = 1.2f + 2.4f * energy;
    const int crownLayers = 1 + int(2.0f * energy);
    const int around = std::max(8, int(2.0f * 3.14159f * crownR / s));
    for (int l = 0; l < crownLayers; ++l)
        for (int k = 0; k < around; ++k) {
            const float a = 2.0f * 3.14159f * (float(k) + 0.5f * float(l & 1)) / float(around);
            const float c = std::cos(a), sn = std::sin(a);
            np.push_back(Vec3(at.x + c * crownR, y0 + float(l) * s, at.z + sn * crownR));
            const float j = 0.85f + 0.3f * rnd();
            nv.push_back(Vec3(c * crownOut * j, crownUp * j * (1.0f + 0.15f * float(l)), sn * crownOut * j));
        }
    const int k = std::min(int(np.size()), kMax - n0 - int(pendPos_.size()));
    if (k <= 0) return 0;
    pendPos_.insert(pendPos_.end(), np.begin(), np.begin() + k);
    pendVel_.insert(pendVel_.end(), nv.begin(), nv.begin() + k);
    pendBorn_.insert(pendBorn_.end(), size_t(k), nowS);
    (void)m;
    return k;
}

void PxFluid::applyPending() {
    Impl &m = *impl_;
    const int n0 = int(pos_.size()), k = std::min(int(pendPos_.size()), kMax - n0);
    if (k > 0) {
        for (int i = 0; i < k; ++i) {
            const Vec3 &p = pendPos_[size_t(i)], &v = pendVel_[size_t(i)];
            m.hostPos[n0 + i] = PxVec4(p.x, p.y, p.z, m.invMass);
            m.hostVel[n0 + i] = PxVec4(v.x, v.y, v.z, 0.0f);
            pos_.push_back(p), vel_.push_back(v), born_.push_back(pendBorn_[size_t(i)]);
        }
        {
            PxScopedCudaLock lock(*m.cuda);
            Ext::PxCudaHelpersExt::copyHToD(*m.cuda, m.buffer->getPositionInvMasses() + n0, m.hostPos + n0, PxU64(k));
            Ext::PxCudaHelpersExt::copyHToD(*m.cuda, m.buffer->getVelocities() + n0, m.hostVel + n0, PxU64(k));
        }
        m.buffer->setNbActiveParticles(PxU32(n0 + k));
        m.buffer->raiseFlags(PxParticleBufferFlag::eUPDATE_POSITION);
        m.buffer->raiseFlags(PxParticleBufferFlag::eUPDATE_VELOCITY);
    }
    pendPos_.clear(), pendVel_.clear(), pendBorn_.clear();
}

void PxFluid::step(float dt, double nowS, const std::function<float(float, float)> &surfaceAt) {
    if (!ready_) return;
    Impl &m = *impl_;
    const auto t0 = std::chrono::steady_clock::now();
    if (running_) {
        if (!m.scene->fetchResults(false)) return;   // (the GPU is still on it: last frame's positions stand)
        running_ = false;
        const int n = int(pos_.size());
        if (n > 0) {
            PxScopedCudaLock lock(*m.cuda);
            Ext::PxCudaHelpersExt::copyDToH(*m.cuda, m.hostPos, m.buffer->getPositionInvMasses(), PxU64(n));
            Ext::PxCudaHelpersExt::copyDToH(*m.cuda, m.hostVel, m.buffer->getVelocities(), PxU64(n));
        }
        // BACK INTO THE LAKE: a particle on its way down that has come through a water surface has rejoined it; one that
        // has lived kLifeS (on dry ground, a puddle soaking in) or fallen off the world goes too
        int w = 0;
        for (int i = 0; i < n; ++i) {
            const PxVec4 p = m.hostPos[i], v = m.hostVel[i];
            const double age = nowS - born_[size_t(i)];
            bool gone = age > double(kLifeS) || !std::isfinite(p.x + p.y + p.z) || p.y < -2000.0f;
            if (!gone && age > 0.15 && v.y < 0.0f) {
                const float sy = surfaceAt(p.x, p.z);
                gone = std::isfinite(sy) && p.y < sy;
            }
            if (gone) continue;
            m.hostPos[w] = p, m.hostVel[w] = v;
            pos_[size_t(w)] = Vec3(p.x, p.y, p.z), vel_[size_t(w)] = Vec3(v.x, v.y, v.z), born_[size_t(w)] = born_[size_t(i)];
            ++w;
        }
        if (w != n) {
            pos_.resize(size_t(w)), vel_.resize(size_t(w)), born_.resize(size_t(w));
            if (w > 0) {
                PxScopedCudaLock lock(*m.cuda);
                Ext::PxCudaHelpersExt::copyHToD(*m.cuda, m.buffer->getPositionInvMasses(), m.hostPos, PxU64(w));
                Ext::PxCudaHelpersExt::copyHToD(*m.cuda, m.buffer->getVelocities(), m.hostVel, PxU64(w));
            }
            m.buffer->setNbActiveParticles(PxU32(w));
            m.buffer->raiseFlags(PxParticleBufferFlag::eUPDATE_POSITION);
            m.buffer->raiseFlags(PxParticleBufferFlag::eUPDATE_VELOCITY);
        }
    }
    if (!pendPos_.empty()) applyPending();
    if (!pos_.empty()) {
        m.scene->simulate(std::clamp(dt, 1.0f / 240.0f, 1.0f / 40.0f));
        running_ = true;
    }
    stepMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void PxFluid::shutdown() {
    if (!impl_) return;
    Impl &m = *impl_;
    if (running_ && m.scene) m.scene->fetchResults(true), running_ = false;   // (never release under a running step)
    if (m.cuda) {
        if (m.hostPos) PX_EXT_PINNED_MEMORY_FREE(*m.cuda, m.hostPos);
        if (m.hostVel) PX_EXT_PINNED_MEMORY_FREE(*m.cuda, m.hostVel);
    }
    if (m.system && m.buffer) m.system->removeParticleBuffer(m.buffer);
    if (m.buffer) m.buffer->release();
    if (m.scene) m.scene->release();   // (the system, the ground: released with it)
    if (m.water) m.water->release();
    if (m.rigidMat) m.rigidMat->release();
    if (m.dispatcher) m.dispatcher->release();
    if (m.cuda) m.cuda->release();
    delete impl_;
    impl_ = nullptr;
    ready_ = false;
    pos_.clear(), vel_.clear(), born_.clear(), pendPos_.clear(), pendVel_.clear(), pendBorn_.clear();
}

#else   // ---- no GPU PhysX in this build: no fluid ----------------------------------------------------------------------

struct PxFluid::Impl {};
bool PxFluid::init(physx::PxPhysics *, physx::PxFoundation *) {
    status_ = "this build has no GPU PhysX (build_physx_gpu.bat)";
    return false;
}
void PxFluid::syncGround(physx::PxRigidStatic *, int) {}
int PxFluid::splash(const Vec3 &, float, double) { return 0; }
void PxFluid::step(float, double, const std::function<float(float, float)> &) {}
void PxFluid::applyPending() {}
void PxFluid::shutdown() {}

#endif

// DRAWN: one pale voxel a particle, its centre on the particle; the slots it drew last time and not now are hidden
void PxFluid::publish(World &world, int model) const {
    static int shown = 0;
    const int n = std::min(int(pos_.size()), kFluidSlots);
    constexpr float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const float h = 0.5f * VOXEL_M;
    for (int i = 0; i < n; ++i) {
        const Vec3 &p = pos_[size_t(i)];
        const float spin[4] = {p.x, p.y, p.z, 0.0f};
        world.setFlyerInstance(kFluidSlot0 + i, model, kI, p.x - h, p.y - h, p.z - h, nullptr, model >= 0, spin);
    }
    for (int i = n; i < shown; ++i) world.setFlyerInstance(kFluidSlot0 + i, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
    shown = n;
}

}  // namespace v2
