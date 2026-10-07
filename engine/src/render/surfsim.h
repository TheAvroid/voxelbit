// ---------------------------------------------------------------------------
// surfsim.h -- the water round the eye as a real wave model (water v4).
//
// (2026-10-06, user: "I want realisitic voxelized waves that brush against
// the shore like natural waves do. then add the foam. the main thing is that
// its 10cm and voxelized", "the ocean waves are different then lake waves,
// and a pond is still", "we are going for realism".)
//
// Celeris's extended Boussinesq model (shaders/SurfSim.cs.slang) over a
// kN x kN square of kDx cells centred on the eye: the bed is measured from the
// terrain's own column rules, and the water then does what water does on it --
// shoals, turns to the shore, breaks and runs up the sand. WaterGrid lays its
// surface on the 10 cm columns (shaders/WaterGrid.cs.slang), so the swash is
// one voxel of water sliding up the beach and back.
//
// THE SEA STATE comes in through the edge and is not made up per place: it is
// what the wind can raise over the water it blows across (the JONSWAP fetch
// laws, from measured seas), plus, on the open sea, a swell from offshore.
//   * the Gulf: fully developed wind sea + swell (kSwellHs, kSwellTp);
//   * a lake: the fetch upwind sets the height and period -- Tahoe's 30 km
//     raise a real chop, a 1 km lake ripples;
//   * a pond: a few centimetres at sub-second periods, which the 10 cm grid
//     rounds to still water. Nobody tells it to be still; it is.
// V2_SURF=0 turns it off (the FFT ocean of render/oceanfft.h stays).
// ---------------------------------------------------------------------------
#pragma once

#include "Core/API/Device.h"
#include "Core/API/RenderContext.h"
#include "Core/API/Texture.h"
#include "Core/Pass/ComputePass.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <execution>
#include <future>
#include <map>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

#include "world/voxelworld.h"

namespace v2 {

class SurfSim {
  public:
    static constexpr uint32_t kN = 512;      // cells a side (SURF_N in the shader)
    static constexpr float kDx = 0.2f;       // metres a cell: 102 m, level 0's square
    static constexpr float kDmax = 3.0f;     // the model's bed goes no deeper: waves break in < 2 m, and depth sets the step
    static constexpr int kRelax = 40;        // the edge's relaxation zone, cells (8 m)
    static constexpr float kCourant = 0.2f;  // Celeris: ~0.25 for the predictor-corrector
    static constexpr float kSwellHs = 0.4f;  // the Gulf's swell, m: a summer swell's height
    static constexpr float kSwellTp = 8.0f;  //   and its period, s
    static constexpr float kInfil = 0.01f;   // dry sand drinks 1 cm of swash a second (coarse beach sand)
    static constexpr int kMaxSteps = 6;      // a frame's steps at most; past that the water runs slow, not wrong
    static constexpr int kComps = 6;         // components a sea system

    bool init(const Falcor::ref<Falcor::Device> &device) {
        // OFF unless asked for since water v5 (render/surfwaves.h) took the sea
        if (const char *e = std::getenv("V2_SURF"); !e || e[0] != '1') {
            status_ = "off (V2_SURF=1 runs it)";
            return false;
        }
        device_ = device;
        using Falcor::ResourceBindFlags;
        const ResourceBindFlags rw = ResourceBindFlags::ShaderResource | ResourceBindFlags::UnorderedAccess;
        const std::vector<float> zero(size_t(kN) * kN * 4, 0.0f);
        auto mk = [&](const char *name) {
            auto t = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::RGBA32Float, 1, 1, zero.data(), rw);
            t->setName(name);
            return t;
        };
        state_ = mk("v2::surfState"), newState_ = mk("v2::surfNew"), uvStar_ = mk("v2::surfUV"), curUV_ = mk("v2::surfCurUV");
        H_ = mk("v2::surfH"), U_ = mk("v2::surfU"), V_ = mk("v2::surfV"), C_ = mk("v2::surfC");
        xf_ = mk("v2::surfXF"), yf_ = mk("v2::surfYF");
        brk_ = mk("v2::surfBrk"), brkTmp_ = mk("v2::surfBrk2"), diss_ = mk("v2::surfDiss");
        dCorr_ = mk("v2::surfDudt"), pred_ = mk("v2::surfPred"), old_ = mk("v2::surfOld"), oldOld_ = mk("v2::surfOldOld");
        fgPred_ = mk("v2::surfFG"), fgOld_ = mk("v2::surfFGOld"), fgOldOld_ = mk("v2::surfFGOldOld");
        bottom_ = mk("v2::surfBottom"), coefX_ = mk("v2::surfCoefX"), coefY_ = mk("v2::surfCoefY");
        scratch_ = mk("v2::surfScratch");
        const std::vector<float> zero1(size_t(kN) * kN, 0.0f);
        own_ = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::R32Float, 1, 1, zero1.data(),
                                        ResourceBindFlags::ShaderResource);
        last_ = dCorr_;
        try {
            Falcor::DefineList d;
            d.add("SURF_N", std::to_string(kN));
            const char *f = "v1/shaders/SurfSim.cs.slang";
            faces_ = Falcor::ComputePass::create(device_, f, "faces", d);
            fluxes_ = Falcor::ComputePass::create(device_, f, "fluxes", d);
            breaking_ = Falcor::ComputePass::create(device_, f, "breaking", d);
            advance_ = Falcor::ComputePass::create(device_, f, "advance", d);
            boundary_ = Falcor::ComputePass::create(device_, f, "boundary", d);
            solveX_ = Falcor::ComputePass::create(device_, f, "solveX", d);
            solveY_ = Falcor::ComputePass::create(device_, f, "solveY", d);
            shift_ = Falcor::ComputePass::create(device_, f, "shift", d);
        } catch (const std::exception &ex) {
            status_ = std::string("surf shader did not compile: ") + ex.what();
            return false;
        }
        // THE SEAS' FIXED DRAWS: each component's share of the period, its
        // angle off the mean and its phase -- the same sea every run
        uint32_t seed = 0x3C6EF372u;
        auto rnd = [&seed]() {
            seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
            return (float(seed) + 0.5f) * 2.3283064e-10f;
        };
        for (auto &c : draw_) c = {0.8f + 0.45f * rnd(), rnd() * 2.0f - 1.0f, 6.2831853f * rnd()};
        ready_ = true;
        status_ = "Boussinesq " + std::to_string(kN) + "^2 x " + std::to_string(int(kDx * 100.0f)) + " cm (Celeris)";
        return true;
    }

    bool available() const { return ready_; }
    bool live() const { return ready_ && live_ && wet_; }
    const std::string &status() const { return status_; }
    // for shaders/WaterGrid.cs.slang
    const Falcor::ref<Falcor::Texture> &state() const { return state_; }
    const Falcor::ref<Falcor::Texture> &own() const { return own_; }
    Falcor::float2 origin() const { return Falcor::float2(x0_, z0_); }
    float datum() const { return datum_; }
    float edgeM() const { return float(kRelax) * kDx; }
    bool isSea() const { return sea_; }
    // THE SEA STATE'S HEIGHTS, for the FFT ocean past the square: the open sea's
    // (a fully developed wind sea and the swell together), and the inland
    // water's at this fetch
    float seaHs() const {
        const float U = std::max(windU_, 0.5f), ws = 0.243f * U * U / 9.81f;
        return std::sqrt(ws * ws + kSwellHs * kSwellHs);
    }
    float lakeHs() const { return sea_ ? seaHs() : hsWind_; }

    // ONCE A FRAME: take a finished measurement in, start one where the eye
    // has walked a quarter of the square off its centre.
    void follow(const VoxelTerrain &terrain, float px, float pz, float tropicsX, Falcor::RenderContext *ctx) {
        if (!ready_ || !ctx) return;
        if (job_.valid() && job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) adopt(ctx);
        if (job_.valid()) return;
        const float side = float(kN) * kDx;
        if (started_ && std::fabs(px - (x0_ + 0.5f * side)) < 0.25f * side && std::fabs(pz - (z0_ + 0.5f * side)) < 0.25f * side)
            return;
        started_ = true;
        const float snap = 16.0f * kDx;
        const float x0 = std::floor((px - 0.5f * side) / snap) * snap;
        const float z0 = std::floor((pz - 0.5f * side) / snap) * snap;
        job_ = std::async(std::launch::async, [&terrain, x0, z0, tropicsX] { return measure(terrain, x0, z0, tropicsX); });
    }

    // THE FRAME'S WATER: as many model steps as the frame's time holds.
    void step(Falcor::RenderContext *ctx, float dt, float windU, float windX, float windZ) {
        if (!live() || !ctx) return;
        seaState(windU, windX, windZ);
        const float dtStep = kCourant * kDx / std::sqrt(9.81f * (kDmax + 2.0f * hsMax_));
        acc_ += std::clamp(dt, 0.0f, 0.1f);
        int n = int(acc_ / dtStep);
        if (n > kMaxSteps) n = kMaxSteps, acc_ = 0.0f;
        else acc_ -= float(n) * dtStep;
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < n; ++i) {
            time_ += double(dtStep);
            oneStep(ctx, dtStep);
        }
        stepsLogged_ += n;
        cpuMs_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (logOn() && ++logTick_ >= 120) {
            logTick_ = 0;
            logState(ctx);
            std::printf("surf: %s sea, wind %.1f m/s, fetch %.0f m | wind sea Hs %.2f m Tp %.1f s, swell Hs %.2f m | "
                        "dt %.4f s, %d steps over 120 frames, recording them %.2f ms a frame on the CPU\n",
                        sea_ ? "open" : "lake", windU, fetchNow_, hsWind_, tpWind_, sea_ ? kSwellHs : 0.0f, dtStep,
                        stepsLogged_, cpuMs_ / 120.0);
            stepsLogged_ = 0;
            cpuMs_ = 0.0;
            std::fflush(stdout);
        }
    }

  private:
    // V2_WATER_LOG: the model's water read back (a stall -- the log's only):
    // its surface, flows, foam and breaking, and a row of it toward the shore
    void logState(Falcor::RenderContext *ctx) {
        const std::vector<uint8_t> raw = ctx->readTextureSubresource(state_.get(), 0);
        const std::vector<uint8_t> braw = ctx->readTextureSubresource(brk_.get(), 0);
        const std::vector<uint8_t> bot = ctx->readTextureSubresource(bottom_.get(), 0);
        const float *s = reinterpret_cast<const float *>(raw.data());
        const float *b = reinterpret_cast<const float *>(braw.data());
        const float *B = reinterpret_cast<const float *>(bot.data());
        float eLo = 1e9f, eHi = -1e9f, pMax = 0.0f, fMax = 0.0f;
        double fSum = 0.0;
        int wet = 0, nan = 0, foamy = 0, brk = 0, runup = 0;
        size_t kMax = 0;
        for (size_t k = 0; k < size_t(kN) * kN; ++k) {
            const float e = s[k * 4], P = s[k * 4 + 1], Q = s[k * 4 + 2], f = s[k * 4 + 3];
            if (!(e == e) || !(P == P) || !(f == f)) { ++nan; continue; }
            const float h = e - B[k * 4 + 2];
            if (h <= 0.0005f) continue;
            ++wet;
            if (B[k * 4 + 2] > 0.0f) ++runup;
            eLo = std::min(eLo, e), eHi = std::max(eHi, e);
            if (std::sqrt(P * P + Q * Q) > pMax) pMax = std::sqrt(P * P + Q * Q), kMax = k;
            fMax = std::max(fMax, f), fSum += f;
            if (f > 0.1f) ++foamy;
            if (b[k * 4 + 2] > 0.0f) ++brk;
        }
        std::printf("surf: state eta %.2f..%.2f m, |flow| up to %.2f m2/s, %d wet (%d up the beach), foam mean %.3f max %.2f, "
                    "%d foamy, %d breaking, %d NaN\n",
                    eLo, eHi, pMax, wet, runup, wet ? fSum / wet : 0.0, fMax, foamy, brk, nan);
        // THE FASTEST CELL and its neighbours: bed / depth / P,Q -- where a blow-up starts
        {
            const int ci = int(kMax % kN), cj = int(kMax / kN);
            std::printf("surf: fastest at cell %d,%d (world %.1f %.1f), near-dry %.0f:\n", ci, cj, x0_ + (float(ci) + 0.5f) * kDx,
                        z0_ + (float(cj) + 0.5f) * kDx, B[kMax * 4 + 3]);
            for (int dj = -2; dj <= 2; ++dj) {
                std::string ln;
                char t2[64];
                for (int di = -2; di <= 2; ++di) {
                    const int i = std::clamp(ci + di, 0, int(kN) - 1), j = std::clamp(cj + dj, 0, int(kN) - 1);
                    const size_t k = size_t(j) * kN + size_t(i);
                    std::snprintf(t2, sizeof t2, " [B%5.2f h%5.2f %6.1f,%6.1f]", B[k * 4 + 2], s[k * 4] - B[k * 4 + 2], s[k * 4 + 1],
                                  s[k * 4 + 2]);
                    ln += t2;
                }
                std::printf("surf:  %s\n", ln.c_str());
            }
        }
        // the middle row: bed, surface, foam every 8 cells (1.6 m)
        const size_t r = kN / 2;
        std::string lb, le, lf;
        char tmp[16];
        for (size_t c = 0; c < kN; c += 8) {
            const size_t k = r * kN + c;
            std::snprintf(tmp, sizeof tmp, "%5.2f", B[k * 4 + 2]), lb += tmp;
            std::snprintf(tmp, sizeof tmp, "%5.2f", s[k * 4]), le += tmp;
            std::snprintf(tmp, sizeof tmp, "%5.2f", s[k * 4 + 3]), lf += tmp;
        }
        std::printf("surf: row bed  %s\nsurf: row eta  %s\nsurf: row foam %s\n", lb.c_str(), le.c_str(), lf.c_str());
    }

    static bool logOn() {
        static const bool on = std::getenv("V2_WATER_LOG") != nullptr;
        return on;
    }

    struct Domain {
        float x0 = 0.0f, z0 = 0.0f, datum = 0.0f;
        bool wet = false, sea = false;
        float shoreX = 1.0f, shoreZ = 0.0f;   // the way the swell runs: toward the shallows
        std::array<float, 16> fetch{};        // metres of the datum's water upwind, 16 ways
        std::vector<float> bottom, coefX, coefY, own;
        int wetCells = 0;
        double ms = 0.0;
    };

    // THE BED AND WHOSE WATER IS WHOSE, under every cell's centre.
    static Domain measure(const VoxelTerrain &terrain, float x0, float z0, float tropicsX) {
        const auto t0 = std::chrono::steady_clock::now();
        Domain q;
        q.x0 = x0, q.z0 = z0;
        const size_t n = kN;
        std::vector<float> bed(n * n), line(n * n, -1e4f);
        std::vector<int> rows(n);
        std::iota(rows.begin(), rows.end(), 0);
        std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int r) {
            TerrainMemo memo;
            for (size_t c = 0; c < n; ++c) {
                const int i = int(std::floor((x0 + (float(c) + 0.5f) * kDx) / VOXEL_M));
                const int j = int(std::floor((z0 + (float(r) + 0.5f) * kDx) / VOXEL_M));
                const int h = terrain.heightVox(i, j, memo);
                int w = 0;
                const size_t k = size_t(r) * n + c;
                bed[k] = float(h + 1) * VOXEL_M;   // the ground's top face (voxel h is solid)
                if (terrain.lakeColumn(i, j, memo, &w) && w > h) line[k] = float(w) * VOXEL_M;
            }
        });
        // THE DATUM: the still line most of the square's water stands at
        std::map<int, int> votes;
        for (size_t k = 0; k < n * n; ++k)
            if (line[k] > -1e3f) ++votes[int(std::lround(line[k] / VOXEL_M))];
        int best = 0, bestN = 0;
        for (const auto &[l, c] : votes)
            if (c > bestN) best = l, bestN = c;
        q.wet = bestN > 0;
        q.datum = float(best) * VOXEL_M;
        q.wetCells = bestN;
        const float cx = x0 + 0.5f * float(n) * kDx, cz = z0 + 0.5f * float(n) * kDx;
        q.sea = cx > tropicsX;   // the Gulf (TraceWater.slang's tropicsSeaAt seam)
        // THE BED, against the datum: its water to kDmax deep; dry ground never
        // below the line (it would fill); another water's cells stand as land
        std::vector<float> B(n * n);
        q.own.assign(n * n, 0.0f);
        double sx = 0.0, sz = 0.0, sw = 0.0;
        for (size_t k = 0; k < n * n; ++k) {
            const float rel = bed[k] - q.datum;
            const bool mine = line[k] > -1e3f && std::fabs(line[k] - q.datum) < 0.5f * VOXEL_M;
            if (mine) {
                B[k] = std::max(rel, -kDmax);
                q.own[k] = 1.0f;
                const float dep = std::min(-rel, 8.0f);
                const float px = (float(k % n) + 0.5f) * kDx - 0.5f * float(n) * kDx;
                const float pz = (float(k / n) + 0.5f) * kDx - 0.5f * float(n) * kDx;
                sx += double(px * dep), sz += double(pz * dep), sw += double(dep);
            } else if (line[k] > -1e3f) {
                B[k] = std::max(rel, 0.3f);
            } else {
                B[k] = std::max(rel, 0.02f);
                q.own[k] = 1.0f;
            }
        }
        // the swell comes from where the water is deepest, toward the shallows
        if (sw > 0.0) {
            const double l = std::sqrt(sx * sx + sz * sz);
            if (l > 1e-3 * sw) q.shoreX = -float(sx / l), q.shoreZ = -float(sz / l);
        }
        // THE BOTTOM TEXTURE: faces, centre, near-dry (no land within 3 cells)
        q.bottom.assign(n * n * 4, 0.0f);
        std::vector<uint8_t> land(n * n), landX(n * n);
        for (size_t k = 0; k < n * n; ++k) land[k] = B[k] >= 0.0f ? 1 : 0;
        for (size_t r = 0; r < n; ++r)
            for (size_t c = 0; c < n; ++c) {
                uint8_t m = 0;
                for (int o = -3; o <= 3 && !m; ++o) m = land[r * n + size_t(std::clamp(int(c) + o, 0, int(n) - 1))];
                landX[r * n + c] = m;
            }
        for (size_t r = 0; r < n; ++r)
            for (size_t c = 0; c < n; ++c) {
                uint8_t m = 0;
                for (int o = -3; o <= 3 && !m; ++o) m = landX[size_t(std::clamp(int(r) + o, 0, int(n) - 1)) * n + c];
                const size_t k = r * n + c;
                const float b = B[k];
                q.bottom[k * 4 + 0] = 0.5f * b + 0.5f * B[std::min(r + 1, n - 1) * n + c];
                q.bottom[k * 4 + 1] = 0.5f * b + 0.5f * B[r * n + std::min(c + 1, n - 1)];
                q.bottom[k * 4 + 2] = b;
                q.bottom[k * 4 + 3] = m ? -99.0f : 99.0f;
            }
        // THE DISPERSIVE SYSTEM'S COEFFICIENTS (Celeris Update_TriDiag_coef)
        q.coefX.assign(n * n * 4, 0.0f);
        q.coefY.assign(n * n * 4, 0.0f);
        const float Bc = 1.0f / 15.0f + 1.0f / 3.0f, dx2 = kDx * kDx;
        for (size_t r = 0; r < n; ++r)
            for (size_t c = 0; c < n; ++c) {
                const size_t k = r * n + c;
                const float d = -B[k];
                const bool dry = q.bottom[k * 4 + 3] < 0.0f;
                float *cx4 = &q.coefX[k * 4], *cy4 = &q.coefY[k * 4];
                cx4[1] = cy4[1] = 1.0f;
                if (!(c <= 2 || c >= n - 3 || dry)) {
                    const float ddx = (-B[k + 1] + B[k - 1]) / (2.0f * kDx);
                    cx4[0] = d * ddx / (6.0f * kDx) - Bc * d * d / dx2;
                    cx4[1] = 1.0f + 2.0f * Bc * d * d / dx2;
                    cx4[2] = -d * ddx / (6.0f * kDx) - Bc * d * d / dx2;
                }
                if (!(r <= 2 || r >= n - 3 || dry)) {
                    const float ddy = (-B[k + n] + B[k - n]) / (2.0f * kDx);
                    cy4[0] = d * ddy / (6.0f * kDx) - Bc * d * d / dx2;
                    cy4[1] = 1.0f + 2.0f * Bc * d * d / dx2;
                    cy4[2] = -d * ddy / (6.0f * kDx) - Bc * d * d / dx2;
                }
            }
        // THE FETCH: from the square's deepest water, metres of the same water
        // upwind each of 16 ways (4 m steps, to 30 km) -- what sizes a lake's sea
        if (q.wet && !q.sea) {
            size_t deep = 0;
            for (size_t k = 0; k < n * n; ++k)
                if (q.own[k] > 0.0f && B[k] < B[deep]) deep = k;
            const float ox = x0 + (float(deep % n) + 0.5f) * kDx, oz = z0 + (float(deep / n) + 0.5f) * kDx;
            const int lineVox = best;
            std::vector<int> dirs(16);
            std::iota(dirs.begin(), dirs.end(), 0);
            std::for_each(std::execution::par, dirs.begin(), dirs.end(), [&](int a) {
                TerrainMemo memo;
                const float an = 6.2831853f * float(a) / 16.0f;
                // upwind of a wind blowing toward `an` is the way back
                const float ux = -std::cos(an), uz = -std::sin(an);
                float s = 0.0f;
                for (; s < 30000.0f; s += 4.0f) {
                    const int i = int(std::floor((ox + ux * s) / VOXEL_M)), j = int(std::floor((oz + uz * s) / VOXEL_M));
                    int w = 0;
                    const int h = terrain.heightVox(i, j, memo);
                    if (!(terrain.lakeColumn(i, j, memo, &w) && w > h && std::abs(w - lineVox) <= 1)) break;
                }
                q.fetch[size_t(a)] = s;
            });
        } else {
            q.fetch.fill(1.0e6f);
        }
        // V2_WATER_LOG: where the shore is, 8 ways from the square's deepest water (to aim a camera at a beach)
        if (logOn() && q.wet) {
            TerrainMemo memo;
            size_t deepK = 0;
            float deepB = 1e9f;
            for (size_t k = 0; k < n * n; ++k)
                if (q.own[k] > 0.0f && line[k] > -1e3f && bed[k] - q.datum < deepB) deepB = bed[k] - q.datum, deepK = k;
            const float px0 = x0 + (float(deepK % n) + 0.5f) * kDx, pz0 = z0 + (float(deepK / n) + 0.5f) * kDx;
            std::printf("surf: deepest water in the square at %.0f %.0f, %.1f m deep\n", px0, pz0, -deepB);
            for (int a = 0; a < 8; ++a) {
                const float an = 6.2831853f * float(a) / 8.0f, ux = std::cos(an), uz = std::sin(an);
                for (float s = 0.0f; s < 3000.0f; s += 2.0f) {
                    const int i = int(std::floor((px0 + ux * s) / VOXEL_M)), j = int(std::floor((pz0 + uz * s) / VOXEL_M));
                    int w = 0;
                    const int h = terrain.heightVox(i, j, memo);
                    if (!(terrain.lakeColumn(i, j, memo, &w) && w > h)) {
                        // and how the ground climbs from it: 5, 10, 20, 40 m inland
                        float up[4];
                        const float at[4] = {5.0f, 10.0f, 20.0f, 40.0f};
                        for (int u = 0; u < 4; ++u)
                            up[u] = float(terrain.heightVox(int(std::floor((px0 + ux * (s + at[u])) / VOXEL_M)),
                                                            int(std::floor((pz0 + uz * (s + at[u])) / VOXEL_M)), memo)) * VOXEL_M -
                                    q.datum;
                        std::printf("surf: shore %3d deg at %.0f %.0f (%.0f m), ground %.1f m; inland +%.1f +%.1f +%.1f +%.1f\n",
                                    a * 45, px0 + ux * s, pz0 + uz * s, s, float(h) * VOXEL_M, up[0], up[1], up[2], up[3]);
                        break;
                    }
                }
            }
        }
        q.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return q;
    }

    void adopt(Falcor::RenderContext *ctx) {
        Domain q = job_.get();
        job_ = {};
        const bool carry = live_ && wet_ && q.wet && std::fabs(q.datum - datum_) < 0.05f && q.sea == sea_;
        const int sx = int(std::lround((q.x0 - x0_) / kDx)), sz = int(std::lround((q.z0 - z0_) / kDx));
        x0_ = q.x0, z0_ = q.z0, datum_ = q.datum, wet_ = q.wet, sea_ = q.sea;
        ++stamp_;   // the origin moved: every pass sets its constants again
        shoreX_ = q.shoreX, shoreZ_ = q.shoreZ, fetch_ = q.fetch;
        live_ = true;
        if (wet_) {
            ctx->updateTextureData(bottom_.get(), q.bottom.data());
            ctx->updateTextureData(coefX_.get(), q.coefX.data());
            ctx->updateTextureData(coefY_.get(), q.coefY.data());
            ctx->updateTextureData(own_.get(), q.own.data());
            // the water it held moves with it; a new square starts as still water with the sea on it
            const Falcor::int2 off = carry ? Falcor::int2(sx, sz) : Falcor::int2(1 << 20, 1 << 20);
            seaState(windU_, windX_, windZ_);
            shiftOne(ctx, state_, off, 1);
            shiftOne(ctx, uvStar_, off, 1);
            for (auto *t : {&brk_, &dCorr_, &pred_, &old_, &oldOld_, &fgOld_, &fgOldOld_}) shiftOne(ctx, *t, off, 0);
            last_ = dCorr_;   // (the shift swapped the textures under it)
            if (!carry) acc_ = 0.0f;
        }
        std::printf("surf: square at %.0f %.0f, still line %.1f m, %d wet cells, %s, measured in %.0f ms%s\n", x0_, z0_, datum_,
                    q.wetCells, sea_ ? "open sea" : "inland water", q.ms, carry ? " (water carried over)" : "");
        std::fflush(stdout);
    }

    // THE SEA COMING IN, as components for the relaxation zone
    void seaState(float windU, float windX, float windZ) {
        windU_ = windU, windX_ = windX, windZ_ = windZ;
        const float g = 9.81f, U = std::max(windU, 0.5f);
        const float wl = std::sqrt(windX * windX + windZ * windZ);
        const float dirW = wl > 1e-4f ? std::atan2(windZ, windX) : 0.0f;
        // the fetch the wind blows over now, between the two nearest of the 16
        float a = dirW / 6.2831853f * 16.0f;
        a -= std::floor(a / 16.0f) * 16.0f;
        const int a0 = int(a) % 16, a1 = (a0 + 1) % 16;
        const float F = sea_ ? 1.0e6f : fetch_[size_t(a0)] + (fetch_[size_t(a1)] - fetch_[size_t(a0)]) * (a - std::floor(a));
        fetchNow_ = F;
        // JONSWAP fetch-limited growth, capped at the fully developed sea
        const float x = g * F / (U * U);
        hsWind_ = std::min(0.0016f * std::sqrt(x), 0.243f) * U * U / g;
        tpWind_ = std::min(0.286f * std::cbrt(x), 7.69f) * U / g;
        nWaves_ = 0;
        hsMax_ = hsWind_;
        auto add = [&](float Hs, float Tp, float dir, float spread, int first) {
            const float amp = Hs / 4.0f * std::sqrt(2.0f / float(kComps));
            for (int i = 0; i < kComps && nWaves_ < 16; ++i) {
                const auto &d = draw_[size_t(first + i)];
                const float T = Tp * d[0];
                // too short for the cells to carry (under 8 a wavelength): it is not there
                if (g * T * T / 6.2831853f < 8.0f * kDx || amp < 0.004f) continue;
                const float om = 6.2831853f / T;
                const double ph = std::fmod(double(d[2]) + double(om) * time_, 6.283185307179586);
                waves_[size_t(nWaves_++)] = Falcor::float4(amp, om, dir + spread * d[1], float(ph));
            }
        };
        add(hsWind_, tpWind_, dirW, 0.6f, 0);
        if (sea_) {
            add(kSwellHs, kSwellTp, std::atan2(shoreZ_, shoreX_), 0.25f, kComps);
            hsMax_ = std::max(hsMax_, kSwellHs);
        }
    }

    // THE CONSTANTS: what never changes is set once a pass (again after the
    // square moves); a dispatch sets only its step, clock and stage -- by name
    // each is a reflection lookup, and ~40 of them on ~80 dispatches a frame
    // cost the main thread ~8 ms
    void setCB(const Falcor::ShaderVar &var, float dtStep, int pred, const Falcor::ComputePass *p) {
        auto cb = var["SurfCB"];
        int &st = cbStamp_[p];
        if (st != stamp_) {
            st = stamp_;
            cb["gN"] = int(kN);
            cb["gDx"] = kDx;
            cb["gOrigin"] = Falcor::float2(x0_, z0_);
            cb["gBcoef"] = 1.0f / 15.0f;
            cb["gDelta"] = 0.0005f;
            cb["gEps"] = 0.0005f * 0.0005f;
            cb["gBaseDepth"] = kDmax;
            cb["gTwoTheta"] = 2.0f * 2.0f;
            cb["gFoamDecay"] = 0.12f;   // foam lace lasts ~8 s (Celeris 0.02 kept it ~50 s)
            cb["gFoamDisp"] = 0.05f;
            cb["gDmax"] = kDmax;
            cb["gDeltaBreak"] = 2.0f;
            cb["gTStar"] = 5.0f;
            cb["gDzdtI"] = 0.5f;
            cb["gDzdtF"] = 0.15f;
            cb["gRelax"] = kRelax;
            cb["gInfil"] = kInfil;
        }
        cb["gDt"] = dtStep;
        cb["gTime"] = float(std::fmod(time_, 3600.0)) + 10.0f;
        cb["gPred"] = pred;
        // the sea coming in: only the passes that make it
        if (p == boundary_.get() || p == shift_.get()) {
            cb["gWaves"] = nWaves_;
            auto w = cb["gWave"];
            for (size_t i = 0; i < 16; ++i) w[i] = int(i) < nWaves_ ? waves_[i] : Falcor::float4(0.0f);
        }
        if (p == shift_.get()) {
            cb["gShift"] = shiftNow_;
            cb["gShiftMode"] = shiftMode_;
        }
    }

    void run(Falcor::RenderContext *ctx, const Falcor::ref<Falcor::ComputePass> &p, float dtStep, int pred,
             std::initializer_list<std::pair<const char *, Falcor::ref<Falcor::Texture>>> in,
             std::initializer_list<std::pair<const char *, Falcor::ref<Falcor::Texture>>> out, uint32_t gx = kN, uint32_t gy = kN) {
        auto var = p->getRootVar();
        setCB(var, dtStep, pred, p.get());
        for (const auto &[name, t] : in) var[name] = t;
        for (const auto &[name, t] : out) var[name].setUav(t->getUAV(0));
        p->execute(ctx, gx, gy, 1);
        for (const auto &[name, t] : out) ctx->uavBarrier(t.get());
    }

    void shiftOne(Falcor::RenderContext *ctx, Falcor::ref<Falcor::Texture> &t, Falcor::int2 off, int mode) {
        shiftNow_ = off, shiftMode_ = mode;
        run(ctx, shift_, 0.01f, 1, {{"gState", t}, {"gBottom", bottom_}}, {{"gOut0", scratch_}});
        std::swap(t, scratch_);
        shiftNow_ = Falcor::int2(0), shiftMode_ = 0;
    }

    // ONE STEP: Celeris's predictor and corrector, pass for pass
    void oneStep(Falcor::RenderContext *ctx, float dtS) {
        for (int pc = 1; pc <= 2; ++pc) {
            if (pc == 2) std::swap(state_, newState_);   // the corrector works from the predicted water
            run(ctx, faces_, dtS, pc, {{"gState", state_}, {"gBottom", bottom_}},
                {{"gOut0", H_}, {"gOut1", U_}, {"gOut2", V_}, {"gOut3", C_}});
            run(ctx, fluxes_, dtS, pc, {{"gState", state_}, {"gBottom", bottom_}, {"gH", H_}, {"gU", U_}, {"gV", V_}, {"gC", C_}},
                {{"gOut0", xf_}, {"gOut1", yf_}});
            run(ctx, breaking_, dtS, pc,
                {{"gState", state_}, {"gBottom", bottom_}, {"gDudt", last_}, {"gXFlux", xf_}, {"gYFlux", yf_}, {"gBreak", brk_}},
                {{"gOut0", diss_}, {"gOut1", brkTmp_}});
            std::swap(brk_, brkTmp_);
            const Falcor::ref<Falcor::Texture> dOut = pc == 1 ? pred_ : dCorr_;
            run(ctx, advance_, dtS, pc,
                {{"gState", state_}, {"gBottom", bottom_}, {"gXFlux", xf_}, {"gYFlux", yf_}, {"gOld", old_}, {"gOldOld", oldOld_},
                 // (the predictor writes pred_, so reads it not: any other texture)
                 {"gPredicted", pc == 1 ? old_ : pred_}, {"gFGOldOld", fgOldOld_}, {"gUVStar", uvStar_}, {"gBreak", brk_}, {"gDiss", diss_}},
                {{"gOut0", curUV_}, {"gOut1", dOut}, {"gOut2", fgPred_}});
            last_ = dOut;
            run(ctx, boundary_, dtS, pc, {{"gState", curUV_}, {"gBottom", bottom_}}, {{"gOut0", scratch_}});
            std::swap(curUV_, scratch_);
            run(ctx, solveX_, dtS, pc, {{"gCoef", coefX_}, {"gUVStar", curUV_}}, {{"gOut0", newState_}}, kN, kN);
            run(ctx, solveY_, dtS, pc, {{"gCoef", coefY_}, {"gUVStar", curUV_}}, {{"gOut0", newState_}}, kN, kN);
            run(ctx, boundary_, dtS, pc, {{"gState", newState_}, {"gBottom", bottom_}}, {{"gOut0", scratch_}});
            std::swap(newState_, scratch_);
            if (pc == 1) {   // F*, G* step back a level
                std::swap(fgOldOld_, fgOld_);
                std::swap(fgOld_, fgPred_);
            }
        }
        // the gradients step back; the corrected water is now
        std::swap(oldOld_, old_);
        std::swap(old_, pred_);
        std::swap(state_, newState_);
        std::swap(uvStar_, curUV_);
    }

    Falcor::ref<Falcor::Device> device_;
    Falcor::ref<Falcor::ComputePass> faces_, fluxes_, breaking_, advance_, boundary_, solveX_, solveY_, shift_;
    Falcor::ref<Falcor::Texture> state_, newState_, uvStar_, curUV_, H_, U_, V_, C_, xf_, yf_, brk_, brkTmp_, diss_;
    Falcor::ref<Falcor::Texture> dCorr_, pred_, old_, oldOld_, fgPred_, fgOld_, fgOldOld_, bottom_, coefX_, coefY_, scratch_, own_;
    Falcor::ref<Falcor::Texture> last_;
    std::future<Domain> job_;
    std::array<std::array<float, 3>, 2 * kComps> draw_{};
    std::array<Falcor::float4, 16> waves_{};
    std::array<float, 16> fetch_{};
    Falcor::int2 shiftNow_{0, 0};
    std::map<const Falcor::ComputePass *, int> cbStamp_;
    int stamp_ = 1;
    int shiftMode_ = 0, nWaves_ = 0, logTick_ = 0, stepsLogged_ = 0;
    float x0_ = 0.0f, z0_ = 0.0f, datum_ = 0.0f, shoreX_ = 1.0f, shoreZ_ = 0.0f;
    float windU_ = 5.0f, windX_ = 1.0f, windZ_ = 0.0f, hsWind_ = 0.0f, tpWind_ = 0.0f, hsMax_ = 0.0f, fetchNow_ = 0.0f;
    float acc_ = 0.0f;
    double time_ = 0.0, cpuMs_ = 0.0;
    bool ready_ = false, live_ = false, wet_ = false, sea_ = false, started_ = false;
    std::string status_ = "not initialised";
};

}  // namespace v2
