// ---------------------------------------------------------------------------
// dlssg_linux.h -- DLSS Frame Generation on Linux, straight through NGX (the native port, 2026-11-04).
//
// WHY NOT STREAMLINE: Streamline ships for Windows only (x64, ARM64, ARM64EC -- no Linux build), but the DLSS SDK
// carries libnvidia-ngx-dlssg.so and its Vulkan helpers (NGX_VK_CREATE_DLSSG / NGX_VK_EVALUATE_DLSSG), and its
// "DLSS-FG Programming Guide" is the contract followed here. This is a `Streamline` with the same interface as
// render/streamline.h's, so the game drives it exactly as it drives Streamline on Windows.
//
// WHAT STREAMLINE DID THAT THIS HAS TO DO ITSELF (the guide, section 7): NGX makes the in-between frame; the app
// presents it, and then the real one. Falcor's SampleApp now calls ForestApp::onBeforePresent with the finished
// frame (fork patch 21) and offers presentExtra(); presentGenerated() below evaluates once per generated frame and
// presents each, and SampleApp's own present shows the real frame after them.
//
// THE PACING IS THE DISPLAY'S. The guide wants the real frame presented later, evenly spaced, "typically ...
// asynchronously from the main render thread". Falcor records and submits on one thread and Vulkan forbids a
// queue being used from two at once, so instead the swapchain goes to FIFO (vsync) while frame generation runs:
// back-to-back presents are each shown for one refresh, evenly, by the display itself. The cost is the cap at the
// refresh rate (120 on this machine's monitor) -- uncapped frame generation needs a present thread Falcor cannot
// give. Turned back to what it was when frame generation goes off.
//
// THE INPUTS, as Streamline was given them on Windows: depth (hardware 0 near .. 1 far) and motion vectors in
// render pixels, at render size; the camera as the same matrices (setFrameConstants is the Windows maths verbatim:
// row vectors, post-multiplied, NGX's convention too). No HUD-less colour -- dropped on Windows for a measured
// reason (see tagResources in streamline.h), dropped here for the same.
//
// THE NGX SESSION IS DLSS's: render/dlss.h initialises NGX on this device for Ray Reconstruction, and this asks the
// same session for its capability parameters -- lazily, the first time anything is asked, because init() here
// runs before Dlss::init does (app_load.cpp). Without Ray Reconstruction there is no frame generation either.
// ---------------------------------------------------------------------------
#pragma once

#include "Core/API/Device.h"
#include "Core/API/NativeFormats.h"
#include "Core/API/NativeHandleTraits.h"
#include "Core/API/RenderContext.h"
#include "Core/API/Texture.h"

#include <vulkan/vulkan.h>
#include <nvsdk_ngx.h>
#include <nvsdk_ngx_defs_dlssg.h>
#include <nvsdk_ngx_helpers.h>
#include <nvsdk_ngx_helpers_vk.h>
#include <nvsdk_ngx_helpers_dlssg_vk.h>
#include <nvsdk_ngx_params_dlssg.h>
#include <nvsdk_ngx_vk.h>

#include <algorithm>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>

namespace v2 {

class Streamline {
  public:
    // ---- the interface render/streamline.h's classes share --------------------------------------------------------
    Streamline() = default;
    // the feature goes before NGX does: Dlss's destructor shuts NGX down, and sl_ is declared after dlss_ in
    // ForestApp, so this runs first (found by the first combined test: a crash in NVSDK_NGX_VULKAN_Shutdown1 with
    // the frame-generation feature still alive)
    ~Streamline() { shutdown(); }
    Streamline(const Streamline &) = delete;
    Streamline &operator=(const Streamline &) = delete;
    static bool preInit(const std::filesystem::path &, bool = false) { return false; }
    static const std::string &preInitStatus() { return s_pre; }
    bool init(const Falcor::ref<Falcor::Device> &device) {
        device_ = device;
        if (!device_ || device_->getType() != Falcor::Device::Type::Vulkan) {
            status_ = "not a Vulkan device";
            return false;
        }
        status_ = "NGX direct (Linux) -- waiting for DLSS to bring NGX up";
        return true;   // ("up": the summary line asks the feature questions below, which connect lazily)
    }
    bool available() const { return device_ != nullptr; }
    bool hasSuperResolution() const { return false; }
    bool hasRayReconstruction() const { return false; }
    bool hasFrameGeneration() const { return connect() && hasFG_; }
    static bool swapchainIsProxied() { return false; }
    bool hasReflex() const { return false; }
    float latencyMs() const { return -1.0f; }
    bool reflexLowLatency() const { return false; }
    void setReflexLowLatency(bool) {}
    // THE FRAME CAP, ON LINUX (2026-11-04): it was empty -- "frames SHOWN a second" (Options::fpsCap, Reflex's meaning on
    // Windows) did nothing here, so --background's 60 and the headless feed's pace were never applied. Now the frame
    // start (markSimulationStart) sleeps to a deadline: one shown frame's period times the frames this one is shown as
    // (the real one plus what frame generation presented last frame), so the cap counts SHOWN frames as Reflex does.
    void setFrameLimitUs(uint32_t us) { limitUs_ = us; }
    const std::string &status() const { return status_; }
    const std::string &featureReport() const {
        connect();
        report_ = "  fg       NGX DLSS-G (Linux, no Streamline): ";
        report_ += hasFG_ ? "available, up to " + std::to_string(maxGen_ + 1) + "x" : status_;
        report_ += "\n";
        return report_;
    }
    bool setFrameGeneration(FrameGen f, Falcor::uint2 renderSize, Falcor::uint2 outputSize) {
        if (!connect() || !hasFG_) return false;
        fg_ = f;
        renderSize_ = renderSize, outputSize_ = outputSize;
        return true;
    }
    FrameGen frameGeneration() const { return fg_; }
    void newFrame() {}
    void markSimulationStart() { pace(); }
    void markSimulationEnd() {}
    void markRenderSubmitStart() {}
    void markRenderSubmitEnd() {}
    void markPresentStart() {}
    void markPresentEnd() {}
    void pollFrameGenState() {}
    std::string frameGenStatus() const {
        if (!hasFG_) return status_;
        if (fg_ == FrameGen::Off) return "off";
        if (!lastError_.empty()) return lastError_;
        return "ok, presenting " + std::to_string(presented_) + " of a possible " + std::to_string(maxGen_ + 1) +
               " (NGX direct, vsync-paced)";
    }
    static std::string moduleReport() { return "  (no Streamline on Linux -- NGX DLSS-G direct)\n"; }

    // the Windows maths, verbatim (render/streamline.h setFrameConstants): world -> view -> clip, row vectors
    bool setFrameConstants(const float *pos, const float *right, const float *up, const float *fwd, float halfW,
                           float halfH, float jitterX, float jitterY, bool reset) {
        const float n = kNear, f = kFar, A = f / (f - n), B = -n * f / (f - n);
        M V{}, invV{}, P{}, invP{};
        V.set(0, right[0], up[0], fwd[0], 0.0f);
        V.set(1, right[1], up[1], fwd[1], 0.0f);
        V.set(2, right[2], up[2], fwd[2], 0.0f);
        V.set(3, -dot3(pos, right), -dot3(pos, up), -dot3(pos, fwd), 1.0f);
        invV.set(0, right[0], right[1], right[2], 0.0f);
        invV.set(1, up[0], up[1], up[2], 0.0f);
        invV.set(2, fwd[0], fwd[1], fwd[2], 0.0f);
        invV.set(3, pos[0], pos[1], pos[2], 1.0f);
        P.set(0, 1.0f / halfW, 0.0f, 0.0f, 0.0f);
        P.set(1, 0.0f, 1.0f / halfH, 0.0f, 0.0f);
        P.set(2, 0.0f, 0.0f, A, 1.0f);
        P.set(3, 0.0f, 0.0f, B, 0.0f);
        invP.set(0, halfW, 0.0f, 0.0f, 0.0f);
        invP.set(1, 0.0f, halfH, 0.0f, 0.0f);
        invP.set(2, 0.0f, 0.0f, 0.0f, 1.0f / B);
        invP.set(3, 0.0f, 0.0f, 1.0f, -A / B);
        NVSDK_NGX_DLSSG_Opt_Eval_Params &c = opt_;
        c = NVSDK_NGX_DLSSG_Opt_Eval_Params{};
        P.to(c.cameraViewToClip);
        invP.to(c.clipToCameraView);
        M::identity().to(c.clipToLensClip);
        if (havePrev_) {
            mul(mul(invP, invV), mul(prevV_, prevP_)).to(c.clipToPrevClip);
            mul(mul(invPrevP_, invPrevV_), mul(V, P)).to(c.prevClipToClip);
        } else {
            M::identity().to(c.clipToPrevClip);
            M::identity().to(c.prevClipToClip);
        }
        c.jitterOffset[0] = jitterX, c.jitterOffset[1] = jitterY;
        c.mvecScale[0] = mvecScale_[0], c.mvecScale[1] = mvecScale_[1];
        for (int k = 0; k < 3; ++k)
            c.cameraPos[k] = pos[k], c.cameraUp[k] = up[k], c.cameraRight[k] = right[k], c.cameraFwd[k] = fwd[k];
        c.cameraNear = n, c.cameraFar = f;
        c.cameraFOV = 2.0f * std::atan(halfH);
        c.cameraAspectRatio = halfW / halfH;
        c.depthInverted = false;          // ndcDepth: 0 near, 1 far
        c.cameraMotionIncluded = true;    // the vectors are this frame's hit through last frame's camera
        c.reset = reset;
        constantsReady_ = true;
        prevV_ = V, prevP_ = P, invPrevV_ = invV, invPrevP_ = invP;
        havePrev_ = true;
        return true;
    }
    bool tagResources(Falcor::RenderContext *, Falcor::Texture *, Falcor::Texture *depth, Falcor::Texture *mvec,
                      Falcor::uint2 renderDim, Falcor::uint2, Falcor::uint2 activeDim = {0, 0}) {
        if (!depth || !mvec) return false;
        if (activeDim.x == 0 || activeDim.y == 0) activeDim = renderDim;
        depth_ = depth, mvec_ = mvec;
        mvecScale_[0] = 1.0f / float(activeDim.x);   // render pixels -> NGX's normalised [-1, 1]
        mvecScale_[1] = 1.0f / float(activeDim.y);
        activeDim_ = activeDim;
        return true;
    }
    int framesPresented() const { return fg_ == FrameGen::Off || !hasFG_ ? 1 : presented_; }
    int maxGeneratedFrames() const { return connect() ? maxGen_ : 0; }
    void shutdown() {
        if (handle_) NVSDK_NGX_VULKAN_ReleaseFeature(handle_), handle_ = nullptr;
        params_ = nullptr;   // (DLSS's session owns the capability map)
    }

    // ---- what Streamline did inside the swapchain, done here (ForestApp::onBeforePresent calls it) ---------------
    // `present` is SampleApp::presentExtra; `vsync` is SampleApp::setSwapchainVsync (see the pacing note above)
    void presentGenerated(Falcor::RenderContext *ctx, const Falcor::ref<Falcor::Texture> &finalColor,
                          const std::function<bool(const Falcor::Texture *)> &present,
                          const std::function<void(bool)> &vsync, const std::function<bool()> &vsyncNow,
                          bool visible) {
        // NOWHERE TO PRESENT, NOTHING TO GENERATE (found by the first combined test: a --background run's minimised
        // window cannot take a new swapchain, and the vsync switch threw on frame 1). Hidden, minimised or occluded:
        // frame generation stands aside, vsync is left as it is, and the next visible frame starts it again (reset).
        const bool want = visible && !failed_ && hasFG_ && fg_ != FrameGen::Off && finalColor && depth_ && mvec_ &&
                          constantsReady_;
        if (want != pacing_) {   // vsync on for the pacing, and back as it was
            if (want) vsyncWas_ = vsyncNow(), vsync(true);
            else vsync(vsyncWas_);
            pacing_ = want;
            needReset_ = true;
        }
        presented_ = 1;
        if (!want) return;
        // A FAILURE HERE TURNS FRAME GENERATION OFF, IT DOES NOT END THE GAME: this runs inside Falcor's renderFrame,
        // where an exception is fatal (see ensureFeature's note for the one that was). The real frame is still
        // presented by renderFrame either way; vsync goes back as it was on the next call (want is false then).
        try {
            generate(ctx, finalColor, present);
        } catch (const std::exception &e) {
            failed_ = true;
            lastError_ = std::string("off after an error: ") + e.what();
            std::printf("  fg       frame generation OFF for this session: %s\n", e.what());
            std::fflush(stdout);
        }
    }

  private:
    void pace() {
        using Clock = std::chrono::steady_clock;
        if (!limitUs_) {
            next_ = Clock::time_point{};
            return;
        }
        const auto period = std::chrono::microseconds(uint64_t(limitUs_) * uint64_t(std::max(1, presented_)));
        const auto now = Clock::now();
        // (the first frame, or a hitch longer than a few periods: start the count again from now, no catch-up burst)
        if (next_ == Clock::time_point{} || now - next_ > 4 * period) next_ = now;
        if (next_ > now) std::this_thread::sleep_until(next_);
        next_ += period;
    }
    void generate(Falcor::RenderContext *ctx, const Falcor::ref<Falcor::Texture> &finalColor,
                  const std::function<bool(const Falcor::Texture *)> &present) {
        const int extra = std::clamp(frameGenExtraFrames(fg_), 1, std::max(1, maxGen_));
        if (!ensureFeature(ctx, finalColor.get())) {
            failed_ = true;   // (not every frame: a failed create costs a full GPU wait each time)
            std::printf("  fg       frame generation OFF for this session: %s\n", lastError_.c_str());
            std::fflush(stdout);
            return;
        }
        ctx->copyResource(backLin_.get(), finalColor.get());   // (bit for bit -- see ensureFeature)
        ctx->resourceBarrier(backLin_.get(), Falcor::Resource::State::ShaderResource);
        ctx->resourceBarrier(depth_, Falcor::Resource::State::ShaderResource);
        ctx->resourceBarrier(mvec_, Falcor::Resource::State::ShaderResource);
        NVSDK_NGX_Resource_VK back = vkResource(backLin_.get(), false), depth = vkResource(depth_, false),
                              mvec = vkResource(mvec_, false);
        NVSDK_NGX_DLSSG_Opt_Eval_Params o = opt_;
        o.reset = o.reset || needReset_;
        o.multiFrameCount = unsigned(extra);
        for (int i = 1; i <= extra; ++i) {
            ctx->resourceBarrier(interp_.get(), Falcor::Resource::State::UnorderedAccess);
            ctx->submit(false);
            NVSDK_NGX_Resource_VK out = vkResource(interp_.get(), true);
            NVSDK_NGX_VK_DLSSG_Eval_Params ep = {};
            ep.pBackbuffer = &back;
            ep.pDepth = &depth;
            ep.pMVecs = &mvec;
            ep.pOutputInterpFrame = &out;
            o.multiFrameIndex = unsigned(i);
            const NVSDK_NGX_Result r = NGX_VK_EVALUATE_DLSSG(
                ctx->getLowLevelData()->getCommandBufferNativeHandle().as<VkCommandBuffer>(), handle_, params_, &ep, &o);
            ctx->submit(false);   // (NGX's own bindings, kept off Falcor's next pass)
            if (NVSDK_NGX_FAILED(r)) {
                lastError_ = "evaluate failed (" + result(r) + ")";
                static bool said = false;   // (once: it would fail every frame the same way)
                if (!said) said = true, std::printf("  fg       %s at %d of %d generated\n", lastError_.c_str(), i, extra), std::fflush(stdout);
                return;
            }
            ctx->resourceBarrier(interp_.get(), Falcor::Resource::State::CopySource);
            if (present(interp_.get())) ++presented_;
        }
        needReset_ = false;
        lastError_.clear();
        if (!announced_ && presented_ > 1) {   // (once: the proof a run really generated, for logs and tests)
            announced_ = true;
            std::printf("  fg       generating: %d frames presented for each one rendered\n", presented_);
            std::fflush(stdout);
        }
    }

    struct M {
        float m[4][4] = {};
        void set(int r, float a, float b, float c, float d) { m[r][0] = a, m[r][1] = b, m[r][2] = c, m[r][3] = d; }
        void to(float out[4][4]) const { std::memcpy(out, m, sizeof m); }
        static M identity() {
            M i;
            for (int k = 0; k < 4; ++k) i.m[k][k] = 1.0f;
            return i;
        }
    };
    static M mul(const M &a, const M &b) {
        M r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                for (int k = 0; k < 4; ++k) r.m[i][j] += a.m[i][k] * b.m[k][j];
        return r;
    }
    static float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    static std::string result(NVSDK_NGX_Result r) {
        char b[32];
        std::snprintf(b, sizeof b, "0x%08x", unsigned(r));
        return b;
    }
    static NVSDK_NGX_Resource_VK vkResource(Falcor::Texture *t, bool uav) {   // (as render/dlss.h's)
        const VkImageView view = uav ? t->getUAV()->getNativeHandle().as<VkImageView>()
                                     : t->getSRV(0, 1)->getNativeHandle().as<VkImageView>();
        VkImageSubresourceRange range = {};
        range.aspectMask = Falcor::isDepthFormat(t->getFormat()) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        range.levelCount = 1;
        range.layerCount = 1;
        return NVSDK_NGX_Create_ImageView_Resource_VK(view, t->getNativeHandle().as<VkImage>(), range,
                                                      Falcor::getVulkanFormat(t->getFormat()), t->getWidth(),
                                                      t->getHeight(), uav);
    }
    // DLSS's NGX session, asked once it exists: is frame generation here, and how many frames between two
    bool connect() const {
        if (params_) return true;
        if (!device_) return false;
        NVSDK_NGX_Parameter *p = nullptr;
        if (NVSDK_NGX_FAILED(NVSDK_NGX_VULKAN_GetCapabilityParameters(&p)) || !p) {
            status_ = "NGX is not up (frame generation rides Ray Reconstruction's NGX session)";
            return false;
        }
        params_ = p;
        int avail = 0;
        NVSDK_NGX_Parameter_GetI(p, NVSDK_NGX_Parameter_FrameGeneration_Available, &avail);
        unsigned int maxCount = 0;
        const NVSDK_NGX_Result mr = NVSDK_NGX_Parameter_GetUI(p, NVSDK_NGX_DLSSG_Parameter_MultiFrameCountMax, &maxCount);
        std::printf("  fg       NGX says MultiFrameCountMax %u (%s)\n", maxCount, NVSDK_NGX_FAILED(mr) ? "query failed" : "ok");
        if (NVSDK_NGX_FAILED(mr)) maxCount = 1;
        hasFG_ = avail != 0;
        maxGen_ = int(std::max(1u, maxCount));
        if (const char *e = std::getenv("V2_FG_MAXGEN")) maxGen_ = std::clamp(std::atoi(e), 1, 5);   // (a PROBE: past what NGX says)
        if (!hasFG_) {
            int why = 0;
            NVSDK_NGX_Parameter_GetI(p, NVSDK_NGX_Parameter_FrameGeneration_FeatureInitResult, &why);
            status_ = "DLSS-G not available on this GPU / driver (init result " + std::to_string(why) + ")";
        } else {
            status_ = "NGX DLSS-G ready";
        }
        return true;
    }
    // the feature at the back buffer's size and format and the render size; made again when either changes
    //
    // THE SAME BYTES, NOT THE sRGB FORMAT (2026-11-04, the user's first windowed launch crashed here): the frame is
    // BGRA8UnormSrgb, and Vulkan has no storage images in sRGB formats -- creating the interpolated frame in it threw
    // ("requested bind-flags are not supported ... UnorderedAccess"), from inside renderFrame, and the process died
    // (heap corruption on the way out, then an 11 GB core dump that froze the desktop). --background runs never
    // got here: frame generation only runs on a visible window. So NGX works in the linear twin (BGRA8Unorm),
    // which has the same 4 bytes per texel: the frame is COPIED into `backLin_` (vkCmdCopyImage copies bits
    // between size-compatible formats, no conversion) and the interpolated frame comes out in it, so input and
    // output are encoded alike and the extra present copies it to the swapchain bit for bit.
    bool ensureFeature(Falcor::RenderContext *ctx, Falcor::Texture *back) {
        const unsigned w = back->getWidth(), h = back->getHeight();
        const Falcor::ResourceFormat lin = Falcor::srgbToLinearFormat(back->getFormat());
        const auto need = Falcor::ResourceBindFlags::UnorderedAccess | Falcor::ResourceBindFlags::ShaderResource;
        if ((device_->getFormatBindFlags(lin) & need) != need) {
            lastError_ = std::string("no storage images in the frame's format (") + Falcor::to_string(lin) + ")";
            return false;
        }
        const unsigned fmt = unsigned(Falcor::getVulkanFormat(lin));
        const unsigned rw = renderSize_.x ? renderSize_.x : activeDim_.x, rh = renderSize_.y ? renderSize_.y : activeDim_.y;
        if (handle_ && w == fw_ && h == fh_ && fmt == ffmt_ && rw == frw_ && rh == frh_) return true;
        ctx->submit(true);   // (the old feature may still be read by frames in flight)
        if (handle_) NVSDK_NGX_VULKAN_ReleaseFeature(handle_), handle_ = nullptr;
        NVSDK_NGX_DLSSG_Create_Params cp = {};
        cp.Width = w, cp.Height = h, cp.NativeBackbufferFormat = fmt;
        cp.RenderWidth = rw, cp.RenderHeight = rh;
        cp.DynamicResolutionScaling = true;   // (the tracer's active rectangle moves with dynamic resolution)
        const NVSDK_NGX_Result r = NGX_VK_CREATE_DLSSG(
            ctx->getLowLevelData()->getCommandBufferNativeHandle().as<VkCommandBuffer>(), 1, 1, &handle_, params_, &cp);
        ctx->submit(true);
        if (NVSDK_NGX_FAILED(r) || !handle_) {
            handle_ = nullptr;
            lastError_ = "feature creation failed (" + result(r) + ") -- __NGX_LOG_LEVEL=2 says why";
            return false;
        }
        interp_ = device_->createTexture2D(w, h, lin, 1, 1, nullptr, need);
        interp_->setName("v2::dlssg::interp");
        backLin_ = device_->createTexture2D(w, h, lin, 1, 1, nullptr, Falcor::ResourceBindFlags::ShaderResource);
        backLin_->setName("v2::dlssg::frame");
        fw_ = w, fh_ = h, ffmt_ = fmt, frw_ = rw, frh_ = rh;
        needReset_ = true;
        std::printf("  fg       NGX DLSS-G feature %ux%u (render %ux%u), up to %dx\n", w, h, rw, rh, maxGen_ + 1);
        std::fflush(stdout);
        return true;
    }

    static constexpr float kNear = 0.05f, kFar = 8000.0f;   // (streamline.h's -- the tracer's ndcDepth)
    static inline std::string s_pre = "no Streamline on Linux -- NGX DLSS-G direct";
    Falcor::ref<Falcor::Device> device_;
    mutable NVSDK_NGX_Parameter *params_ = nullptr;
    mutable bool hasFG_ = false;
    mutable int maxGen_ = 0;
    mutable std::string status_ = "not initialised", report_;
    NVSDK_NGX_Handle *handle_ = nullptr;
    Falcor::ref<Falcor::Texture> interp_, backLin_;
    unsigned fw_ = 0, fh_ = 0, ffmt_ = 0, frw_ = 0, frh_ = 0;
    FrameGen fg_ = FrameGen::Off;
    Falcor::uint2 renderSize_{0, 0}, outputSize_{0, 0}, activeDim_{0, 0};
    Falcor::Texture *depth_ = nullptr, *mvec_ = nullptr;
    float mvecScale_[2] = {1.0f, 1.0f};
    NVSDK_NGX_DLSSG_Opt_Eval_Params opt_{};
    bool constantsReady_ = false, havePrev_ = false, needReset_ = true, pacing_ = false, vsyncWas_ = false,
         failed_ = false, announced_ = false;
    M prevV_{}, prevP_{}, invPrevV_{}, invPrevP_{};
    int presented_ = 1;
    uint32_t limitUs_ = 0;
    std::chrono::steady_clock::time_point next_{};
    std::string lastError_;
};

}  // namespace v2
