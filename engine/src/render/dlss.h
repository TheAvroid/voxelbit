// ---------------------------------------------------------------------------
// dlss.h -- DLSS Ray Reconstruction, as the denoiser and the upscaler at once.
//
// WHY RAY RECONSTRUCTION AND NOT A DENOISER. Every spatial denoiser this
// lineage tried was removed, and always for the same reason: a voxel canopy is
// thousands of needle-sized faces, and a filter that decides how much to blur
// from the noise it can see cannot tell a needle from the grain between two
// needles. The canopy came out as felt.
//
// Ray Reconstruction is trained on the other thing. It is handed the one-sample
// path traced radiance AND the albedo, normal, roughness and depth that
// produced it, so it can separate what is noise in the LIGHTING from what is
// detail in the SURFACE -- and the surface detail is precisely what a voxel
// wood is made of. It also replaces the temporal accumulation rather than
// sitting on top of it: with RR running there is no film, the tracer draws one
// sample a frame and RR carries the history on the motion vectors.
//
// WHY NOT FALCOR'S DLSSPass. Falcor ships one, and it is DLSS Super Resolution
// -- the packman DLSS package it builds against has no Ray Reconstruction
// headers at all (no nvsdk_ngx_defs_dlssd.h). Super Resolution is an upscaler
// that assumes a clean input; fed a one-sample path trace it upscales the
// noise. So this talks to NGX directly, against the full SDK.
//
// WHAT IT IS NOT: this file does not own a single pixel. It hands NGX the
// textures the tracer already wrote and gets one back. Everything about what
// goes IN those textures is in shaders/Trace.cs.slang, which is where it
// belongs.
// ---------------------------------------------------------------------------
#pragma once

#include "Core/API/Device.h"
#include "Core/API/NativeHandleTraits.h"
#include "Core/API/RenderContext.h"
#include "Core/API/Texture.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#if V2_HAS_DLSS
#if FALCOR_HAS_D3D12   // (Linux, 2026-11-04: Vulkan only -- the _VK half below is the whole of it there)
#include <d3d12.h>
#endif
#include <nvsdk_ngx.h>
#include <nvsdk_ngx_helpers.h>
#include <nvsdk_ngx_defs_dlssd.h>
// SDK 310.9 split the helpers per API and deprecated the old name (it now only
// forwards and prints a warning); the old SDK has only the old name.
#if FALCOR_HAS_D3D12
#if __has_include(<nvsdk_ngx_helpers_dlssd_d3d.h>)
#include <nvsdk_ngx_helpers_dlssd_d3d.h>
#else
#include <nvsdk_ngx_helpers_dlssd.h>
#endif
#endif
// ...AND THE SAME FEATURE ON VULKAN (2026-10-17, the Vulkan backend for cloud play on Linux): one SDK,
// one library, the _VK twins of every call. Falcor's own DLSSPass (RenderPasses/DLSSPass/NGXWrapper.cpp)
// is the reference for the Vulkan handles.
#if __has_include(<nvsdk_ngx_helpers_dlssd_vk.h>) && __has_include(<vulkan/vulkan.h>)
#define V2_DLSS_VK 1
#include <vulkan/vulkan.h>
#include <nvsdk_ngx_vk.h>
#include <nvsdk_ngx_helpers_vk.h>
#include <nvsdk_ngx_helpers_dlssd_vk.h>
#include "Core/API/NativeFormats.h"
#else
#define V2_DLSS_VK 0
#endif
#if !FALCOR_HAS_D3D12
// NGX_DLSSD_GET_OPTIMAL_SETTINGS, verbatim from the SDK's nvsdk_ngx_helpers_dlssd_d3d.h (310.9.16) -- it touches no
// API at all (parameters in, a callback, parameters out), but the SDK defines it only in the D3D12 and CUDA helper
// headers, and Linux can include neither. (The Linux port, 2026-11-04.)
static inline NVSDK_NGX_Result NGX_DLSSD_GET_OPTIMAL_SETTINGS(
    NVSDK_NGX_Parameter *pInParams, unsigned int InUserSelectedWidth, unsigned int InUserSelectedHeight,
    NVSDK_NGX_PerfQuality_Value InPerfQualityValue, unsigned int *pOutRenderOptimalWidth,
    unsigned int *pOutRenderOptimalHeight, unsigned int *pOutRenderMaxWidth, unsigned int *pOutRenderMaxHeight,
    unsigned int *pOutRenderMinWidth, unsigned int *pOutRenderMinHeight, float *pOutSharpness) {
    void *Callback = NULL;
    NVSDK_NGX_Parameter_GetVoidPointer(pInParams, NVSDK_NGX_Parameter_DLSSDOptimalSettingsCallback, &Callback);
    if (!Callback) return NVSDK_NGX_Result_FAIL_OutOfDate;
    NVSDK_NGX_Parameter_SetUI(pInParams, NVSDK_NGX_Parameter_Width, InUserSelectedWidth);
    NVSDK_NGX_Parameter_SetUI(pInParams, NVSDK_NGX_Parameter_Height, InUserSelectedHeight);
    NVSDK_NGX_Parameter_SetI(pInParams, NVSDK_NGX_Parameter_PerfQualityValue, InPerfQualityValue);
    NVSDK_NGX_Parameter_SetI(pInParams, NVSDK_NGX_Parameter_RTXValue, false);
    PFN_NVSDK_NGX_DLSS_GetOptimalSettingsCallback PFNCallback = (PFN_NVSDK_NGX_DLSS_GetOptimalSettingsCallback)Callback;
    NVSDK_NGX_Result Res = PFNCallback(pInParams);
    if (NVSDK_NGX_FAILED(Res)) return Res;
    NVSDK_NGX_Parameter_GetUI(pInParams, NVSDK_NGX_Parameter_OutWidth, pOutRenderOptimalWidth);
    NVSDK_NGX_Parameter_GetUI(pInParams, NVSDK_NGX_Parameter_OutHeight, pOutRenderOptimalHeight);
    *pOutRenderMaxWidth = *pOutRenderOptimalWidth;
    *pOutRenderMaxHeight = *pOutRenderOptimalHeight;
    *pOutRenderMinWidth = *pOutRenderOptimalWidth;
    *pOutRenderMinHeight = *pOutRenderOptimalHeight;
    NVSDK_NGX_Parameter_GetUI(pInParams, NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Max_Render_Width, pOutRenderMaxWidth);
    NVSDK_NGX_Parameter_GetUI(pInParams, NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Max_Render_Height, pOutRenderMaxHeight);
    NVSDK_NGX_Parameter_GetUI(pInParams, NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Min_Render_Width, pOutRenderMinWidth);
    NVSDK_NGX_Parameter_GetUI(pInParams, NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Min_Render_Height, pOutRenderMinHeight);
    NVSDK_NGX_Parameter_GetF(pInParams, NVSDK_NGX_Parameter_Sharpness, pOutSharpness);
    return Res;
}
#endif
#endif

namespace v2 {

// The quality ladder, which for Ray Reconstruction is really a RESOLUTION
// ladder: every rung denoises, and what changes is how many pixels are traced
// before it does. DLAA traces every one.
enum class DlssQuality { UltraPerformance, Performance, Balanced, Quality, Dlaa };

// WHICH RAY RECONSTRUCTION MODEL, as the NGX hint enum -- 6 is preset F, DLSS
// 4.5's second-generation transformer ("RR2", SDK 310.9.1); 5 is E, the first.
// Not the SDK's own symbol, because this header still has to compile in a
// build with no SDK in it. Why it is pinned at all, and what it was measured
// against, is in Dlss::resize. An nvngx_dlssd.dll older than 310.9 has no F
// and quietly falls back to its default.
static const int kDlssPresetE = 5;
static const int kDlssPresetF = 6;
// E again (user 2026-10-08: "just make the old dlss the default and remove dlss
// 4.5 from the toggle. keep the code though"). F stays reachable with
// --rr-preset 6; the 310.9.1 DLL carries both models.
static const int kDlssPresetDefault = kDlssPresetE;

inline const char *dlssQualityName(DlssQuality q) {
    switch (q) {
        case DlssQuality::UltraPerformance: return "ultra performance";
        case DlssQuality::Performance: return "performance";
        case DlssQuality::Balanced: return "balanced";
        case DlssQuality::Quality: return "quality";
        default: return "DLAA";
    }
}

#if !V2_HAS_DLSS
// ---------------------------------------------------------------------------
// Built without the SDK: the same class, permanently unavailable.
//
// A stub rather than an #ifdef at every call site. The engine already has to
// handle "the driver cannot do this" at runtime, so having it also handle "this
// build has no DLSS" costs nothing and keeps the frame loop readable.
// ---------------------------------------------------------------------------
class Dlss {
  public:
    int preset = kDlssPresetDefault;
    bool available() const { return false; }
    const std::string &status() const { return status_; }
    bool init(const Falcor::ref<Falcor::Device> &, const std::filesystem::path &) { return false; }
    bool optimalRenderSize(uint2, DlssQuality, uint2 *) { return false; }
    uint2 rangeMin() const { return uint2(0, 0); }
    uint2 rangeMax() const { return uint2(0, 0); }
    bool resize(Falcor::RenderContext *, uint2, uint2, DlssQuality) { return false; }
    struct Inputs {
        Falcor::Texture *color, *output, *depth, *motion;
        Falcor::Texture *diffuseAlbedo, *specularAlbedo, *normalRoughness;
        float jitterX, jitterY;
        bool reset;
        uint32_t subW = 0, subH = 0;
    };
    bool evaluate(Falcor::RenderContext *, const Inputs &) { return false; }
    void shutdown() {}

  private:
    std::string status_ = "built without the DLSS SDK (set V2_DLSS_DIR)";
};
#else

inline NVSDK_NGX_PerfQuality_Value toNgxQuality(DlssQuality q) {
    switch (q) {
        case DlssQuality::UltraPerformance: return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
        case DlssQuality::Performance: return NVSDK_NGX_PerfQuality_Value_MaxPerf;
        case DlssQuality::Balanced: return NVSDK_NGX_PerfQuality_Value_Balanced;
        case DlssQuality::Quality: return NVSDK_NGX_PerfQuality_Value_MaxQuality;
        default: return NVSDK_NGX_PerfQuality_Value_DLAA;
    }
}

class Dlss {
  public:
    // AN APPLICATION ID, NOT A PROJECT UUID.
    //
    // NGX offers both: Init(appId, ...) and Init_with_ProjectID(uuid, ...). The
    // project form validates the string as a real UUID and returns
    // InvalidParameter for anything else, which is how this first went wrong --
    // a readable id with the engine's name in it is not a UUID. An
    // unregistered integration is expected to pass an arbitrary application id
    // here, which is what Falcor's own DLSS pass does.
    static constexpr unsigned long long kAppId = 0x763478626974ull;  // 'voxbit'

    ~Dlss() { shutdown(); }

    bool available() const { return ngxReady_ && rrSupported_; }
    const std::string &status() const { return status_; }
    uint2 renderSize() const { return renderSize_; }
    uint2 outputSize() const { return outputSize_; }

    // -----------------------------------------------------------------------
    // Bring NGX up. Failure here is NOT fatal: the engine falls back to
    // accumulating, which is what it did before this file existed, and says so.
    // A denoiser that takes the whole program down when a driver is old is a
    // worse denoiser than none.
    // -----------------------------------------------------------------------
    bool init(const Falcor::ref<Falcor::Device> &device, const std::filesystem::path &searchPath) {
        device_ = device;
        // THE DEVICE IS ASKED WHAT IT IS, not what its handle looks like.
        //
        // This used to test the pointer, and the test did not work. Falcor's
        // NativeHandle::as<T> is a REINTERPRETATION, not a checked cast -- on a
        // Vulkan device it hands back the VkDevice under an ID3D12Device*, which
        // is not null, so the guard passed and the first NGX call walked a
        // Vulkan handle through a D3D12 vtable. The result was a segfault two
        // lines into a function whose whole job was to fail politely.
        //
        // getType() is the question that was actually meant.
        //
        // VULKAN TOO since 2026-10-17 -- vk_ picks the _VK twin of every call below.
        vk_ = device_->getType() == Falcor::Device::Type::Vulkan;
#if !V2_DLSS_VK
        if (vk_) {
            status_ = "Vulkan device, but this build has no NGX Vulkan headers";
            return false;
        }
#endif
        if (!vk_ && device_->getType() != Falcor::Device::Type::D3D12) {
            status_ = "neither a D3D12 nor a Vulkan device";
            return false;
        }
#if FALCOR_HAS_D3D12
        ID3D12Device *d3d = vk_ ? nullptr : device_->getNativeHandle().as<ID3D12Device *>();
#else
        void *d3d = nullptr;   // (Linux: Vulkan only)
#endif
        if (!vk_ && !d3d) {
            status_ = "no D3D12 device handle";
            return false;
        }

        // Where nvngx_dlssd.dll is looked for -- 40 MB of model that NGX loads
        // by name. The build copies it next to the exe, so this is the exe's
        // own folder, and it doubles as the writable path NGX logs into.
        const std::wstring dir = searchPath.wstring();
        const wchar_t *pathList[] = {dir.c_str()};
        NVSDK_NGX_FeatureCommonInfo info = {};
        info.PathListInfo.Path = const_cast<wchar_t **>(&pathList[0]);
        info.PathListInfo.Length = 1;

        NVSDK_NGX_Result r;
#if V2_DLSS_VK
        if (vk_)
            r = NVSDK_NGX_VULKAN_Init(kAppId, dir.c_str(), device_->getNativeHandle(0).as<VkInstance>(),
                                      device_->getNativeHandle(1).as<VkPhysicalDevice>(), vkDevice(), nullptr, nullptr,
                                      &info);
        else
#endif
#if FALCOR_HAS_D3D12
            r = NVSDK_NGX_D3D12_Init(kAppId, dir.c_str(), d3d, &info);
#else
            r = NVSDK_NGX_Result_FAIL_PlatformError;
#endif
        if (NVSDK_NGX_FAILED(r)) {
            status_ = "NGX init failed (" + resultString(r) + ")";
            return false;
        }
        ngxReady_ = true;

#if V2_DLSS_VK
        if (vk_)
            r = NVSDK_NGX_VULKAN_GetCapabilityParameters(&params_);
        else
#endif
#if FALCOR_HAS_D3D12
            r = NVSDK_NGX_D3D12_GetCapabilityParameters(&params_);
#else
            r = NVSDK_NGX_Result_FAIL_PlatformError;
#endif
        if (NVSDK_NGX_FAILED(r) || !params_) {
            status_ = "NGX capability query failed (" + resultString(r) + ")";
            return false;
        }

        int available = 0;
        r = params_->Get(NVSDK_NGX_Parameter_SuperSamplingDenoising_Available, &available);
        if (NVSDK_NGX_FAILED(r) || !available) {
            // The driver says why, and the reason is usually worth printing:
            // an old driver and an unsupported GPU are very different problems.
            int reason = 0;
            params_->Get(NVSDK_NGX_Parameter_SuperSamplingDenoising_FeatureInitResult, &reason);
            status_ = "Ray Reconstruction unavailable on this driver/GPU (result " +
                      std::to_string(reason) + ")";
            return false;
        }
        rrSupported_ = true;
        status_ = "ready";
        return true;
    }

    // -----------------------------------------------------------------------
    // What resolution to trace at for a given output size and quality.
    //
    // Asked of NGX rather than hardcoded as a ratio: the optimal input size for
    // a mode is the model's business and it has changed between DLSS versions.
    // -----------------------------------------------------------------------
    bool optimalRenderSize(uint2 output, DlssQuality q, uint2 *out) {
        if (!available()) return false;
        unsigned int ow = 0, oh = 0, maxW = 0, maxH = 0, minW = 0, minH = 0;
        float sharpness = 0.0f;
        const NVSDK_NGX_Result r =
            NGX_DLSSD_GET_OPTIMAL_SETTINGS(params_, output.x, output.y, toNgxQuality(q), &ow, &oh,
                                           &maxW, &maxH, &minW, &minH, &sharpness);
        if (NVSDK_NGX_FAILED(r) || ow == 0 || oh == 0) return false;
        *out = uint2(ow, oh);
        // the range a subrect may take for this mode -- dynamic resolution
        rangeMin_ = uint2(minW, minH);
        rangeMax_ = uint2(maxW, maxH);
        return true;
    }
    // What NGX said the render size may range over, last optimalRenderSize call.
    uint2 rangeMin() const { return rangeMin_; }
    uint2 rangeMax() const { return rangeMax_; }

    // -----------------------------------------------------------------------
    // Create (or recreate) the feature for a render/output size pair.
    // -----------------------------------------------------------------------
    bool resize(Falcor::RenderContext *ctx, uint2 render, uint2 output, DlssQuality q) {
        if (!available()) return false;
        // all(), because comparing two uint2s gives a bool2 and a size that
        // matched in one dimension only would silently keep the old feature.
        // The preset too: the hint is read only at creation, so [\] swapping
        // models mid-game has to rebuild the feature like a resize does.
        if (handle_ && all(render == renderSize_) && all(output == outputSize_) &&
            q == quality_ && preset == builtPreset_)
            return true;

        releaseFeature(ctx);
        renderSize_ = render;
        outputSize_ = output;
        quality_ = q;
        builtPreset_ = preset;

        // -- WHICH MODEL, AND WHY IT IS PINNED ------------------------------
        //
        // NGX ships several Ray Reconstruction models and the app picks with a
        // HINT, one per quality rung. Left unset the hint is Preset_Default,
        // which the SDK's own header describes as "may or may not change after
        // OTA" -- so what denoises this wood is whatever the driver shipped
        // last, and a picture taken today is not a picture that can be
        // reproduced tomorrow.
        //
        // MEASURED, NOT ASSUMED. The default and preset E were shot from the
        // same seed, camera and frame, and E is visibly sharper on exactly the
        // things this renderer is made of: a needle against the sky, a
        // mushroom cap, and a butterfly, which is the whole reason it was
        // looked at. It is also FREE -- 7.91 ms of reconstruction against the
        // default's 8.19, over 210 frames at 2216x1154 into 3820x1990, which is
        // inside the noise either way.
        //
        // F REPLACED E on 2026-10-08 (DLSS 4.5 RR, SDK 310.9.1), and F is NOT
        // free. Headless --shot-walk in the dense pines (9699 -2158), 1500
        // frames, 1910x995 into 3820x1990, run E F F E: reconstruct 5.84/6.07 ms
        // for E against 6.67/7.31 for F -- about +1 ms, +17%, the same ratio
        // NVIDIA publishes -- and +158 MB outside Falcor. What it buys: cube
        // silhouettes E left stair-stepped come out straight, and two identical
        // runs differ by 0.15/255 against E's 0.6, i.e. far less frame-to-frame
        // flicker. --rr-preset 5 takes the millisecond back. (Default went back to
        // E the same day at the user's word; F is --rr-preset 6.)
        //
        // A preset the driver does not have reverts to the default behaviour
        // rather than failing, so pinning one costs nothing on an older driver.
        // --rr-preset 0 puts it back to whatever that driver would have chosen.
        if (preset != 0) {
            const unsigned int v = unsigned(preset);
            NVSDK_NGX_Parameter_SetUI(
                params_, NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_DLAA, v);
            NVSDK_NGX_Parameter_SetUI(
                params_, NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_Quality, v);
            NVSDK_NGX_Parameter_SetUI(
                params_, NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_Balanced, v);
            NVSDK_NGX_Parameter_SetUI(
                params_, NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_Performance, v);
            NVSDK_NGX_Parameter_SetUI(
                params_, NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_UltraPerformance,
                v);
        }

        NVSDK_NGX_DLSSD_Create_Params cp = {};
        cp.InWidth = render.x;
        cp.InHeight = render.y;
        cp.InTargetWidth = output.x;
        cp.InTargetHeight = output.y;
        cp.InPerfQualityValue = toNgxQuality(q);
        // The colour handed over is linear radiance with a sun in it, so the
        // range runs to five figures -- IsHDR is not optional here. Auto
        // exposure lets NGX work that range out for itself rather than being
        // handed an exposure texture the tracer does not otherwise need.
        cp.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_IsHDR |
                                  NVSDK_NGX_DLSS_Feature_Flags_AutoExposure |
                                  NVSDK_NGX_DLSS_Feature_Flags_MVLowRes;
        // Roughness travels in the w of the normal texture -- one fetch, one
        // less surface to allocate and keep in step.
        cp.InRoughnessMode = NVSDK_NGX_DLSS_Roughness_Mode_Packed;
        // The depth the tracer writes is the standard DirectX perspective
        // mapping, not linear metres. See ndcDepth() in Trace.cs.slang.
        cp.InUseHWDepth = NVSDK_NGX_DLSS_Depth_Type_HW;

        NVSDK_NGX_Result r;
#if V2_DLSS_VK
        if (vk_)
            r = NGX_VULKAN_CREATE_DLSSD_EXT1(
                vkDevice(), ctx->getLowLevelData()->getCommandBufferNativeHandle().as<VkCommandBuffer>(), 1, 1,
                &handle_, params_, &cp);
        else
#endif
        {
#if FALCOR_HAS_D3D12
            ID3D12GraphicsCommandList *cmd =
                ctx->getLowLevelData()->getCommandBufferNativeHandle().as<ID3D12GraphicsCommandList *>();
            r = NGX_D3D12_CREATE_DLSSD_EXT(cmd, 1, 1, &handle_, params_, &cp);
#else
            r = NVSDK_NGX_Result_FAIL_PlatformError;
#endif
        }
        if (NVSDK_NGX_FAILED(r)) {
            handle_ = nullptr;
            status_ = "feature creation failed (" + resultString(r) + ")";
            return false;
        }
        // The creation was RECORDED, not executed. NGX allocates and uploads
        // weights on that list, and evaluating before it has run reads them
        // half-written -- which shows up as a driver-side crash rather than
        // anything this code could catch.
        ctx->submit(true);
        return true;
    }

    struct Inputs {
        Falcor::Texture *color = nullptr;
        Falcor::Texture *output = nullptr;
        Falcor::Texture *depth = nullptr;
        Falcor::Texture *motion = nullptr;
        Falcor::Texture *diffuseAlbedo = nullptr;
        Falcor::Texture *specularAlbedo = nullptr;
        Falcor::Texture *normalRoughness = nullptr;
        float jitterX = 0.0f, jitterY = 0.0f;
        bool reset = false;
        // DYNAMIC RESOLUTION: the top-left subrect actually traced this frame
        // (0 = the whole render size the feature was created at). The feature
        // is created at the largest size and never recreated for this.
        uint32_t subW = 0, subH = 0;
    };

    bool evaluate(Falcor::RenderContext *ctx, const Inputs &in) {
        if (!handle_ || !available()) return false;
#if V2_DLSS_VK
        if (vk_) return evaluateVk(ctx, in);
#endif
#if FALCOR_HAS_D3D12

        // Falcor tracks resource states itself, so every texture NGX is about
        // to touch has to be put in the state NGX expects before the raw
        // command list is handed over -- and Falcor has to be told, or its own
        // tracking and the actual state diverge on the next pass.
        ctx->resourceBarrier(in.color, Falcor::Resource::State::NonPixelShader);
        ctx->resourceBarrier(in.depth, Falcor::Resource::State::NonPixelShader);
        ctx->resourceBarrier(in.motion, Falcor::Resource::State::NonPixelShader);
        ctx->resourceBarrier(in.diffuseAlbedo, Falcor::Resource::State::NonPixelShader);
        ctx->resourceBarrier(in.specularAlbedo, Falcor::Resource::State::NonPixelShader);
        ctx->resourceBarrier(in.normalRoughness, Falcor::Resource::State::NonPixelShader);
        ctx->resourceBarrier(in.output, Falcor::Resource::State::UnorderedAccess);
        ctx->submit(false);

        NVSDK_NGX_D3D12_DLSSD_Eval_Params ep = {};
        ep.pInColor = native(in.color);
        ep.pInOutput = native(in.output);
        ep.pInDepth = native(in.depth);
        ep.pInMotionVectors = native(in.motion);
        ep.pInDiffuseAlbedo = native(in.diffuseAlbedo);
        ep.pInSpecularAlbedo = native(in.specularAlbedo);
        ep.pInNormals = native(in.normalRoughness);
        ep.pInRoughness = nullptr;  // packed in normals.w; see InRoughnessMode
        // pInDisocclusionMask IS read, but a mask of 1 over the whole screen
        // moved the output by under 1/255 and left the creature smear intact.
        // NOT pInResponsivityMask: tried 2026-09-24 against the creatures' pose
        // ghost, and a mask of 1 over the WHOLE screen left presets E and D
        // byte-identical. RR 310.7 ignores it.
        ep.InJitterOffsetX = in.jitterX;
        ep.InJitterOffsetY = in.jitterY;
        ep.InRenderSubrectDimensions.Width =
            in.subW ? std::min(in.subW, renderSize_.x) : renderSize_.x;
        ep.InRenderSubrectDimensions.Height =
            in.subH ? std::min(in.subH, renderSize_.y) : renderSize_.y;
        // The vectors are already in render pixels, so there is nothing to
        // scale. Writing them that way rather than in normalised screen space
        // is what makes this a 1.0 and not a number to get wrong.
        ep.InMVScaleX = 1.0f;
        ep.InMVScaleY = 1.0f;
        ep.InReset = in.reset ? 1 : 0;

        ID3D12GraphicsCommandList *cmd =
            ctx->getLowLevelData()->getCommandBufferNativeHandle().as<ID3D12GraphicsCommandList *>();
        const NVSDK_NGX_Result r = NGX_D3D12_EVALUATE_DLSSD_EXT(cmd, handle_, params_, &ep);
        if (NVSDK_NGX_FAILED(r)) {
            status_ = "evaluate failed (" + resultString(r) + ")";
            return false;
        }
        // NGX bound its own descriptor heaps and pipeline state on that list.
        // Falcor's next pass assumes the state it left behind, so the two have
        // to be separated by a submit or the following dispatch runs with
        // NGX's bindings.
        ctx->submit(false);
        return true;
#else
        return false;   // (Linux: evaluateVk above is the whole of it)
#endif
    }

    void shutdown() {
        if (!ngxReady_) return;
#if V2_DLSS_VK
        if (vk_) {
            if (handle_) NVSDK_NGX_VULKAN_ReleaseFeature(handle_);
            handle_ = nullptr;
            if (params_) NVSDK_NGX_VULKAN_DestroyParameters(params_);
            params_ = nullptr;
            if (device_) NVSDK_NGX_VULKAN_Shutdown1(vkDevice());
            ngxReady_ = false;
            rrSupported_ = false;
            return;
        }
#endif
#if FALCOR_HAS_D3D12
        if (handle_) {
            NVSDK_NGX_D3D12_ReleaseFeature(handle_);
            handle_ = nullptr;
        }
        if (params_) {
            NVSDK_NGX_D3D12_DestroyParameters(params_);
            params_ = nullptr;
        }
        if (device_) {
            ID3D12Device *d3d = device_->getNativeHandle().as<ID3D12Device *>();
            if (d3d) NVSDK_NGX_D3D12_Shutdown1(d3d);
        }
#endif
        ngxReady_ = false;
        rrSupported_ = false;
    }

    // The model hint above, as the NGX enum: 4 is preset D, 5 is E, 6 is F, 0
    // is "let the driver choose". Set from --rr-preset; changing it later (the
    // [\] key) rebuilds the feature on the next resize().
    int preset = kDlssPresetDefault;

  private:
    int builtPreset_ = -1;  // the preset the live feature was created with
    Falcor::ref<Falcor::Device> device_;
    NVSDK_NGX_Parameter *params_ = nullptr;
    NVSDK_NGX_Handle *handle_ = nullptr;
    bool ngxReady_ = false, rrSupported_ = false;
    uint2 renderSize_{0, 0}, outputSize_{0, 0};
    uint2 rangeMin_{0, 0}, rangeMax_{0, 0};
    // Matches Options::dlssQuality. It is only the value in force before
    // setQuality() is first called, but two different answers to "what mode is
    // this" is exactly the kind of disagreement nobody goes looking for.
    DlssQuality quality_ = DlssQuality::Balanced;
    std::string status_ = "not initialised";

#if FALCOR_HAS_D3D12
    static ID3D12Resource *native(Falcor::Texture *t) {
        return t ? t->getNativeHandle().as<ID3D12Resource *>() : nullptr;
    }
#endif

    void releaseFeature(Falcor::RenderContext *ctx) {
        if (!handle_) return;
        // The feature owns GPU allocations the last frames may still be
        // reading, so nothing is released until the device is idle.
        ctx->submit(true);
#if V2_DLSS_VK
        if (vk_)
            NVSDK_NGX_VULKAN_ReleaseFeature(handle_);
        else
#endif
#if FALCOR_HAS_D3D12
            NVSDK_NGX_D3D12_ReleaseFeature(handle_);
#else
            {}
#endif
        handle_ = nullptr;
    }

    bool vk_ = false;   // the device is Vulkan: every NGX call is the _VK one
#if V2_DLSS_VK
    VkDevice vkDevice() const { return device_->getNativeHandle(2).as<VkDevice>(); }

    // A texture as NGX's Vulkan resource: its image, a view of mip 0, the format and the size. The SRV for
    // an input, the UAV for the output -- as Falcor's DLSSPass does.
    static NVSDK_NGX_Resource_VK vkResource(Falcor::Texture *t, bool uav) {
        if (!t) return {};
        const VkImageView view = uav ? t->getUAV()->getNativeHandle().as<VkImageView>()
                                     : t->getSRV(0, 1)->getNativeHandle().as<VkImageView>();
        const VkFormat format = Falcor::getVulkanFormat(t->getFormat());
        VkImageSubresourceRange range = {};
        range.aspectMask = Falcor::isDepthFormat(t->getFormat()) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        range.baseMipLevel = 0;
        range.levelCount = 1;
        range.baseArrayLayer = 0;
        range.layerCount = 1;
        return NVSDK_NGX_Create_ImageView_Resource_VK(view, t->getNativeHandle().as<VkImage>(), range, format,
                                                      t->getWidth(), t->getHeight(), uav);
    }

    // evaluate() on Vulkan: the same inputs, the same numbers, NGX's Vulkan resources
    bool evaluateVk(Falcor::RenderContext *ctx, const Inputs &in) {
        ctx->resourceBarrier(in.color, Falcor::Resource::State::ShaderResource);
        ctx->resourceBarrier(in.depth, Falcor::Resource::State::ShaderResource);
        ctx->resourceBarrier(in.motion, Falcor::Resource::State::ShaderResource);
        ctx->resourceBarrier(in.diffuseAlbedo, Falcor::Resource::State::ShaderResource);
        ctx->resourceBarrier(in.specularAlbedo, Falcor::Resource::State::ShaderResource);
        ctx->resourceBarrier(in.normalRoughness, Falcor::Resource::State::ShaderResource);
        ctx->resourceBarrier(in.output, Falcor::Resource::State::UnorderedAccess);
        ctx->submit(false);

        NVSDK_NGX_Resource_VK color = vkResource(in.color, false), output = vkResource(in.output, true),
                              depth = vkResource(in.depth, false), motion = vkResource(in.motion, false),
                              diffuse = vkResource(in.diffuseAlbedo, false), specular = vkResource(in.specularAlbedo, false),
                              normals = vkResource(in.normalRoughness, false);
        NVSDK_NGX_VK_DLSSD_Eval_Params ep = {};
        ep.pInColor = &color;
        ep.pInOutput = &output;
        ep.pInDepth = &depth;
        ep.pInMotionVectors = &motion;
        ep.pInDiffuseAlbedo = &diffuse;
        ep.pInSpecularAlbedo = &specular;
        ep.pInNormals = &normals;
        ep.pInRoughness = nullptr;   // packed in normals.w, as on D3D12
        ep.InJitterOffsetX = in.jitterX;
        ep.InJitterOffsetY = in.jitterY;
        ep.InRenderSubrectDimensions.Width = in.subW ? std::min(in.subW, renderSize_.x) : renderSize_.x;
        ep.InRenderSubrectDimensions.Height = in.subH ? std::min(in.subH, renderSize_.y) : renderSize_.y;
        ep.InMVScaleX = 1.0f;
        ep.InMVScaleY = 1.0f;
        ep.InReset = in.reset ? 1 : 0;

        const NVSDK_NGX_Result r = NGX_VULKAN_EVALUATE_DLSSD_EXT(
            ctx->getLowLevelData()->getCommandBufferNativeHandle().as<VkCommandBuffer>(), handle_, params_, &ep);
        if (NVSDK_NGX_FAILED(r)) {
            status_ = "evaluate failed (" + resultString(r) + ")";
            return false;
        }
        ctx->submit(false);   // NGX's own pipeline and descriptor bindings, kept away from Falcor's next pass
        return true;
    }
#endif

    static std::string resultString(NVSDK_NGX_Result r) {
        char b[32];
        std::snprintf(b, sizeof(b), "0x%08x", unsigned(r));
        return b;
    }
};
#endif  // V2_HAS_DLSS

}  // namespace v2
