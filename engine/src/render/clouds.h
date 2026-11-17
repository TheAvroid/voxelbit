// ---------------------------------------------------------------------------
// clouds.h -- the cloud density cache: one 3D texture, filled once, then left
//             alone.
//
// The graph is in shaders/Clouds.slang and the fill is CloudFill. This file
// owns the memory and the fill schedule, and the schedule is the interesting
// part because it is almost nothing: the cache is a TILE of an endless deck, so
// it never has to be refilled for movement, and the deck has no evolution clock
// so it never has to be refilled for time either. Wind is a lookup offset in
// the march. Once every slice has been written this class stops dispatching.
//
// ---------------------------------------------------------------------------
// WHY A BAND OF SLICES A FRAME.
//
// The whole volume is 256 x 32 x 256 = two million texels, and each one runs a
// fractal Voronoi graph that visits 27 cells an octave. In one dispatch that is
// a visible hitch on the frame the world finishes streaming -- which is exactly
// the frame that can least afford one. Spread over a few frames it is invisible,
// and because the fill is idempotent there is no cost to it taking its time.
//
// At 4 MB in R16Float the cache is a sixth of what the fog volume costs, and it
// buys a sky that a formula cannot produce at all: Sky.slang is Preetham, a
// closed-form clear-sky model with no volume in it anywhere.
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
#include <utility>

namespace v2 {

struct CloudVol {
    // MUST MATCH nothing in the shader -- the shader is told the dimensions.
    // The proportions are not arbitrary: x and z span one 4096 m tile, so 256
    // texels is 16 m each, and y spans the 320 m deck, so 32 texels is 10 m
    // each. Roughly cubic texels, which is what keeps a cloud the same shape
    // horizontally and vertically.
    static constexpr uint32_t kX = 256;
    static constexpr uint32_t kY = 112;   // (32 for the old 320 m deck; 1120 m since 2026-11-14 -- still 10 m a texel)
    static constexpr uint32_t kZ = 256;
    // How many y slices per frame. Eight frames to fill at this rate.
    static constexpr uint32_t kSlicesPerFrame = 4;
};

// THE CUMULUS PORT'S VOLUMES (shaders/Cumulus.slang -- user 2026-11-17: "port the cumulus library to our engine to replace
// our clouds"). The NVDF over one 4096 m x 1800 m tile at ~10.7 x 15 m (RG8: profile, detail type -- 35 MB); the SDF
// the march skips air with, coarse (R16F, 4.4 MB); the 4-channel detail noise, a 100 m cube with mips (RGBA8, 9 MB); the
// light cache (RG16F, 21 MB). ~70 MB in all, against the old deck's 14.
struct CuVol {
    // (the deck 1.8 km deep -- Cumulus.slang CU_DECK_H: 120 slices is 15 m)
    static constexpr uint32_t kNvX = 384, kNvY = 120, kNvZ = 384;
    static constexpr uint32_t kSdfX = 192, kSdfY = 60, kSdfZ = 192;
    static constexpr uint32_t kNoise = 128, kNoiseMips = 4;
    static constexpr uint32_t kLX = 256, kLY = 80, kLZ = 256;
    static constexpr uint32_t kNvSlices = 6, kNoiseSlices = 32, kSdfSlices = 60, kLightSlices = 8;
    // (the skip field's distance transform -- CumulusFill occMain / relaxMain: 40 iterations, a cell each, 4 a frame)
    static constexpr uint32_t kSdfIters = 40, kSdfItersPerFrame = 4;
};

class Clouds {
  public:
    bool enabled = true;

    // How fast the deck drifts. The march turns this into a lookup offset, so
    // it costs nothing and the cache never notices.
    float windSpeed = 1.0f;

    // How bright the deck is against this renderer's illuminant.
    //
    // NOT the source's 17. That figure is against a white sun of 1.0 and a
    // Reinhard tonemap; here the illuminant is the Preetham fit through ACES,
    // so carrying it over would clip the whole deck to white.
    float sunStrength = 2.2f;
    float ambStrength = 0.55f;

    // WHAT THE MOON IS WORTH TO THE DECK. Separate from sky.h's moonKey, which
    // is 300 because a surface needs that much to read through an ACES curve
    // built for daylight. The deck is lit directly rather than through NEE, and
    // at 300 it came out about 550x the sky behind it -- a sunlit cloud over a
    // midnight sky. 16 puts a moonlit cloud a few times its own sky, which is
    // roughly what the eye expects and still leaves the deck legible at night.
    float moonStrength = 16.0f;

    // HOW MUCH OF THE SKY IS CLOUD. 0.45 is the measured median of the field the
    // JS version probed -- about half the deck. Because the cut renormalises,
    // moving it changes how MUCH sky is cloud without changing how solid that
    // cloud is. Raising it thins toward scattered; lowering it merges cells
    // into overcast.
    // (0.66 since 2026-11-14 -- user: "create more variety in the space between clouds. the clouds pretty much fill up the
    //  sky completely": more blue between them, and regVar below opens whole stretches of clear sky beside cloudy ones)
    float cut = 0.66f;

    // HOW FAR COVERAGE VARIES FROM REGION TO REGION, which is what puts weather
    // in the sky instead of an even scatter everywhere. It ADDS to the
    // per-cloud spread rather than replacing it, so a sparse region still has
    // big and small clouds in it -- the two spreads are about different things.
    float regVar = 0.9f;

    bool init(const Falcor::ref<Falcor::Device> &device) {
        device_ = device;

        // THE TEXTURE IS CREATED BEFORE THE SHADER, and even if the shader
        // fails. The tracer DECLARES this volume, and an unbound declared
        // resource fails the dispatch rather than the branch that reads it --
        // so a missing cloud pass has to leave a bindable, empty volume behind
        // rather than nothing at all. `filled()` is what stops the march
        // reading it.
        using Falcor::ResourceBindFlags;
        {   // WHICH CLOUDS THE SESSION STARTS WITH (V2_CLOUDS_OLD=1: v1, the old deck) -- [\] flips them after (setCumulus)
            const char *o = std::getenv("V2_CLOUDS_OLD");
            cumulus = !(o && o[0] == '1');
        }
        // (the side not in use gets 1-texel volumes: the tracer declares both and binds both -- made real when picked)
        const auto rw = ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess;
        vol_ = device_->createTexture3D(1, 1, 1, Falcor::ResourceFormat::R16Float, 1, nullptr, rw);
        vol_->setName("v2::cloudVolume");
        auto one = [&](Falcor::ResourceFormat f, const char *name) {
            auto t = device_->createTexture3D(1, 1, 1, f, 1, nullptr, rw);
            t->setName(name);
            return t;
        };
        cuNvdf_ = one(Falcor::ResourceFormat::RG8Unorm, "v2::cumulusNvdf");
        cuSdf_ = one(Falcor::ResourceFormat::R16Float, "v2::cumulusSdf");
        cuNoise_ = one(Falcor::ResourceFormat::RGBA8Unorm, "v2::cumulusNoise");
        cuLight_ = one(Falcor::ResourceFormat::RG16Float, "v2::cumulusLight");

        // LINEAR AND WRAPPED, and the wrap is not a detail. The march samples
        // at frac(world / tile), so the texture IS the tile: clamping would
        // pin the edge texel across the whole sky instead of repeating the
        // deck, and point sampling would show 16 m texels as blocks.
        Falcor::Sampler::Desc sd;
        sd.setFilterMode(Falcor::TextureFilteringMode::Linear, Falcor::TextureFilteringMode::Linear,
                         Falcor::TextureFilteringMode::Linear);
        sd.setAddressingMode(Falcor::TextureAddressingMode::Wrap,
                             Falcor::TextureAddressingMode::Wrap,
                             Falcor::TextureAddressingMode::Wrap);
        sampler_ = device_->createSampler(sd);
        // (the Cumulus volumes: wrapped across the tile, CLAMPED in height -- the deck's floor and lid are not neighbours)
        sd.setAddressingMode(Falcor::TextureAddressingMode::Wrap, Falcor::TextureAddressingMode::Clamp,
                             Falcor::TextureAddressingMode::Wrap);
        cuSampler_ = device_->createSampler(sd);

        if (!makeSide(cumulus)) return false;
        ready_ = true;
        status_ = sideName();
        return true;
    }

    // THE CUMULUS PORT (see CuVol) = "v2"; false: the old deck = "v1" (V2_CLOUDS_OLD=1 at start). Set it through
    // setCumulus, never directly.
    bool cumulus = true;
    // [\] FLIPS THE CLOUDS (user 2026-11-17: "clear the \ key and let me toggle the clouds with it ... label the first
    // clouds v1, and these new clouds v2"). The side picked for the first time gets its real volumes and compiles its
    // fill shaders then (a one-off hitch), and fills over the next frames; both stay made, so flipping back is instant
    bool setCumulus(bool on) {
        if (!ready_) return false;
        if (on == cumulus) return true;
        if (!makeSide(on)) return false;
        cumulus = on;
        status_ = sideName();
        return true;
    }
    const char *sideName() const {
        return cumulus ? "v2 -- Cumulus (Nubis 3), NVDF 384x120x384, light cache 256x80x256, noise 128^3"
                       : "v1 -- the old deck, 256x112x256 density cache";
    }
    const Falcor::ref<Falcor::Texture> &cuNvdf() const { return cuNvdf_; }
    const Falcor::ref<Falcor::Texture> &cuSdf() const { return cuSdf_; }
    const Falcor::ref<Falcor::Texture> &cuNoise() const { return cuNoise_; }
    const Falcor::ref<Falcor::Texture> &cuLight() const { return cuLight_; }
    const Falcor::ref<Falcor::Sampler> &cuSampler() const { return cuSampler_; }

    // The key light's direction (toward the sun, or the moon at night), every frame. The light cache is marched for
    // one direction; when the light has moved more than half a degree from it the cache is marched again, a few
    // slices a frame, while the old one is still drawn.
    void setKeyDir(float x, float y, float z) {
        const float l = std::sqrt(x * x + y * y + z * z);
        if (l > 1e-6f) key_[0] = x / l, key_[1] = y / l, key_[2] = z / l;
    }
    // Every frame: the light cache's refresh (Cumulus only; nothing while the volumes are still being filled)
    void tickLight(Falcor::RenderContext *ctx) {
        if (!ready_ || !cumulus || !filled()) return;
        if (relight_ < 0) {
            const float c = key_[0] * lit_[0] + key_[1] * lit_[1] + key_[2] * lit_[2];
            if (c > 0.99996f) return;   // (cos 0.5 degree)
            relight_ = 0;
            for (int i = 0; i < 3; ++i) litNext_[i] = key_[i];
        }
        const uint32_t count = std::min(CuVol::kLightSlices, CuVol::kLY - uint32_t(relight_));
        cuLightRun(ctx, uint32_t(relight_), count, litNext_);
        relight_ += int(count);
        if (uint32_t(relight_) >= CuVol::kLY) {
            relight_ = -1;
            for (int i = 0; i < 3; ++i) lit_[i] = litNext_[i];
        }
    }

    bool available() const { return ready_; }
    bool active() const { return ready_ && enabled; }
    const std::string &status() const { return status_; }
    const Falcor::ref<Falcor::Texture> &volume() const { return vol_; }
    const Falcor::ref<Falcor::Sampler> &sampler() const { return sampler_; }

    // Whether the cache has anything in it yet. The march must not run against
    // a volume that is still half zeroes -- it would show as the deck growing
    // in from one end over the first few frames.
    bool filled() const { return cumulus ? cuStage_ >= kCuDone : nextSlice_ >= CloudVol::kY; }
    // ...BEING REBUILT over a sky that is on screen (the snow closing the deck): the NVDF is rewritten in place a few
    // slices a frame and the skip field is still the old one's -- the march is told not to skip by it meanwhile
    bool rebuilding() const { return cumulus && everFilledCu_ && cuStage_ < kCuDone; }
    // ...AND WHETHER IT EVER WAS: a REbuild (the snow's sky closing the deck -- user 2026-10-19, "make the sky dark and
    // cloudy when it snows") writes over a cache that already holds a sky, a few slices a frame, so the march keeps
    // reading it meanwhile -- the deck changes over ~8 frames instead of vanishing for them
    bool everFilled() const { return cumulus ? everFilledCu_ : everFilledOld_; }

    // Either knob above changes what the graph produces, so the cache no longer
    // describes the sky it was filled for and every slice has to be written
    // again. Cheap -- the fill is a few frames.
    void rebuild() {
        nextSlice_ = 0;
        if (cuStage_ > 1) cuStage_ = 1, cuSlice_ = 0;   // (Cumulus: the NVDF, its SDF and its light again -- the noise stays)
    }

    // The wind offset the march applies, in the same clock the day cycle uses.
    float windT() const { return windT_; }
    void advance(float dt) { windT_ += dt * windSpeed; }

    // ---------------------------------------------------------------------
    // Fill the next band. Does nothing once the volume is complete, which is
    // the normal state after the first handful of frames.
    // ---------------------------------------------------------------------
    void update(Falcor::RenderContext *ctx) {
        if (!ready_ || filled()) return;
        if (cumulus) {
            cuUpdate(ctx);
            return;
        }

        const uint32_t begin = nextSlice_;
        const uint32_t count = std::min(CloudVol::kSlicesPerFrame, CloudVol::kY - begin);

        auto var = fill_->getRootVar();
        var["gCloudVol"].setTexture(vol_);
        var["CloudFillCB"]["gDim"] = Falcor::uint3(CloudVol::kX, CloudVol::kY, CloudVol::kZ);
        var["CloudFillCB"]["gSliceBegin"] = begin;
        var["CloudFillCB"]["gSliceCount"] = count;
        var["CloudFillCB"]["gCut"] = cut;
        var["CloudFillCB"]["gRegVar"] = regVar;
        fill_->execute(ctx, CloudVol::kX, CloudVol::kZ, count);
        ctx->uavBarrier(vol_.get());

        nextSlice_ = begin + count;
        if (filled()) everFilledOld_ = true;
    }

  private:
    // ONE SIDE'S REAL VOLUMES AND FILL SHADERS, once (v2: Cumulus; v1: the old deck)
    bool makeSide(bool cu) {
        using Falcor::ResourceBindFlags;
        const auto rw = ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess;
        if (cu ? cuMade_ : oldMade_) return true;
        try {
            if (cu) {
                const char *f = "v1/shaders/CumulusFill.cs.slang";
                cuNoisePass_ = Falcor::ComputePass::create(device_, f, "noiseMain");
                cuNvdfPass_ = Falcor::ComputePass::create(device_, f, "nvdfMain");
                cuSdfPass_ = Falcor::ComputePass::create(device_, f, "sdfMain");
                cuOccPass_ = Falcor::ComputePass::create(device_, f, "occMain");
                cuRelaxPass_ = Falcor::ComputePass::create(device_, f, "relaxMain");
                cuLightPass_ = Falcor::ComputePass::create(device_, f, "lightMain");
            } else {
                fill_ = Falcor::ComputePass::create(device_, "v1/shaders/CloudFill.cs.slang", "main");
            }
        } catch (const std::exception &e) {
            status_ = std::string("cloud shader did not compile: ") + e.what();
            return false;
        }
        if (cu) {
            auto vol3 = [&](uint32_t x, uint32_t y, uint32_t z, Falcor::ResourceFormat f, const char *name) {
                auto t = device_->createTexture3D(x, y, z, f, 1, nullptr, rw);
                t->setName(name);
                return t;
            };
            cuNvdf_ = vol3(CuVol::kNvX, CuVol::kNvY, CuVol::kNvZ, Falcor::ResourceFormat::RG8Unorm, "v2::cumulusNvdf");
            cuSdf_ = vol3(CuVol::kSdfX, CuVol::kSdfY, CuVol::kSdfZ, Falcor::ResourceFormat::R16Float, "v2::cumulusSdf");
            // (...and the two its distance transform is worked out in -- 4.4 MB each)
            cuSdfA_ = vol3(CuVol::kSdfX, CuVol::kSdfY, CuVol::kSdfZ, Falcor::ResourceFormat::R16Float, "v2::cumulusSdfA");
            cuSdfB_ = vol3(CuVol::kSdfX, CuVol::kSdfY, CuVol::kSdfZ, Falcor::ResourceFormat::R16Float, "v2::cumulusSdfB");
            // (the noise WITH MIPS: each level written by noiseMain with that many fewer octaves -- Cumulus.slang's lod)
            cuNoise_ = device_->createTexture3D(CuVol::kNoise, CuVol::kNoise, CuVol::kNoise, Falcor::ResourceFormat::RGBA8Unorm,
                                                CuVol::kNoiseMips, nullptr, rw);
            cuNoise_->setName("v2::cumulusNoise");
            cuLight_ = vol3(CuVol::kLX, CuVol::kLY, CuVol::kLZ, Falcor::ResourceFormat::RG16Float, "v2::cumulusLight");
            cuStage_ = 0, cuSlice_ = 0, cuMip_ = 0, relight_ = -1;
            cuMade_ = true;
        } else {
            vol_ = device_->createTexture3D(CloudVol::kX, CloudVol::kY, CloudVol::kZ, Falcor::ResourceFormat::R16Float, 1,
                                            nullptr, rw);
            vol_->setName("v2::cloudVolume");
            nextSlice_ = 0;
            oldMade_ = true;
        }
        return true;
    }
    bool cuMade_ = false, oldMade_ = false;
    bool everFilledCu_ = false, everFilledOld_ = false;

    // ---- the Cumulus fill, in stages: 0 the noise cube, 1 the NVDF, 2-4 its skip field (which cells hold cloud, their
    //      distance spread outward, the field), 5 the light cache, 6 done ----
    static constexpr uint32_t kCuNvdf = 1, kCuOcc = 2, kCuRelax = 3, kCuSdf = 4, kCuLight = 5, kCuDone = 6;
    void cuRun(Falcor::RenderContext *ctx, const Falcor::ref<Falcor::ComputePass> &pass, const char *out,
               const Falcor::ref<Falcor::Texture> &tex, const Falcor::ref<Falcor::Texture> &inNvdf,
               const Falcor::ref<Falcor::Texture> &inNoise, uint32_t x, uint32_t y, uint32_t z, uint32_t begin, uint32_t count,
               const float *keyDir, int mip = -1, const Falcor::ref<Falcor::Texture> *inSdf = nullptr, float sdfCap = 0.0f) {
        auto var = pass->getRootVar();
        // (the skip field's passes read one of its scratch volumes; every other pass is bound one it does not write)
        if (auto v = var.findMember("gInSdf"); v.isValid()) v.setTexture(inSdf ? *inSdf : (tex.get() == cuSdfA_.get() ? cuSdfB_ : cuSdfA_));
        if (auto v = var.findMember("CuFillCB"); v.isValid()) v["gSdfCap"] = sdfCap;
        if (mip >= 0) var[out].setUav(tex->getUAV(uint32_t(mip), 0, 1));
        else var[out].setTexture(tex);
        if (auto v = var.findMember("CuFillCB"); v.isValid()) v["gMip"] = uint32_t(mip < 0 ? 0 : mip);
        // (every pass is bound its reads -- a texture it does not write where it reads nothing)
        // (findMember: a global an entry point never reads may not be in its reflection, and [] would throw)
        if (auto v = var.findMember("gInNvdf"); v.isValid()) v.setTexture(inNvdf);
        if (auto v = var.findMember("gInNoise"); v.isValid()) v.setTexture(inNoise);
        if (auto v = var.findMember("gInSamp"); v.isValid()) v.setSampler(sampler_);
        var["CuFillCB"]["gDim"] = Falcor::uint3(x, y, z);
        var["CuFillCB"]["gSliceBegin"] = begin;
        var["CuFillCB"]["gSliceCount"] = count;
        var["CuFillCB"]["gCut"] = cut;
        var["CuFillCB"]["gRegVar"] = regVar;
        var["CuFillCB"]["gKeyDir"] = Falcor::float3(keyDir[0], keyDir[1], keyDir[2]);
        pass->execute(ctx, x, z, count);
        ctx->uavBarrier(tex.get());
    }
    void cuLightRun(Falcor::RenderContext *ctx, uint32_t begin, uint32_t count, const float *dir) {
        cuRun(ctx, cuLightPass_, "gOutLight", cuLight_, cuNvdf_, cuNoise_, CuVol::kLX, CuVol::kLY, CuVol::kLZ, begin, count, dir);
    }
    void cuUpdate(Falcor::RenderContext *ctx) {
        if (cuStage_ == 0) {   // (mip by mip -- cuMip_)
            const uint32_t dim = CuVol::kNoise >> cuMip_;
            const uint32_t n = std::min(CuVol::kNoiseSlices, dim - cuSlice_);
            cuRun(ctx, cuNoisePass_, "gOutNoise", cuNoise_, cuSdf_, cuLight_, dim, dim, dim, cuSlice_, n, key_, int(cuMip_));
            if ((cuSlice_ += n) >= dim) {
                cuSlice_ = 0;
                if (++cuMip_ >= CuVol::kNoiseMips) cuStage_ = 1;
            }
        } else if (cuStage_ == 1) {
            const uint32_t n = std::min(CuVol::kNvSlices, CuVol::kNvY - cuSlice_);
            cuRun(ctx, cuNvdfPass_, "gOutNvdf", cuNvdf_, cuSdf_, cuNoise_, CuVol::kNvX, CuVol::kNvY, CuVol::kNvZ, cuSlice_, n, key_);
            if ((cuSlice_ += n) >= CuVol::kNvY) cuStage_ = kCuOcc, cuSlice_ = 0;
        } else if (cuStage_ == kCuOcc) {
            // which cells hold cloud (the whole grid in one dispatch), into scratch A
            cuRun(ctx, cuOccPass_, "gOutSdf", cuSdfA_, cuNvdf_, cuNoise_, CuVol::kSdfX, CuVol::kSdfY, CuVol::kSdfZ, 0, CuVol::kSdfY, key_);
            cuStage_ = kCuRelax, cuSlice_ = 0;
        } else if (cuStage_ == kCuRelax) {
            // their distance, a cell an iteration: A -> B, then the two change places (A is always the newest)
            for (uint32_t k = 0; k < CuVol::kSdfItersPerFrame && cuSlice_ < CuVol::kSdfIters; ++k, ++cuSlice_) {
                cuRun(ctx, cuRelaxPass_, "gOutSdf", cuSdfB_, cuNvdf_, cuNoise_, CuVol::kSdfX, CuVol::kSdfY, CuVol::kSdfZ, 0, CuVol::kSdfY,
                      key_, -1, &cuSdfA_);
                std::swap(cuSdfA_, cuSdfB_);
            }
            if (cuSlice_ >= CuVol::kSdfIters) cuStage_ = kCuSdf, cuSlice_ = 0;
        } else if (cuStage_ == kCuSdf) {
            // the field itself, whole in one dispatch -- so the march never reads a half-written one
            const float minCell = std::min(4096.0f / float(CuVol::kSdfX), std::min(1800.0f / float(CuVol::kSdfY), 4096.0f / float(CuVol::kSdfZ)));
            cuRun(ctx, cuSdfPass_, "gOutSdf", cuSdf_, cuNvdf_, cuNoise_, CuVol::kSdfX, CuVol::kSdfY, CuVol::kSdfZ, 0, CuVol::kSdfY, key_, -1,
                  &cuSdfA_, float(CuVol::kSdfIters) * minCell);
            cuStage_ = kCuLight, cuSlice_ = 0;
        } else if (cuStage_ == kCuLight) {
            const uint32_t n = std::min(CuVol::kLightSlices, CuVol::kLY - cuSlice_);
            cuLightRun(ctx, cuSlice_, n, key_);
            if ((cuSlice_ += n) >= CuVol::kLY) {
                cuStage_ = kCuDone, cuSlice_ = 0;
                for (int i = 0; i < 3; ++i) lit_[i] = key_[i];
                relight_ = -1;
                everFilledCu_ = true;
            }
        }
    }

    Falcor::ref<Falcor::ComputePass> cuNoisePass_, cuNvdfPass_, cuSdfPass_, cuLightPass_, cuOccPass_, cuRelaxPass_;
    Falcor::ref<Falcor::Texture> cuNvdf_, cuSdf_, cuNoise_, cuLight_, cuSdfA_, cuSdfB_;
    Falcor::ref<Falcor::Sampler> cuSampler_;
    uint32_t cuStage_ = 0, cuSlice_ = 0, cuMip_ = 0;
    float key_[3] = {0.0f, 1.0f, 0.0f}, lit_[3] = {0.0f, 1.0f, 0.0f}, litNext_[3] = {0.0f, 1.0f, 0.0f};
    int relight_ = -1;   // >= 0: the light cache's refresh, its next slice

    Falcor::ref<Falcor::Device> device_;
    Falcor::ref<Falcor::ComputePass> fill_;
    Falcor::ref<Falcor::Texture> vol_;
    Falcor::ref<Falcor::Sampler> sampler_;
    uint32_t nextSlice_ = 0;
    float windT_ = 0.0f;
    bool ready_ = false;
    std::string status_ = "not initialised";
};

}  // namespace v2
