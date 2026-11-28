// ---------------------------------------------------------------------------
// wavelets.h -- WATER SURFACE WAVELETS, the interaction waves (user 2026-11-27: "lets attempt another water ... find
// another library thats open ... that simulates realistic water" -> "go ahead and implement water surface wavelets").
//
// WHAT IT IS. Jeschke, Skrivan et al., "Water Surface Wavelets" (SIGGRAPH 2018), after Tomas Skrivan's MIT-licensed C++
// (github.com/lecopivo/WaterSurfaceWavelets) -- ported to compute shaders (shaders/Wavelets.cs.slang, whose header has
// the method). A 256 m square of water round the camera carries an AMPLITUDE per 2 m cell per direction (16): waves the
// player and the boat make as they move through the water travel out at their group speed, REFLECT off the real shores
// and islands (the land's signed distance, sampled from the ground as the square moves), spread and die away.
//
// HOW IT IS DRAWN. Not a sea of its own: the wind's waves stay WaveWorks' (render/waveworks.h). Each frame this writes a
// 1024 x 1024 surface texture over its square -- height, slope, amplitude -- and TraceGround adds it to the smooth water
// where the march and the shading take the boat's wake (surfExtraHeight, gClip42 = the square's world corner, size,
// reach). OFF unless V2_WAVELETS=1 (since 2026-11-27 evening).
// ---------------------------------------------------------------------------
#pragma once

#include "Core/API/Device.h"
#include "Core/API/RenderContext.h"
#include "Core/Pass/ComputePass.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace v2 {

class Wavelets {
  public:
    static constexpr int kN = 128;            // cells a side
    static constexpr float kCell = 2.0f;      // metres a cell -> a 256 m square
    static constexpr int kNth = 16;           // directions
    static constexpr int kSurfRes = 1024;     // the surface texture -- 25 cm a texel
    static constexpr int kProfRes = 4096;
    static constexpr int kSamples = 32;       // directions summed per texel (2 a grid direction, the reference's 4)
    static constexpr float kLamMin = 0.5f, kLamMax = 4.0f;   // the band: ripples to a boat's wake
    static constexpr float kStep = 0.25f;     // the simulation's fixed step, s
    static constexpr float kDecayS = 25.0f;   // a wave's amplitude e-folds in this many seconds
    static constexpr float kRecentreM = 32.0f;

    struct Source { double x, z; float strength, radius; };   // world metres; amplitude a second; metres

    bool init(const Falcor::ref<Falcor::Device> &device) {
        device_ = device;
        // OFF BY DEFAULT (user 2026-11-27 evening: "just restore the water") -- V2_WAVELETS=1 starts them
        if (const char *e = std::getenv("V2_WAVELETS"); !e || std::atoi(e) == 0) {
            status_ = "off (V2_WAVELETS=1 to start them)";
            return false;
        }
        using Falcor::ResourceBindFlags;
        const ResourceBindFlags rw = ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess;
        std::vector<float> zero(size_t(kN) * kN * kNth, 0.0f);
        for (int i = 0; i < 2; ++i) {
            amp_[i] = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::R32Float, kNth, 1, zero.data(), rw);
            amp_[i]->setName(i ? "v2::waveletAmp1" : "v2::waveletAmp0");
        }
        sdfCpu_.assign(size_t(kN) * kN, 1.0e3f);
        sdf_ = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::R32Float, 1, 1, sdfCpu_.data(), ResourceBindFlags::ShaderResource);
        sdf_->setName("v2::waveletSdf");
        profile_ = device_->createTexture2D(kProfRes, 1, Falcor::ResourceFormat::RGBA32Float, 1, 1, nullptr, rw);
        profile_->setName("v2::waveletProfile");
        surf_ = device_->createTexture2D(kSurfRes, kSurfRes, Falcor::ResourceFormat::RGBA16Float, 1, 1, nullptr, rw);
        surf_->setName("v2::waveletSurface");
        try {
            const char *path = "v1/shaders/Wavelets.cs.slang";
            advect_ = Falcor::ComputePass::create(device_, path, "advect");
            relax_ = Falcor::ComputePass::create(device_, path, "relax");
            shift_ = Falcor::ComputePass::create(device_, path, "shift");
            prof_ = Falcor::ComputePass::create(device_, path, "profile");
            surface_ = Falcor::ComputePass::create(device_, path, "surface");
        } catch (const std::exception &ex) {
            status_ = std::string("wavelet shader did not compile: ") + ex.what();
            return false;
        }
        // the band's group speed: deep water's 0.5 sqrt(g / k), averaged over the band by its weight (its wavelength --
        // the profile's), as the reference's precomputeGroupSpeeds (without its "the 3 should not be here")
        double num = 0.0, den = 0.0;
        for (int j = 0; j < 64; ++j) {
            const double zeta = std::log2(kLamMin) + (j + 0.5) / 64.0 * (std::log2(kLamMax) - std::log2(kLamMin));
            const double lam = std::exp2(zeta), k = 6.283185307179586 / lam;
            num += lam * 0.5 * std::sqrt(9.81 / k), den += lam;
        }
        cg_ = float(num / den);
        {   // THE PROFILE'S RMS (shaders' profile: the band's 64 waves, each weighted by its wavelength, summed / the weights):
            //  random phases -> sqrt(sum w^2 / 2) / sum w. Its inverse makes a unit amplitude a wave of RMS height 1
            double sw = 0.0, sw2 = 0.0;
            for (int j = 0; j < 64; ++j) {
                const double zeta = std::log2(kLamMin) + (j + 0.5) / 64.0 * (std::log2(kLamMax) - std::log2(kLamMin));
                const double lam = std::exp2(zeta);
                sw += lam, sw2 += lam * lam;
            }
            profScale_ = float(sw / std::sqrt(0.5 * sw2));
        }
        if (const char *e = std::getenv("V2_WAVELET_GAIN")) gain_ = float(std::atof(e));
        ready_ = true;
        char b[160];
        std::snprintf(b, sizeof b, "%d x %d cells of %.0f m, %d directions, waves %.1f-%.0f m at %.2f m/s", kN, kN, double(kCell),
                      kNth, double(kLamMin), double(kLamMax), double(cg_));
        status_ = b;
        return true;
    }

    bool available() const { return ready_; }
    const std::string &status() const { return status_; }
    const Falcor::ref<Falcor::Texture> &surface() const { return surf_; }
    // for TraceGround's gClip42: the square's world corner (x, z), its size, how far the waves reach (0: off)
    Falcor::float4 domain() const {
        return live_ ? Falcor::float4(float(ox_), float(oz_), kN * kCell, 0.8f) : Falcor::float4(0.0f);
    }

    // ONE FRAME: the square follows the camera (world camX, camZ), the sources pour in, the waves move on in fixed
    // steps, and the surface is drawn at `timeS`. waterAt(world x, z): is there water there (the shore's sampler).
    void update(Falcor::RenderContext *ctx, float dt, double timeS, double camX, double camZ, const std::vector<Source> &src,
                const std::function<bool(double, double)> &waterAt) {
        if (!ready_ || !ctx) return;
        const double half = 0.5 * kN * kCell;
        if (!live_) {
            ox_ = std::floor((camX - half) / kCell) * kCell, oz_ = std::floor((camZ - half) / kCell) * kCell;
            buildSdf(ctx, waterAt);
            live_ = true;
        } else {
            const double cx = ox_ + half, cz = oz_ + half;
            if (std::fabs(camX - cx) > kRecentreM || std::fabs(camZ - cz) > kRecentreM) {
                const int sx = int(std::lround((camX - cx) / kCell)), sz = int(std::lround((camZ - cz) / kCell));
                ox_ += sx * kCell, oz_ += sz * kCell;
                if (std::abs(sx) >= kN || std::abs(sz) >= kN) {   // (a teleport: start still)
                    clear(ctx);
                } else {
                    auto v = shift_->getRootVar();
                    bindCommon(v);
                    v["WvCB"]["gShift"] = Falcor::int2(sx, sz);
                    v["gAmpIn"].setTexture(amp_[cur_]);
                    v["gAmpOut"].setUav(amp_[cur_ ^ 1]->getUAV(0, 0, kNth));
                    shift_->execute(ctx, kN, kN, kNth);
                    cur_ ^= 1;
                }
                buildSdf(ctx, waterAt);
            }
        }
        acc_ = std::min(acc_ + std::max(dt, 0.0f), 4.0f * kStep);
        while (acc_ >= kStep) {
            acc_ -= kStep;
            step(ctx, src);
        }
        {   // the profile at this time
            auto v = prof_->getRootVar();
            bindCommon(v);
            v["WvCB"]["gTime"] = float(std::fmod(timeS, 3600.0)) + 100.0f;   // (the reference starts at 100: no coherence)
            v["WvCB"]["gZetaMin"] = std::log2(kLamMin);
            v["WvCB"]["gZetaMax"] = std::log2(kLamMax);
            v["WvCB"]["gPeriod"] = 2.0f * kLamMax;
            v["WvCB"]["gProfRes"] = kProfRes;
            v["WvCB"]["gProfScale"] = profScale_;
            v["gProfileOut"].setUav(profile_->getUAV(0));
            prof_->execute(ctx, kProfRes, 1, 1);
        }
        {   // the surface
            auto v = surface_->getRootVar();
            bindCommon(v);
            v["WvCB"]["gPeriod"] = 2.0f * kLamMax;
            v["WvCB"]["gProfRes"] = kProfRes;
            v["WvCB"]["gSurfRes"] = kSurfRes;
            v["WvCB"]["gSurfSize"] = kN * kCell;
            v["WvCB"]["gSamples"] = kSamples;
            v["WvCB"]["gGain"] = gain_;
            v["gAmpIn"].setTexture(amp_[cur_]);
            v["gProfile"].setTexture(profile_);
            v["gSurfOut"].setUav(surf_->getUAV(0));
            surface_->execute(ctx, kSurfRes, kSurfRes, 1);
        }
        // V2_WAVELET_STATS: every 2 s, the surface read back -- its highest wave and largest amplitude (a test's proof
        // that the waves are there, and how tall)
        static const bool kStats = std::getenv("V2_WAVELET_STATS") != nullptr;
        if (kStats && (statTick_ += dt) > 2.0f) {
            statTick_ = 0.0f;
            const std::vector<uint8_t> raw = ctx->readTextureSubresource(surf_.get(), 0);
            const auto *hv = reinterpret_cast<const uint16_t *>(raw.data());
            auto fromHalf = [](uint16_t h) {
                const uint32_t s = (h >> 15) & 1u, e = (h >> 10) & 31u, m = h & 1023u;
                const float f = e == 0 ? std::ldexp(float(m), -24) : std::ldexp(float(m | 1024u), int(e) - 25);
                return s ? -f : f;
            };
            float hMax = 0.0f, aMax = 0.0f;
            const size_t n = raw.size() / 8;
            for (size_t k = 0; k < n; ++k) {
                hMax = std::max(hMax, std::fabs(fromHalf(hv[k * 4])));
                aMax = std::max(aMax, fromHalf(hv[k * 4 + 3]));
            }
            std::printf("  water    wavelets: %zu sources, highest wave %.3f m, amplitude %.3f\n", src.size(), hMax, aMax);
            std::fflush(stdout);
        }
    }

  private:
    void bindCommon(Falcor::ShaderVar v) {
        v["WvCB"]["gOrigin"] = Falcor::float2(float(ox_), float(oz_));
        v["WvCB"]["gCell"] = kCell;
        v["WvCB"]["gN"] = kN;
        v["WvCB"]["gNth"] = kNth;
        v["gSdf"].setTexture(sdf_);
    }

    void step(Falcor::RenderContext *ctx, const std::vector<Source> &src) {
        {
            auto v = advect_->getRootVar();
            bindCommon(v);
            v["WvCB"]["gDt"] = kStep;
            v["WvCB"]["gCg"] = cg_;
            v["gAmpIn"].setTexture(amp_[cur_]);
            v["gAmpOut"].setUav(amp_[cur_ ^ 1]->getUAV(0, 0, kNth));
            advect_->execute(ctx, kN, kN, kNth);
            cur_ ^= 1;
        }
        {
            auto v = relax_->getRootVar();
            bindCommon(v);
            v["WvCB"]["gDt"] = kStep;
            v["WvCB"]["gGamma"] = 2.0f * 0.025f * cg_ * kStep / kCell;
            v["WvCB"]["gDecay"] = std::exp(-kStep / kDecayS);
            const int n = std::min(int(src.size()), 8);
            v["WvCB"]["gSources"] = n;
            for (int i = 0; i < 8; ++i)
                v["WvCB"]["gSrc"][i] = i < n ? Falcor::float4(float(src[size_t(i)].x), float(src[size_t(i)].z), src[size_t(i)].strength,
                                                              src[size_t(i)].radius)
                                             : Falcor::float4(0.0f);
            v["gAmpIn"].setTexture(amp_[cur_]);
            v["gAmpOut"].setUav(amp_[cur_ ^ 1]->getUAV(0, 0, kNth));
            relax_->execute(ctx, kN, kN, kNth);
            cur_ ^= 1;
        }
    }

    void clear(Falcor::RenderContext *ctx) {
        std::vector<float> zero(size_t(kN) * kN * kNth, 0.0f);
        for (int i = 0; i < 2; ++i) ctx->updateTextureData(amp_[i].get(), zero.data());
    }

    // THE SHORE: which of the square's cells are water (waterAt at each centre), then the signed distance to the other
    // kind -- metres, > 0 in the water -- by a two-pass chamfer (3-4)
    void buildSdf(Falcor::RenderContext *ctx, const std::function<bool(double, double)> &waterAt) {
        std::vector<uint8_t> wet(size_t(kN) * kN);
        for (int j = 0; j < kN; ++j)
            for (int i = 0; i < kN; ++i)
                wet[size_t(j) * kN + size_t(i)] = waterAt(ox_ + (i + 0.5) * kCell, oz_ + (j + 0.5) * kCell) ? 1 : 0;
        auto chamfer = [&](uint8_t from) {   // the distance (cells) from each cell to the nearest cell of kind `from`
            std::vector<float> d(size_t(kN) * kN, 1.0e6f);
            for (size_t k = 0; k < d.size(); ++k)
                if (wet[k] == from) d[k] = 0.0f;
            auto at = [&](int i, int j) -> float & { return d[size_t(j) * kN + size_t(i)]; };
            for (int j = 0; j < kN; ++j)
                for (int i = 0; i < kN; ++i) {
                    float &c = at(i, j);
                    if (i > 0) c = std::min(c, at(i - 1, j) + 1.0f);
                    if (j > 0) c = std::min(c, at(i, j - 1) + 1.0f);
                    if (i > 0 && j > 0) c = std::min(c, at(i - 1, j - 1) + 1.41421f);
                    if (i + 1 < kN && j > 0) c = std::min(c, at(i + 1, j - 1) + 1.41421f);
                }
            for (int j = kN - 1; j >= 0; --j)
                for (int i = kN - 1; i >= 0; --i) {
                    float &c = at(i, j);
                    if (i + 1 < kN) c = std::min(c, at(i + 1, j) + 1.0f);
                    if (j + 1 < kN) c = std::min(c, at(i, j + 1) + 1.0f);
                    if (i + 1 < kN && j + 1 < kN) c = std::min(c, at(i + 1, j + 1) + 1.41421f);
                    if (i > 0 && j + 1 < kN) c = std::min(c, at(i - 1, j + 1) + 1.41421f);
                }
            return d;
        };
        const std::vector<float> toLand = chamfer(0), toWater = chamfer(1);
        bool anyLand = false;
        for (size_t k = 0; k < sdfCpu_.size(); ++k) {
            // half a cell either way: the shore lies between a wet cell and a dry one
            sdfCpu_[k] = wet[k] ? (toLand[k] - 0.5f) * kCell : -(toWater[k] - 0.5f) * kCell;
            anyLand |= !wet[k];
            if (wet[k] && toLand[k] > 1.0e5f) sdfCpu_[k] = 1.0e3f;   // (no land in the square at all)
        }
        (void)anyLand;
        ctx->updateTextureData(sdf_.get(), sdfCpu_.data());
        size_t nWet = 0;
        for (uint8_t w : wet) nWet += w;
        std::printf("  water    wavelets' square at (%.0f, %.0f): %zu of %d cells water\n", ox_, oz_, nWet, kN * kN);
        std::fflush(stdout);
    }

    Falcor::ref<Falcor::Device> device_;
    Falcor::ref<Falcor::Texture> amp_[2], sdf_, profile_, surf_;
    Falcor::ref<Falcor::ComputePass> advect_, relax_, shift_, prof_, surface_;
    std::vector<float> sdfCpu_;
    int cur_ = 0;
    bool ready_ = false, live_ = false;
    double ox_ = 0.0, oz_ = 0.0;
    // gain_: the RMS height (m) a unit amplitude in every direction stands -- a fast boat (~3.4) ~0.4 m, a wading player ~0.1 m
    float acc_ = 0.0f, cg_ = 1.0f, gain_ = 0.12f, statTick_ = 0.0f, profScale_ = 1.0f;
    std::string status_ = "not started";
};

}  // namespace v2
