// ---------------------------------------------------------------------------------------------------------------------
// ripplesim.h -- THE POND'S OWN RIPPLES: Crest's dynamic waves (wave-harmonic/crest, MIT -- its "dynamic waves" sim, the
// damped 2D wave equation in a window round the camera, added to the FFT surface) on our smooth water.
//
// (user 2026-11-28: "find me another high quality water library ... We're going for realism" -> Crest -> "go ahead on its
// own water.bat file. simulate a pond".) shaders/RippleSim.cs.slang has the method; TraceGround.slang's rippleEta reads
// the result (gRipple, gClip42) into the smooth water's height and normal -- outside the depth's shoaling, as the surf and
// the wake are, so a ring runs right up to the bank.
//
// ON ONLY WHEN ASKED (V2_RIPPLES=1 -- water.bat): elsewhere nothing is made and gClip42.w stays 0.
//
// THE WINDOW: kN x kN cells of kCell (51.2 m of 10 cm) round the player, toroidal (see the shader) -- it follows in whole
// cells, nothing copied. Fixed steps of kStepS (120 Hz: c dt / dx = 0.05, well inside the wave equation's limit).
// THE PUSHES (push): queued during the frame, all handed to the frame's first step.
// ---------------------------------------------------------------------------------------------------------------------
#pragma once

#include "Core/API/Device.h"
#include "Core/API/RenderContext.h"
#include "Core/API/Sampler.h"
#include "Core/API/Texture.h"
#include "Core/Pass/ComputePass.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace v2 {

class RippleSim {
  public:
    static constexpr uint32_t kN = 512;
    static constexpr float kCell = 0.1f;          // the game's voxel
    static constexpr float kStepS = 1.0f / 120.0f;
    static constexpr int kMaxDrops = 16;

    bool init(const Falcor::ref<Falcor::Device> &device) {
        device_ = device;
        using Falcor::ResourceBindFlags;
        const ResourceBindFlags rw = ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess;
        // V2_RIPPLE_SPEED (m/s) / V2_RIPPLE_TAU (s, how long a ring lives) -- tuning
        if (const char *e = std::getenv("V2_RIPPLE_SPEED")) speed_ = std::clamp(float(std::atof(e)), 0.05f, 3.0f);
        if (const char *e = std::getenv("V2_RIPPLE_TAU")) tau_ = std::clamp(float(std::atof(e)), 0.2f, 60.0f);
        const std::vector<float> zero(size_t(kN) * kN * 2, 0.0f);
        for (auto &t : st_) t = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::RG32Float, 1, 1, zero.data(), rw);
        const std::vector<uint16_t> zh(size_t(kN) * kN * 4, 0);
        res_ = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::RGBA16Float, 1, 1, zh.data(), rw);
        res_->setName("v2::ripples");
        try {
            const char *f = "v1/shaders/RippleSim.cs.slang";
            step_ = Falcor::ComputePass::create(device_, f, "rippleStep");
            resolve_ = Falcor::ComputePass::create(device_, f, "rippleResolve");
        } catch (const std::exception &ex) {
            status_ = std::string("ripple shader did not compile: ") + ex.what();
            return false;
        }
        ready_ = true;
        status_ = "512 x 512 cells of 10 cm (51 m) round the player, c " + std::to_string(speed_).substr(0, 4) + " m/s";
        return true;
    }

    bool available() const { return ready_; }
    const std::string &status() const { return status_; }
    const Falcor::ref<Falcor::Texture> &result() const { return res_; }

    // a push at world (x, z): radius (m), the height it adds (m; negative pushes down)
    void push(float wx, float wz, float radius, float height) {
        if (drops_.size() >= size_t(kMaxDrops)) return;
        drops_.push_back({wx, wz, radius, height});
    }

    // the step(s) for this frame, the window centred on world (cx, cz)
    void update(Falcor::RenderContext *ctx, float dt, double cx, double cz) {
        if (!ready_ || !ctx) return;
        const int c0x = int(std::floor(cx / kCell)) - int(kN / 2), c0z = int(std::floor(cz / kCell)) - int(kN / 2);
        if (!started_) prevX_ = c0x, prevZ_ = c0z, started_ = true;
        acc_ += std::clamp(dt, 0.0f, 0.1f);
        int steps = 0;
        const float damp = std::exp(-kStepS / tau_);
        while (acc_ >= kStepS && steps < 6) {
            acc_ -= kStepS;
            auto var = step_->getRootVar();
            auto cb = var["RippleCB"];
            cb["gC0"] = Falcor::int2(c0x, c0z);
            cb["gC0Prev"] = Falcor::int2(prevX_, prevZ_);
            cb["gDt"] = kStepS;
            cb["gSpeed2"] = speed_ * speed_;
            cb["gDamp"] = damp;
            cb["gCell"] = kCell;
            cb["gN"] = kN;
            const uint32_t nd = steps == 0 ? uint32_t(drops_.size()) : 0u;
            cb["gDrops"] = nd;
            cb["gSponge"] = 24u;
            for (uint32_t k = 0; k < nd; ++k) cb["gDrop"][k] = drops_[k];
            var["gRipIn"] = st_[cur_];
            var["gRipOut"] = st_[cur_ ^ 1];
            step_->execute(ctx, kN, kN, 1);
            ctx->uavBarrier(st_[cur_ ^ 1].get());
            cur_ ^= 1;
            prevX_ = c0x, prevZ_ = c0z;
            ++steps;
        }
        if (steps > 0) drops_.clear();
        if (acc_ > kStepS) acc_ = kStepS;   // (a long frame drops the rest -- the rings slow, never explode)
        auto var = resolve_->getRootVar();
        auto cb = var["RippleCB"];
        cb["gC0"] = Falcor::int2(c0x, c0z);
        cb["gC0Prev"] = Falcor::int2(prevX_, prevZ_);
        cb["gCell"] = kCell;
        cb["gN"] = kN;
        var["gRipIn"] = st_[cur_];
        var["gRipRes"] = res_;
        resolve_->execute(ctx, kN, kN, 1);
        ctx->uavBarrier(res_.get());
        winX_ = double(c0x) * kCell, winZ_ = double(c0z) * kCell;
    }

    // the shader's gClip42 in the LOCAL frame (originX/Z: the clip ground's world origin): xy the window's corner, z the cell,
    // w the cells a side
    Falcor::float4 params(double originX, double originZ) const {
        if (!ready_ || !started_) return Falcor::float4(0.0f);
        return Falcor::float4(float(winX_ - originX), float(winZ_ - originZ), kCell, float(kN));
    }
    // the world corner's cell index mod N is the texture's u 0 -- the shader needs the WORLD corner for its wrap: given apart
    Falcor::float2 worldCorner() const { return Falcor::float2(float(winX_), float(winZ_)); }

  private:
    Falcor::ref<Falcor::Device> device_;
    Falcor::ref<Falcor::ComputePass> step_, resolve_;
    Falcor::ref<Falcor::Texture> st_[2], res_;
    std::vector<Falcor::float4> drops_;
    float speed_ = 0.6f, tau_ = 6.0f, acc_ = 0.0f;
    int cur_ = 0, prevX_ = 0, prevZ_ = 0;
    bool started_ = false, ready_ = false;
    double winX_ = 0.0, winZ_ = 0.0;
    std::string status_ = "off";
};

}  // namespace v2
