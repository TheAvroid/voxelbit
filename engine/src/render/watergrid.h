// ---------------------------------------------------------------------------
// watergrid.h -- the water as voxel columns round the eye (water v3).
//
// (2026-10-06, user: "voxelize the sea of thieves water to the 10cm format",
// after "the problem with the current water is that its flat, with waves built
// on top of it" and "why is the distance limited?".)
//
// THREE NESTED LEVELS of kGridRes x kGridRes columns -- 10 cm over 102 m, 40 cm
// over 410 m, 1.6 m over 1.6 km -- each holding its columns' BED and STILL
// LINE (measured once, on a worker, from the terrain's own column rules) and,
// every frame, its water TOPS: the ocean (render/oceanfft.h) laid on the still
// line and floored to 10 cm (shaders/WaterGrid.cs.slang), with a max pyramid
// over them. The tracer walks that pyramid (TraceWater.slang, traceWaterGrid):
// whole metres of open air are skipped in one step, and where it reaches a
// column it meets a real voxel box -- top or side. So:
//   * the water has no flat lid under it any more -- a trough is water gone,
//     down to the bed if need be, and a bed it uncovers is dry;
//   * the swell reaches as far as the eye does, not a 128 m square;
//   * a column is a column at every level: the far levels' cells are wider,
//     their steps still 10 cm tall.
// A level follows the eye: moved a quarter of its side off centre, it is
// measured again on a worker and swapped in whole.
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
#include <execution>
#include <future>
#include <numeric>
#include <string>
#include <vector>

#include "../../shaders/Shared.slang"
#include "render/oceanfft.h"
#include "render/surfsim.h"
#include "render/surfwaves.h"
#include "world/voxelworld.h"

namespace v2 {

class WaterGrid {
  public:
    static constexpr int kLevels = 3;
    static constexpr uint32_t kRes = kGridRes;
    static constexpr uint32_t kMips = 11;   // 1024 down to 1

    static float cellOf(int l) { return l == 0 ? 0.1f : l == 1 ? 0.4f : 1.6f; }

    bool init(const Falcor::ref<Falcor::Device> &device) {
        device_ = device;
        using Falcor::ResourceBindFlags;
        const std::vector<float> dry(size_t(kRes) * kRes, kGridNoWater);
        for (int l = 0; l < kLevels; ++l) {
            Level &v = lv_[l];
            v.bed = device_->createTexture2D(kRes, kRes, Falcor::ResourceFormat::R32Float, 1, 1, dry.data(),
                                             ResourceBindFlags::ShaderResource);
            v.rest = device_->createTexture2D(kRes, kRes, Falcor::ResourceFormat::R32Float, 1, 1, dry.data(),
                                              ResourceBindFlags::ShaderResource);
            v.surf = device_->createTexture2D(kRes, kRes, Falcor::ResourceFormat::R32Float, 1, kMips, nullptr,
                                              ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess);
            v.surf->setName("v2::waterTops");
        }
        // EACH LEVEL'S FOAM a column (the surf's, or the wave model's), and
        // level 0's barrels: the water under a lip and the lip's underside
        const std::vector<float> none(size_t(kRes) * kRes, 0.0f);
        for (int l = 0; l < kLevels; ++l) {
            foam_[l] = device_->createTexture2D(kRes, kRes, Falcor::ResourceFormat::R32Float, 1, 1, none.data(),
                                                ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess);
            foam_[l]->setName("v2::waterFoam");
        }
        const std::vector<float> noLip(size_t(kRes) * kRes * 2, kGridNoWater);
        lip0_ = device_->createTexture2D(kRes, kRes, Falcor::ResourceFormat::RG32Float, 1, 1, noLip.data(),
                                         ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess);
        lip0_->setName("v2::waterLip0");
        // LEVEL 0'S FOAM MAP: each 10 cm column's distance to the bank (m), -1
        // where it is not water to foam on -- see measure()
        const std::vector<float> noBank(size_t(kRes) * kRes, -1.0f);
        bank0_ = device_->createTexture2D(kRes, kRes, Falcor::ResourceFormat::R32Float, 1, 1, noBank.data(),
                                          ResourceBindFlags::ShaderResource);
        bank0_->setName("v2::waterBank0");
        surf_.init(device_);
        surfw_.init(device_);
        try {
            surface_ = Falcor::ComputePass::create(device_, "v1/shaders/WaterGrid.cs.slang", "surface");
            maxDown_ = Falcor::ComputePass::create(device_, "v1/shaders/WaterGrid.cs.slang", "maxDown");
        } catch (const std::exception &ex) {
            status_ = std::string("water grid shader did not compile: ") + ex.what();
            return false;
        }
        ready_ = true;
        status_ = "3 levels x 1024^2 columns (10 cm / 40 cm / 1.6 m); waves: " + surf_.status();
        return true;
    }

    bool available() const { return ready_; }
    const std::string &status() const { return status_; }
    const Falcor::ref<Falcor::Texture> &tops(int l) const { return lv_[l].surf; }
    const Falcor::ref<Falcor::Texture> &rest(int l) const { return lv_[l].rest; }
    const Falcor::ref<Falcor::Texture> &foam(int l) const { return foam_[l]; }
    const Falcor::ref<Falcor::Texture> &lip0() const { return lip0_; }
    const Falcor::ref<Falcor::Texture> &bank0() const { return bank0_; }   // the shore foam's map
    const Falcor::ref<Falcor::Texture> &bed(int l) const { return lv_[l].bed; }   // the tracer's column floors
    // V6Params::waterGrid[l]: corner (x, z), column size, 1 while it holds a measured square
    Falcor::float4 rect(int l) const {
        const Level &v = lv_[l];
        return Falcor::float4(v.x0, v.z0, cellOf(l), v.live && ready_ ? 1.0f : 0.0f);
    }

    // ONCE A FRAME on the main thread: take in finished measurements, start
    // new ones where the eye has walked a quarter of a level off its centre.
    void follow(const VoxelTerrain &terrain, float px, float pz, Falcor::RenderContext *ctx, float py = 0.0f,
                int levels = kLevels) {
        if (!ready_ || !ctx) return;
        eyeX_ = px, eyeZ_ = pz, eyeY_ = py;
        terrain_ = &terrain;
        for (int l = 0; l < levels; ++l) {
            Level &v = lv_[l];
            if (v.job.valid() && v.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) adopt(l, ctx);
            if (v.job.valid()) continue;
            const float side = float(kRes) * cellOf(l);
            if (v.started && std::fabs(px - (v.x0 + 0.5f * side)) < 0.25f * side &&
                std::fabs(pz - (v.z0 + 0.5f * side)) < 0.25f * side)
                continue;
            v.started = true;
            // snapped to 16 columns, so a level's columns stay on one lattice as it moves
            const float snap = 16.0f * cellOf(l);
            const float x0 = std::floor((px - 0.5f * side) / snap) * snap;
            const float z0 = std::floor((pz - 0.5f * side) / snap) * snap;
            const float cell = cellOf(l);
            v.job = std::async(std::launch::async, [&terrain, x0, z0, cell] { return measure(terrain, x0, z0, cell); });
        }
    }

    // THE FRAME'S WATER TOPS, every live level, and their max pyramids.
    void update(Falcor::RenderContext *ctx, const OceanFFT &ocean, float gain, float swampX, float tropicsX, float dt = 0.0f) {
        if (!ready_ || !ctx) return;
        logStats(ctx, ocean);
        // THE WAVE MODEL round the eye, stepped before the columns read it
        if (surf_.available() && terrain_) {
            surf_.follow(*terrain_, eyeX_, eyeZ_, tropicsX, ctx);
            surf_.step(ctx, dt, ocean.windSpeed(), ocean.windDirX(), ocean.windDirZ());
        }
        const bool simLive = surf_.live();
        // THE SURF (water v5): the time-to-shore field round the eye, and the swell's clock
        if (terrain_) surfw_.follow(*terrain_, eyeX_, eyeZ_, tropicsX, ctx);
        surfw_.tick(dt);
        const bool surfLive = surfw_.live();
        // THE OCEAN PAST THE MODEL'S SQUARE, as high as the model's sea state:
        // the open sea's real height, and inland the fetch-limited one of the
        // water the eye is at -- so a pond the model holds still stays still
        // past its square too (user: "half the water is still and the other
        // half has waves"). Off the model, the old 1 and 1/3.
        const float oceanHs = std::max(ocean.significantHeight(), 0.05f);
        const float seaGain = simLive ? std::min(surf_.seaHs() / oceanHs, 1.0f) : 1.0f;
        const float lakeGain = simLive && !surf_.isSea() ? std::min(surf_.lakeHs() / oceanHs, 1.0f) : 0.33f * seaGain;
        // COARSEST FIRST: each finer level morphs into the next coarser one's
        // water along its edge (WaterGrid.cs.slang), so that one must be built
        // THE FAR LEVELS AT HALF RATE (2026-10-06, "it runs terrible"): level 0
        // every frame; the 40 cm and 1.6 m levels on alternate frames -- a
        // frame-old swell 50 m and more away is not something anyone sees
        ++updateTick_;
        for (int l = kLevels - 1; l >= 0; --l) {
            Level &v = lv_[l];
            if (!v.live) continue;
            if (l > 0 && v.built && (updateTick_ & 1u) != uint32_t(l - 1)) continue;
            v.built = true;
            const bool coarse = l + 1 < kLevels && lv_[l + 1].live;
            auto var = surface_->getRootVar();
            var["gCoarseTops"] = coarse ? lv_[l + 1].surf : v.bed;   // (bed: any texture, never read)
            var["GridCB"]["gCoarseOrigin"] = coarse ? Falcor::float2(lv_[l + 1].x0, lv_[l + 1].z0) : Falcor::float2(0.0f);
            var["GridCB"]["gCoarseCell"] = coarse ? cellOf(l + 1) : 1.0f;
            var["GridCB"]["gCoarseOn"] = coarse ? 1.0f : 0.0f;
            var["GridCB"]["gMorphM"] = coarse ? 80.0f * cellOf(l) : 0.0f;   // 8 m at 10 cm, 32 m at 40 cm
            var["gGridBed"] = v.bed;
            var["gGridRest"] = v.rest;
            var["gGridSurfOut"].setUav(v.surf->getUAV(0));
            var["gOcean0"] = ocean.disp(0);
            var["gOcean1"] = ocean.disp(1);
            var["gOcean2"] = ocean.disp(2);
            var["gOceanSamp"] = ocean.sampler();
            auto cb = var["GridCB"];
            cb["gOrigin"] = Falcor::float2(v.x0, v.z0);
            cb["gCell"] = cellOf(l);
            cb["gRes"] = kRes;
            cb["gTiles"] = Falcor::float3(kOceanTile0, kOceanTile1, kOceanTile2);
            // a 1.6 m column cannot hold the chop, a 40 cm one the finest of it
            cb["gCascades"] = uint32_t(l == 0 ? 3 : l == 1 ? 2 : 1);
            cb["gSwampX"] = swampX;
            cb["gTropicsX"] = tropicsX;
            cb["gGain"] = gain;
            cb["gShoalM"] = 5.0f;   // the sea comes to full height only 5 m deep: it calms toward a beach
            // the wave model, level 0's alone (its 20 cm cells are finer than level 1's)
            var["gSimState"] = simLive ? surf_.state() : ocean.disp(0);
            var["gSimOwn"] = simLive ? surf_.own() : v.bed;
            var["gGridFoamOut"].setUav(foam_[l]->getUAV(0));
            var["gGridLipOut"].setUav(lip0_->getUAV(0));
            var["gSurfTau"] = surfw_.tau();
            cb["gSurfOrigin"] = surfw_.origin();
            cb["gSurfCell"] = SurfWaves::kCell;
            cb["gSurfN"] = uint32_t(SurfWaves::kN);
            cb["gSurfTan"] = surfw_.tangent();
            cb["gSurfAlongK"] = surfw_.alongK();
            cb["gSurfOn"] = surfLive ? 1.0f : 0.0f;
            cb["gSurfDatum"] = surfw_.datum();
            cb["gSurfCycle"] = surfw_.cycle();
            cb["gSurfPeriod"] = SurfWaves::kPeriod;
            cb["gSurfSetH"] = SurfWaves::kSetH;
            cb["gWriteLip"] = l == 0 ? 1.0f : 0.0f;
            cb["gSimOrigin"] = surf_.origin();
            cb["gSimCell"] = SurfSim::kDx;
            cb["gSimN"] = SurfSim::kN;
            cb["gSimDatum"] = surf_.datum();
            cb["gSimOn"] = simLive && l == 0 ? 1.0f : 0.0f;
            cb["gSimEdgeM"] = surf_.edgeM();
            cb["gWriteFoam"] = l == 0 ? 1.0f : 0.0f;
            cb["gSeaGain"] = std::max(seaGain, 1e-4f);
            cb["gLakeGain"] = lakeGain;
            surface_->execute(ctx, kRes, kRes, 1);
            ctx->uavBarrier(foam_[l].get());
            if (l == 0) ctx->uavBarrier(lip0_.get());
            ctx->uavBarrier(v.surf.get());
            uint32_t res = kRes;
            for (uint32_t m = 1; m < kMips; ++m) {
                res = std::max(1u, res / 2u);
                auto mv = maxDown_->getRootVar();
                mv["gMipSrc"].setUav(v.surf->getUAV(m - 1));
                mv["gMipDst"].setUav(v.surf->getUAV(m));
                mv["GridCB"]["gDstRes"] = res;
                maxDown_->execute(ctx, res, res, 1);
                ctx->uavBarrier(v.surf.get());
            }
        }
    }

  private:
    // V2_WATER_LOG=1: every ~2 s, the ocean's heights and level 0's columns
    // against their still line, read back (a stall -- the log's only)
    void logStats(Falcor::RenderContext *ctx, const OceanFFT &ocean) {
        static const bool kLog = std::getenv("V2_WATER_LOG") != nullptr;
        if (!kLog) return;
        if (++logTick_ < 120) return;
        logTick_ = 0;
        for (int c = 0; c < OceanFFT::kCascades; ++c) {
            const std::vector<uint8_t> raw = ctx->readTextureSubresource(ocean.disp(c).get(), 0);
            const uint16_t *hh = reinterpret_cast<const uint16_t *>(raw.data());
            float lo = 1e9f, hi = -1e9f, lean = 0.0f, foam = 0.0f;
            double sq = 0.0;
            const size_t n = raw.size() / 8;
            for (size_t i = 0; i < n; ++i) {
                const float h = halfToFloat(hh[i * 4 + 1]);
                lo = std::min(lo, h), hi = std::max(hi, h), sq += double(h) * h;
                lean = std::max(lean, std::fabs(halfToFloat(hh[i * 4 + 0])));
                foam += halfToFloat(hh[i * 4 + 3]);
            }
            std::printf("ocean: cascade %d height %.3f..%.3f rms %.3f m, lean up to %.3f m, foam %.1f%% | Hs %.2f\n", c, lo,
                        hi, n ? std::sqrt(sq / double(n)) : 0.0, lean, n ? 100.0 * foam / double(n) : 0.0,
                        ocean.significantHeight());
        }
        if (lv_[0].live) {
            const std::vector<uint8_t> t = ctx->readTextureSubresource(lv_[0].surf.get(), 0);
            const std::vector<uint8_t> r = ctx->readTextureSubresource(lv_[0].rest.get(), 0);
            const float *tp = reinterpret_cast<const float *>(t.data());
            const float *rp = reinterpret_cast<const float *>(r.data());
            float lo = 1e9f, hi = -1e9f;
            int wet = 0, dry = 0;
            for (size_t i = 0; i < size_t(kRes) * kRes; ++i) {
                if (rp[i] <= kGridNoWater + 1.0f) continue;
                if (tp[i] <= kGridNoWater + 1.0f) { ++dry; continue; }
                lo = std::min(lo, tp[i] - rp[i]), hi = std::max(hi, tp[i] - rp[i]), ++wet;
            }
            std::printf("water grid: level 0 tops vs still line %.2f..%.2f m over %d columns, %d uncovered\n", lo, hi, wet, dry);
            // THE PYRAMID: mip 6 read back against the max of mip 0 over each block
            {
                const std::vector<uint8_t> m6 = ctx->readTextureSubresource(lv_[0].surf.get(), 6);
                const float *mp = reinterpret_cast<const float *>(m6.data());
                const uint32_t r6 = kRes >> 6;
                int bad = 0, cells = 0;
                float worstLow = 0.0f;
                for (uint32_t j = 0; j < r6; ++j)
                    for (uint32_t i = 0; i < r6; ++i) {
                        float mx = kGridNoWater;
                        for (uint32_t y = 0; y < 64; ++y)
                            for (uint32_t x = 0; x < 64; ++x) mx = std::max(mx, tp[size_t(j * 64 + y) * kRes + i * 64 + x]);
                        const float g = mp[size_t(j) * r6 + i];
                        ++cells;
                        if (g + 1e-3f < mx) ++bad, worstLow = std::max(worstLow, mx - g);
                    }
                std::printf("water grid: level 0 mip 6 vs its blocks: %d of %d cells below their max (worst %.2f m short)%s\n",
                            bad, cells, worstLow, m6.size() == size_t(r6) * r6 * 4 ? "" : " -- READBACK SIZE WRONG");
            }
            // THE WALK, ON THE CPU: TraceWater.slang's traceLevel line for line, on the
            // read-back pyramid, for a ray from the eye to the water 30 m west
            {
                std::vector<std::vector<float>> mips(kMips);
                for (uint32_t m = 0; m < kMips; ++m) {
                    const std::vector<uint8_t> mm = ctx->readTextureSubresource(lv_[0].surf.get(), m);
                    mips[m].assign(reinterpret_cast<const float *>(mm.data()),
                                   reinterpret_cast<const float *>(mm.data()) + mm.size() / 4);
                }
                const float ox = eyeX_, oz = eyeZ_, oy = eyeY_;
                const float tx0 = ox - 9.0f, tz0 = oz - 2.0f;
                const int ti = int((tx0 - lv_[0].x0) / 0.1f), tj = int((tz0 - lv_[0].z0) / 0.1f);
                const float ty = mips[0][size_t(tj) * kRes + size_t(ti)];
                float dx = tx0 - ox, dy = ty - oy, dz = tz0 - oz;
                const float dl = std::sqrt(dx * dx + dy * dy + dz * dz);
                dx /= dl, dy /= dl, dz /= dl;
                const float gx = lv_[0].x0, gz = lv_[0].z0;
                float tw = 1e-4f, t1 = dl + 20.0f;
                int m = 6, steps = 0;
                bool crossed = false;
                std::string why = "ran out of steps";
                for (int it = 0; it < 1024 && tw < t1; ++it, ++steps) {
                    const float px = ox + dx * tw, pz = oz + dz * tw;
                    const float cs = 0.1f * float(1u << m);
                    const int res = int(kRes >> m);
                    const int cx = int(std::floor((px - gx) / cs)), cz = int(std::floor((pz - gz) / cs));
                    if (cx < 0 || cz < 0 || cx >= res || cz >= res) { why = "left the level"; break; }
                    const float hmax = mips[m][size_t(cz) * size_t(res) + size_t(cx)];
                    const float cminx = gx + float(cx) * cs, cminz = gz + float(cz) * cs;
                    const float txe = dx > 0 ? (cminx + cs - ox) / dx : (dx < 0 ? (cminx - ox) / dx : 1e30f);
                    const float tze = dz > 0 ? (cminz + cs - oz) / dz : (dz < 0 ? (cminz - oz) / dz : 1e30f);
                    const float tExit = std::max(std::min(std::min(txe, tze), t1), tw);
                    const float yA = oy + dy * tw, yB = oy + dy * tExit;
                    if (it < 12 || std::min(yA, yB) <= hmax)
                        if (it < 40)
                            std::printf("  walk it %d m %d cell %d,%d hmax %.2f tw %.2f..%.2f y %.2f..%.2f\n", it, m, cx, cz, hmax,
                                        tw, tExit, yA, yB);
                    if (std::min(yA, yB) > hmax) {
                        tw = tExit + 1e-4f + tExit * 1e-6f;
                        crossed = true;
                        int cnx = int(std::floor((ox + dx * tw - gx) / cs)), cnz = int(std::floor((oz + dz * tw - gz) / cs));
                        int cox = cx, coz = cz;
                        while (m < 9 && ((cnx >> 1) != (cox >> 1) || (cnz >> 1) != (coz >> 1))) ++m, cnx >>= 1, cnz >>= 1, cox >>= 1, coz >>= 1;
                        continue;
                    }
                    if (m > 0) { --m; continue; }
                    if (yA <= hmax) {
                        if (!crossed) { tw = tExit + 1e-4f + tExit * 1e-6f; crossed = true; continue; }
                        why = "SIDE hit";
                        break;
                    }
                    why = "TOP hit";
                    break;
                }
                std::printf("water grid: CPU walk eye (%.1f %.2f %.1f) to the water at %.1f %.2f %.1f (%.1f m): %s after %d steps, tw %.2f\n",
                            ox, oy, oz, tx0, ty, tz0, dl, why.c_str(), steps, tw);
            }
            // THE SEAM: level 0's border columns against level 1's columns at the same place
            if (lv_[1].live) {
                const std::vector<uint8_t> t1 = ctx->readTextureSubresource(lv_[1].surf.get(), 0);
                const std::vector<uint8_t> r1 = ctx->readTextureSubresource(lv_[1].rest.get(), 0);
                const float *tp1 = reinterpret_cast<const float *>(t1.data());
                const float *rp1 = reinterpret_cast<const float *>(r1.data());
                double sum = 0.0;
                float worst = 0.0f;
                int n = 0;
                for (uint32_t s = 0; s < kRes; s += 4) {
                    const uint32_t ij[4][2] = {{s, 0}, {s, kRes - 1}, {0, s}, {kRes - 1, s}};
                    for (const auto &e : ij) {
                        const size_t k0 = size_t(e[1]) * kRes + e[0];
                        if (tp[k0] <= kGridNoWater + 1.0f) continue;
                        const float wx = lv_[0].x0 + (float(e[0]) + 0.5f) * 0.1f, wz = lv_[0].z0 + (float(e[1]) + 0.5f) * 0.1f;
                        const int i1 = int(std::floor((wx - lv_[1].x0) / 0.4f)), j1 = int(std::floor((wz - lv_[1].z0) / 0.4f));
                        if (i1 < 0 || j1 < 0 || i1 >= int(kRes) || j1 >= int(kRes)) continue;
                        const size_t k1 = size_t(j1) * kRes + size_t(i1);
                        if (tp1[k1] <= kGridNoWater + 1.0f) continue;
                        const float dd = tp1[k1] - tp[k0];
                        sum += dd, worst = std::max(worst, std::fabs(dd)), ++n;
                    }
                }
                float lo1 = 1e9f, hi1 = -1e9f;
                for (size_t i = 0; i < size_t(kRes) * kRes; ++i)
                    if (rp1[i] > kGridNoWater + 1.0f && tp1[i] > kGridNoWater + 1.0f)
                        lo1 = std::min(lo1, tp1[i] - rp1[i]), hi1 = std::max(hi1, tp1[i] - rp1[i]);
                std::printf("water grid: seam 0|1 over %d border columns: level 1 minus level 0 mean %+.3f m, worst %.3f m | "
                            "level 1 tops vs still %.2f..%.2f\n",
                            n, n ? sum / n : 0.0, worst, lo1, hi1);
            }
            // a map round the eye, 1 m a character: '.' dry, '~' wet, '#' wet but uncovered
            const std::vector<uint8_t> bb = ctx->readTextureSubresource(lv_[0].bed.get(), 0);
            const float *bp = reinterpret_cast<const float *>(bb.data());
            const int ci = int((eyeX_ - lv_[0].x0) / 0.1f), cj = int((eyeZ_ - lv_[0].z0) / 0.1f);
            if (ci >= 0 && cj >= 0 && ci < int(kRes) && cj < int(kRes)) {
                const size_t k = size_t(cj) * kRes + size_t(ci);
                std::printf("water grid: at the eye (%.1f %.1f): bed %.2f, still %.2f, top %.2f\n", eyeX_, eyeZ_, bp[k], rp[k],
                            tp[k]);
            }
            for (int row = -15; row <= 15; ++row) {
                char line[72];
                int o = 0;
                for (int c = -32; c <= 32 && o < 70; ++c) {
                    const int i = ci + c * 10, j = cj + row * 10;
                    char ch = ' ';
                    if (i >= 0 && j >= 0 && i < int(kRes) && j < int(kRes)) {
                        const size_t k = size_t(j) * kRes + size_t(i);
                        ch = rp[k] <= kGridNoWater + 1.0f ? '.' : (tp[k] <= kGridNoWater + 1.0f ? '#' : '~');
                        if (c == 0 && row == 0) ch = '@';
                    }
                    line[o++] = ch;
                }
                line[o] = 0;
                std::printf("  %s\n", line);
            }
        }
        std::fflush(stdout);
    }
    static float halfToFloat(uint16_t h) {
        const uint32_t s = (h >> 15) & 1u, e = (h >> 10) & 31u, m = h & 1023u;
        float v = e == 0 ? std::ldexp(float(m), -24) : e == 31 ? 65504.0f : std::ldexp(float(m | 1024u), int(e) - 25);
        return s ? -v : v;
    }
    int logTick_ = 0;
    float eyeX_ = 0.0f, eyeZ_ = 0.0f, eyeY_ = 0.0f;

    struct Square {
        float x0 = 0.0f, z0 = 0.0f;
        std::vector<float> bed, rest, bank;
        int wet = 0;
        double ms = 0.0;
    };
    struct Level {
        float x0 = 0.0f, z0 = 0.0f;
        Falcor::ref<Falcor::Texture> bed, rest, surf;
        std::future<Square> job;
        bool live = false, started = false, built = false;
    };

    // THE BED AND THE STILL LINE under every column's centre, from the
    // terrain's own rules -- the ones the mesher builds the lakes from.
    static Square measure(const VoxelTerrain &terrain, float x0, float z0, float cell) {
        const auto t0 = std::chrono::steady_clock::now();
        Square q;
        q.x0 = x0, q.z0 = z0;
        const size_t n = kRes;
        q.bed.assign(n * n, 0.0f);
        q.rest.assign(n * n, kGridNoWater);
        std::vector<int> rows(n);
        std::iota(rows.begin(), rows.end(), 0);
        std::atomic<int> wet{0};
        std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int r) {
            TerrainMemo memo;
            int w = 0;
            for (size_t c = 0; c < n; ++c) {
                const int i = int(std::floor((x0 + (float(c) + 0.5f) * cell) / VOXEL_M));
                const int j = int(std::floor((z0 + (float(r) + 0.5f) * cell) / VOXEL_M));
                const int h = terrain.heightVox(i, j, memo);
                int line = 0;
                const bool lake = terrain.lakeColumn(i, j, memo, &line) && line > h;
                const size_t k = size_t(r) * n + c;
                // THE GROUND'S TOP FACE: voxel h is solid, so it ends at h + 1.
                // (h itself put every bed a voxel low -- a swash sheet one voxel
                // deep lay IN the sand's top face and drew black, 2026-10-06)
                q.bed[k] = float(h + 1) * VOXEL_M;
                if (lake) q.rest[k] = float(line) * VOXEL_M, ++w;
            }
            wet.fetch_add(w, std::memory_order_relaxed);
        });
        q.wet = wet.load();
        // THE SHORE FOAM'S MAP (2026-10-06, user: "I want the foam to rise up 1
        // voxel on the y axis, sitting above the water by 1 voxel"; and "the foam
        // has to remain on the 10cm grid at all times"): at 10 cm, each column's
        // distance to the bank in metres -- the bank being any column that is
        // not water at least 7 cm deep (dry ground, or a flat lying level with
        // the line) -- capped at 2 m, and -1 on the bank itself. The shader
        // decides a foam voxel from this and the voxel's centre alone, so every
        // ray agrees about every voxel. Two chamfer passes.
        if (cell < 0.15f) {
            const float INF = 1.0e9f, d1 = cell, d2 = cell * 1.41421356f;
            std::vector<float> &b = q.bank;
            b.assign(n * n, INF);
            for (size_t k = 0; k < n * n; ++k)
                if (!(q.rest[k] > kGridNoWater + 1.0f && q.rest[k] - q.bed[k] >= 0.07f)) b[k] = 0.0f;
            for (size_t r = 0; r < n; ++r)
                for (size_t c = 0; c < n; ++c) {
                    float &v = b[r * n + c];
                    if (c > 0) v = std::min(v, b[r * n + c - 1] + d1);
                    if (r > 0) v = std::min(v, b[(r - 1) * n + c] + d1);
                    if (r > 0 && c > 0) v = std::min(v, b[(r - 1) * n + c - 1] + d2);
                    if (r > 0 && c + 1 < n) v = std::min(v, b[(r - 1) * n + c + 1] + d2);
                }
            for (size_t r = n; r-- > 0;)
                for (size_t c = n; c-- > 0;) {
                    float &v = b[r * n + c];
                    if (c + 1 < n) v = std::min(v, b[r * n + c + 1] + d1);
                    if (r + 1 < n) v = std::min(v, b[(r + 1) * n + c] + d1);
                    if (r + 1 < n && c + 1 < n) v = std::min(v, b[(r + 1) * n + c + 1] + d2);
                    if (r + 1 < n && c > 0) v = std::min(v, b[(r + 1) * n + c - 1] + d2);
                }
            for (size_t k = 0; k < n * n; ++k) b[k] = b[k] <= 0.0f ? -1.0f : std::min(b[k], 2.0f);
        }
        q.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return q;
    }

    void adopt(int l, Falcor::RenderContext *ctx) {
        Level &v = lv_[l];
        Square q = v.job.get();
        v.job = {};
        v.x0 = q.x0, v.z0 = q.z0;
        ctx->updateTextureData(v.bed.get(), q.bed.data());
        ctx->updateTextureData(v.rest.get(), q.rest.data());
        if (l == 0 && !q.bank.empty()) ctx->updateTextureData(bank0_.get(), q.bank.data());
        v.live = true;
        v.built = false;   // a new square is built on the next frame, whatever its turn
        int onBank = 0, nearBank = 0;   // the shore foam's map: bank cells, and water within 2 m of one
        for (float b : q.bank) onBank += b < 0.0f ? 1 : 0, nearBank += (b >= 0.0f && b < 2.0f) ? 1 : 0;
        // V2_BANK_DUMP=<file.pgm>: level 0's bank map as an image (black bank, grey near, white open)
        if (const char *dump = std::getenv("V2_BANK_DUMP"); dump && l == 0 && !q.bank.empty() && onBank > 0)
            if (FILE *f = std::fopen(dump, "wb")) {
                std::fprintf(f, "P5 %u %u 255\n", kRes, kRes);
                for (float b : q.bank) std::fputc(b < 0.0f ? 0 : int(std::min(b, 2.0f) * 127.0f), f);
                std::fclose(f);
            }
        std::printf("water grid: level %d (%.1f m columns) at %.0f %.0f, %d wet, measured in %.0f ms | bank %d, near it %d\n", l,
                    cellOf(l), v.x0, v.z0, q.wet, q.ms, onBank, nearBank);
        std::fflush(stdout);
    }

    Falcor::ref<Falcor::Device> device_;
    Falcor::ref<Falcor::ComputePass> surface_, maxDown_;
    Level lv_[kLevels];
    SurfSim surf_;                               // water v4: the wave model round the eye
    SurfWaves surfw_;                            // water v5: the surf's time-to-shore field
    Falcor::ref<Falcor::Texture> foam_[kLevels]; // each level's foam a column
    Falcor::ref<Falcor::Texture> lip0_;          // level 0's barrels
    Falcor::ref<Falcor::Texture> bank0_;         // level 0's shore-foam map: metres to the bank
    const VoxelTerrain *terrain_ = nullptr;      // (follow's, for the model's measuring)
    uint32_t updateTick_ = 0;                    // the far levels alternate frames
    bool ready_ = false;
    std::string status_ = "not initialised";
};

}  // namespace v2
