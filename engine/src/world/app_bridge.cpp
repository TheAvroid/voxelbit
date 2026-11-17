// ---------------------------------------------------------------------------------------------------------------------
// world/app_bridge.cpp -- THE MAP'S BRIDGES (user 2026-11-13, earth.bat, WA 20 ending on two sandy spits across Thunder
// Arm: "can you create a bridge here: and connect the road").
//
// tools/osm_bridges.py writes <map>.vbbridges beside the map: each OpenStreetMap road bridge's centreline, its deck height
// (the graded road's own at each end, straight between) and its piers. Each one is built here as VOXELS ON THE WORLD'S OWN
// 10 cm LATTICE -- the rule every voxel keeps -- so a diagonal bridge steps along its edges as a road does:
//   * the deck, 0.4 m: asphalt between the road's half widths with its lines (osm_roads.py's flags: the yellow dashed
//     middle 3 m on, 9 m off; the white edges), a 0.5 m concrete curb each side;
//   * a concrete barrier on each edge, 0.8 m over the deck, 0.3 m thick;
//   * a girder under the roadway, 1.2 m, and a pier every ~30 m: a cap, then a wall down to its foot (4 m into the ground,
//     40 m under the water on the lake -- its bed is deeper than the DEM, which lies on the water).
// Drawn as tiles of flyer props (kBridgeSlot0..), published every frame; STOOD ON AS A BUILDING'S FLOOR IS -- each bridge a
// Solid with its own voxels (World::levelSolid's recipe: interior, standable, a sparse grid and its column tops); the car
// rides the deck's own smooth line (bridgeDeckY in carGroundY), its barriers stop the car (carHitsWild's solids).
// V2_NO_BRIDGES=1: none.
// ---------------------------------------------------------------------------------------------------------------------
#include "platform/app_unit.h"
#include <algorithm>
#include <filesystem>
#include <tuple>

namespace v2 {

namespace {
constexpr float kBridgeCurbM = 0.5f;      // past the road's half width: the curb
constexpr float kBridgeWallM = 0.3f;      // ...then the barrier
constexpr int kBridgeDeckVox = 4;         // the deck's thickness
constexpr int kBridgeWallVox = 8;         // the barrier over the deck's top
constexpr int kBridgeGirderVox = 12;      // the girder under the deck
constexpr int kBridgeTile = 192;          // a drawn piece's columns a side
// (the palette: entry e is kPal[e - 1])
enum : uint8_t { kAsphalt = 1, kAsphalt2, kYellow, kWhite, kConcrete, kConcrete2, kConcreteDark, kBridgePalN };
const uint8_t kBridgePal[kBridgePalN - 1][3] = {
    {66, 66, 68}, {58, 58, 61}, {206, 173, 52}, {206, 206, 206}, {170, 168, 162}, {152, 150, 145}, {118, 116, 112}};
}   // namespace

void ForestApp::loadBridges() {
    bridges_.clear();
    if (std::getenv("V2_NO_BRIDGES") || !clip_.ok || world_.levelOn() || opt_.clipDem.empty()) return;
    std::string path = opt_.clipDem;
    const size_t dot = path.rfind('.');
    if (dot != std::string::npos) path = path.substr(0, dot);
    path += ".vbbridges";
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return;
    const auto t0 = std::chrono::steady_clock::now();
    char magic[8] = {};
    int32_t n = 0;
    if (std::fread(magic, 1, 8, f) != 8 || std::memcmp(magic, "VBBRIDG2", 8) != 0 || std::fread(&n, 4, 1, f) != 1 || n < 0 ||
        n > 100000) {
        std::fclose(f);
        std::printf("  bridges  %s: not a VBBRIDG2 file -- none\n", path.c_str());
        return;
    }
    struct Pier { float x, z, bottom; };
    std::vector<std::vector<Pier>> piersOf;
    for (int b = 0; b < n; ++b) {
        int32_t np = 0;
        float hdr[3] = {};
        if (std::fread(&np, 4, 1, f) != 1 || std::fread(hdr, 4, 3, f) != 3 || np < 2 || np > 100000) break;
        Bridge br;
        br.half = hdr[0];
        br.flags = int(hdr[1]);
        br.pts.resize(size_t(np));
        if (std::fread(br.pts.data(), 12, size_t(np), f) != size_t(np)) break;
        int32_t nq = 0;
        if (std::fread(&nq, 4, 1, f) != 1 || nq < 0 || nq > 100000) break;
        std::vector<Pier> pq(static_cast<size_t>(nq));   // (not size_t(nq): that parses as a function declaration)
        if (nq && std::fread(pq.data(), 12, size_t(nq), f) != size_t(nq)) break;
        // THE FILE'S HEIGHTS ARE SEA LEVEL'S (the .vbdem's own); the ground's are above the map's datum (DemTiles::datum,
        // 20 m under its lowest ground -- 70 m on dia50): taken off here, or every deck stood that much over its road
        const float datum = clip_.demDatumAsl();
        for (auto &p : br.pts) p[2] -= datum;
        for (Pier &p : pq) p.bottom -= datum;
        bridges_.push_back(std::move(br));
        piersOf.push_back(std::move(pq));
    }
    std::fclose(f);

    VoxModel tm;   // (the tiles' shared palette)
    for (int e = 1; e < kBridgePalN; ++e)
        tm.pal[size_t(e - 1)] = {kBridgePal[e - 1][0], kBridgePal[e - 1][1], kBridgePal[e - 1][2], 255};
    size_t voxels = 0, tiles = 0;
    for (size_t bi = 0; bi < bridges_.size(); ++bi) {
        Bridge &br = bridges_[bi];
        const std::vector<Pier> &pq = piersOf[bi];
        const float hw = br.half + kBridgeCurbM + kBridgeWallM;   // the whole width's half
        // ITS BOX: the centreline's, out by the width and a metre; down to the deepest pier's foot
        double x0 = 1e30, z0 = 1e30, x1 = -1e30, z1 = -1e30, yLo = 1e30, yHi = -1e30;
        for (const auto &p : br.pts) {
            x0 = std::min(x0, double(p[0])), x1 = std::max(x1, double(p[0]));
            z0 = std::min(z0, double(p[1])), z1 = std::max(z1, double(p[1]));
            yLo = std::min(yLo, double(p[2])), yHi = std::max(yHi, double(p[2]));
        }
        for (const Pier &p : pq) yLo = std::min(yLo, double(p.bottom));
        const double pad = double(hw) + 1.5;
        br.i0 = int64_t(std::floor((x0 - pad) / VOXEL_M));
        br.j0 = int64_t(std::floor((z0 - pad) / VOXEL_M));
        br.nx = int(std::ceil((x1 + pad) / VOXEL_M)) - int(br.i0);
        br.nz = int(std::ceil((z1 + pad) / VOXEL_M)) - int(br.j0);
        const int deckLo = int(std::lround(yLo / VOXEL_M)) - kBridgeDeckVox - kBridgeGirderVox - 8;
        br.y0 = std::min(deckLo, int(std::floor(yLo / VOXEL_M)) - 2);
        br.ny = int(std::lround(yHi / VOXEL_M)) + kBridgeWallVox + 2 - br.y0;
        if (br.nx <= 0 || br.nz <= 0 || br.ny <= 0 || br.nx > 32000 || br.nz > 32000 || br.ny > 32000) {
            br.nx = 0;
            continue;
        }
        br.vox.init(br.nx, br.ny, br.nz);
        br.col.assign(size_t(br.nx) * size_t(br.nz), 0);
        br.colLo.assign(size_t(br.nx) * size_t(br.nz), int16_t(32767));   // (each column's lowest voxel)
        std::vector<int16_t> &colLo = br.colLo;
        // the centreline's lengths along (for the dashes' phase)
        std::vector<float> along(br.pts.size(), 0.0f);
        for (size_t k = 1; k < br.pts.size(); ++k)
            along[k] = along[k - 1] + std::hypot(br.pts[k][0] - br.pts[k - 1][0], br.pts[k][1] - br.pts[k - 1][1]);
        auto put = [&](int x, int y, int z, uint8_t v) {
            if (x < 0 || z < 0 || x >= br.nx || z >= br.nz || y < 0 || y >= br.ny) return;
            br.vox.set(x, y, z, v);
            int16_t &c = br.col[size_t(x) + size_t(z) * size_t(br.nx)];
            if (y + 1 > c) c = int16_t(y + 1);
            int16_t &l = colLo[size_t(x) + size_t(z) * size_t(br.nx)];
            if (y < l) l = int16_t(y);
        };
        // -- THE DECK, column by column: the nearest point of the centreline, across it and along it
        for (int z = 0; z < br.nz; ++z)
            for (int x = 0; x < br.nx; ++x) {
                const float wx = float((double(br.i0 + x) + 0.5) * VOXEL_M), wz = float((double(br.j0 + z) + 0.5) * VOXEL_M);
                float bestA = 1e30f, bestS = 0.0f, bestY = 0.0f;
                bool inside = false;
                for (size_t k = 0; k + 1 < br.pts.size(); ++k) {
                    const float ax = br.pts[k][0], az = br.pts[k][1], bx = br.pts[k + 1][0], bz = br.pts[k + 1][1];
                    const float dx = bx - ax, dz = bz - az, L2 = dx * dx + dz * dz;
                    if (L2 < 1e-6f) continue;
                    const float t = ((wx - ax) * dx + (wz - az) * dz) / L2;
                    const bool endCap = (k == 0 && t < 0.0f) || (k + 2 == br.pts.size() && t > 1.0f);
                    if (endCap) continue;   // (square ends: no deck past either end of the bridge)
                    const float tc = std::clamp(t, 0.0f, 1.0f);
                    const float px = ax + dx * tc, pz = az + dz * tc;
                    const float a = std::hypot(wx - px, wz - pz);
                    if (a < bestA) {
                        bestA = a;
                        bestS = along[k] + tc * std::sqrt(L2);
                        bestY = br.pts[k][2] + (br.pts[k + 1][2] - br.pts[k][2]) * tc;
                        inside = true;
                    }
                }
                if (!inside || bestA > hw) continue;
                const int tV = int(std::lround(double(bestY) / VOXEL_M)) - br.y0;   // the deck's top voxel (a road column's)
                const float roadHalf = br.half, curb = br.half + kBridgeCurbM;
                if (bestA <= curb) {
                    // the slab
                    for (int y = tV - kBridgeDeckVox + 1; y < tV; ++y) put(x, y, z, kConcrete2);
                    uint8_t top = kConcrete;
                    if (bestA <= roadHalf) {
                        {   // (a per-voxel speckle of the darker asphalt -- 2.5 m XOR blocks drew diagonal triangles across the deck)
                            const uint32_t hsh = uint32_t(br.i0 + x) * 73856093u ^ uint32_t(br.j0 + z) * 19349663u;
                            top = ((hsh >> 7) % 5u) == 0u ? kAsphalt2 : kAsphalt;
                        }
                        const bool dash = std::fmod(bestS, 12.0f) < 3.0f;
                        if ((br.flags & 1) && bestA < 0.11f && dash) top = kYellow;
                        if ((br.flags & 2) && std::fabs(bestA - (roadHalf - 0.45f)) < 0.07f) top = kWhite;
                    }
                    put(x, tV, z, top);
                    // the girder under the roadway
                    if (bestA <= roadHalf - 0.3f)
                        for (int y = tV - kBridgeDeckVox - kBridgeGirderVox + 1; y <= tV - kBridgeDeckVox; ++y) put(x, y, z, kConcreteDark);
                } else {
                    // the barrier: the slab under it, then 0.8 m over the deck's top
                    for (int y = tV - kBridgeDeckVox + 1; y <= tV + kBridgeWallVox; ++y)
                        put(x, y, z, y > tV + kBridgeWallVox - 1 ? kConcrete2 : kConcrete);
                }
            }
        // -- THE PIERS: a cap under the girder, then a wall the roadway's width less a metre, 1.6 m thick, to its foot
        for (const Pier &p : pq) {
            // its heading: the centreline's segment nearest it
            float ux = 1.0f, uz = 0.0f, best = 1e30f, py = br.pts[0][2];
            for (size_t k = 0; k + 1 < br.pts.size(); ++k) {
                const float ax = br.pts[k][0], az = br.pts[k][1], dx = br.pts[k + 1][0] - ax, dz = br.pts[k + 1][1] - az;
                const float L2 = dx * dx + dz * dz;
                if (L2 < 1e-6f) continue;
                const float t = std::clamp(((p.x - ax) * dx + (p.z - az) * dz) / L2, 0.0f, 1.0f);
                const float d = std::hypot(p.x - (ax + dx * t), p.z - (az + dz * t));
                if (d < best) {
                    best = d;
                    const float L = std::sqrt(L2);
                    ux = dx / L, uz = dz / L;
                    py = br.pts[k][2] + (br.pts[k + 1][2] - br.pts[k][2]) * t;
                }
            }
            const int tV = int(std::lround(double(py) / VOXEL_M)) - br.y0;
            const int capTop = tV - kBridgeDeckVox - kBridgeGirderVox, capBot = capTop - 5;
            const int foot = std::max(0, int(std::floor(double(p.bottom) / VOXEL_M)) - br.y0);
            const float r = std::max(br.half + 0.5f, 2.0f);
            const int x0p = int(std::floor((double(p.x) - r) / VOXEL_M)) - int(br.i0), x1p = int(std::ceil((double(p.x) + r) / VOXEL_M)) - int(br.i0);
            const int z0p = int(std::floor((double(p.z) - r) / VOXEL_M)) - int(br.j0), z1p = int(std::ceil((double(p.z) + r) / VOXEL_M)) - int(br.j0);
            for (int z = z0p; z <= z1p; ++z)
                for (int x = x0p; x <= x1p; ++x) {
                    const float wx = float((double(br.i0 + x) + 0.5) * VOXEL_M) - p.x, wz = float((double(br.j0 + z) + 0.5) * VOXEL_M) - p.z;
                    const float al = std::fabs(wx * ux + wz * uz), ac = std::fabs(-wx * uz + wz * ux);
                    if (al <= 1.1f && ac <= br.half + 0.3f)   // the cap
                        for (int y = capBot; y <= capTop; ++y) put(x, y, z, kConcreteDark);
                    if (al <= 0.8f && ac <= std::max(1.0f, br.half - 1.0f))   // the wall
                        for (int y = foot; y < capBot; ++y) put(x, y, z, kConcrete2);
                }
        }
        // -- DRAWN IN TILES: each kBridgeTile columns a side, as tall as what is in it
        for (int tz = 0; tz < br.nz; tz += kBridgeTile)
            for (int tx = 0; tx < br.nx; tx += kBridgeTile) {
                // (+1: each tile takes its +x and +z neighbours' first voxels too -- the seams' faces coincide, the same
                //  colour, so nothing shows; without it the float corners left hairline gaps a ray fell through)
                const int sx = std::min(kBridgeTile + 1, br.nx - tx), sz = std::min(kBridgeTile + 1, br.nz - tz);
                int lo = br.ny, hi = -1;
                for (int z = tz; z < tz + sz; ++z)
                    for (int x = tx; x < tx + sx; ++x) {
                        const int c = br.col[size_t(x) + size_t(z) * size_t(br.nx)];
                        if (c <= 0) continue;
                        hi = std::max(hi, c - 1);
                        lo = std::min(lo, int(colLo[size_t(x) + size_t(z) * size_t(br.nx)]));
                    }
                if (hi < 0) continue;
                // (BUILT LATER, NEAR -- tickBridges / buildBridgeTile; here only its box)
                Bridge::Tile t;
                t.x0 = tx, t.z0 = tz, t.y0 = lo, t.w = sx, t.d = sz, t.h = hi - lo + 1;
                br.tiles.push_back(t);
                ++tiles;
            }
    }
    {   // (the hidden slots' model: one concrete voxel)
        VoxModel hm;
        hm.pal = tm.pal;
        hm.sx = hm.sy = hm.sz = 1;
        hm.m.assign(1, uint8_t(kConcrete));
        int a = 0, b = 0, c = 0;
        bridgeHoldModel_ = world_.addFlyerModel(hm, "bridge hold", &a, &b, &c, /*keepVoxels=*/false, /*matchTol=*/0);
    }
    bridgeSlotUsed_.assign(size_t(kBridgeSlots), 0);
    bridgeWant_.clear();
    // NO TREE THROUGH A DECK (user 2026-11-14: "I see trees coming out of bridges. fix this"): the lidar's and the canopy
    // map's trees stand in the valley a bridge spans and grew up through it. Each bridge's footprint -- its deck's columns
    // (`col`), grown kBridgeClearM every way so a crown beside it cannot reach over it either -- is a no-place mask for the
    // streamed trees and plants (TreeStream::addNoPlace, the caves' and the tunnels' own)
    {
        constexpr float kBridgeClearM = 4.0f;
        const int g = int(std::lround(kBridgeClearM / ClipGround::kCell0));
        long cleared = 0;
        for (const Bridge &br : bridges_) {
            if (br.nx <= 0 || br.nz <= 0 || br.col.size() != size_t(br.nx) * size_t(br.nz)) continue;
            const int w = br.nx + 2 * g, d = br.nz + 2 * g;
            // (the grow: a running max along x, then along z -- separable, as a square's dilation is)
            std::vector<uint8_t> rowGrown(size_t(w) * size_t(br.nz), 0), m(size_t(w) * size_t(d), 0);
            for (int z = 0; z < br.nz; ++z) {
                int last = -1000000;
                for (int x = 0; x < w; ++x) {   // forward: the nearest deck column at or behind
                    const int sx = x - g;
                    if (sx >= 0 && sx < br.nx && br.col[size_t(sx) + size_t(z) * size_t(br.nx)] != 0) last = x;
                    if (x - last <= g) rowGrown[size_t(x) + size_t(z) * size_t(w)] = 1;
                }
                last = 1000000;
                for (int x = w - 1; x >= 0; --x) {   // backward: ahead
                    const int sx = x - g;
                    if (sx >= 0 && sx < br.nx && br.col[size_t(sx) + size_t(z) * size_t(br.nx)] != 0) last = x;
                    if (last - x <= g) rowGrown[size_t(x) + size_t(z) * size_t(w)] = 1;
                }
            }
            for (int x = 0; x < w; ++x) {
                int last = -1000000;
                for (int z = 0; z < d; ++z) {
                    const int sz = z - g;
                    if (sz >= 0 && sz < br.nz && rowGrown[size_t(x) + size_t(sz) * size_t(w)]) last = z;
                    if (z - last <= g) m[size_t(x) + size_t(z) * size_t(w)] = 1;
                }
                last = 1000000;
                for (int z = d - 1; z >= 0; --z) {
                    const int sz = z - g;
                    if (sz >= 0 && sz < br.nz && rowGrown[size_t(x) + size_t(sz) * size_t(w)]) last = z;
                    if (last - z <= g) m[size_t(x) + size_t(z) * size_t(w)] = 1;
                }
            }
            for (uint8_t v : m) cleared += v;
            trees_.addNoPlace(br.i0 - g, br.j0 - g, w, d, std::move(m));
        }
        if (!bridges_.empty())
            std::printf("  bridges  no trees through them: %.1f k m2 kept clear (%.0f m round each deck)\n", double(cleared) * 0.01 * 1e-3,
                        double(kBridgeClearM));
    }
    (void)voxels;
    std::printf("  bridges  %s: %zu bridges, %zu tiles (built near you, %d at most -- tickBridges), %.0f ms\n", path.c_str(),
                bridges_.size(), tiles, kBridgeSlots,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

// ONE TILE'S MODEL, cut from its bridge's voxels (the load used to make every one of them -- see bridgeWant_)
bool ForestApp::buildBridgeTile(Bridge &br, Bridge::Tile &t) {
    const auto tBuild0 = std::chrono::steady_clock::now();
    VoxModel m;
    for (int e = 1; e < kBridgePalN; ++e)
        m.pal[size_t(e - 1)] = {kBridgePal[e - 1][0], kBridgePal[e - 1][1], kBridgePal[e - 1][2], 255};
    m.sx = t.w, m.sy = t.d, m.sz = t.h;   // (model y is world z; model z the height)
    m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
    size_t got = 0;
    for (int z = 0; z < t.d; ++z)
        for (int x = 0; x < t.w; ++x) {
            const size_t c0 = size_t(t.x0 + x) + size_t(t.z0 + z) * size_t(br.nx);
            const int c = br.col[c0];
            for (int y = std::max(t.y0, int(br.colLo[c0])); y < c && y < t.y0 + t.h; ++y)
                if (const uint8_t v = br.vox.get(t.x0 + x, y, t.z0 + z)) {
                    m.m[size_t(x) + size_t(z) * size_t(m.sx) + size_t(y - t.y0) * size_t(m.sx) * size_t(m.sy)] = v;
                    ++got;
                }
        }
    // (NOTHING IN IT, or meshed to nothing: -2, never asked again -- at -1 it was cut again every frame it stayed near, and
    //  since the frame's tiles go in one batch -- tickBridges -- each try would be a wait on the device)
    if (!got) {
        t.model = -2;
        return false;
    }
    const auto tCut = std::chrono::steady_clock::now();
    t.model = world_.addFlyerModel(m, "bridge", &t.sx, &t.sy, &t.sz, /*keepVoxels=*/false, /*matchTol=*/0);
    if (t.model < 0) t.model = -2;
    {   // (what it cost this thread, when it is a hitch: the cut, then the model -- mesh and structure)
        const double cutMs = std::chrono::duration<double, std::milli>(tCut - tBuild0).count();
        const double modelMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tCut).count();
        if (cutMs + modelMs > 5.0)
            std::printf("bridges: a tile %d x %d x %d, %zu voxels -- cut %.1f ms, model %.1f ms%c", t.w, t.d, t.h, got, cutMs, modelMs, 10);
    }
    return t.model >= 0;
}

void ForestApp::tickBridges() {
    if (bridges_.empty() || !clip_.ok) return;
    const bool show = !world_.levelOn();
    constexpr float kBridgeDrawM = 3000.0f, kBridgeKeepM = 3600.0f;
    auto midOf = [&](const Bridge &br, const Bridge::Tile &t) {
        const Vec3 corner(float(double(br.i0 + t.x0) * VOXEL_M - clip_.originX), clip_.datumY + float(double(br.y0 + t.y0) * VOXEL_M),
                          float(double(br.j0 + t.z0) * VOXEL_M - clip_.originZ));
        return corner + Vec3(0.5f * float(t.w) * VOXEL_M, 0.5f * float(t.h) * VOXEL_M, 0.5f * float(t.d) * VOXEL_M);
    };
    // WHICH: the nearest kBridgeSlots within kBridgeDrawM -- picked again every 20 frames (a jet's 250 m/s is 80 m of it);
    // one built and now past kBridgeKeepM gives its model back
    if (bridgeTickN_++ % 20 == 0) {
        std::vector<std::tuple<float, int, int>> cands;
        for (int bi = 0; bi < int(bridges_.size()); ++bi) {
            Bridge &br = bridges_[size_t(bi)];
            for (int ti = 0; ti < int(br.tiles.size()); ++ti) {
                Bridge::Tile &t = br.tiles[size_t(ti)];
                const Vec3 q = midOf(br, t) - pos_;
                const float d2 = q.x * q.x + q.z * q.z;
                if (d2 <= kBridgeDrawM * kBridgeDrawM) cands.emplace_back(d2, bi, ti);
                else if (t.model >= 0 && d2 > kBridgeKeepM * kBridgeKeepM) {
                    world_.releaseFlyerModel(t.model);   // (no slot wears it: it left the near list before it got this far)
                    t.model = -1;
                }
            }
        }
        const size_t keep = std::min(cands.size(), size_t(kBridgeSlots));
        std::partial_sort(cands.begin(), cands.begin() + ptrdiff_t(keep), cands.end());
        bridgeWant_.clear();
        for (size_t k = 0; k < keep; ++k) bridgeWant_.emplace_back(std::get<1>(cands[k]), std::get<2>(cands[k]));
    }
    // BUILT: nearest first -- all of them under the loading screen; else ~3 ms of them a frame
    // IN ONE FLYER BATCH A FRAME (the streaming core, 2026-11-15: "bridges: a tile 179 x 28 x 12, 1060 voxels -- cut 0.0 ms,
    // model 45.6 ms"): out of a batch addFlyerModel builds each structure with TWO waits on the device and sends the whole
    // material table -- 45-54 ms a tile whatever its size, so flying past a bridge was five frames of 80-100 ms in a row.
    // World::beginFlyerBatch records the structures and holds the materials to one drain and one upload when the frame's
    // tiles are in -- the caves' way (app_cave.cpp, caveLoadStep). Opened only when there is a tile to build.
    {
        const auto t0 = std::chrono::steady_clock::now();
        bool batch = false;
        for (const auto &w : bridgeWant_) {
            Bridge &br = bridges_[size_t(w.first)];
            Bridge::Tile &t = br.tiles[size_t(w.second)];
            if (t.model != -1) continue;   // (built, or nothing to build -- see buildBridgeTile)
            static const bool kBatch = std::getenv("V2_CORE_OLD") == nullptr;   // (V2_CORE_OLD=1: a wait a tile, as before)
            if (!batch && kBatch) world_.beginFlyerBatch(), world_.setLazyMaterials(true), batch = true;
            buildBridgeTile(br, t);
            // (in a batch the frame's cost is its END -- one wait on the device and the material table sent once, whatever the
            //  count -- so the tiles that are due go in together, ~5 ms each, up to 20 ms: one long frame, not one a tile)
            if (bootShown_ && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() > (batch ? 20.0 : 3.0)) break;
        }
        // (...and ENDED WITHOUT THE WAIT: World::endFlyerBatchLazy -- the tiles are drawn uncompacted until their
        //  compactions land in the world's own drain)
        if (batch) world_.endFlyerBatchLazy(), world_.setLazyMaterials(false);
        // ...AND THEIR OWN COLOUR TABLES (user 2026-11-16: "the bridges are pink"): the palette is full, so a tile's
        // colours the wood refused are its own -- and a model made in play has no table to hold them (matBase 0), so they
        // were read out of the wood's table at those ids: whatever lives there, pink. The load built every tile before
        // assignModelTables ran; since the tiles stream (11-14) none of them got one. Idempotent; only the new tables go up
        if (batch) world_.assignModelTables();
    }
    // DRAWN: the built ones of the near list in the slots; the rest of the slots dark, on the hold model
    int slot = 0;
    for (const auto &w : bridgeWant_) {
        if (slot >= kBridgeSlots) break;
        const Bridge &br = bridges_[size_t(w.first)];
        const Bridge::Tile &t = br.tiles[size_t(w.second)];
        if (t.model < 0) continue;
        world_.publishProp(kBridgeSlot0 + slot, show, t.model, t.sx, t.sy, t.sz, midOf(br, t), Vec3(1, 0, 0), Vec3(0, 1, 0),
                           Vec3(0, 0, 1), /*flush=*/false);
        bridgeSlotUsed_[size_t(slot)] = 1;
        ++slot;
    }
    for (; slot < kBridgeSlots && bridgeHoldModel_ >= 0; ++slot)
        if (bridgeSlotUsed_[size_t(slot)]) {
            world_.publishProp(kBridgeSlot0 + slot, false, bridgeHoldModel_, 1, 1, 1, Vec3(0.0f, -1000.0f, 0.0f), Vec3(1, 0, 0),
                               Vec3(0, 1, 0), Vec3(0, 0, 1), /*flush=*/false);
            bridgeSlotUsed_[size_t(slot)] = 0;
        }
    world_.flushFlyerInstances();   // (the vines flush before this is called: its own slots go up here)
    bridgesShown_ = show;
}

void ForestApp::bridgeSolids(std::vector<Solid> *out, float reachM, const Vec3 &at) const {
    if (bridges_.empty() || !clip_.ok || world_.levelOn()) return;
    for (const Bridge &br : bridges_) {
        if (br.nx <= 0) continue;
        const float tx = float(double(br.i0) * VOXEL_M - clip_.originX), tz = float(double(br.j0) * VOXEL_M - clip_.originZ);
        const float hx = 0.5f * float(br.nx) * VOXEL_M, hz = 0.5f * float(br.nz) * VOXEL_M;
        if (std::fabs(at.x - (tx + hx)) > hx + reachM || std::fabs(at.z - (tz + hz)) > hz + reachM) continue;
        // A BUILDING'S RECIPE (World::levelSolid): its floors are stood on, its barriers stop you, voxel by voxel
        Solid s;
        s.interior = true;
        s.standable = true;
        s.cx = tx + hx, s.cz = tz + hz;
        s.hx = hx, s.hz = hz;
        s.baseY = clip_.datumY + float(double(br.y0) * VOXEL_M);
        s.top = s.baseY + float(br.ny) * VOXEL_M;
        s.col = br.col.data();
        s.msx = int16_t(br.nx), s.msz = int16_t(br.nz);
        s.svol = &br.vox;
        s.vsy = int16_t(br.ny);
        s.yaw = 0;
        s.tx = tx, s.tz = tz;
        out->push_back(s);
    }
}

bool ForestApp::bridgeDeckY(float x, float z, float nearY, float below, float *y) const {
    if (bridges_.empty() || !clip_.ok) return false;
    const double wx = double(x) + clip_.originX, wz = double(z) + clip_.originZ;
    bool found = false;
    float best = -1e30f;
    for (const Bridge &br : bridges_) {
        if (br.nx <= 0) continue;
        if (wx < double(br.i0) * VOXEL_M || wz < double(br.j0) * VOXEL_M || wx > double(br.i0 + br.nx) * VOXEL_M ||
            wz > double(br.j0 + br.nz) * VOXEL_M)
            continue;
        for (size_t k = 0; k + 1 < br.pts.size(); ++k) {
            const double ax = br.pts[k][0], az = br.pts[k][1], dx = br.pts[k + 1][0] - ax, dz = br.pts[k + 1][1] - az;
            const double L2 = dx * dx + dz * dz;
            if (L2 < 1e-6) continue;
            const double t = ((wx - ax) * dx + (wz - az) * dz) / L2;
            if (t < 0.0 || t > 1.0) continue;
            const double a = std::hypot(wx - (ax + dx * t), wz - (az + dz * t));
            if (a > double(br.half + kBridgeCurbM)) continue;
            // (the top of the deck's top voxel, as carGroundY's road: the DEM's own line + one voxel)
            const float top = clip_.datumY + float(double(br.pts[k][2]) + (double(br.pts[k + 1][2]) - double(br.pts[k][2])) * t) +
                              VOXEL_M;
            if (top < nearY - below || top > nearY + 3.0f) continue;
            if (top > best) best = top, found = true;
        }
    }
    if (found) *y = best;
    return found;
}

}   // namespace v2
