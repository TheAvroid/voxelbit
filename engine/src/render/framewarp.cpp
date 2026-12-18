// framewarp.cpp -- REFLEX 2 FRAME WARP, DEV TEST ONLY. What it is, why it is dev-only, and its switches: framewarp.h.
#include "render/framewarp.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#if V2_HAS_DLSS
#include <windows.h>   // (GetModuleFileNameW: the DLL is looked for beside v1.exe)
#include <d3d12.h>
#include "Core/API/NativeHandleTraits.h"
#include <nvsdk_ngx.h>
#endif

namespace v2 {

bool framewarpWanted() {
    static const bool on = [] {
        const char *e = std::getenv("V2_FRAMEWARP");
        return e && e[0] && e[0] != '0';
    }();
    return on;
}

// (a plain global, not a function-local static: blink reloads this file while test.bat runs)
// OFF UNTIL SWITCHED ON (user 2026-12-16: "keep reflex 2 off by default"): nothing of NVIDIA's is loaded or built until
// the ESC menu's "reflex 2" is turned on.
bool gFramewarpOn = false;
bool framewarpOn() { return gFramewarpOn; }
void framewarpSetOn(bool on) {
    gFramewarpOn = on;
    std::printf("framewarp: %s (settings)\n", on ? "on" : "off");
    std::fflush(stdout);
}

FwCam framewarpTurned(const FwCam &c, float yawDeg) {
    // About world up (+Y). Camera::direction turns -Z toward +X as yaw grows, and +X is the camera's right there,
    // so + is to the right: x' = x cos - z sin, z' = x sin + z cos.
    const float t = yawDeg * 3.14159265358979f / 180.0f, cs = std::cos(t), sn = std::sin(t);
    auto rot = [&](const float *a, float *o) {
        const float x = a[0], z = a[2];
        o[0] = x * cs - z * sn;
        o[1] = a[1];
        o[2] = x * sn + z * cs;
    };
    FwCam r = c;
    rot(c.right, r.right);
    rot(c.up, r.up);
    rot(c.fwd, r.fwd);
    return r;
}

FwCam framewarpLooked(const FwCam &c, float yawDeg, float pitchDeg) {
    FwCam r = framewarpTurned(c, yawDeg);
    // then about the (turned) right axis: + tips forward toward up, as a mouse moved up does
    const float t = pitchDeg * 3.14159265358979f / 180.0f, cs = std::cos(t), sn = std::sin(t);
    float f[3], u[3];
    for (int a = 0; a < 3; ++a) {
        f[a] = r.fwd[a] * cs + r.up[a] * sn;
        u[a] = r.up[a] * cs - r.fwd[a] * sn;
    }
    for (int a = 0; a < 3; ++a) r.fwd[a] = f[a], r.up[a] = u[a];
    return r;
}

void framewarpNoteLook(float yawDeg, float pitchDeg) {
    static double sum = 0.0;
    static float most = 0.0f;
    static unsigned n = 0;
    const float d = std::sqrt(yawDeg * yawDeg + pitchDeg * pitchDeg);
    sum += d;
    most = d > most ? d : most;
    if (++n >= 600) {
        std::printf("framewarp: late look over the last %u frames: mean %.3f deg, largest %.2f deg\n", n,
                    float(sum / n), most);
        std::fflush(stdout);
        sum = 0.0, most = 0.0f, n = 0;
    }
}

#if !V2_HAS_DLSS
Falcor::Texture *framewarpApply(Falcor::RenderContext *, const Falcor::ref<Falcor::Device> &, Falcor::Texture *,
                                uint32_t, uint32_t, Falcor::Texture *, uint32_t, uint32_t, const FwCam &,
                                const FwCam &) {
    static bool said = false;
    if (!said) std::printf("framewarp: built without the NGX SDK -- off\n"), std::fflush(stdout), said = true;
    return nullptr;
}
#else

namespace {

// NVIDIA's public sample application id -- the one the add-on uses, accepted for local development. NOT ours to
// ship (framewarp.h); Ray Reconstruction keeps its own id in dlss.h.
constexpr unsigned long long kSampleAppId = 231313132ull;
constexpr NVSDK_NGX_Feature kLatewarp = NVSDK_NGX_Feature_Reserved15;  // 15: Frame Warp

// The depth range ndcDepth() was written against -- the same two numbers as tracer.h kDepthNear/kDepthFar and
// streamline.h kNear/kFar (all three must agree, see the note there).
constexpr float kNear = 0.05f, kFar = 8000.0f;

struct State {
    bool tried = false, ready = false, failed = false;
    NVSDK_NGX_Parameter *params = nullptr;
    NVSDK_NGX_Handle *feature = nullptr;
    uint32_t w = 0, h = 0, frameId = 0, evals = 0;
    Falcor::ref<Falcor::Texture> out;
    float mats[4][16] = {};
};
State g;

void say(const char *fmt, const char *a = "", unsigned b = 0, unsigned c = 0) {
    std::printf(fmt, a, b, c);
    std::printf("\n");
    std::fflush(stdout);
}

bool ok(NVSDK_NGX_Result r, const char *what) {
    if (NVSDK_NGX_SUCCEED(r)) return true;
    std::printf("framewarp: %s failed: 0x%08X\n", what, unsigned(r));
    std::fflush(stdout);
    return false;
}

// world -> view and view -> clip, row-major, row-vector (clip = world * V * P) -- written to agree with
// Streamline::setFrameConstants, which is written to agree with ndcDepth (0 near, 1 far: not inverted).
void viewMatrix(const FwCam &c, float *V) {
    auto d = [](const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const float m[16] = {c.right[0], c.up[0], c.fwd[0], 0.0f,
                         c.right[1], c.up[1], c.fwd[1], 0.0f,
                         c.right[2], c.up[2], c.fwd[2], 0.0f,
                         -d(c.pos, c.right), -d(c.pos, c.up), -d(c.pos, c.fwd), 1.0f};
    std::memcpy(V, m, sizeof(m));
}
void projMatrix(const FwCam &c, float *P) {
    const float A = kFar / (kFar - kNear), B = -kNear * kFar / (kFar - kNear);
    const float m[16] = {1.0f / c.halfW, 0.0f, 0.0f, 0.0f,
                         0.0f, 1.0f / c.halfH, 0.0f, 0.0f,
                         0.0f, 0.0f, A, 1.0f,
                         0.0f, 0.0f, B, 0.0f};
    std::memcpy(P, m, sizeof(m));
}

void subrect(NVSDK_NGX_Parameter *p, const char *key, uint32_t w, uint32_t h) {
    char n[128];
    std::snprintf(n, sizeof(n), "%s.Subrect.Base.X", key), p->Set(n, 0u);
    std::snprintf(n, sizeof(n), "%s.Subrect.Base.Y", key), p->Set(n, 0u);
    std::snprintf(n, sizeof(n), "%s.Subrect.Width", key), p->Set(n, w);
    std::snprintf(n, sizeof(n), "%s.Subrect.Height", key), p->Set(n, h);
}

ID3D12Resource *native(Falcor::Texture *t) { return t ? t->getNativeHandle().as<ID3D12Resource *>() : nullptr; }

// Bring NGX up for Frame Warp. Streamline and Ray Reconstruction (dlss.h) have already initialised NGX on this
// device; this is one more user of it, as the add-on is in Cyberpunk (same call, same sample id -- the one the 4070
// accepted, 2026-12-16), and it is never shut down from here. The DLL is looked for beside v1.exe: framewarp.h.
bool init(const Falcor::ref<Falcor::Device> &device) {
    g.tried = true;
    if (device->getType() != Falcor::Device::Type::D3D12) {
        say("framewarp: not a D3D12 device -- off");
        return false;
    }
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const std::wstring dir = std::filesystem::path(exe).parent_path().wstring();
    if (!std::filesystem::is_regular_file(std::filesystem::path(dir) / L"nvngx_latewarp.dll")) {
        say("framewarp: no nvngx_latewarp.dll beside v1.exe -- off (copy it there for the test; framewarp.h)");
        return false;
    }
    std::wstring logDir = std::filesystem::temp_directory_path().wstring() + L"voxelbit-framewarp";
    std::error_code ec;
    std::filesystem::create_directories(logDir, ec);

    ID3D12Device *d3d = device->getNativeHandle().as<ID3D12Device *>();
    const wchar_t *paths[] = {dir.c_str()};
    NVSDK_NGX_FeatureCommonInfo common{};
    common.PathListInfo.Path = const_cast<wchar_t **>(&paths[0]);
    common.PathListInfo.Length = 1;
    common.LoggingInfo.MinimumLoggingLevel = NVSDK_NGX_LOGGING_LEVEL_ON;
    const NVSDK_NGX_Result r = NVSDK_NGX_D3D12_Init(kSampleAppId, logDir.c_str(), d3d, &common, NVSDK_NGX_Version_API);
    if (!ok(r, "NGX init (second user, sample app id)")) return false;
    if (!ok(NVSDK_NGX_D3D12_AllocateParameters(&g.params), "allocate parameters")) return false;
    std::printf("framewarp: NGX up for Frame Warp (nvngx_latewarp.dll from %ls; NGX log in %ls)\n", dir.c_str(),
                logDir.c_str());
    std::fflush(stdout);
    g.ready = true;
    return true;
}

void release(Falcor::RenderContext *ctx) {
    if (!g.feature) return;
    ctx->submit(true);  // the feature's allocations may still be in use by the last frames
    NVSDK_NGX_D3D12_ReleaseFeature(g.feature);
    g.feature = nullptr;
}

}  // namespace

Falcor::Texture *framewarpApply(Falcor::RenderContext *ctx, const Falcor::ref<Falcor::Device> &device,
                                Falcor::Texture *color, uint32_t displayW, uint32_t displayH,
                                Falcor::Texture *depth, uint32_t depthW, uint32_t depthH,
                                const FwCam &rendered, const FwCam &target) {
    if (g.failed || !color || !depth || !displayW || !displayH || !depthW || !depthH) return nullptr;
    if (!g.tried && !init(device)) g.failed = true;
    if (!g.ready) return nullptr;

    ID3D12GraphicsCommandList *cmd =
        ctx->getLowLevelData()->getCommandBufferNativeHandle().as<ID3D12GraphicsCommandList *>();

    // THE FEATURE AND ITS OUTPUT, at the display size; rebuilt only when that changes.
    if (!g.feature || g.w != displayW || g.h != displayH) {
        release(ctx);
        g.out = device->createTexture2D(displayW, displayH, Falcor::ResourceFormat::RGBA16Float, 1, 1, nullptr,
                                        Falcor::ResourceBindFlags::ShaderResource |
                                            Falcor::ResourceBindFlags::UnorderedAccess);
        g.out->setName("v2::framewarp");
        g.params->Set("Latewarp.Output.Width", displayW);
        g.params->Set("Latewarp.Output.Height", displayH);
        // THE ANSWER THIS TEST EXISTS FOR: does the driver build NVIDIA's warp on this card.
        if (!ok(NVSDK_NGX_D3D12_CreateFeature(cmd, kLatewarp, g.params, &g.feature), "create feature (NGX 15)")) {
            g.feature = nullptr;
            g.failed = true;  // a refusal does not change by asking again
            ctx->submit(false);
            return nullptr;
        }
        ctx->submit(false);  // NGX bound its own heaps on that list
        g.w = displayW, g.h = displayH;
        std::printf("framewarp: NVIDIA's Frame Warp created at %ux%u -- this card runs it\n", displayW, displayH);
        std::fflush(stdout);
    }

    ctx->resourceBarrier(color, Falcor::Resource::State::NonPixelShader);
    ctx->resourceBarrier(depth, Falcor::Resource::State::NonPixelShader);
    ctx->resourceBarrier(g.out.get(), Falcor::Resource::State::UnorderedAccess);
    ctx->submit(false);
    cmd = ctx->getLowLevelData()->getCommandBufferNativeHandle().as<ID3D12GraphicsCommandList *>();

    NVSDK_NGX_Parameter *p = g.params;
    p->Set("Latewarp.Backbuffer", static_cast<ID3D12Resource *>(nullptr));  // no separate UI: the HUD goes on after
    p->Set("Latewarp.HudlessColor", native(color));
    p->Set("Latewarp.UIColorAlpha", static_cast<ID3D12Resource *>(nullptr));
    p->Set("Depth", native(depth));
    p->Set("MotionVectors", static_cast<ID3D12Resource *>(nullptr));
    p->Set("Latewarp.NoWarpMask", static_cast<ID3D12Resource *>(nullptr));
    p->Set("Output", native(g.out.get()));
    subrect(p, "Latewarp.HudlessColor", displayW, displayH);
    subrect(p, "Latewarp.Depth", depthW, depthH);
    subrect(p, "Latewarp.Output", displayW, displayH);
    subrect(p, "Latewarp.Backbuffer", displayW, displayH);
    subrect(p, "Latewarp.UIColorAlpha", displayW, displayH);
    subrect(p, "Latewarp.NoWarpMask", 0, 0);

    // The runtime copies 64 bytes from each pointer during the evaluate call.
    p->Set("Latewarp.MatrixBuffer", static_cast<void *>(nullptr));
    viewMatrix(target, g.mats[0]);
    projMatrix(target, g.mats[1]);
    viewMatrix(rendered, g.mats[2]);
    projMatrix(rendered, g.mats[3]);
    p->Set("Latewarp.WorldToViewMatrix", static_cast<void *>(g.mats[0]));
    p->Set("Latewarp.ViewToClipMatrix", static_cast<void *>(g.mats[1]));
    p->Set("Latewarp.PrevRenderedWorldToViewMatrix", static_cast<void *>(g.mats[2]));
    p->Set("Latewarp.PrevRenderedViewToClipMatrix", static_cast<void *>(g.mats[3]));

    p->Set("Latewarp.DepthInverted", 0u);  // ndcDepth: 0 near, 1 far
    p->Set("Latewarp.EvalFlags", 0u);
    p->Set("Latewarp.UsePremultiplyUIAlpha", 0u);
    p->Set("Latewarp.IsRenderedFrame", 0u);
    p->Set("Latewarp.FrameID", ++g.frameId);

    if (!ok(NVSDK_NGX_D3D12_EvaluateFeature(cmd, g.feature, p, nullptr), "evaluate")) {
        g.failed = true;
        ctx->submit(false);
        return nullptr;
    }
    ctx->submit(false);  // NGX's pipeline and heaps, kept away from Falcor's next pass
    if (++g.evals == 1 || g.evals % 600 == 0) {
        std::printf("framewarp: warped %u frame(s)\n", g.evals);
        std::fflush(stdout);
    }
    return g.out.get();
}

#endif  // V2_HAS_DLSS

}  // namespace v2
