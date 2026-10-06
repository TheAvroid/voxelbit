// ---------------------------------------------------------------------------
// nrcsdk.cpp -- the BODIES of NrcSdk's longer methods.
//
// Declared in render/nrcsdk.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "render/nrcsdk.h"

#if V2_HAS_NRCSDK   // the class only exists with the SDK -- see nrcsdk.h

namespace v2 {

bool NrcSdk::init(const Falcor::ref<Falcor::Device> &device) {
    device_ = device;

    // THE DLL IS SIGNATURE-CHECKED BEFORE IT IS TRUSTED. The SDK ships the
    // check for a reason: this is a binary blob that will be handed the
    // D3D12 device and a command list, and it loads CUDA behind us.
    const std::string dll =
        (Falcor::getRuntimeDirectory() / "NRC_D3D12.dll").string();
    const std::wstring wdll(dll.begin(), dll.end());
    if (!nrc::security::VerifySignature(wdll.c_str())) {
        status_ = "NRC_D3D12.dll failed its signature check";
        return false;
    }

    nrc::GlobalSettings gs;
    // LET THE SDK OWN ITS BUFFERS. The alternative is calling
    // GetBuffersAllocationInfo and creating eight resources by hand, and
    // the only thing it buys is placing them in our own heap -- which this
    // engine has no reason to want. GetBuffers() still hands back the
    // resources so the tracer can bind them.
    // THE APP OWNS THE BUFFERS, and this is not a preference.
    //
    // Left to itself the SDK allocates them and hands back bare
    // ID3D12Resource pointers -- which Falcor cannot bind, because a
    // ShaderVar takes a Falcor::Buffer and there is no way to wrap a
    // foreign resource in one. The tracer has to READ these buffers, so
    // they have to be Falcor's.
    //
    // So GetBuffersAllocationInfo tells us the shape, we create ordinary
    // Falcor structured buffers, and Configure is handed their native
    // pointers back. Falcor owns the lifetime and the binding; the SDK just
    // writes into them.
    gs.enableGPUMemoryAllocation = false;
    // ON, because some of the debug resolve modes are backed by them and
    // silently draw black without -- DirectCacheView, which is the SDK's
    // own recommended correctness check, is one of them.
    gs.enableDebugBuffers = true;
    // Falcor keeps a small number of frames in flight; the SDK only uses
    // this to size its own ring of staging allocations, so the conservative
    // default is left alone.
    gs.maxNumFramesInFlight = 4;
    gs.loggerFn = &NrcSdk::logThunk;

    logSink_ = this;
    nrc::Status st = nrc::d3d12::Initialize(gs);
    if (st != nrc::Status::OK) {
        status_ = "Initialize failed: " + statusName(st) + lastLog();
        return false;
    }
    initialised_ = true;

    // ID3D12Device5, which is what the SDK signs for, reached the same way
    // clusters.h reaches NVAPI: Falcor hands out the plain ID3D12Device and
    // QueryInterface is the version that can say no.
    ID3D12Device *d3d = device_->getNativeHandle().as<ID3D12Device *>();
    if (!d3d) {
        status_ = "no native ID3D12Device (is this the Vulkan backend?)";
        return false;
    }
    ID3D12Device5 *dev5 = nullptr;
    if (FAILED(d3d->QueryInterface(IID_PPV_ARGS(&dev5))) || !dev5) {
        status_ = "device is not an ID3D12Device5";
        return false;
    }

    st = nrc::d3d12::Context::Create(dev5, ctx_);
    dev5->Release();
    if (st != nrc::Status::OK || !ctx_) {
        status_ = "Context::Create failed: " + statusName(st) + lastLog();
        return false;
    }

    ready_ = true;
    status_ = "RTXGI " + std::to_string(NRC_VERSION_MAJOR) + "." +
              std::to_string(NRC_VERSION_MINOR) + " on tensor cores";
    return true;
}

bool NrcSdk::configure(uint32_t w, uint32_t h, const Vec3 &cameraPos, uint32_t maxPathVertices) {
    if (!ready_) return false;

    const float snap = kNrcSdkBoundsMargin;
    const float cx = std::floor(cameraPos.x / snap) * snap;
    const float cz = std::floor(cameraPos.z / snap) * snap;

    nrc::ContextSettings cs;
    // FALSE, because v2 hands the cache radiance and not irradiance --
    // learnIrradiance wants albedo demodulation applied first and the
    // tracer's demodulate pass runs after this, not before.
    cs.learnIrradiance = false;
    // TRUE, because the point of the cache here is early path termination:
    // a path that stops at a cached vertex has to be given everything that
    // leaves it, direct light included, or the wood loses its sun.
    cs.includeDirectLighting = true;
    cs.sceneBoundsMin = {cx - snap, kNrcSdkWorldFloor, cz - snap};
    cs.sceneBoundsMax = {cx + snap, kNrcSdkWorldCeil, cz + snap};
    // A voxel is 10 cm and nothing in this world is smaller, so asking the
    // cache to resolve below that is spending its resolution on detail the
    // geometry does not have.
    cs.smallestResolvableFeatureSize = 0.1f;
    cs.frameDimensions = {w, h};
    cs.samplesPerPixel = 1;
    cs.maxPathVertices = maxPathVertices;
    cs.trainingDimensions =
        nrc::ComputeIdealTrainingDimensions({w, h}, kTrainingIterations, 0.0f);

    if (cs == applied_ && configured_) return true;

    std::printf("  nrc dims frame %ux%u  training %ux%u  spp %u  maxVerts %u\n",
                cs.frameDimensions.x, cs.frameDimensions.y,
                cs.trainingDimensions.x, cs.trainingDimensions.y,
                cs.samplesPerPixel, cs.maxPathVertices);
    if (!allocateBuffers(cs)) return false;

    const nrc::Status st = ctx_->Configure(cs, &native_);
    if (st != nrc::Status::OK) {
        status_ = "Configure failed: " + statusName(st) + lastLog();
        ready_ = false;
        return false;
    }
    applied_ = cs;
    configured_ = true;
    trainW_ = cs.trainingDimensions.x;
    trainH_ = cs.trainingDimensions.y;
    return true;
}

bool NrcSdk::beginFrame(Falcor::RenderContext *rc, float) {
    if (!configured()) return false;
    ID3D12GraphicsCommandList4 *cmd = cmdList(rc);
    if (!cmd) return false;

    nrc::FrameSettings fs;
    // THE SCALE THE NETWORK LEARNS IN. The library rescales radiance into a
    // friendly range by this before fitting, so a value far from what the
    // renderer actually produces trains the network on targets it cannot
    // represent. This wood's sun is a five-figure radiance, so 1.0 -- the
    // SDK's default -- is not obviously right and is worth sweeping.
    fs.maxExpectedAverageRadianceValue = maxRadiance;
    fs.usedTrainingDimensions = {trainW_, trainH_};
    fs.numTrainingIterations = kTrainingIterations;
    fs.trainTheCache = training;
    fs.learningRate = learningRate;
    // The tracer adds the cache's answer into its own accumulation, so the
    // SDK's resolve must ADD rather than replace -- the other modes are the
    // debug visualisations.
    // Global enum, not nrc::-scoped -- it lives in NrcStructures.h, which is
    // the header the SHADER side shares.
    // DEBUG MODES OVERWRITE THE OUTPUT rather than adding to it, which is
    // what makes them worth having: DirectCacheView is the SDK's own
    // recommended check that an integration is correct, and it shows what
    // the network has actually learnt with nothing of ours on top.
    fs.resolveMode = (debugMode > 0)
                         ? NrcResolveMode(debugMode)
                         : NrcResolveMode::AddQueryResultToOutput;

    const nrc::Status st = ctx_->BeginFrame(cmd, fs);
    cmd->Release();
    return st == nrc::Status::OK;
}

bool NrcSdk::allocateBuffers(const nrc::ContextSettings &cs) {
    nrc::BuffersAllocationInfo info{};
    if (nrc::d3d12::Context::GetBuffersAllocationInfo(cs, info) != nrc::Status::OK) {
        status_ = "GetBuffersAllocationInfo failed" + lastLog();
        return false;
    }

    using Falcor::ResourceBindFlags;
    for (int i = 0; i < (int)nrc::BufferIdx::Count; ++i) {
        const nrc::AllocationInfo &ai = info.allocationInfo[i];
        owned_[i] = nullptr;
        native_.buffers[i].resource = nullptr;
        native_.buffers[i].allocatedSize = 0;
        if (ai.elementCount == 0 || ai.elementSize == 0) continue;

        // ShaderResource as well as UnorderedAccess: the tracer writes
        // records, and the resolve reads them back.
        auto flags = ResourceBindFlags::ShaderResource;
        if (ai.allowUAV) flags |= ResourceBindFlags::UnorderedAccess;

        owned_[i] = device_->createStructuredBuffer(
            uint32_t(ai.elementSize), uint32_t(ai.elementCount), flags,
            Falcor::MemoryType::DeviceLocal, nullptr, false);
        if (!owned_[i]) {
            status_ = std::string("could not allocate ") +
                      (ai.debugName ? ai.debugName : "an NRC buffer");
            return false;
        }
        owned_[i]->setName(std::string("v2::nrcsdk::") +
                           (ai.debugName ? ai.debugName : std::to_string(i)));
        native_.buffers[i].resource =
            owned_[i]->getNativeHandle().as<ID3D12Resource *>();
        native_.buffers[i].allocatedSize = ai.elementCount * ai.elementSize;
        // Printed once per configure. The element sizes are what a custom
        // resolve pass has to declare its buffers as, and guessing them is
        // a silently wrong read rather than an error.
        std::printf("  nrc buf  %-24s %7zu x %3zu bytes\n",
                    ai.debugName ? ai.debugName : "?", ai.elementCount,
                    ai.elementSize);
    }
    std::fflush(stdout);
    return true;
}

}  // namespace v2

#endif  // V2_HAS_NRCSDK
