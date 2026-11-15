// waveworks.cpp -- see waveworks.h. The GFSDK headers live here alone.
#include "render/waveworks.h"
#include "render/oceanfft.h"

#include "Core/API/Sampler.h"
#include "Core/API/Texture.h"
#include "Core/Pass/ComputePass.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#if V2_HAS_WAVEWORKS
#include "Core/API/NativeHandleTraits.h"
#include <d3d12.h>
#include "GFSDK_WaveWorks.h"
#endif

namespace v2 {

struct WaveWorksWater::Impl {
    bool ok = false;
    std::string status = "not started";
    float tiles[3] = {233.0f, 47.3f, 10.7f};
    float reach = 0.3f;
#if V2_HAS_WAVEWORKS
    Falcor::ref<Falcor::Device> device;
    GFSDK_WaveWorks_Wind_Waves_SimulationHandle sim = nullptr;
    GFSDK_WaveWorks_Wind_Waves_Simulation_Settings settings{};
    GFSDK_WaveWorks_Wind_Waves_Simulation_Parameters params{};
    bool libUp = false;
    void *wrappedNative = nullptr, *wrappedGrad = nullptr;
    Falcor::ref<Falcor::Texture> disp, grad;   // its displacement and gradients arrays, wrapped
    uint32_t size = 0, mips = 1;
    Falcor::ref<Falcor::ComputePass> adapt;
    Falcor::ref<Falcor::Sampler> samp;
    float lastWind = -1.0f, lastDirX = 0.0f, lastDirZ = 0.0f, lastFetch = -1.0f;
    int slot[3] = {0, 1, 2};
    int frames = 0;
    double lastT = -1.0;
#endif
};

WaveWorksWater::WaveWorksWater() : p_(std::make_unique<Impl>()) {}
WaveWorksWater::~WaveWorksWater() { shutdown(); }
bool WaveWorksWater::available() const { return p_->ok; }
const std::string &WaveWorksWater::status() const { return p_->status; }
float WaveWorksWater::tile(int s) const { return p_->tiles[std::clamp(s, 0, 2)]; }
float WaveWorksWater::reach() const { return p_->reach; }

#if !V2_HAS_WAVEWORKS
bool WaveWorksWater::init(const Falcor::ref<Falcor::Device> &, Falcor::RenderContext *) {
    p_->status = "not built in (no engine/external/waveworks at configure time)";
    return false;
}
void WaveWorksWater::shutdown() {}
void WaveWorksWater::update(Falcor::RenderContext *, double, float, float, float, float, OceanFFT &) {}
#else

static const char *wwr(gfsdk_wwresult r) {
    return r == gfsdk_wwresult_OK ? "ok" : r == gfsdk_wwresult_NONE ? "none" : r == gfsdk_wwresult_WOULD_BLOCK ? "would block"
         : r == gfsdk_wwresult_FAIL ? "fail" : "internal error";
}

bool WaveWorksWater::init(const Falcor::ref<Falcor::Device> &device, Falcor::RenderContext *ctx) {
    Impl &m = *p_;
    if (m.ok) return true;
    m.device = device;
    gfsdk_wwresult r = GFSDK_WaveWorks_Init(nullptr, GFSDK_WAVEWORKS_API_GUID);
    if (r != gfsdk_wwresult_OK) {
        m.status = std::string("GFSDK_WaveWorks_Init: ") + wwr(r);
        return false;
    }
    m.libUp = true;
    // THE SEA: a 400 m period -- cascades of 400, then each a cascade_to_cascade_scale smaller (x5.23: 76.5, 14.6, 2.8);
    // the three nearest ~76 / 15 / 3 m are picked once the rendering data says the scale (update; V2_WW_SEA: our 233 / 47 / 10.7)
    m.settings.detail_level = GFSDK_WaveWorks_Simulation_DetailLevel_High;
    m.settings.simulation_api = GFSDK_WaveWorks_Simulation_API_Compute;
    m.settings.simulation_period = std::getenv("V2_WW_PERIOD") ? float(std::atof(std::getenv("V2_WW_PERIOD"))) : 400.0f;
    m.settings.use_Beaufort_scale = false;
    m.settings.enable_CPU_driven_displacement_calculation = false;
    m.settings.enable_GPU_driven_displacement_calculation = false;
    m.settings.num_readback_FIFO_entries = 0;
    m.settings.CPU_simulation_threading_model = GFSDK_WaveWorks_Simulation_CPU_Threading_Model_Automatic;
    m.settings.num_GPUs = 1;
    m.settings.enable_GPU_timers = false;
    m.settings.enable_CPU_timers = false;
    GFSDK_WaveWorks_Wind_Waves_Simulation_Parameters &q = m.params;
    q.base_wind_direction = {1.0f, 0.0f};
    q.base_wind_speed = 5.0f;
    q.base_wind_distance = 15.0f;   // km
    q.base_wind_dependency = 0.9f;
    q.base_spectrum_peaking = 3.3f;
    q.base_small_waves_cutoff_length = 0.0f;
    q.base_small_waves_cutoff_power = 0.0f;
    q.base_amplitude_multiplier = 1.0f;
    q.swell_wind_direction = {1.0f, 0.0f};
    q.swell_wind_speed = 0.0f;   // a lake: no distant swell
    q.swell_wind_distance = 100.0f;
    q.swell_wind_dependency = 1.0f;
    q.swell_spectrum_peaking = 3.3f;
    q.swell_small_waves_cutoff_length = 0.0f;
    q.swell_small_waves_cutoff_power = 0.0f;
    q.swell_amplitude_multiplier = 0.0f;
    q.lateral_multiplier = 1.0f;
    q.time_scale = 1.0f;
    q.uv_warping_amplitude = 0.0f;   // (the adapter samples by tile: no warp)
    q.uv_warping_frequency = 1.0f;
    q.foam_whitecaps_threshold = 0.9f;
    q.foam_generation_threshold = 0.3f;
    q.foam_generation_amount = 0.05f;
    q.foam_dissipation_speed = 0.8f;
    q.foam_falloff_speed = 0.95f;
    ID3D12Device *d3d = device->getNativeHandle().as<ID3D12Device *>();
    ID3D12CommandQueue *queue = ctx->getLowLevelData()->getCommandQueueNativeHandle().as<ID3D12CommandQueue *>();
    if (!d3d || !queue) {
        m.status = "no native D3D12 device/queue";
        return false;
    }
    r = GFSDK_WaveWorks_Wind_Waves_Simulation_CreateDirectX12(d3d, queue, /*enable_graphics=*/true, m.settings, m.params, &m.sim);
    if (r != gfsdk_wwresult_OK || !m.sim) {
        m.status = std::string("Wind_Waves_Simulation_CreateDirectX12: ") + wwr(r);
        return false;
    }
    try {
        m.adapt = Falcor::ComputePass::create(device, "v1/shaders/WaveWorksAdapt.cs.slang", "adapt");
    } catch (const std::exception &ex) {
        m.status = std::string("WaveWorksAdapt.cs.slang did not compile: ") + ex.what();
        return false;
    }
    Falcor::Sampler::Desc sd;
    sd.setFilterMode(Falcor::TextureFilteringMode::Linear, Falcor::TextureFilteringMode::Linear, Falcor::TextureFilteringMode::Point);
    sd.setAddressingMode(Falcor::TextureAddressingMode::Wrap, Falcor::TextureAddressingMode::Wrap, Falcor::TextureAddressingMode::Wrap);
    m.samp = device->createSampler(sd);
    m.ok = true;
    m.status = std::string("WaveWorks ") + GFSDK_WaveWorks_GetBuildString() + " -- wind waves, high detail, " +
               std::to_string(int(m.settings.simulation_period)) + " m period, GPU";
    return true;
}

void WaveWorksWater::shutdown() {
    Impl &m = *p_;
    m.disp = nullptr;
    m.adapt = nullptr;
    if (m.sim) GFSDK_WaveWorks_Wind_Waves_Simulation_Destroy(m.sim), m.sim = nullptr;
    if (m.libUp) GFSDK_WaveWorks_Release(), m.libUp = false;
    m.ok = false;
}

void WaveWorksWater::update(Falcor::RenderContext *ctx, double timeS, float windMs, float dirX, float dirZ, float fetchM,
                            OceanFFT &ocean) {
    Impl &m = *p_;
    if (!m.ok) return;
    static const bool kLog = std::getenv("V2_WW_LOG") != nullptr;
    // THE SEA STATE, re-spectrumed only when it has really moved (a new spectrum is not free)
    const float dl = std::sqrt(dirX * dirX + dirZ * dirZ);
    const float dx = dl > 1e-4f ? dirX / dl : 1.0f, dz = dl > 1e-4f ? dirZ / dl : 0.0f;
    if (std::fabs(windMs - m.lastWind) > 0.4f || dx * m.lastDirX + dz * m.lastDirZ < 0.985f || std::fabs(fetchM - m.lastFetch) > 500.0f) {
        m.params.base_wind_speed = std::max(0.5f, windMs);
        m.params.base_wind_direction = {dx, dz};   // WaveWorks' sea plane is (x, y): ours is (x, z)
        m.params.base_wind_distance = std::max(0.2f, fetchM * 0.001f);
        const gfsdk_wwresult r = GFSDK_WaveWorks_Wind_Waves_Simulation_UpdateProperties(m.sim, m.settings, m.params);
        if (kLog || m.lastWind < 0.0f)
            std::printf("[waveworks] sea: wind %.1f m/s (%.2f, %.2f), fetch %.1f km -> %s\n", double(m.params.base_wind_speed),
                        double(dx), double(dz), double(m.params.base_wind_distance), wwr(r));
        m.lastWind = windMs, m.lastDirX = dx, m.lastDirZ = dz, m.lastFetch = fetchM;
    }
    // STEP AND KICK: the simulation's own command lists, onto our queue now -- ahead of this frame's, which read them
    GFSDK_WaveWorks_Wind_Waves_Simulation_SetTime(m.sim, timeS);
    uint64_t kick = 0;
    gfsdk_wwresult r = GFSDK_WaveWorks_Wind_Waves_Simulation_Kick(m.sim, &kick);
    if (r != gfsdk_wwresult_OK) {
        if (m.frames < 3) std::printf("[waveworks] kick: %s\n", wwr(r));
        ++m.frames;
        return;
    }
    // (the pipeline is a few kicks deep: until the staging cursor has a result, nothing is drawable)
    uint64_t staged = 0;
    if (GFSDK_WaveWorks_Wind_Waves_Simulation_GetStagingCursor(m.sim, &staged) == gfsdk_wwresult_NONE) {
        GFSDK_WaveWorks_Wind_Waves_Simulation_AdvanceStagingCursor(m.sim, true);
    }
    GFSDK_WaveWorks_Wind_Waves_Rendering_Data rd{};
    if (GFSDK_WaveWorks_Wind_Waves_GetDataForRendering(m.sim, rd) != gfsdk_wwresult_OK || !rd.displacements_texture_array) return;
    // ITS ARRAYS AS FALCOR TEXTURES (re-wrapped only when WaveWorks makes new ones): the displacement, and the gradients
    // -- which carry its FOAM (the turbulent energy its foam simulation spreads, dissipates and fades: the streaks)
    auto wrap = [&](void *native) -> Falcor::ref<Falcor::Texture> {
        ID3D12Resource *res = static_cast<ID3D12Resource *>(native);
        const D3D12_RESOURCE_DESC rdsc = res->GetDesc();
        gfx::ITextureResource::Desc td{};
        td.type = gfx::IResource::Type::Texture2D;
        td.size.width = int(rdsc.Width), td.size.height = int(rdsc.Height), td.size.depth = 1;
        td.arraySize = int(rdsc.DepthOrArraySize);
        td.numMipLevels = int(rdsc.MipLevels);
        td.format = gfx::Format::R16G16B16A16_FLOAT;
        td.defaultState = gfx::ResourceState::ShaderResource;
        td.allowedStates = gfx::ResourceStateSet(gfx::ResourceState::ShaderResource, gfx::ResourceState::CopySource);
        Slang::ComPtr<gfx::ITextureResource> gt;
        gfx::InteropHandle h;
        h.api = gfx::InteropHandleAPI::D3D12;
        h.handleValue = uint64_t(reinterpret_cast<uintptr_t>(res));
        if (SLANG_FAILED(m.device->getGfxDevice()->createTextureFromNativeHandle(h, td, gt.writeRef()))) return nullptr;
        return m.device->createTextureFromResource(gt.get(), Falcor::Texture::Type::Texture2D, Falcor::ResourceFormat::RGBA16Float,
                                                   uint32_t(rdsc.Width), uint32_t(rdsc.Height), 1, uint32_t(rdsc.DepthOrArraySize),
                                                   uint32_t(rdsc.MipLevels), 1, Falcor::ResourceBindFlags::ShaderResource,
                                                   Falcor::Resource::State::ShaderResource);
    };
    if (rd.gradients_texture_array && rd.gradients_texture_array != m.wrappedGrad) {
        m.grad = wrap(rd.gradients_texture_array);
        m.wrappedGrad = rd.gradients_texture_array;
    }
    if (rd.displacements_texture_array != m.wrappedNative) {
        const D3D12_RESOURCE_DESC rdsc = static_cast<ID3D12Resource *>(rd.displacements_texture_array)->GetDesc();
        m.disp = wrap(rd.displacements_texture_array);
        if (!m.disp) {
            if (m.frames < 3) std::printf("[waveworks] could not wrap its displacement array\n");
            ++m.frames;
            return;
        }
        m.wrappedNative = rd.displacements_texture_array;
        m.size = uint32_t(rdsc.Width), m.mips = uint32_t(rdsc.MipLevels);
        // THE THREE CASCADES nearest our lake's tiles, in log size (WaveWorks' 0 is the biggest)
        const float sc[4] = {rd.cascade0_UV_scale, rd.cascade1_UV_scale, rd.cascade2_UV_scale, rd.cascade3_UV_scale};
        // (a LAKE's waves: the 400 m cascade is all but flat at a lake's few m/s over its fetch -- the slots take the body,
        //  the chop and the RIPPLES: ~76 / 15 / 3 m, the finest one only near the eye, as the march fades it)
        static const bool kSea = std::getenv("V2_WW_SEA") != nullptr;
        const float want[3] = {kSea ? 233.0f : 76.0f, kSea ? 47.3f : 15.0f, kSea ? 10.7f : 3.0f};
        int used = -1;
        for (int s = 0; s < 3; ++s) {
            int best = std::min(3, used + 1);
            float bestD = 1e30f;
            for (int c = used + 1; c <= 3 - (2 - s); ++c) {
                const float t = sc[c] > 0.0f ? 1.0f / sc[c] : 1.0f;
                const float d = std::fabs(std::log(t / want[s]));
                if (d < bestD) bestD = d, best = c;
            }
            m.slot[s] = used = best;
            m.tiles[s] = sc[best] > 0.0f ? 1.0f / sc[best] : want[s];
        }
        std::printf("[waveworks] %ux%u x%u cascades (%u mips): tiles %.1f / %.1f / %.1f / %.1f m (x%.2f a step) -> slots use "
                    "cascades %d %d %d (%.1f / %.1f / %.1f m)\n",
                    unsigned(rdsc.Width), unsigned(rdsc.Height), unsigned(rdsc.DepthOrArraySize), unsigned(rdsc.MipLevels),
                    double(sc[0] > 0 ? 1.0f / sc[0] : 0), double(sc[1] > 0 ? 1.0f / sc[1] : 0), double(sc[2] > 0 ? 1.0f / sc[2] : 0),
                    double(sc[3] > 0 ? 1.0f / sc[3] : 0), double(rd.cascade_to_cascade_scale), m.slot[0], m.slot[1], m.slot[2],
                    double(m.tiles[0]), double(m.tiles[1]), double(m.tiles[2]));
        std::fflush(stdout);
    }
    m.reach = std::max(0.05f, GFSDK_WaveWorks_Wind_Waves_Simulation_GetConservativeMaxDisplacementEstimate(m.sim));
    // INTO OUR LAYOUT: each slot's cascade -> OceanFFT's out0 / out1 (the march, normals and foam read those)
    const float offs[4] = {rd.cascade0_UV_offset, rd.cascade1_UV_offset, rd.cascade2_UV_offset, rd.cascade3_UV_offset};
    const uint32_t N = OceanFFT::kN;
    for (int s = 0; s < 3; ++s) {
        auto var = m.adapt->getRootVar();
        var["gWWDisp"] = m.disp;
        var["gWWGrad"] = m.grad ? m.grad : m.disp;
        var["gWWSamp"] = m.samp;
        var["gOut0"] = ocean.disp(s);
        var["gOut1"] = ocean.slope(s);
        var["CB"]["gSlice"] = uint32_t(m.slot[s]);
        var["CB"]["gN"] = N;
        var["CB"]["gUVOffset"] = offs[m.slot[s]];
        var["CB"]["gTexelM"] = m.tiles[s] / float(N);
        var["CB"]["gFoamDecay"] = 0.985f;
        // (OUR fold rule OFF when WaveWorks' foam is there: at 10 m/s the 2.8 m ripples' Jacobian folds everywhere and the
        //  lake went white -- the first rough-sea shot, 11-14)
        var["CB"]["gFoamGain"] = m.grad ? 0.0f : 2.2f;
        var["CB"]["gFoamAt"] = 0.55f;
        // ITS FOAM (the gradients' turbulent energy -- see kFoamChan): taken where it has it, our fold rule beside it
        static const int kFoamChan = std::getenv("V2_WW_FOAM_CH") ? std::atoi(std::getenv("V2_WW_FOAM_CH")) : 3;   // (probed 11-14: x, y the slopes, z the Jacobian (mean 1), w the foam energy 0..~0.15)
        static const float kFoamScale = std::getenv("V2_WW_FOAM_K") ? float(std::atof(std::getenv("V2_WW_FOAM_K"))) : 7.0f;
        var["CB"]["gFoamChan"] = m.grad ? kFoamChan : -1;
        var["CB"]["gFoamScale"] = kFoamScale;
        m.adapt->execute(ctx, N, N, 1);
        ctx->uavBarrier(ocean.disp(s).get());
        ctx->uavBarrier(ocean.slope(s).get());
    }
    // (V2_WW_LOG: the first frames and every ~5 s -- the sea state and what the simulation estimates)
    if (kLog && (m.frames < 3 || m.frames % 300 == 0)) {
        GFSDK_WaveWorks_Wind_Waves_Simulation_Stats st{};
        GFSDK_WaveWorks_Wind_Waves_Simulation_GetStats(m.sim, st);
        std::printf("[waveworks] t %.1f s kick %llu staged %llu: max displacement %.2f m, gpu %.2f ms\n", timeS,
                    (unsigned long long)kick, (unsigned long long)staged, double(m.reach), double(st.GPU_total_time));
        std::fflush(stdout);
    }
    // (V2_WW_PROBE: once, read a cascade of each array back -- every channel's mean, spread, low and high: which is the
    //  height, which the foam)
    static const bool kProbe = std::getenv("V2_WW_PROBE") != nullptr;
    if (kProbe && m.frames == 240) {
        auto half = [](uint16_t h) {
            const uint32_t sg = (h >> 15) & 1u, e = (h >> 10) & 31u, f = h & 1023u;
            const float v = e == 0 ? std::ldexp(float(f), -24) : e == 31 ? 65504.0f : std::ldexp(float(f | 1024u), int(e) - 25);
            return sg ? -v : v;
        };
        for (int which = 0; which < 2; ++which) {
            const Falcor::ref<Falcor::Texture> &t = which == 0 ? m.disp : m.grad;
            if (!t) continue;
            for (int s = 0; s < 3; s += 2) {
                const uint32_t sub = t->getSubresourceIndex(uint32_t(m.slot[s]), 0);
                const std::vector<uint8_t> raw = ctx->readTextureSubresource(t.get(), sub);
                const size_t n = raw.size() / 8;
                double sum[4] = {}, sq[4] = {}, lo[4] = {1e9, 1e9, 1e9, 1e9}, hi[4] = {-1e9, -1e9, -1e9, -1e9};
                for (size_t i = 0; i < n; ++i)
                    for (int c = 0; c < 4; ++c) {
                        uint16_t h;
                        std::memcpy(&h, raw.data() + i * 8 + size_t(c) * 2, 2);
                        const double v = half(h);
                        sum[c] += v, sq[c] += v * v, lo[c] = std::min(lo[c], v), hi[c] = std::max(hi[c], v);
                    }
                std::printf("[waveworks] probe %s cascade %d:", which == 0 ? "disp" : "grad", m.slot[s]);
                for (int c = 0; c < 4; ++c) {
                    const double mu = sum[c] / double(n);
                    std::printf("  %c mean %.3f sd %.3f [%.3f, %.3f]", "xyzw"[c], mu, std::sqrt(std::max(0.0, sq[c] / double(n) - mu * mu)), lo[c], hi[c]);
                }
                std::printf("\n");
            }
        }
        std::fflush(stdout);
    }
    ++m.frames;
}
#endif

}  // namespace v2
