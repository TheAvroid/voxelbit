// ---------------------------------------------------------------------------
// oceanfft.h -- the ocean, Tessendorf's way, on the GPU (water v3).
//
// (2026-10-06, user: "I want you to voxelize the sea of thieves water to the
// 10cm format" + "can you use this library: github.com/iamyoukou/fftWater" --
// MIT, credited in license.txt. That one runs its FFT on the CPU at 0.7 s a
// frame; this is the same method -- Phillips/JONSWAP spectrum, choppy lean,
// foam where the Jacobian folds -- as GPU passes: shaders/OceanFFT.cs.slang.)
//
// THREE CASCADES, each a 256 x 256 FFT over its own tile, each owning a band
// of wavelengths so none is counted twice:
//   0: 233 m tile, waves longer than 12 m -- the swell
//   1: 47.3 m tile, 2-12 m -- the body of the sea
//   2: 10.7 m tile, 0.2-2 m -- the chop
// The tile sides share no small common multiple, so the sum repeats nowhere.
//
// THE WIND (Flow's prevailing, smoothed over seconds) sets the sea state: the
// peak wavelength (fully developed, ~0.83 U^2 m) and the significant height
// (~0.157 U^1.4 m: 1.5 m at 5 m/s). That is the OPEN SEA; render/watergrid.h
// scales it down for lakes and over shoaling water. The random draw and the
// phases are fixed or carried, so a change of wind grows or calms the sea it
// already has -- nothing re-rolls.
//
// Output per cascade, sampled by world position / tile:
//   out0 (lean x, height, lean z, foam)    out1 (dh/dx, dh/dz, Jacobian, 0)
// ---------------------------------------------------------------------------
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

#include "../../shaders/Shared.slang"

namespace v2 {

class OceanFFT {
  public:
    static constexpr int kCascades = 3;
    static constexpr uint32_t kN = 256;
    // How fast the waves run against real deep water (omega = speed sqrt(g k)).
    // V2_OCEAN_SPEED. The user halved the last water's speed, so not 1.
    static constexpr float kSpeed = 0.6f;
    // The lean: 0 is round swell, ~1 sharp Sea-of-Thieves crests. V2_OCEAN_CHOP.
    static constexpr float kChop = 1.1f;

    static float tile(int c) { return c == 0 ? kOceanTile0 : c == 1 ? kOceanTile1 : kOceanTile2; }

    bool init(const Falcor::ref<Falcor::Device> &device) {
        device_ = device;
        using Falcor::ResourceBindFlags;
        const ResourceBindFlags rw = ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess;
        if (const char *e = std::getenv("V2_OCEAN_SPEED")) speed_ = std::max(0.0f, float(std::atof(e)));
        if (const char *e = std::getenv("V2_OCEAN_CHOP")) chop_ = std::max(0.0f, float(std::atof(e)));
        // V2_WATER_PEAK_MIN (m): the shortest peak wavelength a LAKE's sea may have (2 m by default). A pond's is far less --
        // Big Beaver pond, ~300 m of fetch in a 2.5 m/s breeze, peaks at ~0.5 m (JONSWAP's fetch laws below) -- water.bat
        if (const char *e = std::getenv("V2_WATER_PEAK_MIN")) peakMin_ = std::clamp(float(std::atof(e)), 0.1f, 6.0f);
        if (const char *e = std::getenv("V2_WATER_SHORTEST")) shortest_ = std::clamp(float(std::atof(e)), 0.2f, 1.4f);
        uint32_t seed = 0x6A09E667u;
        auto rnd = [&seed]() {
            seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
            return (float(seed) + 0.5f) * 2.3283064e-10f;
        };
        for (int c = 0; c < kCascades; ++c) {
            Cascade &q = cas_[c];
            // THE FIXED DRAW: a complex Gaussian per wave vector (Box-Muller)
            std::vector<float> xi(size_t(kN) * kN * 4, 0.0f);
            for (size_t i = 0; i < size_t(kN) * kN; ++i) {
                const float r = std::sqrt(-2.0f * std::log(rnd())), a = 6.2831853f * rnd();
                xi[i * 4 + 0] = r * std::cos(a);
                xi[i * 4 + 1] = r * std::sin(a);
            }
            q.xi = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::RGBA32Float, 1, 1, xi.data(), rw);
            const std::vector<float> zero(size_t(kN) * kN, 0.0f);
            q.phase = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::R32Float, 1, 1, zero.data(), rw);
            q.a = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::RGBA32Float, 1, 1, nullptr, rw);
            q.b = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::RGBA32Float, 1, 1, nullptr, rw);
            const std::vector<uint16_t> zh(size_t(kN) * kN * 4, 0);
            q.out0 = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::RGBA16Float, 1, 1, zh.data(), rw);
            q.out1 = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::RGBA16Float, 1, 1, zh.data(), rw);
            q.out0->setName("v2::oceanDisp");
            q.out1->setName("v2::oceanSlope");
        }
        Falcor::Sampler::Desc sd;
        sd.setFilterMode(Falcor::TextureFilteringMode::Linear, Falcor::TextureFilteringMode::Linear,
                         Falcor::TextureFilteringMode::Point);
        sd.setAddressingMode(Falcor::TextureAddressingMode::Wrap, Falcor::TextureAddressingMode::Wrap,
                             Falcor::TextureAddressingMode::Wrap);
        sampler_ = device_->createSampler(sd);
        try {
            const char *f = "v1/shaders/OceanFFT.cs.slang";
            spectrum_ = Falcor::ComputePass::create(device_, f, "spectrum");
            rows_ = Falcor::ComputePass::create(device_, f, "fftRows");
            cols_ = Falcor::ComputePass::create(device_, f, "fftCols");
            assemble_ = Falcor::ComputePass::create(device_, f, "assemble");
        } catch (const std::exception &ex) {
            status_ = std::string("ocean shader did not compile: ") + ex.what();
            return false;   // the outputs exist and hold a flat sea, so bindings stay valid
        }
        ready_ = true;
        status_ = "3 cascades x 256^2 FFT (233 / 47.3 / 10.7 m)";
        return true;
    }

    bool available() const { return ready_; }
    const std::string &status() const { return status_; }
    const Falcor::ref<Falcor::Texture> &disp(int c) const { return cas_[c].out0; }
    const Falcor::ref<Falcor::Texture> &slope(int c) const { return cas_[c].out1; }
    const Falcor::ref<Falcor::Texture> &xiTex(int c) const { return cas_[c].xi; }
    const Falcor::ref<Falcor::Sampler> &sampler() const { return sampler_; }
    float significantHeight() const { return hs_; }
    // the smoothed wind (m/s) and the way it blows -- render/surfsim.h's sea state
    float windSpeed() const { return windS_; }
    float windDirX() const { return dirX_; }
    float windDirZ() const { return dirZ_; }
    float chop() const { return chop_; }

    // A LAKE (the smooth water, 2026-10-11): metres of open water upwind; 0 = the open sea.
    // A fetch-limited sea (JONSWAP's fetch laws) is lower and shorter than the open sea's
    // fully developed one -- Tahoe at 5 m/s over ~15 km: Hs ~0.3 m, peak ~11 m -- and its
    // cascades split lower (the swell tile takes waves over 8 m, the chop under 1.5 m), so the
    // lake's peak lies in the 233 m tile rather than repeating every 47 m. A new split moves
    // waves between cascades, whose random draws differ, so it changes only with the mode.
    void setFetch(float metres) {
        const float f = std::max(metres, 0.0f);
        if ((f > 0.0f) != (fetch_ > 0.0f)) {
            split0_ = f > 0.0f ? 8.0f : 12.0f;
            split1_ = f > 0.0f ? 1.5f : 2.0f;
            normAcc_ = 1.0f;   // the sea state at once, not in a quarter second
        }
        fetch_ = f;
    }
    float fetch() const { return fetch_; }
    // THE NEW WATER'S SEA ([L] -> water, ForestApp::applyNewWater): the shortest peak a lake's sea may have (m; 2 by default,
    // V2_WATER_PEAK_MIN) and the shortest wave carried at all (m; 0.2, V2_WATER_SHORTEST) -- the sea state summed again
    void setPeakMin(float m) {
        m = std::clamp(m, 0.1f, 6.0f);
        if (m != peakMin_) peakMin_ = m, normF_ = -1.0f, normAcc_ = 1.0f;
    }
    void setShortest(float m) {
        m = std::clamp(m, 0.2f, 1.4f);
        if (m != shortest_) shortest_ = m, normF_ = -1.0f, normAcc_ = 1.0f;
    }
    float peakMin() const { return peakMin_; }
    float peakLength() const { return 6.2831853f / kp_; }   // the sea state's peak wavelength (m)

    // THE WIND, once a frame (m/s): smoothed over ~6 s -- a sea builds slowly
    void setWind(float wx, float wz, float dt) {
        const float s = std::sqrt(wx * wx + wz * wz);
        const float a = 1.0f - std::exp(-std::max(dt, 0.0f) / 6.0f);
        windS_ += (s - windS_) * a;
        if (s > 0.05f) {
            dirX_ += (wx / s - dirX_) * a, dirZ_ += (wz / s - dirZ_) * a;
            const float l = std::sqrt(dirX_ * dirX_ + dirZ_ * dirZ_);
            if (l > 1e-4f) dirX_ /= l, dirZ_ /= l;
        }
    }

    void update(Falcor::RenderContext *ctx, float dt) {
        if (!ready_ || !ctx) return;
        normalise(dt);
        const float bandLo[kCascades] = {0.0f, 6.2831853f / split0_, 6.2831853f / split1_};
        const float bandHi[kCascades] = {6.2831853f / split0_, 6.2831853f / split1_, 6.2831853f / shortestM()};
        for (int c = 0; c < kCascades; ++c) {
            Cascade &q = cas_[c];
            auto cb = [&](const Falcor::ShaderVar &var) {
                auto o = var["OceanCB"];
                o["gTile"] = tile(c);
                o["gDt"] = std::clamp(dt, 0.0f, 0.1f);
                o["gSpeed"] = speed_;
                o["gScale"] = scale_;
                o["gWindDir"] = Falcor::float2(dirX_, dirZ_);
                o["gKp"] = kp_;
                o["gKMin"] = bandLo[c];
                o["gKMax"] = bandHi[c];
                o["gChop"] = chop_;
                // foam fades over ~2 s: a breaking crest leaves a trail
                o["gFoamDecay"] = std::exp(-std::clamp(dt, 0.0f, 0.1f) / 2.0f);
                o["gFoamGain"] = 2.5f;
                o["gFoamAt"] = 0.8f;   // steep crests whiten, not only folded ones (0.35 made none)
            };
            {
                auto var = spectrum_->getRootVar();
                cb(var);
                var["gOcA"] = q.a;
                var["gOcB"] = q.b;
                var["gOcXi"] = q.xi;
                var["gOcPhase"] = q.phase;
                spectrum_->execute(ctx, kN, kN, 1);
            }
            for (const auto &t : {q.a, q.b}) {
                ctx->uavBarrier(t.get());
                auto rv = rows_->getRootVar();
                rv["gOcFft"] = t;
                rows_->execute(ctx, kN * 128u, 1, 1);   // one group of 128 a row
                ctx->uavBarrier(t.get());
                auto cv = cols_->getRootVar();
                cv["gOcFft"] = t;
                cols_->execute(ctx, kN * 128u, 1, 1);
                ctx->uavBarrier(t.get());
            }
            {
                auto var = assemble_->getRootVar();
                cb(var);
                var["gOcA"] = q.a;
                var["gOcB"] = q.b;
                var["gOcOut0"] = q.out0;
                var["gOcOut1"] = q.out1;
                assemble_->execute(ctx, kN, kN, 1);
                ctx->uavBarrier(q.out0.get());
                ctx->uavBarrier(q.out1.get());
            }
        }
    }

  private:
    struct Cascade {
        Falcor::ref<Falcor::Texture> xi, phase, a, b, out0, out1;
    };

    // THE SHORTEST WAVE (m) the chop cascade carries -- 0.2 m by default. The new water raises it (setShortest; user
    // 2026-11-28: "can you remove the small ripples.. make the waves a little more dramatic"): no wind ripples under it,
    // only the waves themselves. V2_WATER_SHORTEST (m) holds it from the start.
    float shortestM() const { return shortest_; }

    // The shader's spectrumW, word for word -- the normalisation sums it.
    float spectrumW(float kx, float kz, float kMin, float kMax) const {
        const float kl = std::sqrt(kx * kx + kz * kz);
        if (kl < kMin || kl >= kMax || kl < 1e-6f) return 0.0f;
        const float r = kp_ / kl;
        const float pm = std::pow(kl, -4.0f) * std::exp(-1.25f * r * r);
        const float x = std::sqrt(kl / kp_) - 1.0f;
        const float peak = std::pow(3.3f, std::exp(-x * x / (2.0f * 0.08f * 0.08f)));
        const float c = (kx * dirX_ + kz * dirZ_) / kl;
        const float spread = std::pow(std::clamp(0.5f + 0.5f * c, 0.0f, 1.0f), 4.0f) + 0.03f;
        const float tiny = std::exp(-kl * kl * 0.0004f);
        return pm * peak * spread * tiny;
    }

    // THE SEA STATE FOR THIS WIND, and the scale that makes the field's height
    // variance (Hs/4)^2. Every quarter second; the k grid sampled every other
    // wave vector each way (x4), which is plenty for a sum.
    void normalise(float dt) {
        normAcc_ += dt;
        if (normAcc_ < 0.25f && scale_ > 0.0f) return;
        normAcc_ = 0.0f;
        const float U = std::max(windS_, 0.5f);
        // ONLY WHEN THE SEA STATE MOVED (2026-10-11 perf pass): the sum below is ~49k spectrum
        // evaluations (pow, exp) -- a few ms of main thread, four times a second, for a wind that
        // had barely changed. Under 1% of speed and ~0.5 degree of heading, the last scale stands.
        if (scale_ > 0.0f && std::fabs(U - normU_) < 0.01f * normU_ && dirX_ * normDx_ + dirZ_ * normDz_ > 0.99996f &&
            fetch_ == normF_)
            return;
        normU_ = U, normDx_ = dirX_, normDz_ = dirZ_, normF_ = fetch_;
        float peakL = 0.833f * U * U;
        hs_ = 0.157f * std::pow(U, 1.4f);
        if (fetch_ > 0.0f) {
            // JONSWAP's fetch laws: g Hs / U^2 = 1.6e-3 (g F / U^2)^(1/2), g Tp / U = 0.286 (g F / U^2)^(1/3),
            // never past the fully developed sea
            const float g = 9.81f, x = g * fetch_ / (U * U);
            const float tp = 0.286f * std::cbrt(x) * U / g;
            hs_ = std::min(hs_, 1.6e-3f * std::sqrt(x) * U * U / g);
            peakL = std::min(peakL, g * tp * tp / 6.2831853f);
        }
        kp_ = 6.2831853f / std::clamp(peakL, fetch_ > 0.0f ? peakMin_ : 6.0f, 120.0f);
        hs_ = std::clamp(hs_, 0.02f, 3.2f);
        const float bandLo[kCascades] = {0.0f, 6.2831853f / split0_, 6.2831853f / split1_};
        const float bandHi[kCascades] = {6.2831853f / split0_, 6.2831853f / split1_, 6.2831853f / shortestM()};
        double sum = 0.0;
        for (int c = 0; c < kCascades; ++c) {
            const float dk = 6.2831853f / tile(c);
            for (uint32_t j = 0; j < kN; j += 2)
                for (uint32_t i = 0; i < kN; i += 2) {
                    const int n = i < kN / 2 ? int(i) : int(i) - int(kN);
                    const int m = j < kN / 2 ? int(j) : int(j) - int(kN);
                    // (each wave weighted by its k cell, dk^2 -- the shader's share; see OceanFFT.cs.slang)
                    sum += 4.0 * double(dk) * double(dk) * double(spectrumW(dk * float(n), dk * float(m), bandLo[c], bandHi[c]));
                }
        }
        // E|h(k)|^2 = 2 scale^2 w(k), and a real field's variance is the sum of them
        const double var = double(hs_ / 4.0f) * double(hs_ / 4.0f);
        scale_ = sum > 0.0 ? float(std::sqrt(var / (2.0 * sum))) : 0.0f;
    }

    Falcor::ref<Falcor::Device> device_;
    Falcor::ref<Falcor::ComputePass> spectrum_, rows_, cols_, assemble_;
    Falcor::ref<Falcor::Sampler> sampler_;
    Cascade cas_[kCascades];
    float speed_ = kSpeed, chop_ = kChop;
    float windS_ = 5.0f, dirX_ = 1.0f, dirZ_ = 0.0f;
    float kp_ = 0.3f, hs_ = 1.5f, scale_ = 0.0f, normAcc_ = 0.0f;
    float fetch_ = 0.0f, split0_ = 12.0f, split1_ = 2.0f;   // see setFetch
    float peakMin_ = 2.0f;   // V2_WATER_PEAK_MIN -- see init
    float shortest_ = 0.2f;  // V2_WATER_SHORTEST / setShortest -- see shortestM
    float normU_ = 0.0f, normDx_ = 0.0f, normDz_ = 0.0f, normF_ = -1.0f;   // the sea state normalise last summed for
    bool ready_ = false;
    std::string status_ = "not initialised";
};

}  // namespace v2
