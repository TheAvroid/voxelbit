// ---------------------------------------------------------------------------
// surfwaves.h -- the open sea's surf: swell that wraps round the coast and
// breaks on it (water v5).
//
// (2026-10-06, user: "none of the water has looked good. In the ocean I want
// high waves that people surf. and little waves that resemble the big crest
// waves. I want crest waves in the ocean and still water in ponds and lakes.")
//
// THE TIME TO THE SHORE. Every cell of a 2 km square round the eye holds how
// many seconds a wave needs to reach the coast from there: the eikonal
// |grad tau| = 1 / c(depth), solved outward from the sea's own shoreline by fast
// sweeping, with c the speed of a long wave in that depth. Its level sets ARE
// the crests -- they slow and bunch up over the shallows and wrap round
// headlands and reefs the way refraction turns real swell -- and because it is
// anchored to the coast, not to the square's edge, a new square holds the same
// crests where they overlap. Land within 40 m of the sea holds minus its
// distance (the swash). shaders/WaterGrid.cs.slang turns tau into the waves:
// sets of big crests and smaller ones between, each rising as the water
// shallows, breaking where it is 0.78 of the depth (the measured breaker
// index), throwing a lip over a barrel, collapsing into whitewater and running
// up the sand. The swell comes in at kPeelDeg to the coast, so a wave breaks
// along its crest -- it peels.
//
// Only the open sea surfs: lakes and ponds are held still.
// ---------------------------------------------------------------------------
#pragma once

#include "Core/API/Device.h"
#include "Core/API/RenderContext.h"
#include "Core/API/Texture.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <execution>
#include <future>
#include <map>
#include <numeric>
#include <string>
#include <vector>

#include "world/voxelworld.h"

namespace v2 {

class SurfWaves {
  public:
    static constexpr int kN = 1024;            // cells a side
    static constexpr float kCell = 2.0f;       // metres a cell: 2 km
    static constexpr float kPeriod = 12.0f;    // the swell's period, s (a groundswell)
    static constexpr float kSetH = 2.2f;       // a set wave's height in deep water, m (overhead surf)
    static constexpr float kPeelDeg = 30.0f;   // the swell's angle to the coast: how fast a wave peels
    static constexpr float kLandM = 40.0f;     // how far inland the swash field reaches

    bool init(const Falcor::ref<Falcor::Device> &device) {
        device_ = device;
        const std::vector<float> none(size_t(kN) * kN, -1000.0f);
        tau_ = device_->createTexture2D(kN, kN, Falcor::ResourceFormat::R32Float, 1, 1, none.data(),
                                        Falcor::ResourceBindFlags::ShaderResource);
        tau_->setName("v2::surfTau");
        ready_ = true;
        return true;
    }
    bool live() const { return ready_ && live_; }
    const Falcor::ref<Falcor::Texture> &tau() const { return tau_; }
    Falcor::float2 origin() const { return Falcor::float2(x0_, z0_); }
    float datum() const { return datum_; }
    // the coast's tangent, and the phase a metre along it (cycles): the peel
    Falcor::float2 tangent() const { return Falcor::float2(-offZ_, offX_); }
    float alongK() const {
        const float c = std::sqrt(9.81f * 2.5f);   // where a set wave breaks
        return std::sin(kPeelDeg * 3.14159265f / 180.0f) / (c * kPeriod);
    }
    // the swell's clock, in cycles (wrapped where a float keeps its fraction)
    float cycle() const { return float(std::fmod(time_ / double(kPeriod), 4096.0)); }

    void tick(float dt) { time_ += double(std::clamp(dt, 0.0f, 0.1f)); }

    // ONCE A FRAME: adopt a finished field; start one when the eye is a fifth
    // of the square off its centre, if the square holds any of the sea.
    void follow(const VoxelTerrain &terrain, float px, float pz, float tropicsX, Falcor::RenderContext *ctx) {
        if (!ready_ || !ctx) return;
        if (job_.valid() && job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) adopt(ctx);
        if (job_.valid()) return;
        const float side = float(kN) * kCell;
        if (started_ && std::fabs(px - (x0_ + 0.5f * side)) < 0.2f * side && std::fabs(pz - (z0_ + 0.5f * side)) < 0.2f * side)
            return;
        // inland, far from the Gulf: nothing to solve
        if (px + 0.5f * side < tropicsX) {
            if (live_) live_ = false;
            started_ = false;
            return;
        }
        started_ = true;
        const float snap = 32.0f * kCell;
        const float x0 = std::floor((px - 0.5f * side) / snap) * snap;
        const float z0 = std::floor((pz - 0.5f * side) / snap) * snap;
        job_ = std::async(std::launch::async, [&terrain, x0, z0, tropicsX, px, pz] { return solve(terrain, x0, z0, tropicsX, px, pz); });
    }

  private:
    struct Field {
        float x0 = 0.0f, z0 = 0.0f, datum = 0.0f, offX = 1.0f, offZ = 0.0f;
        bool sea = false;
        std::vector<float> tau;
        int seaCells = 0;
        double ms = 0.0;
    };

    static float speed(float d) {
        // a long wave's speed in depth d, never past the deep-water speed of the swell
        return std::min(std::sqrt(9.81f * std::max(d, 0.2f)), 1.56f * kPeriod);
    }

    static Field solve(const VoxelTerrain &terrain, float x0, float z0, float tropicsX, float px, float pz) {
        const auto t0 = std::chrono::steady_clock::now();
        Field f;
        f.x0 = x0, f.z0 = z0;
        const size_t n = kN;
        std::vector<float> depth(n * n, -1.0f);
        std::vector<int> line(n * n, -1);
        std::vector<int> rows(n);
        std::iota(rows.begin(), rows.end(), 0);
        std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int r) {
            TerrainMemo memo;
            for (size_t c = 0; c < n; ++c) {
                const float wx = x0 + (float(c) + 0.5f) * kCell, wz = z0 + (float(r) + 0.5f) * kCell;
                if (wx < tropicsX) continue;
                const int i = int(std::floor(wx / VOXEL_M)), j = int(std::floor(wz / VOXEL_M));
                const int h = terrain.heightVox(i, j, memo);
                int w = 0;
                if (terrain.lakeColumn(i, j, memo, &w) && w > h + 1) {
                    line[size_t(r) * n + c] = w;
                    depth[size_t(r) * n + c] = float(w - h - 1) * VOXEL_M;
                }
            }
        });
        // THE SEA'S LINE: the still line most of the Gulf's water stands at
        std::map<int, int> votes;
        for (size_t k = 0; k < n * n; ++k)
            if (line[k] >= 0) ++votes[line[k]];
        int best = -1, bestN = 0;
        for (const auto &[l, c] : votes)
            if (c > bestN) best = l, bestN = c;
        f.sea = bestN > 0;
        f.datum = float(best) * VOXEL_M;
        std::vector<uint8_t> sea(n * n, 0);
        for (size_t k = 0; k < n * n; ++k) sea[k] = (line[k] >= 0 && std::abs(line[k] - best) <= 1) ? 1 : 0;
        f.seaCells = bestN;
        const float INF = 1.0e9f;
        f.tau.assign(n * n, INF);
        if (f.sea) {
            // SEEDS: the sea's edge, half a cell from the coast
            auto isSea = [&](int c, int r) { return c >= 0 && r >= 0 && c < int(n) && r < int(n) && sea[size_t(r) * n + size_t(c)]; };
            for (int r = 0; r < int(n); ++r)
                for (int c = 0; c < int(n); ++c) {
                    const size_t k = size_t(r) * n + size_t(c);
                    if (!sea[k]) continue;
                    const bool edge = (c > 0 && !sea[k - 1]) || (c + 1 < int(n) && !sea[k + 1]) || (r > 0 && !sea[k - n]) ||
                                      (r + 1 < int(n) && !sea[k + n]);
                    if (edge) f.tau[k] = 0.5f * kCell / speed(depth[k]);
                }
            (void)isSea;
            // FAST SWEEPING: |grad tau| = 1/c over the sea, four orders, three rounds
            for (int round = 0; round < 3; ++round)
                for (int s = 0; s < 4; ++s) {
                    const int c0 = (s & 1) ? int(n) - 1 : 0, c1 = (s & 1) ? -1 : int(n), dc = (s & 1) ? -1 : 1;
                    const int r0 = (s & 2) ? int(n) - 1 : 0, r1 = (s & 2) ? -1 : int(n), dr = (s & 2) ? -1 : 1;
                    for (int r = r0; r != r1; r += dr)
                        for (int c = c0; c != c1; c += dc) {
                            const size_t k = size_t(r) * n + size_t(c);
                            if (!sea[k]) continue;
                            const float a = std::min(c > 0 ? f.tau[k - 1] : INF, c + 1 < int(n) ? f.tau[k + 1] : INF);
                            const float b = std::min(r > 0 ? f.tau[k - n] : INF, r + 1 < int(n) ? f.tau[k + n] : INF);
                            const float h = kCell / speed(depth[k]);
                            float t;
                            if (std::fabs(a - b) >= h) t = std::min(a, b) + h;
                            else t = 0.5f * (a + b + std::sqrt(2.0f * h * h - (a - b) * (a - b)));
                            if (t < f.tau[k]) f.tau[k] = t;
                        }
                }
            // THE BEACH: land within kLandM of the sea holds minus its distance
            // (two chamfer passes), the rest -1000; unreached sea the same
            std::vector<float> dist(n * n, INF);
            for (size_t k = 0; k < n * n; ++k)
                if (sea[k]) dist[k] = 0.0f;
            const float dd = kCell * 1.41421356f;
            for (int r = 0; r < int(n); ++r)
                for (int c = 0; c < int(n); ++c) {
                    float &v = dist[size_t(r) * n + size_t(c)];
                    if (c > 0) v = std::min(v, dist[size_t(r) * n + size_t(c - 1)] + kCell);
                    if (r > 0) v = std::min(v, dist[size_t(r - 1) * n + size_t(c)] + kCell);
                    if (r > 0 && c > 0) v = std::min(v, dist[size_t(r - 1) * n + size_t(c - 1)] + dd);
                    if (r > 0 && c + 1 < int(n)) v = std::min(v, dist[size_t(r - 1) * n + size_t(c + 1)] + dd);
                }
            for (int r = int(n) - 1; r >= 0; --r)
                for (int c = int(n) - 1; c >= 0; --c) {
                    float &v = dist[size_t(r) * n + size_t(c)];
                    if (c + 1 < int(n)) v = std::min(v, dist[size_t(r) * n + size_t(c + 1)] + kCell);
                    if (r + 1 < int(n)) v = std::min(v, dist[size_t(r + 1) * n + size_t(c)] + kCell);
                    if (r + 1 < int(n) && c + 1 < int(n)) v = std::min(v, dist[size_t(r + 1) * n + size_t(c + 1)] + dd);
                    if (r + 1 < int(n) && c > 0) v = std::min(v, dist[size_t(r + 1) * n + size_t(c - 1)] + dd);
                }
            for (size_t k = 0; k < n * n; ++k) {
                if (sea[k]) {
                    if (f.tau[k] >= INF) f.tau[k] = -1000.0f;
                } else {
                    f.tau[k] = dist[k] <= kLandM ? -dist[k] : -1000.0f;
                }
            }
            // THE COAST'S WAY OFFSHORE near the eye: the mean of grad tau within 200 m
            double gx = 0.0, gz = 0.0;
            const int ci = int((px - x0) / kCell), cj = int((pz - z0) / kCell), R = int(200.0f / kCell);
            for (int r = std::max(1, cj - R); r < std::min(int(n) - 1, cj + R); ++r)
                for (int c = std::max(1, ci - R); c < std::min(int(n) - 1, ci + R); ++c) {
                    const size_t k = size_t(r) * n + size_t(c);
                    if (!sea[k] || !sea[k - 1] || !sea[k + 1] || !sea[k - n] || !sea[k + n]) continue;
                    gx += double(f.tau[k + 1] - f.tau[k - 1]), gz += double(f.tau[k + n] - f.tau[k - n]);
                }
            const double gl = std::sqrt(gx * gx + gz * gz);
            if (gl > 1e-6) f.offX = float(gx / gl), f.offZ = float(gz / gl);
        } else {
            f.tau.assign(n * n, -1000.0f);
        }
        f.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return f;
    }

    void adopt(Falcor::RenderContext *ctx) {
        Field f = job_.get();
        job_ = {};
        x0_ = f.x0, z0_ = f.z0, datum_ = f.datum, offX_ = f.offX, offZ_ = f.offZ;
        live_ = f.sea;
        if (live_) ctx->updateTextureData(tau_.get(), f.tau.data());
        std::printf("surf waves: square at %.0f %.0f, %s (%d sea cells, line %.1f m), offshore (%.2f %.2f), solved in %.0f ms\n", x0_,
                    z0_, live_ ? "the open sea" : "no sea", f.seaCells, datum_, offX_, offZ_, f.ms);
        std::fflush(stdout);
    }

    Falcor::ref<Falcor::Device> device_;
    Falcor::ref<Falcor::Texture> tau_;
    std::future<Field> job_;
    float x0_ = 0.0f, z0_ = 0.0f, datum_ = 0.0f, offX_ = 1.0f, offZ_ = 0.0f;
    double time_ = 0.0;
    bool ready_ = false, live_ = false, started_ = false;
};

}  // namespace v2
