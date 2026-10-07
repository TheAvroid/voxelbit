// ---------------------------------------------------------------------------
// watersim.h -- the lake as real water, round the player (prototype).
//
// (2026-10-06, user: "the problem with the current water is that its flat, with
// waves built on top of it" -> a one-lake prototype.)
//
// A square of kWaterSimRes x kWaterSimRes columns, 10 cm each (128 m), centred
// on the player when it starts and again whenever the player is kWaterSimMoveM
// from the centre. Each column holds a depth of water over its bed and the
// water moves -- shaders/WaterSim.cs.slang, the virtual-pipes model. The
// renderer reads the bed and the depth (TraceWater.slang, marchWaterVoxels):
// inside the square the surface IS the simulated water, crests and troughs,
// still floored to whole voxels; outside it the lakes are as they were.
//
// THE BED AND THE STILL LINE come from the terrain's own column rules
// (VoxelTerrain::heightVox and lakeColumn) -- the same ones the mesher builds
// the lake from -- worked out on a worker thread, all 1.6 M columns at once.
// Until that lands, and whenever the square moves, the water is the old water.
//
// WHAT THE PROTOTYPE DOES NOT DO YET, and says so:
//   * it resets to rest when the square moves -- water you push stays pushed
//     only while you are near it;
//   * it does not read edits: a trench dug from the lake stays dry;
//   * a ray that never touches a lake's flat top does not look for water, so
//     water that climbs a beach shows only near the old edge.
// ---------------------------------------------------------------------------
#pragma once

#include "Core/API/Device.h"
#include "Core/API/RenderContext.h"
#include "Core/API/Texture.h"
#include "Core/Pass/ComputePass.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <execution>
#include <future>
#include <memory>
#include <numeric>
#include <string>
#include <vector>

#include "../../shaders/Shared.slang"
#include "render/waterwaves.h"
#include "world/voxelworld.h"

namespace v2 {

class WaterSim {
  public:
    static constexpr float kMoveM = 40.0f;     // the square follows when the player is this far off centre
    // the deepest a pipe counts: waves top out at sqrt(g kHmax) ~1.1 m/s --
    // 0.125, not 0.5 (~2.2 m/s): user 2026-10-06, "slow down the waves in half"
    static constexpr float kHmax = 0.125f;
    static constexpr float kDamp = 0.997f;     // flux kept a substep
    static constexpr float kSpongeM = 3.0f;    // the border that settles back to rest
    static constexpr int kSubsteps = 2;
    static constexpr int kMaxSources = 8;
    // HOW HARD THE WIND'S WAVES PUSH THE WATER (V2_WATER_FORCE). 0 paints them
    // on top instead, which is the thing this exists to stop doing.
    static constexpr float kForce = 1.0f;

    bool init(const Falcor::ref<Falcor::Device> &device) {
        device_ = device;
        using Falcor::ResourceBindFlags;
        const ResourceBindFlags rw = ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess;
        // PARKED, IT HOLDS ONE COLUMN (2026-10-06 FPS pass): off by default, and
        // its four 1280 x 1280 textures were 46 MB of video memory on a card
        // the game runs within a few hundred MB of. waterSim.w = 0 keeps a 1 x 1
        // unread; V2_WATER_SIM=1 gets the full square.
        bool wantSim = false;
        if (const char *e = std::getenv("V2_WATER_SIM")) wantSim = e[0] != '0';
        const uint32_t n = wantSim ? kWaterSimRes : 1u;
        bed_ = device_->createTexture2D(n, n, Falcor::ResourceFormat::R32Float, 1, 1, nullptr, ResourceBindFlags::ShaderResource);
        rest_ = device_->createTexture2D(n, n, Falcor::ResourceFormat::R32Float, 1, 1, nullptr, ResourceBindFlags::ShaderResource);
        depth_ = device_->createTexture2D(n, n, Falcor::ResourceFormat::R32Float, 1, 1, nullptr, rw);
        flux_ = device_->createTexture2D(n, n, Falcor::ResourceFormat::RGBA32Float, 1, 1, nullptr, rw);
        bed_->setName("v2::simBed");
        rest_->setName("v2::simRest");
        depth_->setName("v2::simDepth");
        flux_->setName("v2::simFlux");
        // OFF BY DEFAULT since water v3 (render/watergrid.h) took its place;
        // V2_WATER_SIM=1 brings version 2 back
        off_ = true;
        if (const char *e = std::getenv("V2_WATER_SIM")) off_ = e[0] == '0';
        if (const char *e = std::getenv("V2_WATER_DROPS")) dropsPerS_ = float(std::atof(e));
        if (const char *e = std::getenv("V2_WATER_DROP_M")) dropM_ = float(std::atof(e));
        if (const char *e = std::getenv("V2_WATER_FORCE")) force_ = std::max(0.0f, float(std::atof(e)));
        try {
            fluxPass_ = Falcor::ComputePass::create(device_, "v1/shaders/WaterSim.cs.slang", "flux");
            depthPass_ = Falcor::ComputePass::create(device_, "v1/shaders/WaterSim.cs.slang", "depth");
        } catch (const std::exception &ex) {
            status_ = std::string("water sim shader did not compile: ") + ex.what();
            return false;
        }
        ready_ = !off_;
        status_ = off_ ? "off (water v2; V2_WATER_SIM=1 for it)" : "1280 x 1280 columns, 128 m, waiting for a centre";
        return true;
    }

    bool available() const { return ready_; }
    bool active() const { return live_; }
    const std::string &status() const { return status_; }
    const Falcor::ref<Falcor::Texture> &bed() const { return bed_; }
    const Falcor::ref<Falcor::Texture> &depth() const { return depth_; }
    // V6Params::waterSim: the square's corner (x, z), its side in metres, and w:
    // 0 no square, 1 live with the wind's waves painted on, 2 live and DRIVEN by them
    Falcor::float4 rect() const {
        return Falcor::float4(x0_, z0_, float(kWaterSimRes) * VOXEL_M, live_ ? (force_ > 0.0f ? 2.0f : 1.0f) : 0.0f);
    }

    // ONCE A FRAME, on the main thread: start a square where there is none,
    // move it when the player has walked off, and take a finished one in.
    // `terrain` is read on a worker until that job is done.
    void follow(const VoxelTerrain &terrain, float px, float pz, Falcor::RenderContext *ctx) {
        if (!ready_) return;
        if (job_.valid() && job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) adopt(ctx);
        if (job_.valid()) return;
        const float half = 0.5f * float(kWaterSimRes) * VOXEL_M;
        const float cx = x0_ + half, cz = z0_ + half;
        if (started_ && std::fabs(px - cx) < kMoveM && std::fabs(pz - cz) < kMoveM) return;
        started_ = true;
        const int i0 = int(std::floor(px / VOXEL_M)) - int(kWaterSimRes / 2);
        const int j0 = int(std::floor(pz / VOXEL_M)) - int(kWaterSimRes / 2);
        job_ = std::async(std::launch::async, [&terrain, i0, j0] { return measure(terrain, i0, j0); });
    }

    // A DISTURBANCE this frame: world (x, z), radius metres, metres of water
    // pushed aside at its centre. Up to kMaxSources; the rest are dropped.
    void push(float x, float z, float radiusM, float metres) {
        if (!live_ || int(src_.size()) >= kMaxSources) return;
        src_.push_back(Falcor::float4((x - x0_) / VOXEL_M, (z - z0_) / VOXEL_M, radiusM / VOXEL_M, metres));
    }
    // Is (x, z) lake in the square, and how deep was it at rest?
    float restDepthAt(float x, float z) const {
        if (!live_) return 0.0f;
        const int i = int(std::floor((x - x0_) / VOXEL_M)), j = int(std::floor((z - z0_) / VOXEL_M));
        if (i < 0 || j < 0 || i >= int(kWaterSimRes) || j >= int(kWaterSimRes)) return 0.0f;
        return restCpu_[size_t(j) * kWaterSimRes + size_t(i)];
    }
    float restSurfaceAt(float x, float z) const {
        if (!live_) return -1e9f;
        const int i = int(std::floor((x - x0_) / VOXEL_M)), j = int(std::floor((z - z0_) / VOXEL_M));
        if (i < 0 || j < 0 || i >= int(kWaterSimRes) || j >= int(kWaterSimRes)) return -1e9f;
        const size_t k = size_t(j) * kWaterSimRes + size_t(i);
        return bedCpu_[k] + restCpu_[k];
    }

    // THE FRAME'S WATER: test drops (V2_WATER_DROPS per second, near `eye`),
    // then kSubsteps of flux and depth. Before the trace.
    void step(Falcor::RenderContext *ctx, float dt, float eyeX, float eyeZ, const WaterWaves *waves) {
        if (!live_ || !ctx) {
            src_.clear();
            return;
        }
        if (dropsPerS_ > 0.0f) {
            dropAcc_ += dropsPerS_ * std::min(dt, 0.1f);
            while (dropAcc_ >= 1.0f) {
                dropAcc_ -= 1.0f;
                // somewhere wet within 14 m of the eye
                for (int tries = 0; tries < 12; ++tries) {
                    const float a = 6.2831853f * rnd(), r = 3.0f + 11.0f * std::sqrt(rnd());
                    const float x = eyeX + r * std::cos(a), z = eyeZ + r * std::sin(a);
                    if (restDepthAt(x, z) > 0.3f) {
                        push(x, z, (0.25f + 0.2f * rnd()) * std::max(1.0f, dropM_ / 0.15f), dropM_ * (0.8f + 0.5f * rnd()));
                        break;
                    }
                }
            }
        }
        static const bool kLog = std::getenv("V2_WATER_LOG") != nullptr;
        if (kLog) {
            static double acc = 0.0;
            static int pushes = 0;
            acc += dt, pushes += int(src_.size());
            if (acc >= 2.0) {
                // WHAT THE WATER IS DOING: the whole depth read back (a stall,
                // the log's only) against rest -- how far it moved, and any
                // column the step has broken
                const std::vector<uint8_t> raw = ctx->readTextureSubresource(depth_.get(), 0);
                const float *dd = reinterpret_cast<const float *>(raw.data());
                float up = 0.0f, down = 0.0f;
                double sq = 0.0;
                int bad = 0, over5 = 0, deep = 0;
                for (size_t k = 0; k < restCpu_.size() && k * 4 < raw.size(); ++k) {
                    const float v = dd[k];
                    if (!(v == v) || v > 100.0f) { ++bad; continue; }
                    const float dv = v - restCpu_[k];
                    up = std::max(up, dv), down = std::min(down, dv);
                    over5 += std::fabs(dv) > 0.05f;
                    if (restCpu_[k] > 1.0f) sq += double(dv) * dv, ++deep;   // open water: the swell's RMS
                }
                std::printf("water sim: %d disturbances in %.1f s, square %s | depth vs rest: +%.3f / %.3f m, rms %.3f m "
                            "over %d deep columns, %d off by >5 cm, %d broken\n",
                            pushes, acc, live_ ? "live" : "idle", up, down, deep ? std::sqrt(sq / deep) : 0.0, deep,
                            over5, bad);
                std::fflush(stdout);
                acc = 0.0, pushes = 0;
            }
        }
        const float sub = std::clamp(dt, 0.0f, 1.0f / 30.0f) / float(kSubsteps);
        for (int s = 0; s < kSubsteps; ++s) {
            auto setCB = [&](const Falcor::ShaderVar &var) {
                var["gSimBed"].setTexture(bed_);
                var["gSimRest"].setTexture(rest_);
                var["gSimDepthRW"].setUav(depth_->getUAV(0));
                var["gSimFlux"].setUav(flux_->getUAV(0));
                auto cb = var["SimCB"];
                cb["gRes"] = uint32_t(kWaterSimRes);
                cb["gDt"] = sub;
                cb["gCell"] = VOXEL_M;
                cb["gHmax"] = kHmax;
                cb["gDamp"] = kDamp;
                cb["gSources"] = uint32_t(src_.size());
                cb["gSponge"] = kSpongeM / VOXEL_M;
                cb["gApply"] = uint32_t(s == 0 ? 1u : 0u);
                const bool driven = waves && waves->available() && force_ > 0.0f;
                cb["gOrigin"] = Falcor::float2(x0_, z0_);
                cb["gForce"] = driven ? force_ : 0.0f;
                cb["gTile0"] = kWaveTile0;
                cb["gTile1"] = kWaveTile1;
                if (waves && waves->tile(0)) {
                    var["gWaveTex0"].setTexture(waves->tile(0));
                    var["gWaveTex1"].setTexture(waves->tile(1));
                    var["gWaveSamp"] = waves->sampler();
                }
                for (size_t i = 0; i < size_t(kMaxSources); ++i)
                    cb["gSrc"][i] = i < src_.size() ? src_[i] : Falcor::float4(0.0f);
            };
            setCB(fluxPass_->getRootVar());
            fluxPass_->execute(ctx, kWaterSimRes, kWaterSimRes, 1);
            ctx->uavBarrier(flux_.get());
            setCB(depthPass_->getRootVar());
            depthPass_->execute(ctx, kWaterSimRes, kWaterSimRes, 1);
            ctx->uavBarrier(depth_.get());
        }
        src_.clear();
    }

  private:
    struct Square {
        int i0 = 0, j0 = 0;
        std::vector<float> bed, rest;
        double ms = 0.0;
        int wet = 0;
    };

    // THE BED AND THE STILL DEPTH of every column, from the terrain's own rules.
    static Square measure(const VoxelTerrain &terrain, int i0, int j0) {
        const auto t0 = std::chrono::steady_clock::now();
        Square q;
        q.i0 = i0, q.j0 = j0;
        const size_t n = kWaterSimRes;
        q.bed.assign(n * n, 0.0f);
        q.rest.assign(n * n, 0.0f);
        std::vector<int> rows(n);
        std::iota(rows.begin(), rows.end(), 0);
        std::atomic<int> wet{0};
        std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int r) {
            TerrainMemo memo;
            int w = 0;
            for (size_t c = 0; c < n; ++c) {
                const int i = i0 + int(c), j = j0 + r;
                const int h = terrain.heightVox(i, j, memo);
                int line = 0;
                const bool lake = terrain.lakeColumn(i, j, memo, &line) && line > h;
                const size_t k = size_t(r) * n + c;
                q.bed[k] = float(h) * VOXEL_M;
                q.rest[k] = lake ? float(line - h) * VOXEL_M : 0.0f;
                w += lake;
            }
            wet.fetch_add(w, std::memory_order_relaxed);
        });
        q.wet = wet.load();
        q.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return q;
    }

    void adopt(Falcor::RenderContext *ctx) {
        Square q = job_.get();
        job_ = {};
        if (!ctx) return;
        x0_ = float(q.i0) * VOXEL_M, z0_ = float(q.j0) * VOXEL_M;
        ctx->updateTextureData(bed_.get(), q.bed.data());
        ctx->updateTextureData(rest_.get(), q.rest.data());
        ctx->updateTextureData(depth_.get(), q.rest.data());   // the water starts at rest
        std::vector<float> zero(size_t(kWaterSimRes) * kWaterSimRes * 4, 0.0f);
        ctx->updateTextureData(flux_.get(), zero.data());
        bedCpu_ = std::move(q.bed);
        restCpu_ = std::move(q.rest);
        live_ = q.wet > 0;   // a square with no lake in it costs nothing
        char b[160];
        std::snprintf(b, sizeof b, "128 m square at %.0f %.0f, %d wet columns, measured in %.0f ms%s", x0_, z0_, q.wet,
                      q.ms, live_ ? "" : " -- no lake here, idle");
        status_ = b;
        std::printf("water sim: %s\n", b);
        std::fflush(stdout);
    }

    float rnd() {
        seed_ ^= seed_ << 13, seed_ ^= seed_ >> 17, seed_ ^= seed_ << 5;
        return float(seed_) * 2.3283064e-10f;
    }

    Falcor::ref<Falcor::Device> device_;
    Falcor::ref<Falcor::ComputePass> fluxPass_, depthPass_;
    Falcor::ref<Falcor::Texture> bed_, rest_, depth_, flux_;
    std::future<Square> job_;
    std::vector<float> bedCpu_, restCpu_;
    std::vector<Falcor::float4> src_;
    float x0_ = 0.0f, z0_ = 0.0f;
    float dropsPerS_ = 0.0f, dropAcc_ = 0.0f, dropM_ = 0.15f;
    float force_ = kForce;
    uint32_t seed_ = 0x2545F491u;
    bool ready_ = false, live_ = false, started_ = false, off_ = false;
    std::string status_ = "not initialised";
};

}  // namespace v2
