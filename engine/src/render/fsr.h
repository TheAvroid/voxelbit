#pragma once
// ---------------------------------------------------------------------------
// AMD FSR -- THE UPSCALER FOR A CARD THAT IS NOT AN RTX (user 2026-11-07: "can you create a version of the game for
// the rx 7600" -> "could we merge this version of the game with the main version later? so one version lets both amd
// and nvidia play?"). So it is not a second game: the same exe, and this sits where Ray Reconstruction (dlss.h) sits.
// On an RTX the game keeps DLSS; when Ray Reconstruction is not there (an AMD or Intel card) this takes its place, and
// --fsr forces it on an RTX (how it was first tested -- on the 4070).
//
// WHAT IT IS AND IS NOT. AMD's FidelityFX SDK 2.3 (external/fidelityfx: the AMD-signed DLLs and headers from
// GPUOpen's GitHub, tag v2.3.0) behind its one loader, amd_fidelityfx_loader_dx12.dll, which picks the provider for
// the card it finds:
//   * an RX 9000, or (since SDK 2.3, 2026-06-24) an RX 7000 such as the RX 7600: FSR 4.1.1, the machine-learned one
//   * anything else (the 4070 here): FSR 3.1, the analytic one -- the same inputs, the same calls
// It is an UPSCALER and anti-aliaser with a temporal history, NOT a denoiser. Ray Reconstruction is both, and this
// path tracer leans on it: one sample a pixel goes in. FSR's history averages some of that grain away, but it is
// built to reject what changes between frames and path-tracing noise changes every frame -- so the picture is
// grainier than DLSS's. AMD's denoiser (FSR Ray Regeneration) is RX 9000 only; not wired.
//
// Loaded at run time (LoadLibrary), never linked: a build or a PC without the DLLs runs as before and says why.
// D3D12 only. The implementation (and windows.h, and the FFX headers) is in fsr.cpp, so this header stays light --
// app.h carries it into every app file.
// ---------------------------------------------------------------------------
#include "Core/API/Device.h"
#include "Core/API/RenderContext.h"
#include "Core/API/Texture.h"

#include <filesystem>
#include <string>

#include "../../shaders/Shared.slang"   // uint2 and the rest, which dlss.h uses -- as tracer.h includes it first
#include "render/dlss.h"   // DlssQuality -- one quality ladder for both upscalers ([Y] and --dlss pick it)

namespace v2 {

// THE RATIO EACH RUNG MEANS, per dimension -- AMD's own table (ffx_upscale.h, FfxApiUpscaleQualityMode). Worked out
// here rather than asked of the runtime so the render size is known before a context exists. DLAA is FSR's NativeAA.
inline float fsrRatio(DlssQuality q) {
    switch (q) {
        case DlssQuality::UltraPerformance: return 3.0f;
        case DlssQuality::Performance: return 2.0f;
        case DlssQuality::Balanced: return 1.7f;
        case DlssQuality::Quality: return 1.5f;
        default: return 1.0f;
    }
}

class Fsr {
  public:
    struct Inputs {
        Falcor::Texture *color = nullptr, *output = nullptr, *depth = nullptr, *motion = nullptr;
        float jitterX = 0.0f, jitterY = 0.0f;   // DLSS's convention -- see Tracer::reconstruct
        bool reset = false;
        uint32_t subW = 0, subH = 0;            // what was traced this frame (0 = the whole render size)
        float frameMs = 16.7f;
        float nearZ = 0.05f, farZ = 8000.0f;    // the guide depth's projection (Tracer::kDepthNear/Far)
        float fovY = 0.733f;                    // radians
    };

    Fsr();
    ~Fsr();
    Fsr(const Fsr &) = delete;
    Fsr &operator=(const Fsr &) = delete;

    bool available() const;
    const std::string &status() const;
    // the upscaler the loader picked for this card ("FSR 4.1.1", "FSR 3.1.x" ...), once a context exists
    const std::string &provider() const;
    bool init(const Falcor::ref<Falcor::Device> &device, const std::filesystem::path &dir);
    bool optimalRenderSize(Falcor::uint2 output, DlssQuality q, Falcor::uint2 *out) const;
    bool resize(Falcor::RenderContext *ctx, Falcor::uint2 render, Falcor::uint2 output);
    bool evaluate(Falcor::RenderContext *ctx, const Inputs &in);
    void shutdown();

  private:
    struct Impl;
    Impl *p_ = nullptr;
};

// ---------------------------------------------------------------------------
// AMD FRAME GENERATION (FSR 3.1 / 4 frame generation, 2026-11-07) -- the RX 7600's answer to DLSS-G. It lives in the
// SWAP CHAIN: AMD's swap chain presents the rendered frame and one it generated between it and the last. Falcor makes
// its swap chain inside gfx.dll, so installSwapchainHook() -- called in main() BEFORE Falcor exists -- patches the
// system DXGI factory's CreateSwapChainForHwnd so that one call returns AMD's frame-generation swap chain instead
// (whatever proxies -- Streamline's, ReShade's -- stand above it still wrap it, as they would a driver's). Then, once
// the device exists, init() makes the generation context, and frame() feeds it each frame: depth, motion, camera.
// Runs on any DX12 card (tested first on the 4070). Off: --no-fsr-fg, or [Y]'s frame generation set to Off.
// ---------------------------------------------------------------------------
namespace fsrfg {
bool installSwapchainHook(const std::filesystem::path &exeDir);
bool swapchainReady();   // the hook made AMD's swap chain
const std::string &status();
bool init(const Falcor::ref<Falcor::Device> &device, Falcor::uint2 maxRender);
bool ready();
struct Frame {
    Falcor::Texture *depth = nullptr, *motion = nullptr;
    Falcor::uint2 renderSize{0, 0};
    float jitterX = 0.0f, jitterY = 0.0f;
    float frameMs = 16.7f, nearZ = 0.05f, farZ = 8000.0f, fovY = 0.733f;
    bool reset = false, enabled = true;
    float camPos[3] = {}, camUp[3] = {}, camRight[3] = {}, camFwd[3] = {};
};
bool frame(Falcor::RenderContext *ctx, const Frame &f);
// WHAT REACHED THE SCREEN since the last call (the swap chain's present count) -- called once a frame where DLSS-G's
// framesPresented() is, so the fps readout's "shown" counts AMD's generated frames too. 1 when not running.
int presentsSinceLastCall();
// for the fps line and the log: "AMD 2x, presenting N" / "AMD off"
std::string statusShort();
void shutdown();
}   // namespace fsrfg

}  // namespace v2
