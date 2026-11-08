// AMD FSR through the FidelityFX API -- see fsr.h for what it is and why it is here.
#include "render/fsr.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#if V2_HAS_FSR
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include "Core/API/NativeHandleTraits.h"
#include <ffx_api.h>
#include <ffx_api_types.h>
#include <dx12/ffx_api_dx12.h>
#include <ffx_upscale.h>
#include <ffx_framegeneration.h>
#include <dx12/ffx_api_framegeneration_dx12.h>
#include <dxgi1_6.h>
#endif

using Falcor::uint2;

namespace v2 {

#if !V2_HAS_FSR
struct Fsr::Impl {
    std::string status = "built without the FidelityFX SDK (external/fidelityfx)";
};
Fsr::Fsr() : p_(new Impl) {}
Fsr::~Fsr() { delete p_; }
bool Fsr::available() const { return false; }
const std::string &Fsr::status() const { return p_->status; }
const std::string &Fsr::provider() const { return p_->status; }
bool Fsr::init(const Falcor::ref<Falcor::Device> &, const std::filesystem::path &) { return false; }
bool Fsr::optimalRenderSize(uint2, DlssQuality, uint2 *) const { return false; }
bool Fsr::resize(Falcor::RenderContext *, uint2, uint2) { return false; }
bool Fsr::evaluate(Falcor::RenderContext *, const Inputs &) { return false; }
void Fsr::shutdown() {}
namespace fsrfg {
static const std::string kNo = "built without the FidelityFX SDK";
bool installSwapchainHook(const std::filesystem::path &) { return false; }
bool swapchainReady() { return false; }
const std::string &status() { return kNo; }
bool init(const Falcor::ref<Falcor::Device> &, uint2) { return false; }
bool ready() { return false; }
bool frame(Falcor::RenderContext *, const Frame &) { return false; }
int presentsSinceLastCall() { return 1; }
std::string statusShort() { return "unavailable"; }
void shutdown() {}
}   // namespace fsrfg
#else

struct Fsr::Impl {
    Falcor::ref<Falcor::Device> device;
    ID3D12Device *d3d = nullptr;
    HMODULE lib = nullptr;
    PfnFfxCreateContext create = nullptr;
    PfnFfxDestroyContext destroy = nullptr;
    PfnFfxQuery query = nullptr;
    PfnFfxDispatch dispatch = nullptr;
    PfnFfxConfigure configure = nullptr;
    ffxContext ctx = nullptr;
    bool ready = false;
    uint2 renderSize{0, 0}, outputSize{0, 0};
    std::string status = "not initialised", provider;

    void releaseContext(Falcor::RenderContext *rc) {
        if (!ctx) return;
        // the context's own resources may still be in flight on the GPU
        if (rc) rc->submit(true);
        else if (device) device->wait();
        destroy(&ctx, nullptr);
        ctx = nullptr;
        renderSize = outputSize = uint2(0, 0);
    }
};

static ID3D12Resource *nativeRes(Falcor::Texture *t) {
    return t ? t->getNativeHandle().as<ID3D12Resource *>() : nullptr;
}

// FSR's own messages (errors, and with V2_FSR_DEBUG=1 its parameter checks) -- into the game's log, a few dozen at most
static void fsrMessage(uint32_t type, const wchar_t *msg) {
    static int told = 0;
    if (told++ > 40) return;
    std::printf("fsr %s: %ls\n", type == FFX_API_MESSAGE_TYPE_ERROR ? "error" : "warning", msg ? msg : L"");
    std::fflush(stdout);
}

Fsr::Fsr() : p_(new Impl) {}
Fsr::~Fsr() {
    shutdown();
    delete p_;
}
bool Fsr::available() const { return p_->ready; }
const std::string &Fsr::status() const { return p_->status; }
const std::string &Fsr::provider() const { return p_->provider; }

bool Fsr::init(const Falcor::ref<Falcor::Device> &device, const std::filesystem::path &dir) {
    Impl &s = *p_;
    s.device = device;
    if (device->getType() != Falcor::Device::Type::D3D12) {
        s.status = "not a D3D12 device (FSR is wired for D3D12 only)";
        return false;
    }
    s.d3d = device->getNativeHandle().as<ID3D12Device *>();
    if (!s.d3d) {
        s.status = "no D3D12 device handle";
        return false;
    }
    const std::filesystem::path dll = dir / "amd_fidelityfx_loader_dx12.dll";
    s.lib = LoadLibraryW(dll.wstring().c_str());
    if (!s.lib) {
        s.status = "amd_fidelityfx_loader_dx12.dll not found beside the exe";
        return false;
    }
    s.create = reinterpret_cast<PfnFfxCreateContext>(GetProcAddress(s.lib, "ffxCreateContext"));
    s.destroy = reinterpret_cast<PfnFfxDestroyContext>(GetProcAddress(s.lib, "ffxDestroyContext"));
    s.query = reinterpret_cast<PfnFfxQuery>(GetProcAddress(s.lib, "ffxQuery"));
    s.dispatch = reinterpret_cast<PfnFfxDispatch>(GetProcAddress(s.lib, "ffxDispatch"));
    s.configure = reinterpret_cast<PfnFfxConfigure>(GetProcAddress(s.lib, "ffxConfigure"));
    if (!s.create || !s.destroy || !s.query || !s.dispatch) {
        s.status = "the FidelityFX loader is missing its entry points";
        FreeLibrary(s.lib);
        s.lib = nullptr;
        return false;
    }
    // WHICH UPSCALERS THIS CARD CAN HAVE -- the loader lists them best first, and a context gets the first
    ffxQueryDescGetVersions vq{};
    vq.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    vq.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    vq.device = s.d3d;
    uint64_t n = 0;
    vq.outputCount = &n;
    if (s.query(nullptr, &vq.header) != FFX_API_RETURN_OK || n == 0) {
        s.status = "no FSR upscaler for this GPU (amd_fidelityfx_upscaler_dx12.dll missing?)";
        return false;
    }
    const char *names[16] = {};
    uint64_t ids[16] = {};
    n = std::min<uint64_t>(n, 16);
    vq.versionIds = ids;
    vq.versionNames = names;
    std::string list;
    if (s.query(nullptr, &vq.header) == FFX_API_RETURN_OK)
        for (uint64_t i = 0; i < n; ++i) list += std::string(i ? ", " : "") + (names[i] ? names[i] : "?");
    s.ready = true;
    s.provider = n && names[0] ? names[0] : "FSR";
    s.status = "ready -- " + list;
    return true;
}

bool Fsr::optimalRenderSize(uint2 output, DlssQuality q, uint2 *out) const {
    if (!p_->ready || !out) return false;
    const float r = fsrRatio(q);
    out->x = std::max(16u, uint32_t(float(output.x) / r + 0.5f)) & ~1u;
    out->y = std::max(16u, uint32_t(float(output.y) / r + 0.5f)) & ~1u;
    return true;
}

// A CONTEXT FOR THESE SIZES -- remade only when they change (a window resize, a new [Y] rung)
bool Fsr::resize(Falcor::RenderContext *rc, uint2 render, uint2 output) {
    Impl &s = *p_;
    if (!s.ready) return false;
    if (s.ctx && render.x == s.renderSize.x && render.y == s.renderSize.y && output.x == s.outputSize.x &&
        output.y == s.outputSize.y)
        return true;
    s.releaseContext(rc);

    ffxCreateBackendDX12Desc be{};
    be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
    be.device = s.d3d;
    ffxCreateContextDescUpscaleVersion ver{};
    ver.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
    ver.header.pNext = &be.header;
    ver.version = FFX_UPSCALER_VERSION;
    ffxCreateContextDescUpscale cd{};
    cd.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    cd.header.pNext = &ver.header;
    // LINEAR HDR RADIANCE straight from the tracer (the sun's disk is ~1e5), so HDR and an exposure FSR works out for
    // itself -- the engine's own exposure comes later, in the tone map. Depth is the guide's NDC depth: 0 at the near
    // plane, 1 at the far one (ndcDepth, TraceSurface.slang) -- neither inverted nor infinite.
    cd.flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
    if (std::getenv("V2_FSR_DEBUG")) cd.flags |= FFX_UPSCALE_ENABLE_DEBUG_CHECKING;
    cd.maxRenderSize = {render.x, render.y};
    cd.maxUpscaleSize = {output.x, output.y};
    cd.fpMessage = &fsrMessage;
    const ffxReturnCode_t r = s.create(&s.ctx, &cd.header, nullptr);
    if (r != FFX_API_RETURN_OK || !s.ctx) {
        s.ctx = nullptr;
        s.status = "ffxCreateContext failed (" + std::to_string(r) + ")";
        return false;
    }
    s.renderSize = render;
    s.outputSize = output;
    ffxQueryGetProviderVersion pv{};
    pv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    if (s.query(&s.ctx, &pv.header) == FFX_API_RETURN_OK && pv.versionName) s.provider = pv.versionName;
    // TUNED FOR A PATH TRACER'S GRAIN (2026-11-07, first look on the 4070: speckle everywhere while walking). FSR is
    // made for raster frames, where a pixel that changes is a real change and leaves the history; here every pixel
    // changes every frame (one random path each), so it kept almost nothing. These keys (FSR 3.1's -- FSR 4 may
    // ignore them) make it hold more: no velocity-driven history cut, a weaker shading-change test, a little less of
    // each new frame. Env overrides, negative = FSR's own default: V2_FSR_VEL, V2_FSR_SHADE, V2_FSR_ACC.
    if (s.configure) {
        static float vals[3];
        const struct { uint64_t key; const char *env; float def; } keys[3] = {
            {FFX_API_CONFIGURE_UPSCALE_KEY_FVELOCITYFACTOR, "V2_FSR_VEL", 0.0f},
            {FFX_API_CONFIGURE_UPSCALE_KEY_FSHADINGCHANGESCALE, "V2_FSR_SHADE", 0.0f},
            {FFX_API_CONFIGURE_UPSCALE_KEY_FACCUMULATIONADDEDPERFRAME, "V2_FSR_ACC", 0.2f},
        };
        for (int i = 0; i < 3; ++i) {
            vals[i] = std::getenv(keys[i].env) ? float(std::atof(std::getenv(keys[i].env))) : keys[i].def;
            if (vals[i] < 0.0f) continue;
            ffxConfigureDescUpscaleKeyValue kv{};
            kv.header.type = FFX_API_CONFIGURE_DESC_TYPE_UPSCALE_KEYVALUE;
            kv.key = keys[i].key;
            kv.ptr = &vals[i];
            s.configure(&s.ctx, &kv.header);
        }
    }
    std::printf("fsr: %s at %ux%u -> %ux%u\n", s.provider.c_str(), render.x, render.y, output.x, output.y);
    std::fflush(stdout);
    return true;
}

bool Fsr::evaluate(Falcor::RenderContext *rc, const Inputs &in) {
    Impl &s = *p_;
    if (!s.ctx) return false;
    // Falcor tracks states itself: every texture FSR touches is put in the state FSR is told it is in
    rc->resourceBarrier(in.color, Falcor::Resource::State::NonPixelShader);
    rc->resourceBarrier(in.depth, Falcor::Resource::State::NonPixelShader);
    rc->resourceBarrier(in.motion, Falcor::Resource::State::NonPixelShader);
    rc->resourceBarrier(in.output, Falcor::Resource::State::UnorderedAccess);
    rc->submit(false);

    ffxDispatchDescUpscale d{};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    d.commandList = rc->getLowLevelData()->getCommandBufferNativeHandle().as<ID3D12GraphicsCommandList *>();
    d.color = ffxApiGetResourceDX12(nativeRes(in.color), FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.depth = ffxApiGetResourceDX12(nativeRes(in.depth), FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.motionVectors = ffxApiGetResourceDX12(nativeRes(in.motion), FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.output = ffxApiGetResourceDX12(nativeRes(in.output), FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    d.jitterOffset = {in.jitterX, in.jitterY};
    // the vectors are already in render pixels, previous minus current -- the same 1.0 DLSS is given
    d.motionVectorScale = {1.0f, 1.0f};
    d.renderSize = {in.subW ? std::min(in.subW, s.renderSize.x) : s.renderSize.x,
                    in.subH ? std::min(in.subH, s.renderSize.y) : s.renderSize.y};
    d.upscaleSize = {s.outputSize.x, s.outputSize.y};
    // A LIGHT TOUCH OF AMD'S SHARPENING (RCAS): FSR comes out softer than Ray Reconstruction. V2_FSR_SHARP=0..1, 0 off
    static const float kSharp = std::getenv("V2_FSR_SHARP") ? float(std::atof(std::getenv("V2_FSR_SHARP"))) : 0.3f;
    d.enableSharpening = kSharp > 0.0f;
    d.sharpness = std::min(1.0f, std::max(0.0f, kSharp));
    d.frameTimeDelta = in.frameMs;
    d.preExposure = 1.0f;
    d.reset = in.reset;
    d.cameraNear = in.nearZ;
    d.cameraFar = in.farZ;
    d.cameraFovAngleVertical = in.fovY;
    d.viewSpaceToMetersFactor = 1.0f;   // the world is in metres
    const ffxReturnCode_t r = s.dispatch(&s.ctx, &d.header);
    if (r != FFX_API_RETURN_OK) {
        s.status = "ffxDispatch failed (" + std::to_string(r) + ")";
        return false;
    }
    // FSR bound its own heaps and pipelines on that list -- Falcor's next pass must not inherit them
    rc->submit(false);
    return true;
}

void Fsr::shutdown() {
    fsrfg::shutdown();
    p_->releaseContext(nullptr);
    if (p_->lib) FreeLibrary(p_->lib);
    p_->lib = nullptr;
    p_->ready = false;
}

// ===========================================================================
// AMD FRAME GENERATION -- see fsr.h (namespace fsrfg) for the shape of it.
// ===========================================================================
namespace fsrfg {
namespace {
struct State {
    HMODULE lib = nullptr;
    PfnFfxCreateContext create = nullptr;
    PfnFfxDestroyContext destroy = nullptr;
    PfnFfxConfigure configure = nullptr;
    PfnFfxDispatch dispatch = nullptr;
    ffxContext swapCtx = nullptr;          // AMD's swap chain context (owns the swap chain)
    IDXGISwapChain4 *swapchain = nullptr;  // AMD's frame-generation swap chain, one reference held here
    ffxContext fgCtx = nullptr;            // the generation context
    Falcor::ref<Falcor::Device> device;
    uint2 maxRender{0, 0};
    uint64_t frameId = 0;
    bool enabledNow = false;   // what the last frame() asked for
    std::string status = "not started";
};
State g;

typedef HRESULT(STDMETHODCALLTYPE *PfnCreateSwapChainForHwnd)(IDXGIFactory2 *, IUnknown *, HWND,
                                                              const DXGI_SWAP_CHAIN_DESC1 *,
                                                              const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *, IDXGIOutput *,
                                                              IDXGISwapChain1 **);
PfnCreateSwapChainForHwnd gOrigCreate = nullptr;
thread_local bool gInside = false;   // AMD's own creation calls the factory again -- that one is the real thing

// IDXGIFactory2's vtable: IUnknown 3, IDXGIObject 4, IDXGIFactory 5, IDXGIFactory1 2, IsWindowedStereoEnabled -> 15
constexpr int kCreateSwapChainForHwndSlot = 15;

HRESULT STDMETHODCALLTYPE hookCreateSwapChainForHwnd(IDXGIFactory2 *factory, IUnknown *device, HWND hwnd,
                                                     const DXGI_SWAP_CHAIN_DESC1 *desc,
                                                     const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fs, IDXGIOutput *out,
                                                     IDXGISwapChain1 **result) {
    if (gInside || g.swapchain || !desc || !result || !device || !hwnd)
        return gOrigCreate(factory, device, hwnd, desc, fs, out, result);
    ID3D12CommandQueue *queue = nullptr;
    if (FAILED(device->QueryInterface(__uuidof(ID3D12CommandQueue), reinterpret_cast<void **>(&queue))) || !queue)
        return gOrigCreate(factory, device, hwnd, desc, fs, out, result);   // not D3D12 -- leave it alone

    gInside = true;
    DXGI_SWAP_CHAIN_DESC1 d = *desc;
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC f{};
    if (fs) f = *fs;
    IDXGISwapChain4 *sc = nullptr;
    ffxCreateContextDescFrameGenerationSwapChainVersionDX12 ver{};
    ver.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_DX12;
    ver.version = FFX_FRAMEGENERATION_SWAPCHAIN_DX12_VERSION;
    ffxCreateContextDescFrameGenerationSwapChainForHwndDX12 cd{};
    cd.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_FOR_HWND_DX12;
    cd.header.pNext = &ver.header;
    cd.swapchain = &sc;
    cd.hwnd = hwnd;
    cd.desc = &d;
    cd.fullscreenDesc = fs ? &f : nullptr;
    cd.dxgiFactory = factory;
    cd.gameQueue = queue;
    const ffxReturnCode_t r = g.create(&g.swapCtx, &cd.header, nullptr);
    gInside = false;
    queue->Release();
    if (r != FFX_API_RETURN_OK || !sc) {
        g.swapCtx = nullptr;
        g.status = "AMD's swap chain was refused (" + std::to_string(r) + ") -- a plain one instead";
        std::printf("fsr fg: %s\n", g.status.c_str());
        std::fflush(stdout);
        return gOrigCreate(factory, device, hwnd, desc, fs, out, result);
    }
    const HRESULT hr = sc->QueryInterface(__uuidof(IDXGISwapChain1), reinterpret_cast<void **>(result));
    g.swapchain = sc;   // keeps the reference the creation gave
    g.status = "AMD frame-generation swap chain made";
    std::printf("fsr fg: swap chain %ux%u is AMD's (frame generation can run)\n", d.Width, d.Height);
    std::fflush(stdout);
    return hr;
}
}   // namespace

bool installSwapchainHook(const std::filesystem::path &exeDir) {
    if (gOrigCreate) return true;
    g.lib = LoadLibraryW((exeDir / "amd_fidelityfx_loader_dx12.dll").wstring().c_str());
    if (!g.lib) {
        g.status = "amd_fidelityfx_loader_dx12.dll not found";
        return false;
    }
    g.create = reinterpret_cast<PfnFfxCreateContext>(GetProcAddress(g.lib, "ffxCreateContext"));
    g.destroy = reinterpret_cast<PfnFfxDestroyContext>(GetProcAddress(g.lib, "ffxDestroyContext"));
    g.configure = reinterpret_cast<PfnFfxConfigure>(GetProcAddress(g.lib, "ffxConfigure"));
    g.dispatch = reinterpret_cast<PfnFfxDispatch>(GetProcAddress(g.lib, "ffxDispatch"));
    if (!g.create || !g.destroy || !g.configure || !g.dispatch) {
        g.status = "the FidelityFX loader is missing entry points";
        return false;
    }
    // THE SYSTEM'S dxgi.dll by full path -- the one beside the exe is ReShade's (the MFG unlock), and every proxy above
    // the real factory (ReShade's, Streamline's) ends in the real factory's method, which is the one patched here
    wchar_t sys[MAX_PATH] = {};
    GetSystemDirectoryW(sys, MAX_PATH);
    HMODULE dxgi = LoadLibraryW((std::wstring(sys) + L"\\dxgi.dll").c_str());
    typedef HRESULT(WINAPI * PfnCreateFactory2)(UINT, REFIID, void **);
    auto mk = dxgi ? reinterpret_cast<PfnCreateFactory2>(GetProcAddress(dxgi, "CreateDXGIFactory2")) : nullptr;
    IDXGIFactory2 *fac = nullptr;
    if (!mk || FAILED(mk(0, __uuidof(IDXGIFactory2), reinterpret_cast<void **>(&fac))) || !fac) {
        g.status = "no system DXGI factory to hook";
        return false;
    }
    void **vt = *reinterpret_cast<void ***>(fac);
    DWORD old = 0;
    if (!VirtualProtect(&vt[kCreateSwapChainForHwndSlot], sizeof(void *), PAGE_EXECUTE_READWRITE, &old)) {
        fac->Release();
        g.status = "could not patch DXGI's swap chain creation";
        return false;
    }
    gOrigCreate = reinterpret_cast<PfnCreateSwapChainForHwnd>(vt[kCreateSwapChainForHwndSlot]);
    vt[kCreateSwapChainForHwndSlot] = reinterpret_cast<void *>(&hookCreateSwapChainForHwnd);
    VirtualProtect(&vt[kCreateSwapChainForHwndSlot], sizeof(void *), old, &old);
    fac->Release();   // dxgi.dll stays loaded (refcounted) -- the patched vtable lives in it
    g.status = "hook installed, waiting for the swap chain";
    return true;
}

bool swapchainReady() { return g.swapchain != nullptr; }
const std::string &status() { return g.status; }
bool ready() { return g.fgCtx != nullptr; }

bool init(const Falcor::ref<Falcor::Device> &device, uint2 maxRender) {
    if (!g.swapchain) return false;
    if (g.fgCtx) return true;
    g.device = device;
    ID3D12Device *d3d = device->getNativeHandle().as<ID3D12Device *>();
    DXGI_SWAP_CHAIN_DESC1 sd{};
    g.swapchain->GetDesc1(&sd);
    ffxCreateBackendDX12Desc be{};
    be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
    be.device = d3d;
    ffxCreateContextDescFrameGenerationVersion ver{};
    ver.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION;
    ver.header.pNext = &be.header;
    ver.version = FFX_FRAMEGENERATION_VERSION;
    ffxCreateContextDescFrameGeneration cd{};
    cd.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
    cd.header.pNext = &ver.header;
    cd.flags = 0;   // depth 0 near .. 1 far, motion in render pixels, no jitter in the vectors
    if (std::getenv("V2_FSR_DEBUG")) cd.flags |= FFX_FRAMEGENERATION_ENABLE_DEBUG_CHECKING;
    cd.displaySize = {sd.Width, sd.Height};
    cd.maxRenderSize = {std::max(maxRender.x, sd.Width), std::max(maxRender.y, sd.Height)};
    cd.backBufferFormat = ffxApiGetSurfaceFormatDX12(sd.Format);
    const ffxReturnCode_t r = g.create(&g.fgCtx, &cd.header, nullptr);
    if (r != FFX_API_RETURN_OK || !g.fgCtx) {
        g.fgCtx = nullptr;
        g.status = "frame generation context refused (" + std::to_string(r) + ")";
        return false;
    }
    g.maxRender = maxRender;
    g.status = "frame generation ready, " + std::to_string(sd.Width) + "x" + std::to_string(sd.Height);
    return true;
}

static ffxReturnCode_t generateCallback(ffxDispatchDescFrameGeneration *params, void *user) {
    return g.dispatch(reinterpret_cast<ffxContext *>(user), &params->header);
}

bool frame(Falcor::RenderContext *rc, const Frame &f) {
    if (!g.fgCtx || !g.swapchain) return false;
    DXGI_SWAP_CHAIN_DESC1 sd{};
    g.swapchain->GetDesc1(&sd);
    ++g.frameId;
    g.enabledNow = f.enabled;

    ffxConfigureDescFrameGeneration cfg{};
    cfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
    cfg.swapChain = g.swapchain;
    cfg.frameGenerationCallback = &generateCallback;
    cfg.frameGenerationCallbackUserContext = &g.fgCtx;
    cfg.frameGenerationEnabled = f.enabled;
    cfg.allowAsyncWorkloads = false;
    cfg.flags = 0;
    cfg.onlyPresentGenerated = false;
    cfg.generationRect = {0, 0, int32_t(sd.Width), int32_t(sd.Height)};
    cfg.frameID = g.frameId;
    ffxReturnCode_t r = g.configure(&g.fgCtx, &cfg.header);
    if (r != FFX_API_RETURN_OK) {
        g.status = "frame generation configure failed (" + std::to_string(r) + ")";
        return false;
    }
    // WHAT REALLY REACHES THE SCREEN, every ~5 s in the log: the swap chain's present count against the frames
    // rendered -- 2x generation shows twice as many (the fps line above counts rendered frames only)
    {
        static uint64_t lastFrame = 0;
        static UINT lastPresents = 0;
        static ULONGLONG lastMs = 0;
        const ULONGLONG now = GetTickCount64();
        UINT presents = 0;
        g.swapchain->GetLastPresentCount(&presents);
        if (lastMs == 0) {
            lastMs = now, lastFrame = g.frameId, lastPresents = presents;
        } else if (now - lastMs >= 5000) {
            const double s = double(now - lastMs) / 1000.0;
            std::printf("fsr fg: %s -- %.0f rendered/s -> %.0f presented/s\n", f.enabled ? "on" : "off",
                        double(g.frameId - lastFrame) / s, double(presents - lastPresents) / s);
            std::fflush(stdout);
            lastMs = now, lastFrame = g.frameId, lastPresents = presents;
        }
    }
    if (!f.enabled) return true;

    rc->resourceBarrier(f.depth, Falcor::Resource::State::NonPixelShader);
    rc->resourceBarrier(f.motion, Falcor::Resource::State::NonPixelShader);
    rc->submit(false);
    ffxDispatchDescFrameGenerationPrepareV2 p{};
    p.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
    p.frameID = g.frameId;
    p.flags = 0;
    p.commandList = rc->getLowLevelData()->getCommandBufferNativeHandle().as<ID3D12GraphicsCommandList *>();
    p.renderSize = {f.renderSize.x, f.renderSize.y};
    p.jitterOffset = {f.jitterX, f.jitterY};
    p.motionVectorScale = {1.0f, 1.0f};   // render pixels, previous minus current
    p.frameTimeDelta = f.frameMs;
    p.reset = f.reset;
    p.cameraNear = f.nearZ;
    p.cameraFar = f.farZ;
    p.cameraFovAngleVertical = f.fovY;
    p.viewSpaceToMetersFactor = 1.0f;
    p.depth = ffxApiGetResourceDX12(nativeRes(f.depth), FFX_API_RESOURCE_STATE_COMPUTE_READ);
    p.motionVectors = ffxApiGetResourceDX12(nativeRes(f.motion), FFX_API_RESOURCE_STATE_COMPUTE_READ);
    for (int i = 0; i < 3; ++i) {
        p.cameraPosition[i] = f.camPos[i];
        p.cameraUp[i] = f.camUp[i];
        p.cameraRight[i] = f.camRight[i];
        p.cameraForward[i] = f.camFwd[i];
    }
    r = g.dispatch(&g.fgCtx, &p.header);
    rc->submit(false);   // FFX's bindings must not leak into Falcor's next pass
    if (r != FFX_API_RETURN_OK) {
        static int told = 0;
        if (told++ < 3) std::printf("fsr fg: prepare failed (%u)\n", unsigned(r));
        return false;
    }
    return true;
}

int presentsSinceLastCall() {
    static UINT last = 0;
    static bool primed = false;
    if (!g.swapchain || !g.fgCtx) return 1;
    UINT now = 0;
    if (FAILED(g.swapchain->GetLastPresentCount(&now))) return 1;
    const UINT d = primed ? now - last : 1u;
    last = now;
    primed = true;
    // generated frames are presented by AMD's own thread, so a frame may see 0..3 -- the readout averages a second
    return int(d > 8u ? 8u : d);
}

std::string statusShort() {
    if (!g.fgCtx) return "AMD unavailable";
    return g.enabledNow ? "AMD 2x" : "AMD off";
}

void shutdown() {
    if (g.fgCtx) {
        if (g.device) g.device->wait();
        // generation off first, so the swap chain stops calling back into a context that is going away
        ffxConfigureDescFrameGeneration cfg{};
        cfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
        cfg.swapChain = g.swapchain;
        cfg.frameGenerationEnabled = false;
        cfg.frameID = ++g.frameId;
        g.configure(&g.fgCtx, &cfg.header);
        g.destroy(&g.fgCtx, nullptr);
        g.fgCtx = nullptr;
    }
    // the swap chain itself (g.swapCtx / g.swapchain) is Falcor's to release with its window; the process is ending
}
}   // namespace fsrfg
#endif

}  // namespace v2
