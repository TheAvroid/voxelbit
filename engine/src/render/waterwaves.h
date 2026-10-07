// ---------------------------------------------------------------------------
// waterwaves.h -- the wave spectrum: the water's swell, from the wind.
//
// (2026-10-06, user: "I want to look into more realistic water movements. right
// now its just the same wave function repeated. its very reptitivve. I want the
// water to be more realistic and flowing ... The most important thing is that
// the water stays on the voxel grid".)
//
// WHAT WAS THERE. v1's four Gerstner trains (kWave in TraceWater.slang) -- four
// wavelengths, four fixed directions, one pattern that repeats across every
// lake and never answers the wind. kWFSpectrum off puts it back, for the A/B.
//
// WHAT THIS IS. The standard thing for game water (Tessendorf's ocean, without
// the FFT): a wind-wave SPECTRUM sampled into two tiles of kWaveComps waves
// each, summed on the GPU every frame into a height-and-slope texture:
//   tile 0, kWaveTile0 m: the swell, wavelengths 3-22 m
//   tile 1, kWaveTile1 m: the chop, 0.35-3 m
// Every wave sits on its tile's lattice, so each tile wraps without a seam, and
// the two sides share no small common multiple, so their sum does not repeat
// anywhere a player can see. A direct sum rather than an FFT: 2 x 128 waves
// over 256 x 256 texels is ~17 M sincos a frame, a small fraction of a
// millisecond, and a few dozen lines instead of a butterfly pass.
//
// THE WIND drives it, through NVIDIA Flow (world/world_wind.h): its speed sets
// the height and the peak wavelength, its direction weights the waves that run
// with it, and both are smoothed over a few seconds so a gust GROWS a sea
// rather than swapping it. Calm is glassy. The waves themselves never change --
// their lattice vectors and phases are drawn once -- only their amplitudes do,
// so nothing ever pops. Locally, setGust lays a 64 x 64 m map of Flow's own
// field round the eye: water under a gust roughens (the chop more than the
// swell), which is what a cat's-paw crossing a lake looks like.
//
// THE GRID IS NOT THIS FILE'S BUSINESS. These are smooth heights; the march in
// TraceWater.slang floors them to whole voxels exactly as it floored v1's, so
// the water steps on the 10 cm grid the terrain stands on.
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

class WaterWaves {
  public:
    // The height at a 5 m/s wind, as an RMS in metres: v1's four trains at
    // gain 1 (sqrt of half the sum of their amplitudes squared), so the
    // default wind looks as busy as the water did -- the slider on the water
    // panel (waterWaveGain) still scales both.
    static constexpr float kRmsAt5 = 0.109f;
    // How fast the waves run against the real deep-water relation w = sqrt(g k):
    // 1 is the real speed. v1 ran at 0.21 ("water 50% slower"). V2_WAVE_SPEED.
    // 0.35, halved from 0.7 the same day (user 2026-10-06: "slow down the
    // waves in half").
    static constexpr float kSpeed = 0.35f;

    bool init(const Falcor::ref<Falcor::Device> &device) {
        device_ = device;
        using Falcor::ResourceBindFlags;
        const ResourceBindFlags rw =
            ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess | ResourceBindFlags::RenderTarget;
        for (int c = 0; c < 2; ++c) {
            tex_[c] = device_->createTexture2D(kWaveRes, kWaveRes, Falcor::ResourceFormat::RGBA16Float, 1,
                                               Falcor::Texture::kMaxPossible, nullptr, rw);
            tex_[c]->setName(c ? "v2::waveChop" : "v2::waveSwell");
        }
        gustCpu_.assign(size_t(kWaveGustRes) * kWaveGustRes, 1.0f);
        gust_ = device_->createTexture2D(kWaveGustRes, kWaveGustRes, Falcor::ResourceFormat::R32Float, 1, 1,
                                         gustCpu_.data(), ResourceBindFlags::ShaderResource);
        gust_->setName("v2::waveGust");
        comps_ = device_->createStructuredBuffer(uint32_t(sizeof(float) * 4), 2u * kWaveComps,
                                                 ResourceBindFlags::ShaderResource);
        comps_->setName("v2::waveComps");

        Falcor::Sampler::Desc sd;
        sd.setFilterMode(Falcor::TextureFilteringMode::Linear, Falcor::TextureFilteringMode::Linear,
                         Falcor::TextureFilteringMode::Linear);
        sd.setAddressingMode(Falcor::TextureAddressingMode::Wrap, Falcor::TextureAddressingMode::Wrap,
                             Falcor::TextureAddressingMode::Wrap);
        sampler_ = device_->createSampler(sd);

        if (const char *e = std::getenv("V2_WAVE_SPEED")) speed_ = std::max(0.0f, float(std::atof(e)));
        drawWaves();
        try {
            pass_ = Falcor::ComputePass::create(device_, "v1/shaders/WaterWaves.cs.slang", "main");
        } catch (const std::exception &ex) {
            status_ = std::string("wave shader did not compile: ") + ex.what();
            return false;   // the textures stay (zero waves), so the binding is still valid
        }
        ready_ = true;
        status_ = "2 x 128 waves, 256 x 256";
        return true;
    }

    bool available() const { return ready_; }
    const std::string &status() const { return status_; }
    const Falcor::ref<Falcor::Texture> &tile(int c) const { return tex_[c & 1]; }
    const Falcor::ref<Falcor::Texture> &gustMap() const { return gust_; }
    const Falcor::ref<Falcor::Sampler> &sampler() const { return sampler_; }

    // waveInfo / waveGust for V6Params -- see Shared.slang.
    Falcor::float4 info() const { return Falcor::float4(crest_, gustLive_ ? 1.0f : 0.0f, windS_, 0.0f); }
    Falcor::float4 gustRect() const {
        return Falcor::float4(gustX0_, gustZ0_, 1.0f / float(kWaveGustRes), 0.0f);
    }

    // THE WIND, once a frame: the prevailing wind (m/s, x and z) and the frame
    // time. Smoothed here -- see the note at the top.
    void setWind(float wx, float wz, float dt) {
        const float s = std::sqrt(wx * wx + wz * wz);
        const float a = 1.0f - std::exp(-std::max(dt, 0.0f) / 4.0f);   // ~4 s to follow a change
        windS_ += (s - windS_) * a;
        if (s > 0.05f) {
            dirX_ += (wx / s - dirX_) * a;
            dirZ_ += (wz / s - dirZ_) * a;
            const float l = std::sqrt(dirX_ * dirX_ + dirZ_ * dirZ_);
            if (l > 1e-4f) dirX_ /= l, dirZ_ /= l;
        }
    }

    // THE GUST MAP: kWaveGustRes^2 multipliers, row-major in z then x, 1 m a
    // texel, corner (x0, z0). Eased toward each new map, so a gust swells in.
    void setGust(const float *mult, float x0, float z0) {
        if (!mult) {
            gustLive_ = false;
            return;
        }
        // a map that MOVED is taken as it is: easing two maps of different
        // places into each other would smear a gust across the shift
        const bool moved = x0 != gustX0_ || z0 != gustZ0_ || !gustLive_;
        for (size_t i = 0; i < gustCpu_.size(); ++i)
            gustCpu_[i] = moved ? mult[i] : gustCpu_[i] + (mult[i] - gustCpu_[i]) * 0.35f;
        gustX0_ = x0, gustZ0_ = z0;
        gustLive_ = true;
        gustDirty_ = true;
    }

    // THE FRAME'S WAVES: amplitudes from the wind, phases at `time` (s), both
    // tiles written and their mips made. Before the trace.
    void update(Falcor::RenderContext *ctx, double time) {
        if (!ready_ || !ctx) return;
        if (gustDirty_) {
            ctx->updateTextureData(gust_.get(), gustCpu_.data());
            gustDirty_ = false;
        }
        retune(time);
        weigh();
        std::vector<float> c(size_t(2) * kWaveComps * 4);
        for (size_t i = 0; i < waves_.size(); ++i) {
            const Wave &w = waves_[i];
            const double ph = std::fmod(double(w.phase) - double(w.omega) * time, 6.283185307179586);
            c[i * 4 + 0] = w.kx;
            c[i * 4 + 1] = w.kz;
            c[i * 4 + 2] = w.amp;
            c[i * 4 + 3] = float(ph);
        }
        ctx->updateBuffer(comps_.get(), c.data(), 0, c.size() * sizeof(float));
        auto var = pass_->getRootVar();
        var["gWaveComps"] = comps_;
        for (int t = 0; t < 2; ++t) {
            var["gWaveOut"].setUav(tex_[t]->getUAV(0));
            var["WaveCB"]["gCount"] = uint32_t(kWaveComps);
            var["WaveCB"]["gFirst"] = uint32_t(t) * kWaveComps;
            var["WaveCB"]["gRes"] = uint32_t(kWaveRes);
            var["WaveCB"]["gTexel"] = (t ? kWaveTile1 : kWaveTile0) / float(kWaveRes);
            var["WaveCB"]["gSpeed"] = speed_;
            pass_->execute(ctx, kWaveRes, kWaveRes, 1);
            ctx->uavBarrier(tex_[t].get());
            tex_[t]->generateMips(ctx);
        }
    }

  private:
    struct Wave {
        float kx = 0.0f, kz = 0.0f, k = 0.0f;   // rad/m, on the tile's lattice
        float dir = 0.0f;                       // its heading, radians
        float phase = 0.0f;                     // at time 0
        float omega = 0.0f;                     // rad/s
        float rayleigh = 1.0f;                  // its own share, drawn once
        float band = 0.0f;                      // ln-wavelength its tile covers / its count
        float amp = 0.0f;                       // metres, this frame
    };

    // THE WAVES, DRAWN ONCE: per tile, kWaveComps wavelengths log-uniform over
    // its band and headings all round the compass, each snapped to the
    // nearest free lattice point. Seeded, so every run is the same sea.
    void drawWaves() {
        waves_.clear();
        uint32_t s = 0x9E3779B9u;
        auto rnd = [&s]() {
            s ^= s << 13, s ^= s >> 17, s ^= s << 5;
            return float(s) * 2.3283064e-10f;
        };
        const float bands[2][2] = {{3.0f, 22.0f}, {0.35f, 3.0f}};
        for (int t = 0; t < 2; ++t) {
            const float L = t ? kWaveTile1 : kWaveTile0;
            const float lo = bands[t][0], hi = bands[t][1];
            std::vector<std::pair<int, int>> used;
            int made = 0;
            for (int tries = 0; made < int(kWaveComps) && tries < 20000; ++tries) {
                const float lambda = lo * std::pow(hi / lo, rnd());
                const float th = 6.2831853f * rnd();
                const float k = 6.2831853f / lambda;
                const int n = int(std::lround(k * std::cos(th) * L / 6.2831853f));
                const int m = int(std::lround(k * std::sin(th) * L / 6.2831853f));
                if (n == 0 && m == 0) continue;
                if (std::find(used.begin(), used.end(), std::make_pair(n, m)) != used.end()) continue;
                used.push_back({n, m});
                Wave w;
                w.kx = 6.2831853f * float(n) / L;
                w.kz = 6.2831853f * float(m) / L;
                w.k = std::sqrt(w.kx * w.kx + w.kz * w.kz);
                w.dir = std::atan2(w.kz, w.kx);
                w.phase = 6.2831853f * rnd();
                w.omega = speed_ * std::sqrt(9.8f * w.k);
                w.rayleigh = std::sqrt(-2.0f * std::log(std::max(rnd(), 1e-6f)));
                w.band = std::log(hi / lo) / float(kWaveComps);
                waves_.push_back(w);
                ++made;
            }
            while (made < int(kWaveComps)) {   // never short: a silent zero wave
                waves_.push_back(Wave{});
                ++made;
            }
        }
    }

    // A NEW SPEED, TAKEN WITHOUT A JUMP: each wave's start phase is moved by
    // what its new clock rate would have run up by now, so the sea at `time`
    // is the same sea and only its pace changes. (Lets kSpeed or V2_WAVE_SPEED
    // change in a game that is running -- a live reload.)
    void retune(double time) {
        const char *e = std::getenv("V2_WAVE_SPEED");
        const float want = e ? std::max(0.0f, float(std::atof(e))) : kSpeed;
        if (std::fabs(want - speed_) < 1e-6f) return;
        for (Wave &w : waves_) {
            const float omega = want * std::sqrt(9.8f * w.k);
            w.phase = float(std::fmod(double(w.phase) + (double(omega) - double(w.omega)) * time, 6.283185307179586));
            w.omega = omega;
        }
        speed_ = want;
    }

    // THE AMPLITUDES FOR THIS WIND. A JONSWAP-shaped spectrum (a Pierson-
    // Moskowitz body with its peak sharpened) around a peak wavelength that
    // grows with the wind, spread round the wind's heading with a little left
    // for the cross-sea, scaled so the whole field's RMS is kRmsAt5 at 5 m/s
    // and goes as the wind to the 1.5.
    void weigh() {
        const float U = windS_;
        const float lambdaP = std::clamp(0.25f * U * U, 1.2f, 8.0f);
        const float kp = 6.2831853f / lambdaP;
        const float heading = std::atan2(dirZ_, dirX_);
        double sum = 0.0;
        for (Wave &w : waves_) {
            if (w.k <= 0.0f) {
                w.amp = 0.0f;
                continue;
            }
            const float r = kp / w.k;
            const float pm = std::pow(w.k, -3.0f) * std::exp(-1.25f * r * r);
            const float x = std::sqrt(w.k / kp) - 1.0f;
            const float peak = std::pow(3.3f, std::exp(-x * x / (2.0f * 0.08f * 0.08f)));
            const float c = std::cos(0.5f * (w.dir - heading));
            const float spread = std::pow(c * c, 6.0f) + 0.04f;
            // the variance this wave carries: density per ln-k, times its share
            const float var = pm * w.k * peak * spread * w.band;
            w.amp = w.rayleigh * std::sqrt(std::max(var, 0.0f));
            sum += 0.5 * double(w.amp) * double(w.amp);
        }
        const float rms = kRmsAt5 * std::min(std::pow(std::max(U, 0.0f) / 5.0f, 1.5f), 2.8f);
        const float scale = sum > 0.0 ? rms / float(std::sqrt(sum)) : 0.0f;
        for (Wave &w : waves_) w.amp *= scale;
        // THE CREST THE MARCH HAS TO REACH: ~3.5 sigma. Higher is rare enough
        // that the odd crest drawn flat past it is invisible.
        crest_ = 3.5f * rms;
    }

    Falcor::ref<Falcor::Device> device_;
    Falcor::ref<Falcor::ComputePass> pass_;
    Falcor::ref<Falcor::Texture> tex_[2];
    Falcor::ref<Falcor::Texture> gust_;
    Falcor::ref<Falcor::Buffer> comps_;
    Falcor::ref<Falcor::Sampler> sampler_;
    std::vector<Wave> waves_;
    std::vector<float> gustCpu_;
    float speed_ = kSpeed;
    float windS_ = 5.0f, dirX_ = 1.0f, dirZ_ = 0.0f;
    float crest_ = 0.3f;
    float gustX0_ = 0.0f, gustZ0_ = 0.0f;
    bool gustLive_ = false, gustDirty_ = false;
    bool ready_ = false;
    std::string status_ = "not initialised";
};

}  // namespace v2
