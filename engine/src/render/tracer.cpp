// ---------------------------------------------------------------------------
// tracer.cpp -- the BODIES of Tracer's longer methods.
//
// Declared in render/tracer.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "render/tracer.h"
#include "world/clipground.h"
#include "world/place.h"

#include <algorithm>

// TEMP (2026-12-01, the canyon's black sand: is it the secondary rays' ground mesh?) -- 1: every ray on the columns; the live
// watcher's `meshoff 1|0` (app_sun.cpp) sets it
int gV2MeshOffDbg = 0;
namespace v2 {
extern uint32_t gWaterExtraBits;   // (ui/app_gui.cpp -- the underwater pass's [L] switches)
extern uint32_t gBlockyCloudOff;   // (ui/app_gui.cpp -- [L]'s clouds page: the switches that are OFF, BlockyClouds.slang's BC_OFF_*)  (2026-12-07)
constexpr uint32_t gWaterExtraMask = 0x1FE000u;   // (bits 13..20)
// THE BUILD HOLOGRAM AS A WIRE OUTLINE (user 2026-11-29 -- /bench's hovered hammer or blueprint, player/app_mapedit.cpp):
// set, buildAlpha goes over negative and the shader draws the volume's outer edges as thin white lines (buildOutline)
bool gBuildOutline = false;

// THE BLOCKY CLOUDS' MAP (shaders/BlockyClouds.slang -- test.bat): 512 x 512 cells, each cloud (255) or clear (0), wrapping.
// Our own, not Complementary's map: smooth value noise (a lattice point every 3.2 cells, 160 across -- so it wraps) x 0.7
// + white noise x 0.3, cut so 11.24% of the cells are cloud -- fitted to the bitclient sky's numbers (its cover, and a
// cloud cell's neighbour a cloud 37% / two over 22% / three 17%: clumps of a few cells, mostly lone squares)
bool Tracer::blockyAllowed() {
    static const bool on = [] { const char *e = std::getenv("V2_BLOCKY_CLOUDS"); return e && std::atoi(e) != 0; }();
    return on;
}
namespace {
std::vector<uint8_t> makeBlockyMap() {
    constexpr int N = 512, L = 160;
    auto hash = [](uint32_t x) {   // (splitmix32-style: one 0..1 value per integer)
        x += 0x9E3779B9u; x = (x ^ (x >> 16)) * 0x85EBCA6Bu; x = (x ^ (x >> 13)) * 0xC2B2AE35u; x ^= x >> 16;
        return float(x >> 8) * (1.0f / 16777216.0f);
    };
    std::vector<float> lat(L * L), v(N * N);
    for (int i = 0; i < L * L; ++i) lat[i] = hash(uint32_t(i) * 2u + 7919u);
    const float sc = float(L) / float(N);
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) {
            const float fx = (float(x) + 0.5f) * sc, fz = (float(z) + 0.5f) * sc;
            const int x0 = int(std::floor(fx)), z0 = int(std::floor(fz));
            float tx = fx - float(x0), tz = fz - float(z0);
            tx = tx * tx * (3.0f - 2.0f * tx);
            tz = tz * tz * (3.0f - 2.0f * tz);
            auto g = [&](int i, int j) { return lat[((j % L + L) % L) * L + ((i % L + L) % L)]; };
            const float a = g(x0, z0) + (g(x0 + 1, z0) - g(x0, z0)) * tx;
            const float b = g(x0, z0 + 1) + (g(x0 + 1, z0 + 1) - g(x0, z0 + 1)) * tx;
            v[z * N + x] = 0.7f * (a + (b - a) * tz) + 0.3f * hash(uint32_t(z * N + x) * 2u + 1000003u);
        }
    std::vector<float> sorted(v);
    const size_t k = size_t(double(N) * N * (1.0 - 0.1124));
    std::nth_element(sorted.begin(), sorted.begin() + k, sorted.end());
    const float cut = sorted[k];
    // TWO BYTES A CELL: cloud (255 / 0), and THE CLOUD'S HEIGHT (user 2026-12-06: "give the clouds more height variation
    // instead of being on the same y level" / "keep the shape of the clouds, just move the entire object up or down the y
    // axis"): each cloud -- the cells joined side or corner, wrapping -- one random height for all its cells, so the
    // whole object moves and its shape stays (BlockyClouds.slang bcLift)
    std::vector<uint8_t> out(N * N * 2, 0);
    for (int i = 0; i < N * N; ++i) out[i * 2] = v[i] > cut ? 255 : 0;
    std::vector<int> stack;
    std::vector<uint8_t> seen(N * N, 0);
    uint32_t id = 0;
    for (int s = 0; s < N * N; ++s) {
        if (!out[s * 2] || seen[s]) continue;
        const uint8_t lift = uint8_t(1.0f + 254.0f * hash(++id * 2654435761u + 17u));
        stack.assign(1, s);
        seen[s] = 1;
        while (!stack.empty()) {
            const int c = stack.back();
            stack.pop_back();
            out[c * 2 + 1] = lift;
            const int cx = c % N, cz = c / N;
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int n = ((cz + dz + N) % N) * N + (cx + dx + N) % N;
                    if (out[n * 2] && !seen[n]) seen[n] = 1, stack.push_back(n);
                }
        }
    }
    return out;
}
}   // namespace

void Tracer::init(const Falcor::ref<Falcor::Device> &device, World *world, bool coopVec,
              bool voxelKey, bool nrcVoxelFeatures) {
    device_ = device;
    blockyClouds = true;    // (THE BLOCKY CLOUDS at every start -- user 2026-12-07: "make the marshmellow clouds the default" (the blocky ones, as they are); was the Cumulus since 12-06. [J] / [L] flip them for the session)
    world_ = world;
    coopVec_ = coopVec;
    voxelKey_ = voxelKey;
    nrcVoxelFeatures_ = nrcVoxelFeatures;

    Falcor::DefineList defs;
    if (coopVec_) defs.add("V2_NRC", "1");
    // THE THIRD PLACE THE ENCODING IS SET, and the one that matters most:
    // this is the program that QUERIES the cache. gpu/nrc.h sets the same
    // define on the two training passes, and if these three ever disagree
    // the network is asked a different question from the one it was
    // taught, which looks like a cache that simply does not work.
    if (coopVec_ && nrcVoxelFeatures_) defs.add("V2_NRC_VOXEL_FEATURES", "1");
#if V2_HAS_SHARC
    // The camera pass READS the cache; the update pass WRITES it. They are
    // the same source file compiled twice, because the update has to shade
    // exactly the way the camera shades or the cache records a different
    // renderer -- see the note on sharcUpdateMain in Trace.cs.slang. The
    // SDK's own headers insist the two modes are separate compilations, so
    // this is also the only shape it allows.
    defs.add("V2_SHARC_QUERY", "1");
    // WHICH KEY THE CACHE IS FILED UNDER, and it has to be a define because
    // both halves of the cache -- the query in the camera pass and the
    // insert in the update pass -- must agree. Two programs, one answer.
    if (voxelKey_) defs.add("V2_SHARC_VOXEL_KEY", "1");
#endif
#if V2_HAS_NRCSDK
    // NVIDIA's cache compiles into the SAME tracer, as a third variant of
    // it. Only when it is actually on: the include pulls in the SDK's
    // headers and its buffer bindings, and a program carrying five
    // resources nothing fills is a dispatch-time validation failure.
    if (nrcSdkOn_) defs.add("V2_NRCSDK", "1");
#endif
    // THE VOXEL OCEAN'S CODE IS NOT IN THE PROGRAM UNTIL IT IS ON -- see
    // renderSample, which flips V2_OCEAN with kWFOcean
    defs.add("V2_OCEAN", "0");
    // THE SELF-TEST'S SWITCHES (voxelbit.exe --diagnose -- platform/main.cpp): V2_DIAG_OFF=<mask> takes parts of the
    // trace away (1 ground, 2 water, 4 objects, 8 shadows, 16 lamps -- TraceGround.slang), to find which one a GPU hangs
    // in. A number only; anything else is ignored.
    if (const char *e = std::getenv("V2_DIAG_OFF"); e && *e && std::strspn(e, "0123456789") == std::strlen(e))
        defs.add("V2_DIAG_OFF", e);
    // V2_WATER_CLOUDS=1 (water.bat only -- user 2026-11-28): the clouds in the water (Trace.cs gCloudRefl, CumulusComposite)
    if (const char *e = std::getenv("V2_WATER_CLOUDS"); e && std::atoi(e) != 0) defs.add("V2_WATER_CLOUDS", "1");
    // V2_GLACIAL_WATER=1: every water North Cascades' glacial jade-cyan, whatever the wave model (Trace.cs.slang -- water.bat's
    // pond, user 2026-11-28: "make the color of the water more cyan like north cascades")
    {
        const char *e = std::getenv("V2_GLACIAL_WATER");
        defs.add("V2_GLACIAL_WATER", e && std::atoi(e) != 0 ? "1" : "0");
    }
    // V2_REFL_TRACE=0 (a MEASURING switch, the 2026-11-28 optimisation pass): the water's mirror ray compiled out of the
    // camera pass -- what its inlined trace costs every pixel, water or not
    {
        // ...2, THE DEFAULT SINCE 2026-12-02 (user: "the fps drops hard when near water"): the mirror ray traced as a BOUNCE
        // (the ground mesh, not the camera's terrain march) -- measured at Gorge Lake it was ~10 of the 24.6 ms camera pass.
        // 1 = the old camera-grade mirror ray
        const char *e = std::getenv("V2_REFL_TRACE");
        defs.add("V2_REFL_TRACE", e ? (std::atoi(e) == 0 ? "0" : std::atoi(e) == 1 ? "1" : "2") : "2");
    }
    oceanCompiled_ = false;
    // ...NOR ReSTIR's RECORD OR THE DEMODULATED SPLIT (2026-10-11): both opt-in, both
    // carried through every bounce while off -- renderSample flips them
    defs.add("V2_TRACE_RESTIR", "0");
    defs.add("V2_TRACE_DEMOD", "0");
    defs.add("V2_TRACE_GI", "0");   // ...and the GI mode: the SHaRC query and the probe lookup
    restirCompiled_ = false;
    demodCompiled_ = false;
    giCompiled_ = 0;
    Falcor::ProgramDesc dt;
    dt.addShaderLibrary("v1/shaders/Trace.cs.slang").csEntry("main");
    if (coopVec_ && device_->getType() == Falcor::Device::Type::Vulkan)
        dt.addCompilerArguments({"-capability", "spvCooperativeVectorNV"});
    // NO VARS YET (2026-10-12): in this Falcor making a pass's vars COMPILES it (ParameterBlock
    // asks for the kernels), and renderSample's first frame flips the defines below to the
    // settings' values -- each flip made new vars, so a cold boot compiled the camera pass three
    // times (11.6 s here + 11.9 + 13.0 s on frame 1, only the last kept). renderSample makes
    // them once, after every define is set (syncTraceVars).
    trace_ = ComputePass::create(device_, dt, defs, false);
    // SER (V2_SER=1): the same camera pass as ray generation, re-sorted after each hit -- see serProg_. Only where
    // NVIDIA's reorder API is there (D3D12 + NVAPI; on a card without the hardware it runs, unsorted)
    {
        const char *e = std::getenv("V2_SER");
        const bool want = e && std::atoi(e) != 0;
        if (want && device_->getType() == Falcor::Device::Type::D3D12 &&
            device_->isFeatureSupported(Falcor::Device::SupportedFeatures::ShaderExecutionReorderingAPI)) {
            Falcor::ProgramDesc ds;
            ds.addShaderLibrary("v1/shaders/Trace.cs.slang");
            const auto rg = ds.addRayGen("serMain");
            ds.addCompilerArguments({"-Xdxc", "-enable-lifetime-markers"});   // (as Falcor's PathTracer does with SER)
            // (NVAPI's reorder, not DirectX's: this Slang writes dx::MaybeReorderThread for plain HLSL, which DXC 1.7 cannot
            //  compile -- the hlsl_nvapi capability makes it NvReorderThread through Falcor's NVAPI slot)
            ds.addCompilerArguments({"-capability", "hlsl_nvapi"});
            ds.setMaxPayloadSize(4);
            ds.setMaxAttributeSize(8);
            ds.setMaxTraceRecursionDepth(1);
            // (SHADER MODEL 6.7: at 6.9 -- what this driver reports -- Slang writes the reorder as DirectX's own
            //  dx::MaybeReorderThread, which the bundled DXC 1.7 does not know; below 6.9 it writes NVAPI's NvReorderThread)
            ds.setShaderModel(Falcor::ShaderModel::SM6_7);
            Falcor::DefineList sd = defs;
            sd.add("V2_SER", "1");
            sd.add("NV_HITOBJECT_USE_MACRO_API", "1");   // (nvHLSLExtns.h's branch that declares NvReorderThread for Slang)
            sd.add("V2_SER_DEPTH", std::getenv("V2_SER_DEPTH") ? std::getenv("V2_SER_DEPTH") : "1");   // (the first bounce re-sorted)
            serProg_ = Falcor::Program::create(device_, ds, sd);
            serTable_ = Falcor::RtBindingTable::create(0, 0, 0);
            serTable_->setRayGen(rg);
            std::printf("v2: SER on -- the camera pass as ray generation, re-sorted after each hit (%s)\n",
                        device_->isFeatureSupported(Falcor::Device::SupportedFeatures::RaytracingReordering)
                            ? "the card reorders" : "the API only: this card runs it unsorted");
        } else if (want) {
            std::printf("v2: SER asked for (V2_SER=1) but not available here -- the compute pass runs\n");
        }
    }

#if V2_HAS_SHARC
    Falcor::DefineList updDefs;
    if (coopVec_) updDefs.add("V2_NRC", "1");
    updDefs.add("V2_SHARC_UPDATE", "1");
    updDefs.add("V2_OCEAN", "0");
    if (voxelKey_) updDefs.add("V2_SHARC_VOXEL_KEY", "1");
    Falcor::ProgramDesc du;
    du.addShaderLibrary("v1/shaders/Trace.cs.slang").csEntry("sharcUpdateMain");
    if (coopVec_ && device_->getType() == Falcor::Device::Type::Vulkan)
        du.addCompilerArguments({"-capability", "spvCooperativeVectorNV"});
    sharcUpdate_ = ComputePass::create(device_, du, updDefs, false);   // vars: see trace_ above
#endif
#if V2_HAS_NRCSDK
    // THE UPDATE PASS, and it is a separate program for the reason the
    // SHaRC pair is: NRC_UPDATE and NRC_QUERY are compile-time on the
    // SDK's side, so the mode cannot be a uniform. It runs at the training
    // resolution rather than the frame's -- see nrcsdk.h.
    if (nrcSdkOn_) {
        Falcor::DefineList un = defs;
        un.add("V2_NRCSDK_UPDATE", "1");
        Falcor::ProgramDesc du2;
        du2.addShaderLibrary("v1/shaders/Trace.cs.slang").csEntry("main");
        nrcSdkUpdate_ = ComputePass::create(device_, du2, un, false);   // vars: see trace_ above
        // The custom resolve, which replaces nrc::Context::Resolve --
        // see the long note at the top of NrcSdkResolve.cs.slang for why
        // the built-in one cannot be used against an accumulating film.
        nrcSdkResolve_ = ComputePass::create(
            device_, "v1/shaders/NrcSdkResolve.cs.slang", "main", defs);
    }
#endif
    tonemap_ = ComputePass::create(device_, "v1/shaders/Tonemap.cs.slang", "main");
    // PHASE B, and the back half of PHASE D. Created unconditionally: they
    // are two small compute passes, and having them always present means the
    // demodulated route can be switched on from the settings menu without a
    // rebuild. Neither is DISPATCHED unless the route that needs it is on.
    demodulate_ = ComputePass::create(device_, "v1/shaders/Demodulate.cs.slang", "main");
    remodulate_ = ComputePass::create(device_, "v1/shaders/Remodulate.cs.slang", "main");

    // The probe placeholder and the sampler the irradiance lookup uses.
    // Made here rather than in ddgi.h because they are needed on the frames
    // -- and the backends -- where there is no Ddgi at all.
    //
    // BILINEAR AND CLAMPED, and both halves matter. The lookup leans on
    // hardware filtering to blend across the one-texel border each probe
    // carries, so point sampling would show the octahedral seam; and a
    // wrapping address mode would fetch the probe on the far side of the
    // atlas at every edge, which reads as light leaking out of nowhere.
    ddgiPlaceholder_ = device_->createTexture2D(1, 1, ResourceFormat::RGBA16Float, 1, 1,
                                                nullptr,
                                                Falcor::ResourceBindFlags::ShaderResource);
    ddgiPlaceholder_->setName("v2::ddgiPlaceholder");


    // -- the blue-noise mask ------------------------------------------
    //
    // GENERATED UNCONDITIONALLY, even with the sampler switched off. It is
    // 32 KB and 22 ms of void-and-cluster, and the alternative -- building
    // it the first time the toggle is used -- puts an allocation and a CPU
    // loop inside a frame, which is a hitch at the exact moment somebody is
    // looking for a difference in the picture.
    {
        const std::vector<float> mask = bluenoise::generateRG();
        blueNoiseTex_ = device_->createTexture2D(
            uint32_t(bluenoise::kDim), uint32_t(bluenoise::kDim), ResourceFormat::RG32Float, 1,
            1, mask.data(), Falcor::ResourceBindFlags::ShaderResource);
        blueNoiseTex_->setName("v2::blueNoise");
    }

    // Auto-exposure and bloom. Failing to come up is not fatal: post.h
    // reports it and both features stay off, which is exactly what they are
    // by default anyway.
    if (!post_.init(device_))
        std::fprintf(stderr, "v2: post: %s\n", post_.status().c_str());
    Falcor::Sampler::Desc sd;
    sd.setFilterMode(Falcor::TextureFilteringMode::Linear,
                     Falcor::TextureFilteringMode::Linear,
                     Falcor::TextureFilteringMode::Linear);
    sd.setAddressingMode(Falcor::TextureAddressingMode::Clamp,
                         Falcor::TextureAddressingMode::Clamp,
                         Falcor::TextureAddressingMode::Clamp);
    ddgiSampler_ = device_->createSampler(sd);

    // ── THE MOON.S FACE ────────────────────────────────────────────────
    //
    // The one image file this renderer loads. Everything else in the wood
    // is generated, so there is no texture pipeline to hang this on -- and
    // it does not need one: a photograph of the near side is a fixed,
    // tidally locked thing that will never want mips, streaming or variants.
    //
    // NOT sRGB. It goes into a linear radiance term, and letting the loader
    // apply a transfer curve here would double one that the tone map is
    // already going to apply.
    //
    // A MISSING FILE IS NOT FATAL. The tracer DECLARES this texture, so
    // something has to be bound -- a 1x1 white pixel leaves a plain white
    // moon rather than a failed dispatch.
    try {
        moonTex_ = Falcor::Texture::createFromFile(device_, moonPath, false, false);
    } catch (const std::exception &) {
        moonTex_ = nullptr;
    }
    if (!moonTex_) {
        const uint32_t white = 0xffffffffu;
        moonTex_ = device_->createTexture2D(1, 1, ResourceFormat::RGBA8Unorm, 1, 1, &white,
                                            Falcor::ResourceBindFlags::ShaderResource);
        moonTex_->setName("v2::moonFallback");
    }

    // The probe rays. Plain Slang on both backends -- it is only the SDK's
    // blend that is D3D12 -- so it is compiled unconditionally and simply
    // never dispatched where there is no volume to fill.
    probeTrace_ = ComputePass::create(device_, "v1/shaders/ProbeTrace.cs.slang", "main");
}

// THE SPLIT CHANNELS AND THE REMODULATED IMAGE, AT FULL SIZE ONLY WHILE THEY
// ARE USED (2026-10-06 VRAM census, user: "Any real waste we find gives memory
// back without changing anything you see"). The demodulated route is off by
// default (Ray Reconstruction demodulates for itself), and every store into
// these is behind gParams.demodulate -- but the seven targets were allocated
// at render and OUTPUT resolution regardless: 224 MB at 3820x1990 that no pass
// wrote or read. Off, each is one texel, which keeps the declared bindings
// valid; setDemodulate(true) makes them full size.
void Tracer::makeDemodTargets() {
    if (!device_ || w_ <= 0) return;
    const Falcor::ResourceBindFlags rw =
        Falcor::ResourceBindFlags::ShaderResource | Falcor::ResourceBindFlags::UnorderedAccess;
    const int rw0 = demod_ ? w_ : 1, rh0 = demod_ ? h_ : 1;
    const int ow0 = demod_ ? ow_ : 1, oh0 = demod_ ? oh_ : 1;
    auto tex = [&](ResourceFormat f, int width, int height, const char *name) {
        auto t = device_->createTexture2D(width, height, f, 1, 1, nullptr, rw);
        t->setName(name);
        return t;
    };
    diffRadiance_ = tex(ResourceFormat::RGBA16Float, rw0, rh0, "v2::diffRadiance");
    specRadiance_ = tex(ResourceFormat::RGBA16Float, rw0, rh0, "v2::specRadiance");
    emission_ = tex(ResourceFormat::RGBA32Float, rw0, rh0, "v2::emission");
    demodAlbedo_ = tex(ResourceFormat::RGBA16Float, rw0, rh0, "v2::demodAlbedo");
    demodDiff_ = tex(ResourceFormat::RGBA16Float, rw0, rh0, "v2::demodDiff");
    demodSpec_ = tex(ResourceFormat::RGBA16Float, rw0, rh0, "v2::demodSpec");
    // Where Remodulate writes. OUTPUT resolution, because on the Super
    // Resolution route the remultiply happens AFTER the upscale -- which is
    // the whole point of doing it last.
    remodOut_ = tex(ResourceFormat::RGBA32Float, ow0, oh0, "v2::remodOut");
    demodSized_ = demod_;
}

void Tracer::resize(int renderW, int renderH, int outW, int outH) {
    renderW = maxi(8, renderW);
    renderH = maxi(8, renderH);
    outW = maxi(8, outW);
    outH = maxi(8, outH);
    if (renderW == w_ && renderH == h_ && outW == ow_ && outH == oh_) return;
    w_ = renderW;
    h_ = renderH;
    aw_ = renderW;   // the whole film until setActiveSize says otherwise
    ah_ = renderH;
    ow_ = outW;
    oh_ = outH;

    const Falcor::ResourceBindFlags rw =
        Falcor::ResourceBindFlags::ShaderResource | Falcor::ResourceBindFlags::UnorderedAccess;
    auto tex = [&](ResourceFormat f, int width, int height, const char *name) {
        auto t = device_->createTexture2D(width, height, f, 1, 1, nullptr, rw);
        t->setName(name);
        return t;
    };

    accum_ = tex(ResourceFormat::RGBA32Float, w_, h_, "v2::accum");
    color_ = tex(ResourceFormat::RGBA32Float, w_, h_, "v2::color");

    // The guides. Half precision throughout rather than full: these are
    // hints to a network, not radiance, and halving the bandwidth of five
    // full-screen surfaces is worth more than precision nobody reads. Depth
    // is the exception -- it is compared between frames to decide what is a
    // disocclusion, and half floats run out of mantissa across a kilometre.
    guideAlbedo_ = tex(ResourceFormat::RGBA16Float, w_, h_, "v2::guideAlbedo");
    guideSpecular_ = tex(ResourceFormat::RGBA16Float, w_, h_, "v2::guideSpecular");
    guideNormRough_ = tex(ResourceFormat::RGBA16Float, w_, h_, "v2::guideNormRough");
    guideDepth_ = tex(ResourceFormat::R32Float, w_, h_, "v2::guideDepth");
    guideMotion_ = tex(ResourceFormat::RG16Float, w_, h_, "v2::guideMotion");
    // THE BUILD HOLOGRAM, as the camera sees it -- premultiplied colour and
    // coverage, written for every pixel by the trace and blended in by the
    // tone map. See setBuildHolo.
    holo_ = tex(ResourceFormat::RGBA16Float, w_, h_, "v2::holo");
    // THE E MENU'S GLASS ITEMS, at the size of the screen (user 2026-11-03: "the white squares ... a little fuzzy"):
    // traced per display pixel and read 1:1 by the tone map, never stretched up from the render size
    // (...1 x 1 UNTIL THE MENU OPENS since 2026-11-28, the optimisation pass: 60 MB at 3820x1990 held all game for a menu
    //  open a few seconds at a time -- renderSample sizes it when glassItems comes on, and gives it back ~10 s after)
    itemGlass_ = tex(ResourceFormat::RGBA16Float, 1, 1, "v2::itemGlass");
    // THE STARS' CLEAR SIGHT: 1 where the primary ray reached open night sky,
    // less under cloud and haze, 0 on anything solid -- written by the trace,
    // read by the tone map, which draws the stars at display resolution
    starVis_ = tex(ResourceFormat::R16Float, w_, h_, "v2::starVis");
    cloudRay_ = tex(ResourceFormat::RGBA32Float, w_, h_, "v2::cloudRay");   // (the Cumulus clouds' ray -- CumulusComposite)
    {   // (...and the water's reflection of them -- V2_WATER_CLOUDS, water.bat; off, one texel that nothing writes or reads)
        static const bool kWaterClouds = [] { const char *e = std::getenv("V2_WATER_CLOUDS"); return e && std::atoi(e) != 0; }();
        cloudRefl_ = kWaterClouds ? tex(ResourceFormat::RGBA32Float, w_, h_, "v2::cloudRefl") : tex(ResourceFormat::RGBA32Float, 1, 1, "v2::cloudRefl");
    }
    if (!buildVol_) {
        // nothing to show yet: one empty voxel keeps the binding valid
        const uint8_t empty = 0;
        buildVol_ = device_->createTexture3D(1, 1, 1, ResourceFormat::R8Uint, 1, &empty,
                                             Falcor::ResourceBindFlags::ShaderResource);
        buildVol_->setName("v2::buildVol");
    }

    // -- PHASE B: the split, and what the division makes of it ----------
    //
    // RGBA16F rather than 32, and that is a BANDWIDTH decision rather than
    // a precision one. These carry radiance with an albedo divided out, so
    // what survives is irradiance -- bounded by how much light reached the
    // point, not by the 10^5 the solar disk itself carries. gEmission is
    // the one channel that CAN hold the disk, so it alone keeps full float.
    //
    // Six extra surfaces touched per frame is the real cost of this phase,
    // and it is exactly why demodulation is not simply always on.
    makeDemodTargets();

    // What Ray Reconstruction writes: output resolution, still linear.
    dlssOut_ = tex(ResourceFormat::RGBA16Float, ow_, oh_, "v2::dlssOut");
    // Linear, post-curve. The swapchain is an sRGB target and applies the
    // transfer function itself on the blit; encoding it here as well would
    // apply the curve twice and wash the frame out.
    // HALF, NOT FULL, FLOAT (2026-10-06 VRAM census): this holds the TONE-MAPPED
    // image, 0..1 plus the flare's overshoot, bound for an 8-bit sRGB swapchain;
    // half's 11-bit mantissa is three bits more than the blit keeps. 119 -> 60 MB
    // at 3820x1990. The two PNG writers decode half (halfToFloat).
    display_ = tex(ResourceFormat::RGBA16Float, ow_, oh_, "v2::display");

    resetAccumulation();
    resetHistory_ = true;
}

void Tracer::renderSample(Falcor::RenderContext *ctx, const V6Camera &cam, const RenderSettings &cfg) {
    if (frozen) return;   // (the web panel is over the frame -- see Tracer::frozen)
    // THE GRASS SWAY'S CODE FOLLOWS ITS SWITCH, as the ocean's below (2026-10-11: compiled in
    // with the sway off it cost 2.1 ms of camera trace at 3820x1990). [\] recompiles once.
    // ...BUT NO LONGER FLIPPED IN PLAY (user 2026-11-22: "when toggling off wind. it crashed my game"): the flip recompiled
    // the trace on the spot -- a frame of minutes (157 s measured 2026-11-15), the game frozen and taken for dead. The
    // blades' code is compiled in for good now; the walk asks gClip8.z (the disc's radius, 0 with the wind off) as it
    // always did, so the wind box costs nothing to switch. V2_GRASS_SWAY_FLIP=1: the old per-switch define (A/B)
    {
        static const bool kFlip = std::getenv("V2_GRASS_SWAY_FLIP") != nullptr;
        const bool want = kFlip ? grassWind.z > 0.0f : true;
        if (want != grassCompiled_) {
            grassCompiled_ = want;
            const char *v = want ? "1" : "0";
            if (trace_) trace_->addDefine("V2_GRASS_SWAY", v, false);
#if V2_HAS_SHARC
            if (sharcUpdate_) sharcUpdate_->addDefine("V2_GRASS_SWAY", v, false);
#endif
#if V2_HAS_NRCSDK
            if (nrcSdkUpdate_) nrcSdkUpdate_->addDefine("V2_GRASS_SWAY", v, false);
#endif
        }
    }
    // THE SMOOTH WATER'S CODE FOLLOWS ITS SWITCH, as the grass's: [\] recompiles the trace once.
    // Only the camera pass marches the waves, so only it takes the define.
    {
        const bool want = smoothWater.x > 0.5f;
        if (want != smoothCompiled_) {
            smoothCompiled_ = want;
            if (trace_) trace_->addDefine("V2_SMOOTH_WATER", want ? "1" : "0", false);
        }
    }
    // THE OCEAN'S CODE FOLLOWS ITS SWITCH (2026-10-06 FPS pass, "I want a smooth
    // 80-90 fps"): the grid walk and the wet sand sat in the camera pass with
    // the ocean off and cost 0.13 ms at 3820x1990 by being there. Turning the
    // ocean on ([\] or the panel) recompiles the trace once.
    {
        const bool want = (waterFlags & kWFOcean) != 0u;
        if (want != oceanCompiled_) {
            oceanCompiled_ = want;
            const char *v = want ? "1" : "0";
            if (trace_) trace_->addDefine("V2_OCEAN", v, false);
#if V2_HAS_SHARC
            if (sharcUpdate_) sharcUpdate_->addDefine("V2_OCEAN", v, false);
#endif
#if V2_HAS_NRCSDK
            if (nrcSdkUpdate_) nrcSdkUpdate_->addDefine("V2_OCEAN", v, false);
#endif
        }
    }
    // ReSTIR AND THE DEMODULATED SPLIT FOLLOW THEIR SWITCHES (2026-10-11 GPU Trace): with them
    // a runtime uniform, the camera pass carried their state through every bounce at its
    // register cap and spilled -- compiled out, trace 10.27 -> 9.21 ms. Switching either on
    // (--restir, --demodulate, a capture) recompiles the trace once.
    {
        const bool restir = restir_ && restir_->active();
        if (restir != restirCompiled_) {
            restirCompiled_ = restir;
            if (trace_) trace_->addDefine("V2_TRACE_RESTIR", restir ? "1" : "0", false);
#if V2_HAS_NRCSDK
            if (nrcSdkUpdate_) nrcSdkUpdate_->addDefine("V2_TRACE_RESTIR", restir ? "1" : "0", false);
#endif
        }
        if (demod_ != demodCompiled_) {
            demodCompiled_ = demod_;
            if (trace_) trace_->addDefine("V2_TRACE_DEMOD", demod_ ? "1" : "0", false);
#if V2_HAS_NRCSDK
            if (nrcSdkUpdate_) nrcSdkUpdate_->addDefine("V2_TRACE_DEMOD", demod_ ? "1" : "0", false);
#endif
        }
        // the GI mode the same way: only the cache this frame asks is compiled in (0 = none)
        if (cfg.giMode != giCompiled_) {
            giCompiled_ = cfg.giMode;
            const std::string g = std::to_string(cfg.giMode);
            if (trace_) trace_->addDefine("V2_TRACE_GI", g, false);
#if V2_HAS_NRCSDK
            if (nrcSdkUpdate_) nrcSdkUpdate_->addDefine("V2_TRACE_GI", g, false);
#endif
        }
    }
    // ...AND THE VARS ONCE, after every define above (see trace_ in init): making them is the
    // compile, so a frame that flips three switches compiles each pass once, not three times.
    // A pass whose defines did not change keeps its vars (same reflector = same version).
    for (ComputePass *pass : {trace_.get(),
#if V2_HAS_SHARC
                              sharcUpdate_.get(),
#endif
#if V2_HAS_NRCSDK
                              nrcSdkUpdate_.get(),
#endif
                              (ComputePass *)nullptr}) {
#if V2_HAS_SHARC
        // ...BUT NOT THE SHaRC UPDATE UNTIL GI MODE 2 USES IT (user 2026-11-17: "now its stalling at 81 pecent"): making its
        // vars compiles a second copy of the whole tracer megakernel -- minutes on a cold cache -- on every first frame,
        // though GI mode defaults to 0 and nothing runs it. Made here the first frame giMode is 2.
        if (pass == sharcUpdate_.get() && cfg.giMode != 2) continue;
#endif
        if (pass && (!pass->hasVars() ||
                     pass->getVars()->getReflection().get() != pass->getProgram()->getReflector().get()))
        {
            // (V2_SHADER_LOG=1: WHICH variant this is -- its defines, for timing the same compile outside the game)
            static const bool say = std::getenv("V2_SHADER_LOG") != nullptr;
            if (say) {
                std::printf("v2: tracer program compiled with:");
                for (const auto &kv : pass->getProgram()->getDefineList()) std::printf(" %s=%s", kv.first.c_str(), kv.second.c_str());
                std::printf("%c", 10);
                std::fflush(stdout);
            }
            pass->setVars(nullptr);
        }
    }
    // Kept for the tone-map pass, which draws the lens flare and therefore
    // needs to know where the sun lands on screen. resolve() runs after
    // this and has no camera of its own.
    flareCam_ = cam;
    if (!accum_ || !world_->tlasRef()) return;

    V6Params p{};
    p.cam = cam;
    p.waterY = waterY;
    p.waterWaveGain = waterWaveGain;
    // THE WAVE SPECTRUM'S FRAME -- render/waterwaves.h. No module: no waves, no gusts.
    p.waveInfo = waves_ ? waves_->info() : float4(0.0f);
    p.waveGust = waves_ ? waves_->gustRect() : float4(0.0f);
    p.waterSim = sim_ ? sim_->rect() : float4(0.0f);   // w 0: no simulated lake
    // WATER v3: the grid's three levels and the ocean (z 1: running)
    const bool v3 = ocean_ && grid_ && ocean_->available() && grid_->available();
    for (int l = 0; l < 3; ++l) p.waterGrid[l] = v3 ? grid_->rect(l) : float4(0.0f);
    // level 0's square is the shore foam's map too, surf or no surf (TraceWater foamOnAt;
    // every other reader of it is behind oceanOn())
    if (!v3 && grid_) p.waterGrid[0] = grid_->rect(0);
    static const float kWaterDebug = std::getenv("V2_WATER_DEBUG") ? float(std::atof(std::getenv("V2_WATER_DEBUG"))) : 0.0f;   // TraceWater.slang: hits painted by kind
    p.oceanInfo = v3 ? float4(ocean_->chop(), ocean_->significantHeight(), 1.0f, kWaterDebug) : float4(0.0f);
    p.bulbPos = float3(bulbPos.x, bulbPos.y, bulbPos.z);
    p.bulbRadius = bulbRadius;
    p.bulbRadiance =
        float3(bulbRadiance.x, bulbRadiance.y, bulbRadiance.z);
    p.bulbMtl = bulbMtl;
    p.glowMtl = glowMtl;
    p.glowRadiance = float3(glowRadiance.x, glowRadiance.y, glowRadiance.z);
    for (int i = 0; i < kEmitSlots; ++i)
        p.emitters[i] = float4(emitters[i].radiance.x, emitters[i].radiance.y,
                               emitters[i].radiance.z, emitters[i].mtl);
    // Filled from 0 up and terminated by a negative w, exactly as the
    // emitters are and for the same reason -- see V6Params::bulbs.
    // ...IN ORDER OF DISTANCE FROM THE ONE NEAREST THE EYE, which goes first (user 2026-10-26: a cave's 97 lights lit at
    // once, and every shading point scanned all of them -- ~5 ms at the mouth). TraceLights reads bulbs[0] as the
    // reference and stops as soon as no later one can be nearer to its point than the best it has (see kBulbGainMax).
    {
        const size_t n = std::min(bulbs.size(), size_t(kBulbSlots));
        std::vector<size_t> order(n);
        for (size_t i = 0; i < n; ++i) order[i] = i;
        if (n > 1) {
            const Vec3 eye(cam.pos.x, cam.pos.y, cam.pos.z);
            auto d2 = [](const Vec3 &a, const Vec3 &b) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z); };
            size_t ref = 0;
            for (size_t i = 1; i < n; ++i)
                if (d2(bulbs[i], eye) < d2(bulbs[ref], eye)) ref = i;
            const Vec3 R = bulbs[ref];
            std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return d2(bulbs[a], R) < d2(bulbs[b], R); });
        }
        for (int i = 0; i < kBulbSlots; ++i) {
            if (size_t(i) < n) {
                const size_t k = order[size_t(i)];
                p.bulbs[i] = float4(bulbs[k].x, bulbs[k].y, bulbs[k].z, k < bulbGain.size() ? bulbGain[k] : 1.0f);
            } else {
                p.bulbs[i] = float4(0.0f, 0.0f, 0.0f, -1.0f);
            }
        }
    }
    for (int i = 0; i < kHoloSlots; ++i) p.holo[i] = holo[i];
    p.waterTime = waterTime;
    p.snowInfo = float4(snowInfo[0], snowInfo[1], snowInfo[2], snowInfo[3]);
    p.snowOffset = float4(snowOffset[0], snowOffset[1], snowOffset[2], snowOffset[3]);
    p.snowVel = float4(snowVel[0], snowVel[1], snowVel[2], snowVel[3]);
    // (...AND THE UNDERWATER PASS'S SWITCHES -- user 2026-12-01: bits 13..17, gWaterExtraBits (ui/app_gui.cpp's [L] rows, all on
    //  by default): kept apart from waterFlags, which the panel writes only while it is open, so they hold from the first frame)
    {   // (#1 of the pass, the caustics on the bed, switched ON once as it went in -- the [L] row turns it back off)
        static bool causticsOnce = false;
        if (!causticsOnce) causticsOnce = true, waterFlags |= (1u << 1);
    }
    p.waterFlags = (waterFlags & ~gWaterExtraMask) | gWaterExtraBits;
    // (V2_WATER_FLAGS_OFF=<hex mask>: those water bits cleared -- the 2026-12-02 water cost A/B, headless; no effect unset)
    static const uint32_t kWaterOff = std::getenv("V2_WATER_FLAGS_OFF") ? uint32_t(std::strtoul(std::getenv("V2_WATER_FLAGS_OFF"), nullptr, 16)) : 0u;
    p.waterFlags &= ~kWaterOff;
    // On the very first frame there is no previous camera; using this one
    // makes every motion vector zero, which is exactly right -- there is no
    // history for them to point into yet.
    p.prevCam = havePrev_ ? prevCam_ : cam;
    // ...and where the tool was, in the same breath and under the same
    // condition: no previous frame, no previous pose, and the w of 0 sends
    // the tracer back to the zero it used to write.
    // -- AND IT HAS TO BE THE SAME TOOL, NOT JUST A VISIBLE ONE --------
    //
    // This asked three questions -- is there a previous frame, was
    // something held then, is something held now -- and none of them is
    // "was it the SAME THING". So on the frame the hand changed tools the
    // tracer reprojected the bow's surface through the AXE's object-to-
    // world of the previous frame: a wrong motion vector on every pixel of
    // the item, which under Ray Reconstruction is a smear across the middle
    // of the screen for a frame or two. That is the swap glitch.
    //
    // The BOW showed it worst of the three and that is not a coincidence:
    // its pose is the furthest from the others (z 6.99 against 8.73, and a
    // scale of its own), so the bad transform was wrongest for it.
    //
    // THE TOOL, NOT THE MODEL. The bow steps through fourteen models as it
    // draws, and those share an origin and a pose by construction -- the
    // strip is meshed whole for exactly that reason -- so the transform
    // stays valid across them and invalidating per model would throw away a
    // good motion vector on every frame of a draw. What is not valid is
    // carrying one across a change of OBJECT.
    p.heldPrevValid =
        (havePrev_ && heldPrevShown_ && heldShown_ && heldWhich_ == heldPrevWhich_) ? 1 : 0;
    // the same flag the world's held instance is shown by (app_frame handDrawn): with
    // nothing in the hand the camera's MASK_HELD trace cannot find anything, so it is skipped
    // ...AND WHILE A 3D MENU IS UP (World::uiSlot: its pieces carry MASK_HELD so nothing in the world hides them)
    p.heldOn = (heldShown_ || offHandOn || (world_ && world_->uiShown())) ? 1 : 0;    p.heldPrev0 = float4(heldPrev_[0], heldPrev_[1], heldPrev_[2], heldPrev_[9]);
    p.heldPrev1 = float4(heldPrev_[3], heldPrev_[4], heldPrev_[5], heldPrev_[10]);
    p.heldPrev2 = float4(heldPrev_[6], heldPrev_[7], heldPrev_[8], heldPrev_[11]);
    for (int k = 0; k < 2; ++k) {   // (the held model's moving pieces -- setHeldPart)
        p.heldPartLo[k] = float4(heldPartLo_[k][0], heldPartLo_[k][1], heldPartLo_[k][2], heldPartOn_[k] ? 1.0f : 0.0f);
        p.heldPartHi[k] = float4(heldPartHi_[k][0], heldPartHi_[k][1], heldPartHi_[k][2], 0.0f);
        p.heldPartD[k] = float4(heldPartD_[k][0], heldPartD_[k][1], heldPartD_[k][2], 0.0f);
    }
    p.sky = world_->sky.gpu();
    // The atmosphere's two borrowed words, patched in per frame rather than
    // baked by the Perez fit. Neither is a function of the sun, so making
    // them wait for a sun rebuild would leave the menu toggle a frame late
    // and the viewer's altitude permanently one rebuild stale.
    p.sky.atmoOn = (atmo_ && atmo_->active()) ? 1.0f : 0.0f;
    p.sky.atmoViewHeight = atmo_ ? atmo_->viewHeightKm() : kAtmoGroundR;
    p.dim = uint2(uint32_t(aw_), uint32_t(ah_));   // the active subrect -- see setActiveSize
    p.frame = frame_;
    p.tick = tick_;
    p.seed = cfg.seed;
    p.maxAccum = cfg.maxAccum;
    p.maxDepth = cfg.maxDepth;
    p.rrStart = cfg.rrStart;
    // WHICH HALF OF gMaterials THIS FRAME READS -- 0 in the sandbox, 255
    // in the arcade. Asked of the world every frame rather than latched at
    // the door, so it cannot disagree with what is in the acceleration
    // structure. See V6Params::matBase and World::uploadMaterials.
    p.matBase = world_ ? world_->matBase() : 0u;
    // THE WEATHER -- see V6Params::snowTime. The clock is the render's own
    // seconds rather than the sim's, because a flake's fall is a LOOK and
    // should not stop when the world is paused.
    p.snowTime = snowTime;
    p.snowFall = snowFall;
    p.snowStep = snowStep;
    p.clampIndirect = cfg.clampIndirect;
    p.fogDensity = cfg.fogDensity;
    // (the apple room's sunbeams: fogHeight carries the sun's gain to the march -- no trace shader reads the height;
    //  the volume's pass is handed its own, renderVolFog -- see roomFog)
    p.fogHeight = roomFog >= 2 ? roomFogSunGain : cfg.fogHeight;
    // The film is real whenever more than one sample will land in it: the
    // accumulating renderer, a capped window, or several samples a frame.
    // Reconstruction at one sample a frame is the case that has no film.
    p.keepFilm = (!denoise_ || cfg.maxAccum > 0u || cfg.samplesPerFrame > 1) ? 1 : 0;
    keepFilm_ = (p.keepFilm != 0);
    // The jitter is a whole-frame Halton offset, driven by the monotonic
    // tick rather than the accumulation index -- see the note on the two
    // counters in Shared.slang. It was always here for the upscaler that
    // did not exist yet: a temporal reconstruction gains detail only if
    // successive frames land on DIFFERENT sub-pixel positions, and white
    // noise clumps.
    const Vec2 j = haltonJitter(tick_);
    p.jitter = float2(j.x, j.y);
    lastJitter_ = j;
    p.shadowRays = cfg.shadowRays;
    p.shadowRayDepth = cfg.shadowRayDepth;
    p.skyRays = cfg.skyRays;
    p.skyRayDepth = cfg.skyRayDepth;
    p.giMode = cfg.giMode;
    p.giDepth = cfg.giDepth;
    p.giStrength = cfg.giStrength;
    p.blueNoise = blueNoise ? 1 : 0;
    p.skyTime = skyTime;
    p.waterClear = waterClear;   // (skyPad1 was -- see V6Params::waterClear)
    p.waterGlacial = waterGlacial;   // (skyPad2 was -- the new water's colour; skyPad0 is heldOn, set with heldPrevValid above)
    // THE BUILD HOLOGRAM -- see setBuildHolo
    p.buildRow0 = float4(buildRows_[0], buildRows_[1], buildRows_[2], buildRows_[3]);
    p.buildRow1 = float4(buildRows_[4], buildRows_[5], buildRows_[6], buildRows_[7]);
    p.buildRow2 = float4(buildRows_[8], buildRows_[9], buildRows_[10], buildRows_[11]);
    p.buildOn = buildOn_ ? 1u : 0u;
    p.buildMatBase = buildMatBase_;
    p.buildAlpha = gBuildOutline ? -0.95f : 0.5f;   // (user: "make the hologram voxel 50% opacity"; negative: the wire outline)
    p.glassOn = glassItems ? 1u : 0u;
    {   // THE GLASS ITEMS' TARGET, ONLY WHILE THEY ARE UP (resize's note at itemGlass_)
        const bool full = itemGlass_ && itemGlass_->getWidth() == uint32_t(ow_) && itemGlass_->getHeight() == uint32_t(oh_);
        if (glassItems) glassIdle_ = 0;
        const bool want = glassItems ? !full : (full && ++glassIdle_ > 600);
        if (want) {
            const uint32_t gw = glassItems ? uint32_t(ow_) : 1u, gh = glassItems ? uint32_t(oh_) : 1u;
            itemGlass_ = device_->createTexture2D(gw, gh, ResourceFormat::RGBA16Float, 1, 1, nullptr,
                                                  ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess);
            itemGlass_->setName("v2::itemGlass");
        }
    }
    // THE GUIDES ARE NOT ONLY FOR THE DENOISER any more. Demodulation
    // divides the specular channel by gGuideSpecular, and NRD reads the
    // normal, depth and motion guides directly -- so the guide block has to
    // run whenever EITHER route is live. Gating it on denoise_ alone left
    // gGuideSpecular unwritten under --demodulate: the divide then hit the
    // epsilon floor and the multiply back hit zero, and the entire specular
    // channel silently vanished from the frame.
    // ReSTIR joins the list of things that need the guides: the temporal
    // pass reprojects on the motion vector and rejects on normal and depth,
    // none of which exist unless these are written.
    // THE FLARE IS IN THIS LIST BECAUSE IT READS THE DEPTH GUIDE. Its
    // occlusion test asks "is something solid in front of the sun", and
    // the guide is where that answer lives -- so a pass that needs it has
    // to ask for it. Without this the flare silently vanished in any
    // configuration that had no other reason to write guides.
    p.writeGuides =
        (denoise_ || demod_ || (restir_ && restir_->active()) || flare > 0.0f) ? 1 : 0;
    p.depthNear = kDepthNear;
    p.depthFar = kDepthFar;
    p.demodulate = demod_ ? 1 : 0;

    // -- the radiance cache --------------------------------------------
    //
    // THE ORIGIN IS SNAPPED, and that is the whole reason it exists. The
    // world is endless, so an absolute position cannot be fed to a network;
    // it has to be relative to something. If that something followed the
    // camera continuously, every input would shift a little every frame and
    // the network would spend its whole life chasing a moving encoding
    // instead of learning the wood. Snapping to a coarse grid means the
    // origin holds still for many metres of walking and then jumps once --
    // one discontinuity to relearn, instead of a permanent one.
    if (nrc_ && nrc_->available()) {
        p.nrcMode = nrc_->enabled ? (nrc_->shouldQuery() ? 2 : 1) : 0;
        p.nrcQueryDepth = nrc_->queryDepth;
        p.nrcTrainEvery = nrc_->trainEvery;
        p.nrcInvExtent = 1.0f / kNrcExtent;
        const float snap = kNrcExtent * 0.5f;
        p.nrcOrigin = float3(std::floor(p.cam.pos.x / snap) * snap, 0.0f,
                             std::floor(p.cam.pos.z / snap) * snap);
    } else {
        p.nrcMode = 0;
        p.nrcQueryDepth = 0;
        p.nrcTrainEvery = 1;
        p.nrcInvExtent = 1.0f;
        p.nrcOrigin = float3(0.0f);
    }
    // ReSTIR: collect from the first frame, but only SHADE from the
    // reservoirs once there is a resampled result to shade from.
    // The froxel grid, and the limits the tracer must map depth through.
    // ...AND NO WEATHER INDOORS. See Tracer::indoors.
    p.volFog = (volfog_ && volfog_->active() && !indoors) ? 1 : 0;
    if (forestRays && p.volFog == 1) {   // (the forest sunbeams outdoors -- forestRays)
        p.volFog = 3;
        p.fogHeight = forestRaysNearM;   // (no trace shader reads the height -- as roomFogSunGain rides in it, the fine reach does)
    }
    if (roomFog > 0 && volfog_ && volfog_->active()) p.volFog = roomFog;   // (the apple room's sunbeams, indoors -- roomFog)
    p.fogFar = volfog_ ? volfog_->farD : 400.0f;
    // The phase lobe and the dome moved into the tracer with the radiance:
    // the volume stores only what each cell can SEE. See VolFog.slang.
    p.fogAniso = volfog_ ? volfog_->anisotropy : 0.7f;
    p.fogAmbient = volfog_ ? volfog_->ambient : 0.25f;
    p.sparkGlow = cfg.sparkGlow;
    p.aerialSigma = cfg.aerialSigma;
    p.farEdge = cfg.farEdge;
    p.swampWaterX = cfg.swampWaterX;
    p.tropicsWaterX = cfg.tropicsWaterX;
    if (volfog_) {
        p.fogOrigin0 = volfog_->originWs(0);
        p.fogCell0 = volfog_->cellSize(0);
        p.fogOrigin1 = volfog_->originWs(1);
        p.fogCell1 = volfog_->cellSize(1);
    } else {
        // A cell size of 1 rather than 0: the march divides by it before it
        // ever checks volFog, and a NaN there would poison the whole frame.
        p.fogOrigin0 = float3(0.0f);
        p.fogCell0 = 1.0f;
        p.fogOrigin1 = float3(0.0f);
        p.fogCell1 = 1.0f;
    }

    // The deck marches only when the cache actually HOLDS something. It is
    // filled a band of slices at a time over the first few frames, and a
    // march against a half-written volume shows as the sky growing clouds
    // in from one end.
    p.clouds = (clouds_ && clouds_->active() && clouds_->everFilled() && !indoors) ? 1 : 0;
    p.cloudWindT = clouds_ ? clouds_->windT() : 0.0f;
    p.cloudSun = clouds_ ? clouds_->sunStrength : 2.2f;
    p.cloudAmb = clouds_ ? clouds_->ambStrength : 0.55f;
    p.cloudMoonKey = clouds_ ? clouds_->moonStrength : 16.0f;

    p.restirMode = (restir_ && restir_->active()) ? (restirWarm_ ? 2 : 1) : 0;

    // -- EVERY BINDING THE TRACER NEEDS, as a lambda rather than in line --
    //
    // Written straight against trace_'s root var until NVIDIA's cache
    // arrived, at which point a SECOND program -- the NRC update pass --
    // needed the identical set. Duplicating a hundred and fifty bindings is
    // how two passes quietly drift into shading differently, which for a
    // cache is not a cosmetic problem: it would be trained on a renderer
    // that is not the one it serves.
    //
    // Captures by reference, so `p` and `cam` are the same objects the
    // caller assembled; only the dispatch DIMENSIONS differ between the two
    // passes, and they are the argument.
    auto bindTrace = [&](const Falcor::ShaderVar &var, uint2 dim) {
    p.dim = dim;
    bindGround(var, 2.0f * cam.halfH / float(std::max(1u, dim.y)));   // the ground (TraceGround.slang)
    var["gScene"].setAccelerationStructure(world_->tlasRef());
    var["gSceneFar"].setAccelerationStructure(world_->tlasFarRef());   // (the far trees: World's split)
    var["gTriPool"] = world_->triPool();
    var["gInstances"] = world_->instanceBuffer();
    var["gMaterials"] = world_->materialBuffer();
    var["gAccum"] = accum_;
    var["gColor"] = color_;
    var["gGuideAlbedo"] = guideAlbedo_;
    var["gGuideSpecular"] = guideSpecular_;
    var["gGuideNormRough"] = guideNormRough_;
    var["gGuideDepth"] = guideDepth_;
    var["gGuideMotion"] = guideMotion_;
    var["gHolo"] = holo_;
    var["gItemGlass"] = itemGlass_;
    var["gItemGlassCB"]["gItemGlassDim"] = glassItems ? uint2(itemGlass_->getWidth(), itemGlass_->getHeight()) : uint2(0u, 0u);
    var["gStarVis"] = starVis_;
    var["gCloudRay"] = cloudRay_;   // (the Cumulus clouds' own pass reads it -- runCumulus)
    var["gCloudRefl"] = cloudRefl_;
    var["gBuildVol"] = buildVol_;
    var["gBlueNoise"] = blueNoiseTex_;
    // Bound every frame even when demodulation is off. Slang reflects the
    // bindings from the SHADER, not from what the host happens to use, and
    // an unbound UAV on a declared resource is a validation error on the
    // dispatch -- not on the branch that would have written it. Binding a
    // descriptor is free; the STORES are what the flag actually skips.
    var["gDiffRadiance"] = diffRadiance_;
    var["gSpecRadiance"] = specRadiance_;
    var["gEmission"] = emission_;
    var["gDemodAlbedo"] = demodAlbedo_;
    // Bound whether or not the cache is on, for the reason given above: an
    // unbound declared resource fails the dispatch, not the branch.
    if (coopVec_ && nrc_ && nrc_->available()) {
        var["gNrcWeights"] = nrc_->weightBuffer();
        var["gNrcSamples"] = nrc_->sampleBuffer();
    }
    if (volfog_ && volfog_->available()) {
        var["gFogVol0"].setTexture(volfog_->volume(0));
        var["gFogVol1"].setTexture(volfog_->volume(1));
        var["gFogSampler"] = volfog_->sampler();
    }
    // ALWAYS BOUND when the object exists, because the tracer DECLARES the
    // volume and an unbound declared resource fails the dispatch rather
    // than the branch. gParams.clouds is what actually gates the march.
    if (clouds_ && clouds_->volume()) {
        var["gCloudVol"].setTexture(clouds_->volume());
        var["gCloudSamp"] = clouds_->sampler();
    }
    // THE DECK OVER THE MOUNTAINS (Clouds.slang, gCloudDeck): its base 500 m over the MAP's highest ground (user
    // 2026-11-14: "are the clouds at the correct height in the sky? they seem a little low to the ground" -- it was
    // 300 m over the tallest ground LOADED so far: low over the peaks, and the whole deck jumped up whenever higher
    // ground came in as you flew), never under v1.6's 760 m
    {
        // ...OVER THE MAP'S MIDDLE GROUND, NOT ITS LOWEST (user 2026-11-17: "the yosemite clouds seem to be way too low. are
        // they the same height as north cascades?"): the rule above never ran -- mapMaxAsl came back NaN under fast float
        // maths, the lift was 0 on every map, and the deck stood 760 m (+ Cumulus's 700) over each map's LOWEST ground:
        // right over the North Cascades (the look approved 11-17, ~160 m over its median ground), down in Yosemite's high
        // country (its low foothills are its datum). The base is now kDeckOverMidM over the map's MEDIAN ground --
        // North Cascades as it was, every other map the same height over its own land
        float lift = 0.0f;
        if (ground && ground->ok) {
            constexpr float kDeckOverMidM = 160.0f, kCuLiftM = 700.0f;   // (Cumulus.slang CU_LIFT)
            const float midLocal = const_cast<ClipGround *>(ground)->mapMidAsl() - ground->demDatumAsl() + ground->datumY;   // (cached)
            lift = std::max(0.0f, midLocal + kDeckOverMidM - 760.0f - kCuLiftM);
            // ...AND OVER THE HIGH COUNTRY ON A HIGH MAP (user 2026-11-18: "the clouds seem way too low on yosemite.. fix the
            // height"): 160 m over Yosemite's median ground (2428 m) is a base at ~2590 m ASL, down among its domes with its
            // high country to ~3990 m over it -- the Sierra's summer cumulus sit near 3600-4300 m. On a map whose median
            // ground is over kHighMapM (Yosemite, Rocky Mountain, Yellowstone) the base is at least kUnderTopM under its
            // highest ground; North Cascades and the Smokies (medians ~1370 m and ~1000 m) keep the approved deck exactly
            constexpr float kHighMapM = 2000.0f, kUnderTopM = 300.0f;
            const float midAsl = const_cast<ClipGround *>(ground)->mapMidAsl();
            const float maxAsl = const_cast<ClipGround *>(ground)->mapMaxAsl();
            if (midAsl > kHighMapM && maxAsl > midAsl) {
                const float maxLocal = maxAsl - ground->demDatumAsl() + ground->datumY;
                lift = std::max(lift, maxLocal - kUnderTopM - 760.0f - kCuLiftM);
            }
            static int told = 0;   // (what the deck was set by, once)
            if (told++ == 0)
                std::printf("v2: cloud deck -- the map's median ground %.0f m ASL (datum %.0f): lift %.0f m, Cumulus base %.0f m ASL%c",
                            double(const_cast<ClipGround *>(ground)->mapMidAsl()), double(ground->demDatumAsl()), double(lift),
                            double(ground->demDatumAsl() + 760.0f + lift + kCuLiftM), 10);
        }
        // V2_CLOUD_LIFT_M (m, a RECORDING switch -- 2026-11-29, the six biomes' clip: the subalpine parkland and the alpine rock
        // sit in the deck on the North Cascades, the camera saw only fog): the deck raised by this much. Off: nothing changes
        {
            static const float kExtraLift = std::getenv("V2_CLOUD_LIFT_M") ? float(std::atof(std::getenv("V2_CLOUD_LIFT_M"))) : 0.0f;
            lift += std::max(0.0f, kExtraLift);
        }
        // (y: 1 the Cumulus port -- Cumulus.slang; 0 the old deck, V2_CLOUDS_OLD=1)
        static const float cuDebug = std::getenv("V2_CU_DEBUG") ? float(std::atoi(std::getenv("V2_CU_DEBUG"))) : 0.0f;   // (z: a view of one term)
        static const float cuGain = std::getenv("V2_CU_GAIN") ? float(std::atof(std::getenv("V2_CU_GAIN"))) : 0.0f;   // (w: 0 = the shader's)
        cloudDeck_ = Falcor::float4(lift, clouds_ && clouds_->cumulus ? 1.0f : 0.0f, cuDebug, cuGain);
        var["gCloudCB"]["gCloudDeck"] = cloudDeck_;
    }
    // ALWAYS BOUND when the textures exist, for the same reason the cloud
    // volume is: Trace.cs.slang DECLARES the table, and an unbound declared
    // resource fails the whole dispatch rather than the branch that reads
    // it. atmosphere.h therefore creates its textures even when its shaders
    // failed to compile, so this binding cannot be the thing that breaks.
    if (atmo_ && atmo_->skyView()) {
        var["gAtmoSkyView"].setTexture(atmo_->skyView());
        var["gAtmoSamp"] = atmo_->sampler();
    }
    if (moonTex_) {
        var["gMoonTex"].setTexture(moonTex_);
        var["gMoonSamp"] = ddgiSampler_;
    }
    // THE VR SHOWCASE'S FRONT PANEL -- ALWAYS BOUND (declared): the atlas once it is named, a black pixel till then
    if (!panelTex_ || panelLoaded_ != panelPath) {
        panelTex_ = nullptr;
        if (!panelPath.empty()) {
            try {
                panelTex_ = Falcor::Texture::createFromFile(device_, panelPath, false, /*loadAsSrgb=*/true);
            } catch (const std::exception &) {
                panelTex_ = nullptr;
            }
            std::printf("v2: vr panel -- %s %s\n", panelPath.c_str(), panelTex_ ? "loaded" : "DID NOT LOAD");
            std::fflush(stdout);
        }
        if (!panelTex_) {
            const uint32_t black = 0xff000000u;
            panelTex_ = device_->createTexture2D(1, 1, ResourceFormat::RGBA8Unorm, 1, 1, &black,
                                                 Falcor::ResourceBindFlags::ShaderResource);
            panelTex_->setName("v2::panelFallback");
        }
        panelLoaded_ = panelPath;
    }
    var["gPanelTex"].setTexture(panelTex_);
    // THE STARS, ALWAYS BOUND (Trace.cs.slang declares them): built on first use
    if (!stars_.ready()) stars_.init(device_);
    var["gStarDir"] = stars_.dir();
    var["gStarColour"] = stars_.colour();
    var["gStarCells"] = stars_.cells();
    // THE WAVE SPECTRUM'S TILES AND GUST MAP, ALWAYS BOUND for the reason the
    // cloud volume is: Trace.cs.slang declares them. Without the module, a
    // 1 x 1 of nothing -- flat water, gust 1 -- stands in.
    if (waves_ && waves_->tile(0)) {
        var["gWaveTex0"].setTexture(waves_->tile(0));
        var["gWaveTex1"].setTexture(waves_->tile(1));
        var["gWaveGust"].setTexture(waves_->gustMap());
        var["gWaveSamp"] = waves_->sampler();
    } else {
        if (!waveNone_) {
            const float zero[4] = {0.0f, 0.0f, 0.0f, 0.0f}, one = 1.0f;
            waveNone_ = device_->createTexture2D(1, 1, ResourceFormat::RGBA32Float, 1, 1, zero,
                                                 Falcor::ResourceBindFlags::ShaderResource);
            waveGustNone_ = device_->createTexture2D(1, 1, ResourceFormat::R32Float, 1, 1, &one,
                                                     Falcor::ResourceBindFlags::ShaderResource);
        }
        var["gWaveTex0"].setTexture(waveNone_);
        var["gWaveTex1"].setTexture(waveNone_);
        var["gWaveGust"].setTexture(waveGustNone_);
        var["gWaveSamp"] = ddgiSampler_;
    }
    // THE SIMULATED LAKE'S BED AND DEPTH, always bound (declared by the trace);
    // with no square, one dry column stands in and waterSim.w keeps it unread
    if (sim_ && sim_->bed()) {
        var["gSimBed"].setTexture(sim_->bed());
        var["gSimDepth"].setTexture(sim_->depth());
    } else {
        if (!simNone_) {
            const float zero = 0.0f;
            simNone_ = device_->createTexture2D(1, 1, ResourceFormat::R32Float, 1, 1, &zero,
                                                Falcor::ResourceBindFlags::ShaderResource);
        }
        var["gSimBed"].setTexture(simNone_);
        var["gSimDepth"].setTexture(simNone_);
    }
    // WATER v3'S COLUMNS AND OCEAN, always bound (declared by the trace); with
    // no module, a dry column and a flat sea stand in and oceanInfo.z keeps
    // them unread
    if (ocean_ && grid_ && grid_->tops(0)) {
        var["gWaterTops0"].setTexture(grid_->tops(0));
        var["gWaterTops1"].setTexture(grid_->tops(1));
        var["gWaterTops2"].setTexture(grid_->tops(2));
        var["gWaterFoam0"].setTexture(grid_->foam(0));
        var["gWaterFoam1"].setTexture(grid_->foam(1));
        var["gWaterFoam2"].setTexture(grid_->foam(2));
        var["gWaterLip0"].setTexture(grid_->lip0());
        var["gWaterBank0"].setTexture(grid_->bank0());
        var["gWaterBed0"].setTexture(grid_->bed(0));
        var["gWaterBed1"].setTexture(grid_->bed(1));
        var["gWaterBed2"].setTexture(grid_->bed(2));
        var["gOceanDisp0"].setTexture(ocean_->disp(0));
        var["gOceanDisp1"].setTexture(ocean_->disp(1));
        var["gOceanDisp2"].setTexture(ocean_->disp(2));
        var["gOceanSlope0"].setTexture(ocean_->slope(0));   // (the smooth water's normals)
        var["gOceanSlope1"].setTexture(ocean_->slope(1));
        var["gOceanSlope2"].setTexture(ocean_->slope(2));
        var["gOceanSamp"] = ocean_->sampler();
        var["gRipple"].setTexture(rippleTex ? rippleTex : ocean_->disp(0));   // (gClip42.w 0 keeps a stand-in unread)
    } else {
        if (!gridNone_) {
            const float dry = kGridNoWater;
            gridNone_ = device_->createTexture2D(1, 1, ResourceFormat::R32Float, 1, 1, &dry,
                                                 Falcor::ResourceBindFlags::ShaderResource);
        }
        if (!waveNone_) {
            const float zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            waveNone_ = device_->createTexture2D(1, 1, ResourceFormat::RGBA32Float, 1, 1, zero,
                                                 Falcor::ResourceBindFlags::ShaderResource);
        }
        var["gWaterTops0"].setTexture(gridNone_);
        var["gWaterTops1"].setTexture(gridNone_);
        var["gWaterTops2"].setTexture(gridNone_);
        var["gWaterFoam0"].setTexture(gridNone_);
        var["gWaterFoam1"].setTexture(gridNone_);
        var["gWaterFoam2"].setTexture(gridNone_);
        if (!lipNone_) {
            const float none2[2] = {kGridNoWater, kGridNoWater};
            lipNone_ = device_->createTexture2D(1, 1, ResourceFormat::RG32Float, 1, 1, none2,
                                                Falcor::ResourceBindFlags::ShaderResource);
        }
        var["gWaterLip0"].setTexture(lipNone_);
        var["gWaterBank0"].setTexture(gridNone_);
        var["gWaterBed0"].setTexture(gridNone_);
        var["gWaterBed1"].setTexture(gridNone_);
        var["gWaterBed2"].setTexture(gridNone_);
        var["gOceanDisp0"].setTexture(waveNone_);
        var["gOceanDisp1"].setTexture(waveNone_);
        var["gOceanDisp2"].setTexture(waveNone_);
        var["gOceanSlope0"].setTexture(waveNone_);
        var["gOceanSlope1"].setTexture(waveNone_);
        var["gOceanSlope2"].setTexture(waveNone_);
        var["gRipple"].setTexture(waveNone_);
        var["gOceanSamp"] = ddgiSampler_;
    }
    if (restir_ && restir_->available()) {
        var["gRestirCandidate"] = restir_->candidateBuffer();
        var["gRestirFinal"] = restir_->finalBuffer();
        var["gPrimaryPos"] = restir_->primaryPos();
    }

#if V2_HAS_NRCSDK
    // NVIDIA'S CACHE: five record buffers and the constants it fills in.
    //
    // Bound only when the programs were compiled with V2_NRCSDK -- unlike the
    // probes below, these resources do not exist in the other variant at all,
    // so there is nothing to bind a placeholder to.
    if (nrcSdkOn_ && nrcSdk_ && nrcSdk_->configured()) {
        bindNrcSdk(var);
    }
#endif

    // -- the irradiance probes -------------------------------------------
    //
    // ALWAYS BOUND, even on Vulkan where the volume can never come up: the
    // shader declares the three arrays unconditionally and D3D12 validates
    // descriptors at dispatch, not at first use. A 1x1 placeholder costs
    // one texture for the life of the process and removes a whole class of
    // "works until the toggle is off" failure.
    //
    // The constants go up either way too. With the volume off they are
    // zeroed, and a zero probeCounts is what stops ddgiSampleIrradiance
    // from ever looking at the placeholder -- but giMode is 0 in that case
    // and the branch is not taken at all, so this is the second of two
    // independent reasons nothing reads it.
    // ref, not the raw pointer the accessors hand back: Falcor only ever
    // instantiates ShaderVar::operator= for ref<Texture>, so binding a
    // Texture* compiles happily against the template and then fails to
    // link, naming a mangled symbol that says nothing about which line.
    const bool ddgiLive = ddgi_ && ddgi_->available();
    var["gDdgiIrradiance"] =
        ddgiLive ? Falcor::ref<Texture>(ddgi_->irradiance()) : ddgiPlaceholder_;
    var["gDdgiDistance"] =
        ddgiLive ? Falcor::ref<Texture>(ddgi_->distance()) : ddgiPlaceholder_;
    var["gDdgiProbeData"] =
        ddgiLive ? Falcor::ref<Texture>(ddgi_->probeData()) : ddgiPlaceholder_;
    var["gDdgiSampler"] = ddgiSampler_;
    const V6DdgiConsts dc = ddgiLive ? ddgi_->consts() : V6DdgiConsts{};
    var["gDdgiCB"]["gDdgiConsts"].setBlob(&dc, sizeof(dc));

#if V2_HAS_SHARC
    // Bound whenever the cache exists, for the same reason as the probes:
    // the shader declares the buffers unconditionally.
    if (sharc_ && sharc_->available())
        sharc_->bind(var, Vec3(cam.pos.x, cam.pos.y, cam.pos.z));
#endif

    var["gParamsCB"]["gParams"].setBlob(&p, sizeof(p));
    };

    auto var = trace_->getRootVar();
    bindTrace(var, uint2(uint32_t(aw_), uint32_t(ah_)));

#if V2_HAS_SHARC
    // -- the hash cache: update, resolve, and only then render ------------
    //
    // ALL THREE IN THIS ORDER, INSIDE ONE SAMPLE. The update writes raw
    // sums, the resolve folds them into the running average, and the render
    // reads that average -- so resolving before updating would average last
    // frame's samples into this frame's, and rendering before resolving
    // would read half-written entries. Neither goes wrong loudly.
    //
    // Done here rather than from the app because the launch parameters the
    // update pass needs are `p`, which is assembled just above and nowhere
    // else. Handing it out through an accessor so somebody else could call
    // two dispatches in a fixed order would be a wider interface for
    // nothing -- the same argument runRestir makes.
    if (sharc_ && sharc_->available() && p.giMode == 2 && sharcUpdate_) {
        // ITS OWN GPU SCOPE, like the three below -- "trace" was one number
        // for four dispatches, so no profile could say which one cost.
        FALCOR_PROFILE(ctx, "sharc");
        // Before the update pass, which is the one that records a dropped
        // insert. See clearStats in sharc.h for what clearing it later did.
        sharc_->clearStats(ctx);
        const Vec3 camPos(cam.pos.x, cam.pos.y, cam.pos.z);
        if (sharc_->needsClear()) sharc_->clear(ctx);

        auto uv = sharcUpdate_->getRootVar();
        uv["gScene"].setAccelerationStructure(world_->tlasRef());
        uv["gSceneFar"].setAccelerationStructure(world_->tlasFarRef());
        uv["gTriPool"] = world_->triPool();
        uv["gInstances"] = world_->instanceBuffer();
        uv["gMaterials"] = world_->materialBuffer();
        uv["gBlueNoise"] = blueNoiseTex_;
        // ...AND THE GROUND (2026-10-10): the streamed ground is not in gScene, so
        // an update pass without it filed nothing on the land at all -- 105 live
        // entries, a 0.1% hit rate, every ground path walking all its bounces
        bindGround(uv, 2.0f * cam.halfH / float(std::max(1u, uint32_t(ah_))));
        sharc_->bind(uv, camPos);
        uv["gParamsCB"]["gParams"].setBlob(&p, sizeof(p));

        // One path per 5x5 block: 4 % of the pixels, which the SDK's
        // integration guide recommends as the starting point and which is
        // enough to cover the screen over a second of frames.
        sharcUpdate_->execute(ctx, uint32_t((aw_ + 4) / 5), uint32_t((ah_ + 4) / 5));
        ctx->uavBarrier(sharc_->accumBuffer());
        ctx->uavBarrier(sharc_->hashBuffer());

        sharc_->runResolve(ctx, camPos);
    }
#endif

#if V2_HAS_NRCSDK
    // -- THE CACHE'S OWN PATH TRACE, before the camera's --------------------
    //
    // A SECOND, SMALLER TRACE whose only purpose is to be learnt from. It
    // runs at trainingDimensions rather than the frame's, which
    // ComputeIdealTrainingDimensions sizes so the batch lands near the 64K
    // records the network wants -- a few percent of the pixels, not a
    // second full frame.
    //
    // BEFORE the camera pass, so the records exist by the time QueryAndTrain
    // runs at the end of the frame. It shades through exactly the same code
    // because it IS the same shader, compiled with NRC_UPDATE instead of
    // NRC_QUERY.
    if (nrcSdkOn_ && nrcSdk_ && nrcSdk_->configured() && nrcSdkUpdate_) {
        const uint32_t tw = nrcSdk_->trainingWidth();
        const uint32_t th = nrcSdk_->trainingHeight();
        if (tw > 0 && th > 0) {
            FALCOR_PROFILE(ctx, "nrctrain");
            auto uv = nrcSdkUpdate_->getRootVar();
            bindTrace(uv, uint2(tw, th));
            bindNrcSdk(uv);
            nrcSdkUpdate_->execute(ctx, tw, th);
        }
    }
    // ...and the camera pass is restored to the frame's own size, because
    // bindTrace above left p.dim holding the training grid.
    if (nrcSdkOn_ && nrcSdk_ && nrcSdk_->configured())
        bindTrace(var, uint2(uint32_t(aw_), uint32_t(ah_)));
#endif

    {
        FALCOR_PROFILE(ctx, "camera");
        if (serProg_ && serSync()) {   // (SER: the same pass as ray generation -- see serProg_)
            auto sv = serVars_->getRootVar();
            bindTrace(sv, uint2(uint32_t(aw_), uint32_t(ah_)));
            ctx->raytrace(serProg_.get(), serVars_.get(), uint32_t(aw_), uint32_t(ah_), 1u);
        } else
            trace_->execute(ctx, uint32_t(aw_), uint32_t(ah_));
    }
    // THE CUMULUS CLOUDS, their own pass over what the trace made (CumulusComposite.cs.slang -- user 2026-11-17: "why does
    // it stall on 99 percent repeatedly": the march inlined in the trace made its first-frame compile take minutes)
    if (p.clouds != 0 && clouds_ && clouds_->cumulus && atmo_ && atmo_->skyView()) {
        FALCOR_PROFILE(ctx, "clouds");
        if (!cuComp_ && !cuCompFailed_) {
            try {
                cuComp_ = ComputePass::create(device_, "v1/shaders/CumulusComposite.cs.slang", "main");
            } catch (const std::exception &e) {
                cuCompFailed_ = true;
                std::fprintf(stderr, "v2: the clouds' pass did not compile -- no clouds: %s\n", e.what());
            }
        }
        if (cuComp_) {
            auto cv = cuComp_->getRootVar();
            cv["gParamsCB"]["gParams"].setBlob(&p, sizeof(p));
            cv["gCuCompCB"]["gOrigin"] = ground ? Falcor::float2(float(ground->originX), float(ground->originZ)) : Falcor::float2(0.0f, 0.0f);
            cv["gCuCompCB"]["gDemod"] = uint32_t(p.demodulate != 0 ? 1 : 0);
            cv["gCuCompCB"]["gNoSkip"] = uint32_t(clouds_->rebuilding() ? 1 : 0);
            // THE BLOCKY CLOUDS (test.bat's [J] -- BlockyClouds.slang): the map made once, on the first frame that wants it
            const bool blocky = blockyClouds;   // (test.bat's [J], or [L]'s WORLD switch -- every place since 2026-12-06)
            if (!blockyMap_) {
                if (blocky) {
                    const std::vector<uint8_t> m = makeBlockyMap();
                    blockyMap_ = device_->createTexture2D(512, 512, ResourceFormat::RG8Unorm, 1, 1, m.data(), Falcor::ResourceBindFlags::ShaderResource);
                } else {
                    const uint8_t zero[2] = {0, 0};
                    blockyMap_ = device_->createTexture2D(1, 1, ResourceFormat::RG8Unorm, 1, 1, zero, Falcor::ResourceBindFlags::ShaderResource);
                }
            } else if (blocky && (blockyMap_->getWidth() == 1 || blockyMap_->getFormat() != ResourceFormat::RG8Unorm)) {   // (an older map, live-reloaded: remade)
                const std::vector<uint8_t> m = makeBlockyMap();
                blockyMap_ = device_->createTexture2D(512, 512, ResourceFormat::RG8Unorm, 1, 1, m.data(), Falcor::ResourceBindFlags::ShaderResource);
            }
            // (0 = the shader's own BC_CELL_M -- so the size can be tuned live through blink's shader reload)
            const char *bcEnv = std::getenv("V2_BLOCKY_CELL");
            const float kBlockyCell = bcEnv ? float(std::atof(bcEnv)) : 0.0f;
            cv["gCuCompCB"]["gBlocky"] = uint32_t(blocky ? 1 : 0) | (gBlockyCloudOff << 1);   // (bit 0 the blocky clouds; above it [L]'s clouds page, off bits)
            cv["gCuCompCB"]["gBlockyCell"] = kBlockyCell;
            cv["gBlockyMap"] = blockyMap_;
            cv["gCloudCB"]["gCloudDeck"] = cloudDeck_;
            cv["gAtmoSkyView"].setTexture(atmo_->skyView());
            cv["gAtmoSamp"] = atmo_->sampler();
            cv["gCuNvdf"].setTexture(clouds_->cuNvdf());
            cv["gCuSdf"].setTexture(clouds_->cuSdf());
            cv["gCuNoise"].setTexture(clouds_->cuNoise());
            cv["gCuLight"].setTexture(clouds_->cuLight());
            cv["gCuSamp"] = clouds_->cuSampler();
            cv["gCloudSamp"] = clouds_->sampler();
            cv["gCloudRay"] = cloudRay_;
            cv["gCloudRefl"] = cloudRefl_;
            cv["gColor"] = color_;
            cv["gDiffRadiance"] = diffRadiance_;
            cv["gSpecRadiance"] = specRadiance_;
            cv["gEmission"] = emission_;
            cv["gStarVis"] = starVis_;
            cv["gGuideMotion"] = guideMotion_;   // (the cloud's own depth and motion where it owns the pixel)
            cv["gGuideDepth"] = guideDepth_;
            cuComp_->execute(ctx, uint32_t(aw_), uint32_t(ah_));
        }
    }

    // RESAMPLE WHAT THAT SAMPLE FOUND, per SAMPLE and not per frame. The
    // trace just filled the candidate buffer with one bounce per pixel;
    // the two resampling passes turn it into what the NEXT trace shades
    // from. Run it once a frame at --spf 4 and three quarters of the
    // candidates would be overwritten before anything resampled them.
    //
    // AFTER the trace, never before: the reservoir the tracer reads is
    // last frame's finished one -- see the note at the shading site in
    // Trace.cs.slang -- and running this first would hand it a result built
    // from a candidate buffer this frame has not written yet.
    {
        FALCOR_PROFILE(ctx, "restir");
        runRestir(ctx, uint32_t(tick_));
    }

    ++frame_;
    ++tick_;

    // -- advance the history, ONCE A FRAME AND NOT ONCE A SAMPLE --------
    //
    // frame_ and tick_ are per SAMPLE and belong here: frame_ counts what
    // is in the film, and tick_ has to move or the samples within a frame
    // would all redraw the same one. prevCam_ is a different kind of
    // quantity. It is the camera the PREVIOUS FRAME was drawn from, and
    // that is the only thing a motion vector can be measured against.
    //
    // Setting it every sample was silent at --spf 1 and catastrophic above
    // it. The second sample of a frame found prevCam_ already holding THIS
    // frame's camera, so it wrote a screen of zero motion -- and the guides
    // are overwritten by each sample, so the zeroes are what DLSS got. A
    // reconstruction handed zero motion while the camera walks does not
    // reproject its history at all: it lays the last frame straight over
    // this one, which is ghosting in its most literal form, and it is
    // worst where the two frames disagree most -- a canopy of needles.
    //
    // The Y menu has a Samples / frame slider that runs to 64, so this was
    // one drag away from anyone.
    //
    // The counter comes from cfg, which already carries the count for the
    // film, so the tracer needs no new call from the app to know where a
    // frame ends. >= rather than == so that lowering the slider mid-run
    // cannot strand the counter above the new total.
    if (++sampleInFrame_ >= (cfg.samplesPerFrame > 0 ? cfg.samplesPerFrame : 1)) {
        sampleInFrame_ = 0;
        prevCam_ = cam;
        for (int i = 0; i < 12; ++i) heldPrev_[i] = held_[i];
        heldPrevShown_ = heldShown_;
        heldPrevWhich_ = heldWhich_;
        havePrev_ = true;
    }
}

bool Tracer::reconstruct(Falcor::RenderContext *ctx, Dlss &dlss) {
    if (frozen) return true;   // (the web panel is over the frame -- see Tracer::frozen)
    if (!denoise_ || !dlssOut_) return false;
    if (!dlss.resize(ctx, uint2(uint32_t(w_), uint32_t(h_)),
                     uint2(uint32_t(ow_), uint32_t(oh_)), quality_))
        return false;

    Dlss::Inputs in;
    in.color = color_.get();
    in.output = dlssOut_.get();
    in.depth = guideDepth_.get();
    in.motion = guideMotion_.get();
    in.diffuseAlbedo = guideAlbedo_.get();
    in.specularAlbedo = guideSpecular_.get();
    in.normalRoughness = guideNormRough_.get();
    // THE SIGN IS THE CLASSIC TRAP. DLSS defines the jitter the way a
    // rasteriser applies it -- an offset added to the projection, which
    // moves the image +jitter pixels. This tracer instead builds the ray
    // for pixel + jitter, which moves the image -jitter. The two
    // conventions are opposites, and getting it wrong does not look broken:
    // it looks like an image that is slightly soft and never quite
    // resolves, which is indistinguishable from the denoiser being bad.
    in.jitterX = -lastJitter_.x;
    in.jitterY = -lastJitter_.y;
    in.reset = resetHistory_;
    in.subW = uint32_t(aw_);   // the subrect traced this frame -- see setActiveSize
    in.subH = uint32_t(ah_);
    const bool ok = dlss.evaluate(ctx, in);
    if (!ok) {   // said once: a refused subrect falls back to the raw film (dynamic resolution)
        static int told = 0;
        if (told++ < 3)
            std::printf("dlss: evaluate refused at %dx%d of %dx%d -- %s (range %ux%u .. %ux%u)\n", aw_, ah_, w_, h_,
                        dlss.status().c_str(), dlss.rangeMin().x, dlss.rangeMin().y, dlss.rangeMax().x,
                        dlss.rangeMax().y);
    }
    resetHistory_ = false;
    return ok;
}

// THE GRAIN OUT BEFORE FSR -- shaders/FsrPrefilter.cs.slang says what and why. color_ in, color_ out: pass 0
// (albedo out, fireflies clamped) then V2_FSR_DENOISE a-trous steps (default 3: 1, 2, 4 pixels), 0 = off.
void Tracer::prefilterForFsr(Falcor::RenderContext *ctx) {
    static const int kSteps = std::getenv("V2_FSR_DENOISE") ? std::atoi(std::getenv("V2_FSR_DENOISE")) : 3;
    if (kSteps <= 0 || !color_ || !guideDepth_) return;
    if (!fsrPrefilter_) fsrPrefilter_ = ComputePass::create(device_, "v1/shaders/FsrPrefilter.cs.slang", "main");
    if (!fsrPingA_ || fsrPingA_->getWidth() != uint32_t(w_) || fsrPingA_->getHeight() != uint32_t(h_)) {
        const Falcor::ResourceBindFlags rw =
            Falcor::ResourceBindFlags::ShaderResource | Falcor::ResourceBindFlags::UnorderedAccess;
        fsrPingA_ = device_->createTexture2D(w_, h_, ResourceFormat::RGBA32Float, 1, 1, nullptr, rw);
        fsrPingA_->setName("v2::fsrPingA");
        fsrPingB_ = device_->createTexture2D(w_, h_, ResourceFormat::RGBA32Float, 1, 1, nullptr, rw);
        fsrPingB_->setName("v2::fsrPingB");
    }
    static const float kTol = std::getenv("V2_FSR_PLANE") ? float(std::atof(std::getenv("V2_FSR_PLANE"))) : 0.004f;
    const V6Camera &c = prevCam_;   // this frame's camera (renderSample stamps it at its end)
    auto run = [&](const Falcor::ref<Texture> &src, const Falcor::ref<Texture> &dst, int step, bool first, bool last) {
        auto var = fsrPrefilter_->getRootVar();
        var["gIn"] = src;
        var["gAlbedo"] = guideAlbedo_;
        var["gSpecAlbedo"] = guideSpecular_;
        var["gNormRough"] = guideNormRough_;
        var["gDepth"] = guideDepth_;
        var["gOut"] = dst;
        auto cb = var["gPrefilterCB"];
        cb["gDim"] = uint2(uint32_t(w_), uint32_t(h_));
        cb["gStep"] = step;
        cb["gFirst"] = first ? 1u : 0u;
        cb["gLast"] = last ? 1u : 0u;
        cb["gNear"] = kDepthNear;
        cb["gFar"] = kDepthFar;
        cb["gPlaneTol"] = kTol;
        cb["gCamU"] = c.u;
        cb["gHalfW"] = c.halfW;
        cb["gCamV"] = c.v;
        cb["gHalfH"] = c.halfH;
        cb["gCamW"] = c.w;
        cb["gNormalPow"] = 64.0f;
        fsrPrefilter_->execute(ctx, uint32_t(w_), uint32_t(h_));
    };
    run(color_, fsrPingA_, 1, true, false);
    Falcor::ref<Texture> src = fsrPingA_, other = fsrPingB_;
    for (int i = 0; i < kSteps; ++i) {
        const bool last = i == kSteps - 1;
        const Falcor::ref<Texture> dst = last ? color_ : other;
        run(src, dst, 1 << i, false, last);
        other = src;
        src = dst;
    }
}

// AMD FSR IN RAY RECONSTRUCTION'S PLACE (render/fsr.h) -- the same three of its inputs (no albedo or normals: FSR
// does not take them), the same jitter sign (see above), the same output surface the tone map reads
bool Tracer::reconstruct(Falcor::RenderContext *ctx, Fsr &fsr, float frameMs) {
    if (frozen) return true;   // (the web panel is over the frame -- see Tracer::frozen)
    if (!denoise_ || !dlssOut_) return false;
    if (!fsr.resize(ctx, uint2(uint32_t(w_), uint32_t(h_)), uint2(uint32_t(ow_), uint32_t(oh_)))) return false;
    Fsr::Inputs in;
    in.color = color_.get();
    in.output = dlssOut_.get();
    in.depth = guideDepth_.get();
    in.motion = guideMotion_.get();
    in.jitterX = -lastJitter_.x;
    in.jitterY = -lastJitter_.y;
    in.reset = resetHistory_;
    in.subW = uint32_t(aw_);
    in.subH = uint32_t(ah_);
    in.frameMs = frameMs > 0.0f ? frameMs : 16.7f;
    in.nearZ = kDepthNear;
    in.farZ = kDepthFar;
    in.fovY = 2.0f * std::atan(prevCam_.halfH > 0.0f ? prevCam_.halfH : 0.384f);
    {
        FALCOR_PROFILE(ctx, "fsr prefilter");
        prefilterForFsr(ctx);
    }
    const bool ok = fsr.evaluate(ctx, in);
    if (!ok) {
        static int told = 0;
        if (told++ < 3) std::printf("fsr: evaluate refused at %dx%d -- %s\n", aw_, ah_, fsr.status().c_str());
    }
    resetHistory_ = false;
    return ok;
}

void Tracer::renderVolFog(Falcor::RenderContext *ctx, const V6Camera &cam, float density, float height,
                      bool moving) {
    if (frozen) return;   // (the web panel is over the frame -- see Tracer::frozen)
    if (!volfog_ || !volfog_->active() || !world_ || !world_->tlasRef()) return;
    // TICK, NOT THE SAMPLE COUNT, and the difference is a bug that showed as
    // the fog dragging while you ran.
    //
    // frame_ is "samples in the film for THIS camera" and resetAccumulation
    // zeroes it every time the camera moves. Feeding it to the injection
    // pass meant that while walking, the per-cell jitter was handed the same
    // number every frame -- so every cell re-sampled the SAME point inside
    // itself, the shadow ray returned the same hard 0 or 1 forever, and the
    // penumbra the jitter exists to produce never formed. The temporal blend
    // then held that frozen pattern and only refreshed it where cells
    // shifted, which is what the smearing was. Standing still let frame_
    // climb again and the fog visibly re-converged.
    //
    // tick_ is monotonic and never reset -- it is what the path tracer's own
    // sampler and Halton jitter already use, for exactly this reason.
    volfog_->render(ctx, cam, world_->sky.gpu(), density, height, tick_,
                    world_->tlasRef().get(), moving, world_->tlasFarRef().get(), [&] {
                        float hole[4];
                        world_->farHole(hole);
                        return Falcor::float4(hole[0], hole[1], hole[2], hole[3]);
                    }());
}

void Tracer::traceProbes(Falcor::RenderContext *ctx) {
    if (frozen) return;   // (the web panel is over the frame -- see Tracer::frozen)
    if (!ddgi_ || !ddgi_->available() || !probeTrace_) return;
    if (!world_ || !world_->tlasRef()) return;

    if (!ddgi_->uploadConstants(ctx)) return;

    V6DdgiConsts dc = ddgi_->consts();
    // ddgi.h has no world to ask, so the table offset is filled in here --
    // the probe pass shades its own hits and has to read the same half the
    // main trace does. See V6Params::matBase.
    dc.matBase = world_ ? world_->matBase() : 0u;

    auto var = probeTrace_->getRootVar();
    var["gScene"].setAccelerationStructure(world_->tlasRef());
    var["gSceneFar"].setAccelerationStructure(world_->tlasFarRef());   // (the far trees: World's split)
    var["gTriPool"] = world_->triPool();
    var["gInstances"] = world_->instanceBuffer();
    var["gMaterials"] = world_->materialBuffer();
    var["gProbeRayData"] = Falcor::ref<Texture>(ddgi_->rayData());
    var["gProbeIrradiance"] = Falcor::ref<Texture>(ddgi_->irradiance());
    var["gProbeDistance"] = Falcor::ref<Texture>(ddgi_->distance());
    var["gProbeDataTex"] = Falcor::ref<Texture>(ddgi_->probeData());
    var["gProbeSampler"] = ddgiSampler_;
    var["gProbeCB"]["gDdgi"].setBlob(&dc, sizeof(dc));
    // THE PROBES GET THE SAME SKY THE PRIMARY RAYS DO. Leaving them on the
    // fit while the tracer used the tables would put the indirect fill a
    // different colour from the direct light at every hour where the two
    // models disagree -- which is precisely twilight, where almost all of
    // the light in a wood IS the fill.
    V6Sky sky = world_->sky.gpu();
    sky.atmoOn = (atmo_ && atmo_->active()) ? 1.0f : 0.0f;
    sky.atmoViewHeight = atmo_ ? atmo_->viewHeightKm() : kAtmoGroundR;
    var["gProbeCB"]["gProbeSky"].setBlob(&sky, sizeof(sky));
    if (atmo_ && atmo_->skyView()) {
        var["gProbeAtmoSky"].setTexture(atmo_->skyView());
        var["gProbeAtmoSamp"] = atmo_->sampler();
    }
    var["gProbeCB"]["gProbeSeed"] = uint32_t(0x9E3779B9u);
    var["gProbeCB"]["gProbeTick"] = tick_;
    // FEEDING LAST FRAME'S ATLAS BACK IN is what makes the cache
    // multi-bounce -- see the note at the top of ProbeTrace.cs.slang. It is
    // withheld for the first few frames only because an atlas that has
    // never been blended is not yet zero-meaningful, it is uninitialised.
    var["gProbeCB"]["gProbeUseCache"] = (probeFrames_ > 2u) ? 1 : 0;
    var["gProbeCB"]["gProbePad"] = 0.0f;

    probeTrace_->execute(ctx, uint32_t(ddgi_->raysPerProbe()),
                         uint32_t(ddgi_->numProbes()));

    ddgi_->updateProbes(ctx);
    ++probeFrames_;
}

#if V2_HAS_NRCSDK
void Tracer::runNrcSdkResolve(Falcor::RenderContext *ctx) {
    if (frozen) return;   // (the web panel is over the frame -- see Tracer::frozen)
    if (!nrcSdkOn_ || !nrcSdk_ || !nrcSdk_->configured() || !nrcSdkResolve_) return;
    if (!nrcSdkScratch_ || nrcSdkScratch_->getWidth() != uint32_t(w_) ||
        nrcSdkScratch_->getHeight() != uint32_t(h_)) {
        // Same flags the film uses -- see the tex() lambda in resize(),
        // which is local to it and so not reachable from here.
        const auto rw = Falcor::ResourceBindFlags::ShaderResource |
                        Falcor::ResourceBindFlags::UnorderedAccess;
        nrcSdkScratch_ = device_->createTexture2D(
            uint32_t(w_), uint32_t(h_), ResourceFormat::RGBA32Float, 1, 1, nullptr, rw);
        nrcSdkScratch_->setName("v2::nrcSdkScratch");
    }

    // CLEARED FIRST, because the SDK's resolve mode is ADD. Left dirty it
    // would accumulate its own output frame on frame into a runaway.
    ctx->clearUAV(nrcSdkScratch_->getUAV().get(), Falcor::float4(0.0f));

    // The SDK writes the prediction here rather than into the film. Its own
    // resolve is known good -- its debug views draw the wood -- and this is
    // the only thing that was ever wrong with using it.
    if (!nrcSdk_->resolve(ctx, nrcSdkScratch_.get())) return;
    ctx->uavBarrier(nrcSdkScratch_.get());
    auto var = nrcSdkResolve_->getRootVar();
    var["gNrcScratch"] = nrcSdkScratch_;
    var["gAccum"] = accum_;
    var["gColorOut"] = color_;
    var["NrcResolveCB"]["gResolveDim"] = uint2(uint32_t(w_), uint32_t(h_));
    var["NrcResolveCB"]["gResolveKeepFilm"] = keepFilm_ ? 1u : 0u;
    nrcSdkResolve_->execute(ctx, uint32_t(w_), uint32_t(h_));
}
#endif

void Tracer::resolve(Falcor::RenderContext *ctx, const RenderSettings &cfg, bool fromDenoiser,
                 float dt) {
    if (frozen) return;   // (the web panel is over the frame -- see Tracer::frozen)
    if (!display_) return;
    const Falcor::ref<Texture> &src = fromDenoiser ? dlssOut_ : color_;
    const uint2 dim = fromDenoiser ? uint2(uint32_t(ow_), uint32_t(oh_))
                                   : uint2(uint32_t(w_), uint32_t(h_));

    // -- measure, then bloom, then map --------------------------------
    //
    // SIZED FROM `dim` RATHER THAN FROM ow_/oh_, because those two are not
    // the same thing on the route that does not upscale: without Ray
    // Reconstruction the tone map reads the RENDER-resolution image out of
    // a display-resolution texture, and a bloom chain built for the larger
    // of the two would sample a rectangle of it that was never written.
    // resize() no-ops when nothing changed, so this costs a comparison.
    post_.resize(int(dim.x), int(dim.y));
    {
        FALCOR_PROFILE(ctx, "post");
        post_.run(ctx, src, dim.x, dim.y, cfg.exposure, dt);
    }

    auto var = tonemap_->getRootVar();
    var["gSrc"] = src;
    var["gDst"] = display_;
    var["gTonemapCB"]["gDim"] = dim;
    // WHERE THE TRACED SUBRECT ENDS in the render-sized textures the map reads at
    // display resolution (depth, hologram, star sight): uv scale, and the last
    // texel centre a bilinear tap may reach without reading past what was traced
    var["gTonemapCB"]["gRenderUv"] =
        float4(float(aw_) / float(maxi(1, w_)), float(ah_) / float(maxi(1, h_)),
               (float(aw_) - 0.5f) / float(maxi(1, w_)), (float(ah_) - 0.5f) / float(maxi(1, h_)));
    var["gTonemapCB"]["gCrt"] = crt;
    var["gTonemapCB"]["gExposure"] = cfg.exposure;
    var["gTonemapCB"]["gToe"] = cfg.shadowLift;
    var["gTonemapCB"]["gDeepLift"] = cfg.deepLift;
    var["gTonemapCB"]["gDeepRange"] = cfg.deepRange;

    // The flare. gFlare 0 disables the whole block in the shader.
    var["gFlareDepth"].setTexture(guideDepth_);
    var["gHolo"].setTexture(holo_);   // the build hologram -- see setBuildHolo
    var["gItemGlass"].setTexture(itemGlass_);   // the E menu's glass items, display-sized
    var["gTonemapCB"]["gItemGlassDim"] = uint2(itemGlass_->getWidth(), itemGlass_->getHeight());
    var["gTonemapCB"]["gItemGlassOn"] = glassItems ? 1u : 0u;
    // THE STARS, at display resolution (Stars.slang): the catalogue, the
    // trace's clear sight, the day clock that turns them and the wall clock
    // they shimmer on
    if (!stars_.ready()) stars_.init(device_);
    var["gStarDir"] = stars_.dir();
    var["gStarColour"] = stars_.colour();
    var["gStarCells"] = stars_.cells();
    var["gStarVis"].setTexture(starVis_);
    // THE IN-WORLD WORDS, drawn by the tone map after the denoiser (2026-10-07) --
    // the slots the trace used to read, the eye they were placed for, and the
    // depth mapping that lets the scene hide them. See gTextCB in Tonemap.cs.slang.
    // LIVE SLOTS PACKED TO THE FRONT, and their count: the shader loops over those
    // only, so a frame with no word costs the tone map one compare a pixel
    // ...AND WHICH OF THEM ARE A 3D MENU'S (user 2026-10-18: the menus are never hidden by the world): every slot but
    // a dropped stack's plain count (kHoloDrop0.., which the settings borrow for their switch strip and keybind list --
    // pad0 > 1.5 there) and cinema's names over the animal it follows
    V2Holo live[kHoloSlots] = {};
    uint32_t nLive = 0, onTop = 0, onTop2 = 0;
    for (int i = 0; i < kHoloSlots; ++i)
        if (holo[i].cell > 0.0f && holo[i].count > 0u) {
            const bool dropWord = i >= kHoloDrop0 && i < kHoloDrop0 + kHoloDrops && holo[i].pad0 < 1.5f;
            const bool cineName = i >= kHoloName0 && i < kHoloName0 + kHoloNames;
            // (two 32-bit masks: a live slot beyond the 64th is depth-tested)
            if (!dropWord && !cineName && nLive < 32u) onTop |= 1u << nLive;
            else if (!dropWord && !cineName && nLive < 64u) onTop2 |= 1u << (nLive - 32u);
            live[nLive++] = holo[i];
        }
    var["gTextCB"]["gText"].setBlob(live, sizeof(live));
    var["gTextCB"]["gTextCount"] = nLive;
    var["gTextCB"]["gTextOnTop"] = onTop;
    var["gTextCB"]["gTextOnTop2"] = onTop2;
    V2Glass liveGlass[kGlassBoxes] = {};
    uint32_t nGlass = 0;
    for (int i = 0; i < kGlassBoxes; ++i)
        if (glass[i].n > 0.0f) liveGlass[nGlass++] = glass[i];
    var["gTextCB"]["gGlass"].setBlob(liveGlass, sizeof(liveGlass));
    var["gTextCB"]["gGlassCount"] = nGlass;
    var["gTextCB"]["gKeyText"].setBlob(keyText, sizeof(keyText));   // the 3D menu's keybind list
    var["gTextCB"]["gTextEye"] = flareCam_.pos;
    var["gTextCB"]["gTextNear"] = kDepthNear;
    var["gTextCB"]["gTextFar"] = kDepthFar;
    var["gTextCB"]["gDome"] = dome;
    var["gTextCB"]["gDomeStyle"] = domeStyle;
    var["gTonemapCB"]["gSkyTime"] = skyTime;
    var["gTonemapCB"]["gStarTime"] = waterTime;
    var["gFlareSamp"] = ddgiSampler_;
    const V6Sky sky = world_ ? world_->sky.gpu() : V6Sky{};
    var["gTonemapCB"]["gSunDir"] = sky.sunDir;
    var["gTonemapCB"]["gFlare"] = flare;
    var["gTonemapCB"]["gCamRight"] = flareCam_.u;
    var["gTonemapCB"]["gTanH"] = flareCam_.halfH;
    var["gTonemapCB"]["gCamUp"] = flareCam_.v;
    var["gTonemapCB"]["gAspect"] = flareCam_.halfH > 0.0f ? flareCam_.halfW / flareCam_.halfH : 1.0f;
    var["gTonemapCB"]["gCamFwd"] = flareCam_.w;
    var["gTonemapCB"]["gSunCosR"] = flareSunCosR;
    // ...AND THE MOON'S, at a fraction of it. The moon is the same
    // geometry to this shader -- a small bright disc -- so it takes the
    // same glare rather than a second effect, at moonFlare's own strength.
    // Its angular radius is its own: the two discs subtend nearly the same
    // angle in the sky but this engine draws them at different sizes, so
    // borrowing the sun's would put the moon's halo around the wrong circle.
    var["gTonemapCB"]["gMoonDir"] = sky.moonDir;
    var["gTonemapCB"]["gMoonFlare"] = flare * moonFlare;
    var["gTonemapCB"]["gMoonCosR"] = flareMoonCosR;
    var["gTonemapCB"]["gVignette"] = vignette;

    // The bloom, and the stop. Both resources are bound every frame whether
    // or not they are read -- the placeholder stands in for the chain when
    // there is no bloom -- for the reason spelled out over the demodulation
    // bindings above: reflection comes from the shader, not from the host's
    // intentions.
    const bool bloomOn = post_.bloomActive();
    var["gBloom"] = bloomOn ? post_.bloomTexture() : ddgiPlaceholder_;
    var["gExposureState"] = post_.exposureState();
    var["gTonemapCB"]["gBloomStrength"] = bloomOn ? post_.bloom : 0.0f;
    var["gTonemapCB"]["gUseAuto"] = post_.exposureActive() ? 1u : 0u;

    {
        FALCOR_PROFILE(ctx, "map");
        tonemap_->execute(ctx, dim.x, dim.y);
    }
    displayW_ = int(dim.x);
    displayH_ = int(dim.y);
}

// display_ and shot_ are RGBA16Float -- see resize
static float halfToFloat(uint16_t h) {
    const uint32_t sign = uint32_t(h & 0x8000u) << 16, exp = (h >> 10) & 0x1Fu, man = h & 0x3FFu;
    uint32_t bits;
    if (exp == 0) {
        if (man == 0) {
            bits = sign;
        } else {   // subnormal: normalise it
            int e = -1;
            uint32_t m = man;
            do { ++e; m <<= 1; } while ((m & 0x400u) == 0);
            bits = sign | uint32_t(127 - 15 - e) << 23 | (m & 0x3FFu) << 13;
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | man << 13;
    } else {
        bits = sign | (exp + 112u) << 23 | man << 13;
    }
    float f;
    std::memcpy(&f, &bits, sizeof f);
    return f;
}

bool Tracer::writePng(Falcor::RenderContext *ctx, const std::string &path) {
    if (!display_ || displayW_ <= 0) return false;
    const std::vector<uint8_t> raw = ctx->readTextureSubresource(display_.get(), 0);
    const size_t n = size_t(displayW_) * size_t(displayH_);
    // The display texture is allocated at the OUTPUT size and the tone map
    // may have filled only the traced sub-rectangle of it, so the rows are
    // strided by the full width even when fewer were written.
    const size_t stride = size_t(ow_);
    if (raw.size() < size_t(ow_) * size_t(oh_) * 4 * sizeof(uint16_t)) return false;

    const uint16_t *src = reinterpret_cast<const uint16_t *>(raw.data());
    std::vector<uint8_t> rgba(n * 4);
    for (int y = 0; y < displayH_; ++y)
        for (int x = 0; x < displayW_; ++x) {
            const size_t s = (size_t(y) * stride + size_t(x)) * 4;
            const size_t d = (size_t(y) * size_t(displayW_) + size_t(x)) * 4;
            for (int c = 0; c < 3; ++c) rgba[d + c] = encodeSrgb(halfToFloat(src[s + c]));
            rgba[d + 3] = 255;
        }
    Falcor::Bitmap::saveImage(path, uint32_t(displayW_), uint32_t(displayH_),
                              Falcor::Bitmap::FileFormat::PngFile,
                              Falcor::Bitmap::ExportFlags::None, ResourceFormat::RGBA8Unorm,
                              true, rgba.data());
    return true;
}

bool Tracer::takeCapture(Falcor::RenderContext *ctx, const std::string &path) {
    if (!shot_ || shotW_ <= 0) return false;
    std::vector<uint8_t> raw = ctx->readTextureSubresource(shot_.get(), 0);
    if (raw.size() < size_t(shotStride_) * size_t(shotRows_) * 4 * sizeof(uint16_t)) return false;
    const int w = shotW_, h = shotH_, stride = shotStride_;
    std::thread([raw = std::move(raw), w, h, stride, path]() {
        const uint16_t *src = reinterpret_cast<const uint16_t *>(raw.data());
        std::vector<uint8_t> rgba(size_t(w) * size_t(h) * 4);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t s = (size_t(y) * size_t(stride) + size_t(x)) * 4;
                const size_t d = (size_t(y) * size_t(w) + size_t(x)) * 4;
                for (int c = 0; c < 3; ++c) rgba[d + c] = encodeSrgb(halfToFloat(src[s + c]));
                rgba[d + 3] = 255;
            }
        Falcor::Bitmap::saveImage(path, uint32_t(w), uint32_t(h), Falcor::Bitmap::FileFormat::PngFile,
                                  Falcor::Bitmap::ExportFlags::None, ResourceFormat::RGBA8Unorm, true,
                                  rgba.data());
    }).detach();
    return true;
}

// THE GROUND'S BINDINGS (TraceGround.slang): the clipmap's slices and each
// level's corner, or a 1x1 zero and "off".
// V2_GROUND_STATS: what the ground's walk cost since the last call, by kind of ray
// (camera, bounce, sun: rays, steps, levels walked), and cleared. Reads the GPU
// buffer back -- a stall -- so only ever once a second.
bool Tracer::groundStats(Falcor::RenderContext *ctx, uint32_t out[9]) {
    if (!groundStats_) return false;
    groundStats_->getBlob(out, 0, 36);
    ctx->clearUAV(groundStats_->getUAV().get(), Falcor::uint4(0));
    return true;
}

void Tracer::bindGround(const Falcor::ShaderVar &var, float pixelCone) {
    // THE CONES -- see TraceGround.slang's level of detail: the camera's is one
    // pixel; a bounce takes blocks 5% of its distance across, a shadow ray 3%
    // (the prototype's, measured 2026-10-09)
    static const float kConeBounce = std::getenv("V2_GROUND_CONE_B") ? float(std::atof(std::getenv("V2_GROUND_CONE_B"))) : 0.05f;
    static const float kConeShadow = std::getenv("V2_GROUND_CONE_S") ? float(std::atof(std::getenv("V2_GROUND_CONE_S"))) : 0.03f;
    // V2_GROUND_CONE_C=<x>: a MEASURING override of the camera's cone (0: no level of detail for camera rays)
    static const float kConeCam = std::getenv("V2_GROUND_CONE_C") ? float(std::atof(std::getenv("V2_GROUND_CONE_C"))) : -1.0f;
    // V2_GROUND_DEBUG=1: every ground hit painted by its level (side faces darker) -- a measuring switch
    static const float kGroundDebug = std::getenv("V2_GROUND_DEBUG") ? float(std::atof(std::getenv("V2_GROUND_DEBUG"))) : 0.0f;
    var["gClipCB"]["gClip1"] = Falcor::float4(kConeCam >= 0.0f ? kConeCam : pixelCone, kConeBounce, kConeShadow, kGroundDebug);
    // SECONDARY RAYS BY DISTANCE (TraceGround.slang traceGround's `jump`, 2026-10-10):
    // a bounce walks columns ~t * jumpB wide, a sun ray ~t * jumpS, and a bounce
    // looks for the ground only reachM out. V2_GROUND_JUMP_B / _S / V2_GROUND_REACH
    // are MEASURING overrides.
    static const float kJumpB = std::getenv("V2_GROUND_JUMP_B") ? float(std::atof(std::getenv("V2_GROUND_JUMP_B"))) : 1.0f / 32.0f;
    static const float kJumpS = std::getenv("V2_GROUND_JUMP_S") ? float(std::atof(std::getenv("V2_GROUND_JUMP_S"))) : 1.0f / 64.0f;
    static const float kReach = std::getenv("V2_GROUND_REACH") ? float(std::atof(std::getenv("V2_GROUND_REACH"))) : 400.0f;
    // V2_GROUND_TMIN=<m>: a MEASURING switch -- secondary rays start looking for the ground that far out
    static const float kTMin = std::getenv("V2_GROUND_TMIN") ? float(std::atof(std::getenv("V2_GROUND_TMIN"))) : 0.0f;
    var["gClipCB"]["gClip2"] = Falcor::float4(kJumpB, kJumpS, kReach, kTMin);
    static const float kSteps = std::getenv("V2_GROUND_STEPS") ? float(std::atof(std::getenv("V2_GROUND_STEPS"))) : 384.0f;
    static const bool kStats = std::getenv("V2_GROUND_STATS") != nullptr;
    // the sun's own columns with the mesh up: this far, metres (V2_GROUND_SUNSOFT)
    // (1 m, DOUBLED -- user 2026-10-30: "double the circumference of the grass shadows" -> "shadows under the grass": a
    //  blade's shadow reaches only this far along the sun's ray before the mesh, which has no grass, answers; 0.5 m was
    //  the Kebler gate's cut from 2)
    static const float kSunSoft = std::getenv("V2_GROUND_SUNSOFT") ? float(std::atof(std::getenv("V2_GROUND_SUNSOFT"))) : 1.0f;
    const bool meshOn = groundMeshVerts != nullptr && gV2MeshOffDbg == 0;   // (TEMP: the watcher's meshoff -- app_sun.cpp)
    var["gClipCB"]["gClip3"] = Falcor::float4(kSteps, kStats ? 1.0f : 0.0f, meshOn ? 1.0f : 0.0f, kSunSoft);
    if (!groundStats_) groundStats_ = device_->createBuffer(36);   // 3 kinds x (rays, steps, levels), uint
    var["gGroundStats"] = groundStats_;
    var["gGroundVerts"] = meshOn ? groundMeshVerts : groundStats_;   // any buffer when there is none
    var["gClipCB"]["gClip4"] = groundFar;
    // V2_GROUND_JUMP_C: the camera's band as a multiple of its pixel cone (the column it
    // walks stays under 1/x of a pixel's footprint); 0 = the old unbanded walk
    static const float kJumpC = std::getenv("V2_GROUND_JUMP_C") ? float(std::atof(std::getenv("V2_GROUND_JUMP_C"))) : 0.0f;
    static const float kStartMip = std::getenv("V2_GROUND_STARTMIP") ? float(std::atof(std::getenv("V2_GROUND_STARTMIP"))) : 1.0f;
    static const float kCamSoft = std::getenv("V2_CAM_SOFT_M") ? float(std::atof(std::getenv("V2_CAM_SOFT_M"))) : 0.0f;
    static const float kSkySoft = std::getenv("V2_GROUND_SKYSOFT") ? float(std::atof(std::getenv("V2_GROUND_SKYSOFT"))) : -1.0f;   // -1: as the sun (measured: the mesh-only sky saved nothing)
    var["gClipCB"]["gClip5"] = Falcor::float4(kJumpC, kStartMip, kCamSoft, kSkySoft);
    static const float kSkyDepth = std::getenv("V2_SKY_NEE_DEPTH") ? float(std::atof(std::getenv("V2_SKY_NEE_DEPTH"))) : 99.0f;
    // (w: the ground's datum, m ASL -- the canyon's strata are colours by height above the sea, TraceGround.slang)
    // (INDOORS no vertex samples the sky as a light -- -1: the vr showcase's room shuts it out, and its shadow rays,
    //  which pass the room's walls, would bring it in anyway)
    var["gClipCB"]["gClip6"] = Falcor::float4(indoors ? -1.0f : kSkyDepth, graniteSoil ? 1.0f : 0.0f, float(place().rock),
                                              ground ? ground->demTiles().datum : 0.0f);
    var["gClipCB"]["gClip8"] = grassWind;      // the swaying grass's disc -- see grassWind
    var["gClipCB"]["gClip9"] = smoothWater;    // the smooth water -- see smoothWater
    var["gClipCB"]["gClip34"] = smoothTiles;   // ...whose waves (WaveWorks' tiles) -- see smoothTiles
    var["gClipCB"]["gClip37"] = surf;          // ...the shore's surf -- see surf
    var["gClipCB"]["gClip42"] = rippleTex ? ripple : Falcor::float4(0.0f);   // ...the pond's ripples -- see ripple
    for (int i = 0; i < kWakeN; ++i) var["gClipCB"]["gWake"][i] = i < wakeN ? wake[i] : Falcor::float4(0.0f);
    var["gClipCB"]["gClip38"] = Falcor::float4(float(wakeN), wakeMode, 0.0f, 0.0f);   // (y: 1 a plane's wash -- washEta)
    var["gClipCB"]["gClip39"] = wakeBoat;      // ...and the boat's wake -- see wake
    var["gClipCB"]["gClip41"] = tunnelRoad;    // the dug road tunnel's road -- see tunnelRoad
    var["gClipCB"]["gShadowCfg"] = shadowCfg;  // [L]'s SHADOWS box -- see shadowCfg
    var["gClipCB"]["gShadowCfg2"] = shadowCfg2;
    var["gClipCB"]["gStrandFade"] = strandFade;
    var["gClipCB"]["gPlantFade0"] = plantFade0;
    var["gClipCB"]["gPlantFade1"] = plantFade1;
    for (int i = 0; i < 4; ++i) var["gClipCB"]["gTunnelPts"][i] = tunnelPts[i];
    // ...zw: THE FAR FOREST's level-of-detail bias (V2_CANOPY_LOD, a MEASURING switch: the camera takes a
    // block of canopy whole this many mips sooner than it would bare ground)
    static const float kCanopyLod = std::getenv("V2_CANOPY_LOD") ? float(std::atof(std::getenv("V2_CANOPY_LOD"))) : 0.0f;
    // ...w: how far the far forest reaches, in the tree models' radii (TraceGround gTexCanopyUp; V2_CANOPY_FAR, 2 = the
    // trees' distance doubled, 0 = to the horizon)
    // (canopyFar: app_frame's, grown out from the models' edge to V2_CANOPY_FAR after a load or a jump -- 0 until it runs)
    var["gClipCB"]["gClip10"] = ground ? Falcor::float4(float(ground->originX), float(ground->originZ), kCanopyLod, canopyFar)
                                       : Falcor::float4(0.0f);
    var["gClipCB"]["gClip11"] = ground ? oldEdge : Falcor::float4(0.0f);
    if (!groundNone_) {
        const uint32_t zero = 0;
        groundNone_ = device_->createTexture2D(1, 1, Falcor::ResourceFormat::R32Uint, 1, 1, &zero,
                                               Falcor::ResourceBindFlags::ShaderResource);
    }
    const bool on = ground && ground->ok && ground->tex;
    // THE CAVES' HOLLOW (ClipGround::setHollow -- TraceGround.slang's gCaveVoid): uploaded once a change; its corner in
    // level 0's walk frame every frame, that frame moving with the eye (gClip12: x, y the corner, z, w its size; z 0 none)
    if (on && ground->hollowW > 0 &&
        ground->hollow.size() == size_t(ground->hollowW) * size_t(ground->hollowD) * size_t(ground->hollowRuns)) {
        if (!caveHollowTex_ || caveHollowVer_ != ground->hollowVer) {
            caveHollowTex_ = device_->createTexture2D(uint32_t(ground->hollowW * ground->hollowRuns), uint32_t(ground->hollowD),
                                                      Falcor::ResourceFormat::R32Uint, 1, 1, ground->hollow.data(),
                                                      Falcor::ResourceBindFlags::ShaderResource);
            caveHollowVer_ = ground->hollowVer;
        }
        var["gCaveVoid"].setTexture(caveHollowTex_);
        // (the spans' coarse air map, made with the hollow's texture -- caveAirSkip; none: the 1 x 1 zero)
        if (caveHollowAirVer_ != ground->hollowVer) {
            caveAir8Tex_ = ground->hollowAir8W > 0 ? device_->createTexture2D(uint32_t(ground->hollowAir8W), uint32_t(ground->hollowAir8D),
                                                                             Falcor::ResourceFormat::R32Uint, 1, 1, ground->hollowAir8.data(),
                                                                             Falcor::ResourceBindFlags::ShaderResource)
                                                   : nullptr;
            caveAir64Tex_ = ground->hollowAir64W > 0 ? device_->createTexture2D(uint32_t(ground->hollowAir64W), uint32_t(ground->hollowAir64D),
                                                                               Falcor::ResourceFormat::R32Uint, 1, 1, ground->hollowAir64.data(),
                                                                               Falcor::ResourceBindFlags::ShaderResource)
                                                     : nullptr;
            caveHollowAirVer_ = ground->hollowVer;
        }
        var["gCaveAir8"].setTexture(caveAir8Tex_ ? caveAir8Tex_ : groundNone_);
        var["gCaveAir64"].setTexture(caveAir64Tex_ ? caveAir64Tex_ : groundNone_);
        var["gClipCB"]["gClip12"] = Falcor::float4(ground->hollowC0(), ground->hollowC1(), float(ground->hollowW),
                                                   float(ground->hollowD));
        // (caves 2 step 3: how many runs a column, and whether the ground draws the cave's rock -- see gClip19)
        var["gClipCB"]["gClip19"] = Falcor::float4(float(ground->hollowRuns), ground->hollowRuns > 1 ? 1.0f : 0.0f, 0.0f, 0.0f);
    } else {
        var["gCaveVoid"].setTexture(groundNone_);
        var["gCaveAir8"].setTexture(groundNone_);
        var["gCaveAir64"].setTexture(groundNone_);
        var["gClipCB"]["gClip12"] = Falcor::float4(0.0f);
        var["gClipCB"]["gClip19"] = Falcor::float4(0.0f);
    }
    var["gClipCB"]["gClip13"] = Falcor::float4(cavePortalC.x, cavePortalC.y, cavePortalC.z, cavePortalShare);
    // THE ROADS (ClipGround::loadRoads -- TraceGround's roadPaint): the segments 2 texels each in rows of 2048, the grid's
    // (first, count) pairs, the index list in rows of 4096 -- uploaded once a change; 1 x 1 zeros without
    {
        if (!roadNoneF4_) {
            const float z4[4] = {0, 0, 0, 0};
            const uint32_t z2[2] = {0, 0};
            roadNoneF4_ = device_->createTexture2D(1, 1, Falcor::ResourceFormat::RGBA32Float, 1, 1, z4, Falcor::ResourceBindFlags::ShaderResource);
            roadNoneU2_ = device_->createTexture2D(1, 1, Falcor::ResourceFormat::RG32Uint, 1, 1, z2, Falcor::ResourceBindFlags::ShaderResource);
        }
        const bool roadsOn = on && !ground->roads.empty() && ground->roadGW > 0;
        if (roadsOn && (!roadSegTex_ || roadVer_ != ground->roadVer)) {
            const size_t texels = ground->roads.size() * 2, rowsS = (texels + 2047) / 2048;
            std::vector<float> seg(rowsS * 2048 * 4, 0.0f);
            std::memcpy(seg.data(), ground->roads.data(), ground->roads.size() * sizeof(ClipGround::RoadSeg));
            roadSegTex_ = device_->createTexture2D(2048, uint32_t(rowsS), Falcor::ResourceFormat::RGBA32Float, 1, 1, seg.data(),
                                                   Falcor::ResourceBindFlags::ShaderResource);
            roadCellTex_ = device_->createTexture2D(uint32_t(ground->roadGW), uint32_t(ground->roadGH), Falcor::ResourceFormat::RG32Uint,
                                                    1, 1, ground->roadCell.data(), Falcor::ResourceBindFlags::ShaderResource);
            const size_t rowsI = (ground->roadIdx.size() + 4095) / 4096;
            std::vector<uint32_t> idx(rowsI * 4096, 0u);
            std::copy(ground->roadIdx.begin(), ground->roadIdx.end(), idx.begin());
            roadIdxTex_ = device_->createTexture2D(4096, uint32_t(rowsI), Falcor::ResourceFormat::R32Uint, 1, 1, idx.data(),
                                                   Falcor::ResourceBindFlags::ShaderResource);
            roadVer_ = ground->roadVer;
        }
        var["gRoadSeg"].setTexture(roadsOn ? roadSegTex_ : roadNoneF4_);
        var["gRoadCell"].setTexture(roadsOn ? roadCellTex_ : roadNoneU2_);
        var["gRoadIdx"].setTexture(roadsOn ? roadIdxTex_ : groundNone_);
        var["gClipCB"]["gClip29"] = roadsOn ? Falcor::float4(ground->roadX0, ground->roadZ0, ground->roadCellM, 1.0f) : Falcor::float4(0.0f);
        // (.z: V2_NO_ROCK_DETAIL=1 -- a measuring switch: the mountain rock's jointed look off, TraceGround.slang)
        static const float kNoRockDetail = std::getenv("V2_NO_ROCK_DETAIL") ? 1.0f : 0.0f;
        static const float kNoFarRr = std::getenv("V2_NO_RR_SCALE") ? 1.0f : 0.0f;   // (.w: the deep roulette's scale off -- Trace.cs.slang)
        var["gClipCB"]["gClip30"] = roadsOn ? Falcor::float4(float(ground->roadGW), float(ground->roadGH), kNoRockDetail, kNoFarRr)
                                            : Falcor::float4(0.0f, 0.0f, kNoRockDetail, kNoFarRr);
    }
    // THE RIVERS (ClipGround::loadRivers -- TraceGround's riverFlow): laid out as the roads'; 1 x 1 zeros without
    {
        const bool riversOn = on && !ground->rivers.empty() && ground->riverGW > 0;
        if (riversOn && (!riverSegTex_ || riverVer_ != ground->riverVer)) {
            const size_t texels = ground->rivers.size() * 2, rowsS = (texels + 2047) / 2048;
            std::vector<float> seg(rowsS * 2048 * 4, 0.0f);
            std::memcpy(seg.data(), ground->rivers.data(), ground->rivers.size() * sizeof(ClipGround::RiverSeg));
            riverSegTex_ = device_->createTexture2D(2048, uint32_t(rowsS), Falcor::ResourceFormat::RGBA32Float, 1, 1, seg.data(),
                                                    Falcor::ResourceBindFlags::ShaderResource);
            riverCellTex_ = device_->createTexture2D(uint32_t(ground->riverGW), uint32_t(ground->riverGH), Falcor::ResourceFormat::RG32Uint,
                                                     1, 1, ground->riverCell.data(), Falcor::ResourceBindFlags::ShaderResource);
            const size_t rowsI = (ground->riverIdx.size() + 4095) / 4096;
            std::vector<uint32_t> idx(rowsI * 4096, 0u);
            std::copy(ground->riverIdx.begin(), ground->riverIdx.end(), idx.begin());
            riverIdxTex_ = device_->createTexture2D(4096, uint32_t(rowsI), Falcor::ResourceFormat::R32Uint, 1, 1, idx.data(),
                                                    Falcor::ResourceBindFlags::ShaderResource);
            riverVer_ = ground->riverVer;
        }
        var["gRiverSeg"].setTexture(riversOn ? riverSegTex_ : roadNoneF4_);
        var["gRiverCell"].setTexture(riversOn ? riverCellTex_ : roadNoneU2_);
        var["gRiverIdx"].setTexture(riversOn ? riverIdxTex_ : groundNone_);
        var["gClipCB"]["gClip35"] = riversOn ? Falcor::float4(ground->riverX0, ground->riverZ0, ground->riverCellM, 1.0f) : Falcor::float4(0.0f);
        var["gClipCB"]["gClip36"] = riversOn ? Falcor::float4(float(ground->riverGW), float(ground->riverGH), 0.0f, 0.0f) : Falcor::float4(0.0f);
    }
    // THE FAR FOREST'S HAND-OFF MAP (treeFilled -- TraceGround's gTreeFilled, gClip16): uploaded once a change
    if (on && treeFilledC.z > 0.0f && treeFilled.size() == size_t(treeFilledC.z) * size_t(treeFilledC.z)) {
        if (!treeFilledTex_ || treeFilledTexVer_ != treeFilledVer) {
            treeFilledTex_ = device_->createTexture2D(uint32_t(treeFilledC.z), uint32_t(treeFilledC.z), Falcor::ResourceFormat::R32Uint,
                                                      1, 1, treeFilled.data(), Falcor::ResourceBindFlags::ShaderResource);
            treeFilledTexVer_ = treeFilledVer;
        }
        var["gTreeFilled"].setTexture(treeFilledTex_);
        var["gClipCB"]["gClip16"] = treeFilledC;
    } else {
        var["gTreeFilled"].setTexture(groundNone_);
        var["gClipCB"]["gClip16"] = Falcor::float4(0.0f);
    }
    // THE FOREST'S COVER FOR THE FAR GROUND (treeCover -- TraceGround's gTreeCover, gClip31): uploaded once a change
    {
        if (!treeCoverNone_) {
            const uint8_t z1 = 0;
            treeCoverNone_ = device_->createTexture2D(1, 1, Falcor::ResourceFormat::R8Unorm, 1, 1, &z1, Falcor::ResourceBindFlags::ShaderResource);
        }
        const bool coverOn = on && treeCover && treeCoverW > 0 && treeCoverH > 0 &&
                             treeCover->size() == size_t(treeCoverW) * size_t(treeCoverH) && treeCoverC.w > 0.5f;
        if (coverOn && (!treeCoverTex_ || treeCoverTexVer_ != treeCoverVer)) {
            treeCoverTex_ = device_->createTexture2D(uint32_t(treeCoverW), uint32_t(treeCoverH), Falcor::ResourceFormat::R8Unorm, 1, 1,
                                                     treeCover->data(), Falcor::ResourceBindFlags::ShaderResource);
            treeCoverTexVer_ = treeCoverVer;
        }
        var["gTreeCover"].setTexture(coverOn && treeCoverTex_ ? treeCoverTex_ : treeCoverNone_);
        var["gClipCB"]["gClip31"] = coverOn ? treeCoverC : Falcor::float4(0.0f);
        static const float kNoLite = std::getenv("V2_NO_GROUND_LITE") ? 1.0f : 0.0f;   // (.z: a bounce's plain ground off -- measuring)
        var["gClipCB"]["gClip32"] = coverOn ? Falcor::float4(float(treeCoverW), float(treeCoverH), kNoLite, 0.0f)
                                            : Falcor::float4(0.0f, 0.0f, kNoLite, 0.0f);
        // THE FAR TREES' HOLE (World's split -- gSceneFar is not asked inside it: TraceRadiance's farSpans)
        float hole[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        if (world_) world_->farHole(hole);
        var["gClipCB"]["gClip33"] = Falcor::float4(hole[0], hole[1], hole[2], hole[3]);
    }
    // THE GRAND CANYON INSIDE A BIGGER MAP (place.h canyon, user 2026-10-31): its square (world m), its shift, the seam's
    // feather -- TraceGround's canyonHere (the place's own -- tools/tahoe_paste_canyon.py's FEATHER)
    {
        const Place &pl = place();
        var["gClipCB"]["gClip17"] = pl.canyon ? Falcor::float4(float(pl.canyonX0), float(pl.canyonZ0), float(pl.canyonX1),
                                                               float(pl.canyonZ1))
                                              : Falcor::float4(0.0f);
        // (z: the seam sides, + 16 x the corners' radius in whole metres -- canyonHere splits them)
        var["gClipCB"]["gClip18"] = Falcor::float4(pl.canyon ? pl.canyonShift : 0.0f, pl.canyonFeather,
                                                   float(pl.canyonSeams + 16 * int(std::lround(pl.canyonRound))),
                                                   float(pl.canyonWarp));
        // (warp 3: its own shape, place.h canyonMask -- uploaded once; a 1x1 zero without one, canyonHere then the square)
        if (!canyonMaskTex_ || canyonMaskSrc_ != pl.canyonMask.data()) {
            const float zero = 0.0f;
            const bool has = pl.canyonMaskN > 1;
            canyonMaskTex_ = device_->createTexture2D(has ? uint32_t(pl.canyonMaskN) : 1u, has ? uint32_t(pl.canyonMaskN) : 1u,
                                                      Falcor::ResourceFormat::R32Float, 1, 1,
                                                      has ? static_cast<const void *>(pl.canyonMask.data()) : &zero,
                                                      Falcor::ResourceBindFlags::ShaderResource);
            canyonMaskSrc_ = pl.canyonMask.data();
        }
        var["gCanyonMask"].setTexture(canyonMaskTex_);
        // THE FLOOR'S SATELLITE TINT (place.h floorTint, tools/floor_tint.py -- user 2026-11-15): uploaded once a place, an
        // sRGB texture (the shader's Load gives linear reflectance); a 1x1 nothing without one, gClip40.w 0.
        // V2_FLOOR_TINT=<x>: its strength (1 the default; 0 off -- the A/B)
        static const float kFloorTint = std::getenv("V2_FLOOR_TINT") ? float(std::atof(std::getenv("V2_FLOOR_TINT"))) : 1.0f;
        const bool hasTint = pl.floorTintN > 1 && pl.floorTint.size() == size_t(pl.floorTintN) * size_t(pl.floorTintN) * 4u;
        if (!floorTintTex_ || floorTintSrc_ != (hasTint ? pl.floorTint.data() : nullptr)) {
            const uint32_t zero = 0u;
            floorTintTex_ = device_->createTexture2D(hasTint ? uint32_t(pl.floorTintN) : 1u, hasTint ? uint32_t(pl.floorTintN) : 1u,
                                                     Falcor::ResourceFormat::RGBA8UnormSrgb, 1, 1,
                                                     hasTint ? static_cast<const void *>(pl.floorTint.data()) : &zero,
                                                     Falcor::ResourceBindFlags::ShaderResource);
            floorTintSrc_ = hasTint ? pl.floorTint.data() : nullptr;
        }
        var["gFloorTint"].setTexture(floorTintTex_);
        var["gClipCB"]["gClip40"] = hasTint && kFloorTint > 0.0f
                                        ? Falcor::float4(pl.floorTintX0, pl.floorTintZ0, pl.floorTintCell, kFloorTint)
                                        : Falcor::float4(0.0f);
    }
    var["gClipCB"]["gClip14"] = Falcor::float4(cavePortalA.x, cavePortalA.y, cavePortalA.z, 0.0f);
    // the vr showcase's front panel (panelGlow) -- w 0: off
    var["gClipCB"]["gClip20"] = Falcor::float4(panelOrigin.x, panelOrigin.y, panelOrigin.z, panelTex_ && panelPath == panelLoaded_ &&
                                               !panelPath.empty() ? panelUnit : 0.0f);
    var["gClipCB"]["gClip21"] = Falcor::float4(panelMtl, panelFrame, panelCols, panelGain);
    var["gClipCB"]["gClip28"] = Falcor::float4(headCos, headSin, floorMtl, coveR);   // (the vr headset's turn; z its cove's floor, w its radius)
    for (int r = 0; r < 6; ++r) {
        char nm[16];
        std::snprintf(nm, sizeof nm, "gClip%d", 22 + r);
        var["gClipCB"][nm] = Falcor::float4(ring[r][0], ring[r][1], ring[r][2], ring[r][3]);
    }
    var["gClipCB"]["gClip15"] = Falcor::float4(cavePortalB.x, cavePortalB.y, cavePortalB.z, 0.0f);
    if (on) {
        var["gClipH"].setTexture(ground->tex);
        for (int k = 0; k < ClipGround::kLevels; ++k)
        {
            var["gClipCB"]["gClipLevel"][k] = Falcor::float4(ground->cornerLocalX(k), ClipGround::cellM(k),
                                                             ground->cornerLocalZ(k), ground->built[k] ? 1.0f : 0.0f);
            var["gClipCB"]["gClipOff"][k] = Falcor::float4(float(ground->offI(k)), float(ground->offJ(k)), 0.0f, 0.0f);
        }
        var["gClipCB"]["gClip0"] = Falcor::float4(ground->datumY, float(ground->maxH), 1.0f, float(ClipGround::kLevels));
        // THE DATA'S RECTANGLE (the DEM is centred on world 0), in this frame's local metres
        {
            const double hw = 0.5 * double(ground->demTiles().w0), hh = 0.5 * double(ground->demTiles().h0);
            var["gClipCB"]["gClip7"] = Falcor::float4(float(-hw - ground->originX), float(-hh - ground->originZ),
                                                     float(hw - ground->originX), float(hh - ground->originZ));
        }
        // THE PHOTOGRAPH'S 8 COLOURS (geobake's palette; sRGB -> linear)
        for (int q = 0; q < 8; ++q) {
            const bool have = ground->rampCount >= 8 && !std::getenv("V2_NO_PHOTO");
            auto lin = [](uint8_t c) { const float s = float(c) / 255.0f; return s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f); };
            var["gClipCB"]["gPhoto"][q] = have ? Falcor::float4(lin(ground->ramp[q * 3]), lin(ground->ramp[q * 3 + 1]), lin(ground->ramp[q * 3 + 2]), 1.0f)
                                               : Falcor::float4(0.0f);
        }
        return;
    }
    var["gClipH"].setTexture(groundNone_);
    var["gClipCB"]["gClip7"] = Falcor::float4(0.0f);   // no data: no rim
    for (int k = 0; k < ClipGround::kLevels; ++k) var["gClipCB"]["gClipLevel"][k] = Falcor::float4(0.0f);
    var["gClipCB"]["gClip0"] = Falcor::float4(0.0f);
}

// SER's program keeps the camera pass's defines (renderSample flips them on trace_ as settings change), and its vars are
// made again whenever they changed -- making them is the compile, as with trace_ (see syncTraceVars' note)
bool Tracer::serSync() {
    if (!serProg_ || !serTable_ || !trace_) return false;
    Falcor::DefineList dl = trace_->getProgram()->getDefineList();
    dl.add("V2_SER", "1");
    dl.add("NV_HITOBJECT_USE_MACRO_API", "1");
    dl.add("V2_SER_DEPTH", std::getenv("V2_SER_DEPTH") ? std::getenv("V2_SER_DEPTH") : "1");
    const bool changed = serProg_->addDefines(dl);
    if (changed || !serVars_) serVars_ = Falcor::RtProgramVars::create(device_, serProg_, serTable_);
    return serVars_ != nullptr;
}

}  // namespace v2
