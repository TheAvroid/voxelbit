// ---------------------------------------------------------------------------
// app_tunnel.cpp -- the BODIES of the ForestApp methods declared in world/app_tunnel.inl: THE ROAD TUNNELS.
//
// (user 2026-11-14: "theres a tunnel, but its painted. create an actual tunnel through the mountains where the roads are
//  supposed to go. make this a rule in the terrain generation. detect cave entrances where roads meet and create tunnels")
//
// Read the .inl first. The ground is a column grid -- one height a 10 cm column -- so a passage under a hill cannot be
// drawn by lowering columns. The caves already solved that: ClipGround's HOLLOW is air inside a column ([lo, hi) voxels
// above the datum), which the ground tracer leaves open and whose rock it draws (the spans, gClip19), with the walk cut
// to its floor. A road tunnel is the same shape laid along a line: an arched bore on a grade, dug out of the hill near
// you and put back when you go.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <map>
#include <vector>

namespace v2 {

namespace {
// the nearest point of a polyline (WORLD x, z pairs) to (x, z): its distance and how far along the line it is
void tunnelNearest(const std::vector<float> &xz, double x, double z, double *dist, double *along, double *total) {
    double best = 1e30, bestS = 0.0, s = 0.0;
    const size_t n = xz.size() / 2;
    for (size_t k = 0; k + 1 < n; ++k) {
        const double ax = xz[2 * k], az = xz[2 * k + 1], bx = xz[2 * k + 2], bz = xz[2 * k + 3];
        const double dx = bx - ax, dz = bz - az, L2 = dx * dx + dz * dz, L = std::sqrt(L2);
        const double t = L2 > 1e-9 ? std::clamp(((x - ax) * dx + (z - az) * dz) / L2, 0.0, 1.0) : 0.0;
        const double px = ax + dx * t - x, pz = az + dz * t - z, d = std::sqrt(px * px + pz * pz);
        if (d < best) best = d, bestS = s + t * L;
        s += L;
    }
    *dist = best, *along = bestS, *total = s;
}
}   // namespace

void ForestApp::tickTunnels() {
    static const bool kOff = std::getenv("V2_NO_TUNNELS") != nullptr;
    if (kOff || !clip_.ok || clip_.tunnels.empty() || world_.levelOn()) {
        if (tunnel_.idx >= 0) tunnelUnload();
        return;
    }
    const double wx = double(player_.pos.x) + clip_.originX, wz = double(player_.pos.z) + clip_.originZ;
    // INSIDE: under the dug bore's roof, in its footprint -- the walk stands on its floor (the cave's flag: no cave is live
    // while a tunnel is dug, see below)
    if (tunnel_.idx >= 0) {
        // ...AND AT ITS MOUTHS (user 2026-11-19: "I still cant enter the tunnels on north cascades"): the walk took the bore's
        // floor only once you were ALREADY in a bore column -- standing at a portal you were not, so the bore's first column
        // read as the hillside over it, a wall, and you could never step in. Now it is on anywhere along the tunnel's line
        // and a few metres past either mouth, at road level -- under its crown, not more than 2 m under its floor -- so the
        // walk steps from the road onto the floor. (Up on the hill over it you are above the crown: off)
        double d, s, len;
        tunnelNearest(clip_.tunnels[size_t(tunnel_.idx)].xz, wx, wz, &d, &s, &len);
        const double u = len > 1e-6 ? std::clamp(s / len, 0.0, 1.0) : 0.0;
        const float floorY = clip_.datumY + float((tunnel_.floor0V + (tunnel_.floor1V - tunnel_.floor0V) * u) * ClipGround::kCell0);
        const bool alongIt = d <= tunnel_.halfM + 1.0;
        const bool in = alongIt && player_.pos.y < floorY + float(tunnel_.crownM) - 0.2f && player_.pos.y > floorY - 2.0f;
        if (in != tunnel_.inside) {
            tunnel_.inside = in;
            clip_.walkCutOn = in;
            std::printf("v2: tunnel  %s\n", in ? "in the bore -- the walk on its floor" : "out of the bore");
            std::fflush(stdout);
        }
    }
    if (simMs_ - tunnelCheckMs_ < 400.0) return;
    tunnelCheckMs_ = simMs_;
    // THE NEAREST ROAD TUNNEL
    int best = -1;
    double bestD = 1e30;
    for (int k = 0; k < int(clip_.tunnels.size()); ++k) {
        double d, s, L;
        tunnelNearest(clip_.tunnels[size_t(k)].xz, wx, wz, &d, &s, &L);
        if (d < bestD) bestD = d, best = k;
    }
    if (tunnel_.idx >= 0) {
        double d, s, L;
        tunnelNearest(clip_.tunnels[size_t(tunnel_.idx)].xz, wx, wz, &d, &s, &L);
        if (d > kTunnelFarM) tunnelUnload();
        return;
    }
    // ...AND ONLY ONCE ITS WHOLE BOX IS WELL INSIDE THE GROUND'S NEAR WINDOW (hitch watch 2026-12-01: the dig's column test
    // was 14 ms for a tunnel inside the 384 m near window and 199-840 ms for one reached at speed with part of its box past
    // it -- every such column read through the locked DEM tiles). The window is a square round about you (ClipGround
    // kNearHalfM, private there -- mirrored), lagging a little at speed: so the box, padded by the bore's width, must sit
    // within kTunnelWinM of you on both axes. V2_TUNNEL_ANYWHERE=1: as before
    static const bool kTunnelAnywhere = std::getenv("V2_TUNNEL_ANYWHERE") != nullptr;
    auto boxInWindow = [&](int k) {
        constexpr double kTunnelWinM = 384.0 - 64.0;
        const ClipGround::TunnelLine &tl = clip_.tunnels[size_t(k)];
        const double pad = 0.5 * double(tl.width) + 1.0;
        double x0 = 1e30, x1 = -1e30, z0 = 1e30, z1 = -1e30;
        for (size_t q = 0; q + 1 < tl.xz.size(); q += 2)
            x0 = std::min(x0, double(tl.xz[q])), x1 = std::max(x1, double(tl.xz[q])), z0 = std::min(z0, double(tl.xz[q + 1])),
            z1 = std::max(z1, double(tl.xz[q + 1]));
        if (x1 - x0 + 2.0 * pad > 2.0 * kTunnelWinM || z1 - z0 + 2.0 * pad > 2.0 * kTunnelWinM) return true;   // (never fits: as before)
        for (size_t q = 0; q + 1 < tl.xz.size(); q += 2)
            if (std::abs(double(tl.xz[q]) - wx) + pad > kTunnelWinM || std::abs(double(tl.xz[q + 1]) - wz) + pad > kTunnelWinM)
                return false;
        return true;
    };
    // (one hollow at a time: a live cave keeps it)
    if (best >= 0 && bestD < kTunnelNearM && caves_.empty() && (kTunnelAnywhere || boxInWindow(best))) tunnelLoad(best);
}

bool ForestApp::tunnelLoad(int idx) {
    const auto t0 = std::chrono::steady_clock::now();
    const ClipGround::TunnelLine &tl = clip_.tunnels[size_t(idx)];
    const size_t n = tl.xz.size() / 2;
    const double half = 0.5 * double(tl.width);
    const double crown = std::max(double(tl.height), double(kTunnelWallM) + 0.5);
    // ITS FLOOR'S GRADE: the road just outside each portal (8 m out along its own line -- osm_roads.py graded the DEM
    // there to the road), as metres over the datum
    auto outside = [&](size_t a, size_t b) {   // from point b, away from point a
        const double dx = tl.xz[2 * b] - tl.xz[2 * a], dz = tl.xz[2 * b + 1] - tl.xz[2 * a + 1];
        const double l = std::max(1e-6, std::sqrt(dx * dx + dz * dz));
        return double(clip_.demHeightM(tl.xz[2 * b] + dx / l * 8.0, tl.xz[2 * b + 1] + dz / l * 8.0));
    };
    const double f0 = outside(1, 0), f1 = outside(n - 2, n - 1);
    // ...MET AT THE MOUTH EXACTLY (user 2026-11-18, a shot of the portal: "theres artifacts in front of the cave entrance:
    // blend it in better"): the grade above is the DEM 8 m out, and the road climbs over those 8 m -- the cut's floor met
    // the asphalt a few voxels high or low, a stair-stepped seam across the road and the centre line broken by it. Each
    // end's floor is now the road's own TOP VOXEL just outside its mouth (1.5 m out, the ground as drawn), the floor
    // between laid straight from one to the other in voxels; the DEM's grade stays the fallback (water, nothing loaded)
    auto mouthV = [&](size_t a, size_t b, double fallbackM) {
        const double dx = tl.xz[2 * b] - tl.xz[2 * a], dz = tl.xz[2 * b + 1] - tl.xz[2 * a + 1];
        const double l = std::max(1e-6, std::sqrt(dx * dx + dz * dz));
        const double wx = tl.xz[2 * b] + dx / l * 1.5, wz = tl.xz[2 * b + 1] + dz / l * 1.5;
        const int t = clip_.groundTopVox(int64_t(std::floor(wx / ClipGround::kCell0)), int64_t(std::floor(wz / ClipGround::kCell0)));
        return t == INT_MIN ? double(std::lround(fallbackM / ClipGround::kCell0) + 1) : double(t);
    };
    const double v0 = mouthV(1, 0, f0), v1 = mouthV(n - 2, n - 1, f1);
    // THE BOX: the line's, out to the bore's sides
    double x0 = 1e30, z0 = 1e30, x1 = -1e30, z1 = -1e30;
    for (size_t k = 0; k < n; ++k)
        x0 = std::min(x0, double(tl.xz[2 * k])), x1 = std::max(x1, double(tl.xz[2 * k])), z0 = std::min(z0, double(tl.xz[2 * k + 1])),
        z1 = std::max(z1, double(tl.xz[2 * k + 1]));
    const double pad = half + 1.0;
    TunnelLive L;
    L.idx = idx;
    L.i0 = int64_t(std::floor((x0 - pad) / ClipGround::kCell0));
    L.j0 = int64_t(std::floor((z0 - pad) / ClipGround::kCell0));
    L.w = int(std::ceil((x1 + pad) / ClipGround::kCell0) - double(L.i0));
    L.d = int(std::ceil((z1 + pad) / ClipGround::kCell0) - double(L.j0));
    if (L.w <= 0 || L.d <= 0 || size_t(L.w) * size_t(L.d) > size_t(16) << 20) {
        std::printf("v2: tunnel  %d: a %d x %d box -- too big, left as it is\n", idx, L.w, L.d);
        return false;
    }
    const size_t N = size_t(L.w) * size_t(L.d);
    L.kind.assign(N, 0);
    L.floorV.assign(N, 0);
    L.roofV.assign(N, 0);
    const int K = kCaveSpanRuns;
    std::vector<uint32_t> runs(N * size_t(K), 0u);
    std::map<int, std::vector<std::pair<int64_t, int64_t>>> cut, bore;   // by floor voxel
    std::vector<uint8_t> cutMask(N, 0);
    long nBore = 0, nCut = 0, nLow = 0;
    const int coverV = int(std::lround(kTunnelCoverM / ClipGround::kCell0));
    for (int z = 0; z < L.d; ++z)
        for (int x = 0; x < L.w; ++x) {
            const int64_t ci = L.i0 + x, cj = L.j0 + z;
            const double cx = (double(ci) + 0.5) * ClipGround::kCell0, cz = (double(cj) + 0.5) * ClipGround::kCell0;
            double d, s, len;
            tunnelNearest(tl.xz, cx, cz, &d, &s, &len);
            if (d > half) continue;
            // PAST EITHER END OF THE LINE: the open road's, not the bore's -- left as it is (the first test's portal had a
            // half-disc in front of it cut down under the road: a black pit at the mouth, 2026-11-14)
            if (s <= 1e-3 || s >= len - 1e-3) continue;
            const double u = len > 1e-6 ? std::clamp(s / len, 0.0, 1.0) : 0.0;
            const int floorV = int(std::lround(v0 + (v1 - v0) * u));   // (the road's top at each mouth, straight between)
            const double e = d / half;
            const double roofM = double(kTunnelWallM) + (crown - double(kTunnelWallM)) * std::sqrt(std::max(0.0, 1.0 - e * e));
            const int roofV = floorV + int(std::lround(roofM / ClipGround::kCell0));
            const int top = clip_.groundTopVox(ci, cj);
            if (top == INT_MIN) continue;   // (water)
            const size_t i = size_t(x) + size_t(z) * size_t(L.w);
            L.floorV[i] = floorV, L.roofV[i] = roofV;
            if (top >= roofV + coverV) {
                // UNDER THE HILL: the bore, a hollow in the column (its floor's top to its roof)
                L.kind[i] = 1;
                runs[i * size_t(K)] = uint32_t(floorV) | uint32_t(roofV) << 16;
                bore[floorV].push_back({ci, cj});
                ++nBore;
            } else if (top > floorV) {
                // TOO LITTLE OVER IT FOR A ROOF: the approach, cut open down to the floor
                L.kind[i] = 2;
                cut[floorV].push_back({ci, cj});
                cutMask[i] = 1;
                ++nCut;
            } else {
                ++nLow;   // (the hill is lower than the road here: nothing to dig)
            }
        }
    const auto tClass = std::chrono::steady_clock::now();   // (TEMP stage timing -- the 204 ms dig, hitch watch 2026-12-01)
    // THE CUT, THE WALK, THE HOLLOW -- as a cave goes live (ForestApp::caveLoad's stage 5)
    for (auto &g : cut) clip_.carveColumns(g.second, g.first, L.i0, L.j0, L.i0 + L.w, L.j0 + L.d, &L.undo);
    if (nCut) trees_.addNoPlace(L.i0, L.j0, L.w, L.d, std::move(cutMask));   // (nothing streamed stands in the cut)
    const auto tCarve = std::chrono::steady_clock::now();
    for (auto &g : bore) clip_.setWalkCut(g.second, g.first);
    const auto tWalk = std::chrono::steady_clock::now();
    clip_.walkCutOn = false;   // (on only while you are in the bore -- tickTunnels)
    // the spans' coarse air map (caveSpanAir's rule: per 8 x 8 / 64 x 64 block, the air band every column of it shares)
    auto blockAir = [&](int bx, int bz, int bs) -> uint32_t {
        uint32_t lo = 0, hi = 0xFFFFu;
        for (int z = bz * bs; z < std::min(L.d, bz * bs + bs); ++z)
            for (int x = bx * bs; x < std::min(L.w, bx * bs + bs); ++x) {
                const size_t i = size_t(x) + size_t(z) * size_t(L.w);
                if (L.kind[i] != 1) return 0u;
                lo = std::max(lo, uint32_t(L.floorV[i])), hi = std::min(hi, uint32_t(L.roofV[i]));
                if (hi <= lo) return 0u;
            }
        return lo | hi << 16;
    };
    auto build = [&](int bs, std::vector<uint32_t> *out, int *w, int *d) {
        *w = (L.w + bs - 1) / bs, *d = (L.d + bs - 1) / bs;
        out->assign(size_t(*w) * size_t(*d), 0u);
        for (int bz = 0; bz < *d; ++bz)
            for (int bx = 0; bx < *w; ++bx) (*out)[size_t(bz) * size_t(*w) + size_t(bx)] = blockAir(bx, bz, bs);
    };
    build(8, &clip_.hollowAir8, &clip_.hollowAir8W, &clip_.hollowAir8D);
    build(64, &clip_.hollowAir64, &clip_.hollowAir64W, &clip_.hollowAir64D);
    const auto tAir = std::chrono::steady_clock::now();
    clip_.setHollow(L.i0, L.j0, L.w, L.d, std::move(runs), K);
    {
        const auto tH = std::chrono::steady_clock::now();
        auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        std::printf("tunnel stages: classify %.0f ms, carve %.0f, walk cut %.0f, air maps %.0f, hollow %.0f\n", ms(t0, tClass),
                    ms(tClass, tCarve), ms(tCarve, tWalk), ms(tWalk, tAir), ms(tAir, tH));
    }
    L.floor0V = v0, L.floor1V = v1, L.crownM = crown, L.halfM = half;
    tunnel_ = std::move(L);
    // ITS ROAD, PAINTED (TraceGround tunnelPaint): the centreline (up to 8 points -- longer lines keep their first 8) and
    // the floor's top at either end, as the columns above took it (floorV: DEM + a voxel, the top of that voxel)
    {
        const int np = int(std::min<size_t>(n, 8));
        tracer_.tunnelRoad = Falcor::float4(float(np), float(v0 * ClipGround::kCell0), float(v1 * ClipGround::kCell0),   // (the mouths')
                                            std::max(1.5f, 0.5f * tl.width - 0.6f));
        for (int k = 0; k < 4; ++k) tracer_.tunnelPts[k] = Falcor::float4(0.0f);
        for (int k = 0; k < np; ++k) {
            Falcor::float4 &q = tracer_.tunnelPts[k >> 1];
            if (k & 1) q.z = tl.xz[2 * size_t(k)], q.w = tl.xz[2 * size_t(k) + 1];
            else q.x = tl.xz[2 * size_t(k)], q.y = tl.xz[2 * size_t(k) + 1];
        }
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("v2: tunnel  %d dug: %.0f m long, %.1f m wide, %.1f m crown -- floor %.1f -> %.1f m over the datum, %ld bore "
                "columns, %ld cut open at the portals, %ld under the road (%d x %d box, %.0f ms)\n",
                idx, [&] { double d, s, l; tunnelNearest(tl.xz, tl.xz[0], tl.xz[1], &d, &s, &l); return l; }(), double(tl.width),
                crown, v0 * ClipGround::kCell0, v1 * ClipGround::kCell0, nBore, nCut, nLow, tunnel_.w, tunnel_.d, ms);
    // (its two portals in the LOCAL frame -- where /tp stands you at its mouths)
    std::printf("v2: tunnel  %d portals (local): (%.1f, %.1f, %.1f) and (%.1f, %.1f, %.1f)\n", idx,
                double(tl.xz[0]) - clip_.originX, double(clip_.datumY) + f0 + 0.1, double(tl.xz[1]) - clip_.originZ,
                double(tl.xz[2 * (n - 1)]) - clip_.originX, double(clip_.datumY) + f1 + 0.1, double(tl.xz[2 * (n - 1) + 1]) - clip_.originZ);
    std::fflush(stdout);
    return true;
}

void ForestApp::tunnelUnload() {
    if (tunnel_.idx < 0) return;
    clip_.uncarveColumns(tunnel_.undo, tunnel_.i0, tunnel_.j0, tunnel_.i0 + tunnel_.w, tunnel_.j0 + tunnel_.d);
    clip_.clearWalkCut();
    clip_.hollowAir8.clear(), clip_.hollowAir64.clear();
    clip_.hollowAir8W = clip_.hollowAir8D = clip_.hollowAir64W = clip_.hollowAir64D = 0;
    clip_.setHollow(0, 0, 0, 0, {});
    trees_.removeNoPlace(tunnel_.i0, tunnel_.j0);
    tracer_.tunnelRoad = Falcor::float4(0.0f);   // (its road's paint off -- TraceGround tunnelPaint)
    std::printf("v2: tunnel  %d put back\n", tunnel_.idx);
    std::fflush(stdout);
    tunnel_ = TunnelLive{};
}

bool ForestApp::tunnelFloorAt(float x, float z, float nearY, float *y) const {
    if (tunnel_.idx < 0) return false;
    const double wx = double(x) + clip_.originX, wz = double(z) + clip_.originZ;
    const int64_t ci = int64_t(std::floor(wx / ClipGround::kCell0)), cj = int64_t(std::floor(wz / ClipGround::kCell0));
    if (ci < tunnel_.i0 || cj < tunnel_.j0 || ci >= tunnel_.i0 + tunnel_.w || cj >= tunnel_.j0 + tunnel_.d) return false;
    const size_t i = size_t(ci - tunnel_.i0) + size_t(cj - tunnel_.j0) * size_t(tunnel_.w);
    if (tunnel_.kind[i] == 0) return false;
    const float floorY = clip_.datumY + float(tunnel_.floorV[i]) * ClipGround::kCell0;
    if (tunnel_.kind[i] == 1 && nearY > clip_.datumY + float(tunnel_.roofV[i]) * ClipGround::kCell0) return false;   // (over it: the hill)
    *y = floorY;
    return true;
}

}   // namespace v2
