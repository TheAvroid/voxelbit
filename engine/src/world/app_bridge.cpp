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
#include <thread>
#include <atomic>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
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
enum : uint8_t {
    kAsphalt = 1, kAsphalt2, kYellow, kWhite, kConcrete, kConcrete2, kConcreteDark,
    // THE HOUSES' (see buildHouse): siding families (a colour and its lap line's shade), the logs, trim, roofs, glass
    kSideWhite, kSideWhiteL, kSideCream, kSideCreamL, kSideGrey, kSideGreyL, kSideSage, kSideSageL, kSideBlue, kSideBlueL,
    kSideRed, kSideRedL, kSideYellow, kSideYellowL, kLog, kLog2, kMetal, kMetalL,
    kTrim, kRoofGrey, kRoofBrown, kRoofGreen, kRoofRed, kRoofMetal, kGlassPane, kDoorWood, kFloorWood, kBrick,
    kBlanket, kPillow, kCouch, kCounter, kCounterTop, kBridgePalN
};
const uint8_t kBridgePal[kBridgePalN - 1][3] = {
    {66, 66, 68}, {58, 58, 61}, {206, 173, 52}, {206, 206, 206}, {170, 168, 162}, {152, 150, 145}, {118, 116, 112},
    {230, 228, 220}, {204, 202, 194}, {224, 212, 180}, {198, 186, 156}, {176, 180, 178}, {152, 156, 154}, {148, 160, 136},
    {126, 138, 116}, {126, 144, 160}, {106, 122, 138}, {150, 54, 42}, {124, 42, 32}, {212, 188, 118}, {184, 162, 98},
    {124, 88, 58}, {100, 70, 46}, {150, 154, 158}, {128, 132, 136},
    {238, 238, 234}, {72, 74, 78}, {94, 68, 52}, {66, 92, 72}, {126, 46, 38}, {112, 117, 122},
    {kCarGlassRgb[0], kCarGlassRgb[1], kCarGlassRgb[2]}, {98, 64, 42}, {152, 114, 80}, {140, 72, 56},
    {226, 226, 222}, {244, 244, 240}, {84, 98, 118}, {214, 208, 196}, {70, 70, 74}};

// ONE HOUSE (user 2026-11-17, earth.bat on dia50: "are we missing buildings and houses? I see what looks like streets" ->
// "OSM footprints + voxel houses"): tools/osm_buildings.py's footprint -- WORLD x z, its kind, roof, height and the
// DEM's lowest and highest under it -- built on the world's 10 cm lattice into a Bridge's box (the bridges' own drawing,
// streaming, walking and tree-clearing take it from there):
//   * a FOUNDATION from the lowest ground to the floor (a house on a slope never floats), the floor 25 cm over the
//     highest ground under it; a WOOD FLOOR, the inside hollow -- you can walk in through its DOOR;
//   * WALLS 20 cm thick round the outline, in the kind's material (siding with lap lines, a cabin's logs, a warehouse's
//     metal), white trim on the corners and round each window; WINDOWS of real glass (the car's clear dielectric --
//     kCarGlassRgb) every ~3 m on every storey, 0.9-2.1 m over its floor;
//   * a ROOF over its long axis (OSM's roof:shape, else the kind's): gabled -- the gable ends walled up -- hipped, or
//     flat behind a parapet, 2 voxels thick, overhanging the walls 0.45 m; a brick CHIMNEY on some

struct HouseRec {
    std::vector<float> xz;
    int kind = 0, roof = 1, levels = 1;
    float height = 6.5f, footLo = 0.0f, footHi = 0.0f;
    uint32_t seed = 0;
};

template <typename BridgeT>   // (ForestApp::Bridge -- private; deduced at the call)
bool buildHouse(BridgeT &br, const HouseRec &hr, float datumAsl, bool boxOnly = false) {
    const size_t n = hr.xz.size() / 2;
    if (n < 3) return false;
    auto P = [&](size_t k) { return std::pair<double, double>(hr.xz[2 * (k % n)], hr.xz[2 * (k % n) + 1]); };
    // its long axis: the longest edge's direction; the middle
    double ux = 1.0, uz = 0.0, best = -1.0, cx = 0.0, cz = 0.0;
    for (size_t k = 0; k < n; ++k) {
        const auto [ax, az] = P(k);
        const auto [bx, bz] = P(k + 1);
        const double L = std::hypot(bx - ax, bz - az);
        if (L > best) best = L, ux = (bx - ax) / std::max(L, 1e-9), uz = (bz - az) / std::max(L, 1e-9);
        cx += ax, cz += az;
    }
    cx /= double(n), cz /= double(n);
    double A = 0.0, B = 0.0;   // half extents along / across
    for (size_t k = 0; k < n; ++k) {
        const auto [x, z] = P(k);
        A = std::max(A, std::fabs((x - cx) * ux + (z - cz) * uz));
        B = std::max(B, std::fabs(-(x - cx) * uz + (z - cz) * ux));
    }
    const int kind = hr.kind;
    const bool flat = hr.roof == 0, hip = hr.roof == 2;
    const double pitch = kind == 1 ? 0.35 : kind == 3 ? 0.25 : 0.62;
    const double rise = flat ? 0.0 : std::min(4.5, (hip ? std::min(A, B) : B) * pitch);
    const double wallH = std::max(2.4, double(hr.height) - rise);
    const double over = flat ? 0.0 : 0.45, wallT = 0.2;
    // the box
    double x0 = 1e30, z0 = 1e30, x1 = -1e30, z1 = -1e30;
    for (size_t k = 0; k < n; ++k) {
        const auto [x, z] = P(k);
        x0 = std::min(x0, x), x1 = std::max(x1, x), z0 = std::min(z0, z), z1 = std::max(z1, z);
    }
    const double pad = over + 0.6 + (kind == 0 ? 1.0 : 0.0);
    br.i0 = int64_t(std::floor((x0 - pad) / VOXEL_M));
    br.j0 = int64_t(std::floor((z0 - pad) / VOXEL_M));
    br.nx = int(std::ceil((x1 + pad) / VOXEL_M)) - int(br.i0);
    br.nz = int(std::ceil((z1 + pad) / VOXEL_M)) - int(br.j0);
    const double lo = double(hr.footLo) - datumAsl, hi = double(hr.footHi) - datumAsl;
    const int floorV = int(std::lround((hi + 0.25) / VOXEL_M));                 // the floor's top (first air voxel)
    br.y0 = int(std::floor((lo - 0.6) / VOXEL_M));
    const int eavesV = floorV + int(std::lround(wallH / VOXEL_M));
    const int topV = eavesV + int(std::ceil(rise / VOXEL_M)) + 14;
    br.ny = topV - br.y0 + 2;
    if (br.nx <= 0 || br.nz <= 0 || br.nx > 3000 || br.nz > 3000 || br.ny <= 0 || br.ny > 1200) {
        br.nx = 0;
        return false;
    }
    if (boxOnly) return true;   // (the load: its box -- the voxels when it is first wanted, ForestApp::buildBridgeTile)
    br.half = 0.0f, br.flags = 0;
    br.vox.init(br.nx, br.ny, br.nz);
    br.col.assign(size_t(br.nx) * size_t(br.nz), 0);
    br.colLo.assign(size_t(br.nx) * size_t(br.nz), int16_t(32767));
    auto put = [&](int x, int y, int z, uint8_t v) {
        if (x < 0 || z < 0 || x >= br.nx || z >= br.nz || y < 0 || y >= br.ny) return;
        br.vox.set(x, y, z, v);
        int16_t &c = br.col[size_t(x) + size_t(z) * size_t(br.nx)];
        if (y + 1 > c) c = int16_t(y + 1);
        int16_t &l = br.colLo[size_t(x) + size_t(z) * size_t(br.nx)];
        if (y < l) l = int16_t(y);
    };
    // ITS LOOK, from its kind and its id
    uint32_t h = hr.seed * 2654435761u ^ 0x9E3779B9u;
    auto rnd = [&]() { h ^= h << 13, h ^= h >> 17, h ^= h << 5; return h; };
    static const uint8_t kSidings[7][2] = {{kSideWhite, kSideWhiteL}, {kSideCream, kSideCreamL}, {kSideGrey, kSideGreyL},
                                           {kSideSage, kSideSageL}, {kSideBlue, kSideBlueL}, {kSideRed, kSideRedL},
                                           {kSideYellow, kSideYellowL}};
    uint8_t wallA, wallB, roofC;
    if (kind == 2) wallA = kLog, wallB = kLog2;
    else if (kind == 3) wallA = kMetal, wallB = kMetalL;
    else if (kind == 6) wallA = kSideRed, wallB = kSideRedL;
    else {
        const int s = int(rnd() % 7u);
        wallA = kSidings[s][0], wallB = kSidings[s][1];
    }
    static const uint8_t kRoofs[4] = {kRoofGrey, kRoofBrown, kRoofGreen, kRoofRed};
    roofC = kind == 3 ? kRoofMetal : kRoofs[rnd() % 4u];
    const bool windows = kind != 1 || best > 6.0;
    const bool chimney = (kind == 0 || kind == 2) && !flat && (rnd() % 3u) != 0u;
    // the door: the middle of the longest edge
    size_t doorEdge = 0;
    {
        double bl = -1.0;
        for (size_t k = 0; k < n; ++k) {
            const auto [ax, az] = P(k);
            const auto [bx, bz] = P(k + 1);
            const double L = std::hypot(bx - ax, bz - az);
            if (L > bl) bl = L, doorEdge = k;
        }
    }
    const double chimA = (double(rnd() % 1000u) / 1000.0 - 0.5) * A, chimB = (double(rnd() % 1000u) / 1000.0 - 0.5) * B * 0.5;
    const int levels = std::max(1, std::min(hr.levels, int(wallH / 2.6)));
    for (int z = 0; z < br.nz; ++z)
        for (int x = 0; x < br.nx; ++x) {
            const double wx = (double(br.i0 + x) + 0.5) * VOXEL_M, wz = (double(br.j0 + z) + 0.5) * VOXEL_M;
            // inside (the even-odd rule) and the nearest edge: its distance, which edge, how far along it
            bool in = false;
            double dEdge = 1e30, tEdge = 0.0, lEdge = 0.0;
            size_t eIdx = 0;
            for (size_t k = 0; k < n; ++k) {
                const auto [ax, az] = P(k);
                const auto [bx, bz] = P(k + 1);
                if (((az > wz) != (bz > wz)) && (wx < (bx - ax) * (wz - az) / (bz - az) + ax)) in = !in;
                const double dx = bx - ax, dz = bz - az, L2 = dx * dx + dz * dz;
                const double t = L2 > 1e-12 ? std::clamp(((wx - ax) * dx + (wz - az) * dz) / L2, 0.0, 1.0) : 0.0;
                const double d = std::hypot(wx - (ax + dx * t), wz - (az + dz * t));
                if (d < dEdge) dEdge = d, tEdge = t * std::sqrt(L2), lEdge = std::sqrt(L2), eIdx = k;
            }
            if (!in && dEdge > over) continue;
            const double a = (wx - cx) * ux + (wz - cz) * uz, b = -(wx - cx) * uz + (wz - cz) * ux;
            // the roof's surface over this column (m over the eaves)
            double rr = 0.0;
            if (!flat) rr = hip ? std::min((B - std::fabs(b)), (A - std::fabs(a))) * pitch : (B - std::fabs(b)) * pitch;
            rr = std::min(rr, rise);
            const int roofV = eavesV + int(std::floor(rr / VOXEL_M));
            if (!in) {   // the eaves' overhang: the roof's shell only
                put(x, roofV - br.y0, z, roofC);
                put(x, roofV - 1 - br.y0, z, roofC);
                // ...AND THE DOORSTEP (user 2026-11-17: "make sure ... the player can walk through the door"): a concrete
                // stoop under the doorway, one voxel under the floor, down to the ground -- a house on a slope is stepped up to
                if (eIdx == doorEdge && std::fabs(tEdge - 0.5 * lEdge) < 0.75 && dEdge < 0.45)
                    for (int y = 0; y < floorV - br.y0 - 1; ++y) put(x, y, z, y == floorV - br.y0 - 2 ? kConcrete : kConcrete2);
                continue;
            }
            const bool wall = dEdge <= wallT;
            // the foundation
            // (HOLLOW UNDER THE FLOOR: its walls go down to the ground and a slab lies under the floor -- filled solid, a
            //  building on Gatlinburg's hillsides was a 10 m block of 3-5 million voxels, and a loading frame of them
            //  timed the GPU out: DEVICE REMOVED, 11-17)
            for (int y = wall ? 0 : std::max(0, floorV - br.y0 - 3); y < floorV - br.y0 - 1; ++y) put(x, y, z, wall ? kConcrete2 : kConcrete);
            put(x, floorV - br.y0 - 1, z, wall ? kConcrete2 : kFloorWood);
            if (wall) {
                const bool corner = tEdge < 0.25 || tEdge > lEdge - 0.25;
                const bool doorHere = eIdx == doorEdge && std::fabs(tEdge - 0.5 * lEdge) < 0.5;
                for (int yv = floorV; yv < (flat ? eavesV + 4 : roofV + 1); ++yv) {
                    const double yy = double(yv - floorV) * VOXEL_M;   // over the floor
                    uint8_t v = ((yv - floorV) % 3 == 2) ? wallB : wallA;   // (lap lines every 30 cm)
                    if (kind == 2) v = ((yv - floorV) / 2) % 2 ? kLog2 : kLog;
                    if (corner) v = kind == 2 ? kLog2 : kTrim;
                    if (doorHere && yy < 2.1) {
                        continue;   // the doorway (air: walk in)
                    }
                    if (doorHere && yy < 2.25) v = kTrim;
                    if (windows && !corner && !doorHere && yv < eavesV && lEdge > 2.2) {
                        // windows: 1.2 m wide every ~3 m along the edge, 0.9-2.1 m over each storey's floor
                        const double spacing = kind == 3 ? 5.0 : 3.0;
                        const int nWin = std::max(1, int((lEdge - 0.8) / spacing));
                        const double step = lEdge / double(nWin);
                        const double u = std::fmod(tEdge, step) - 0.5 * step;   // (each window centred in its step)
                        const double lvl = std::fmod(yy, 3.0);
                        const int storey = int(yy / 3.0);
                        if (storey < levels) {
                            const bool inWin = std::fabs(u) < 0.6 && lvl > 0.9 && lvl < 2.1;
                            const bool frame = !inWin && std::fabs(u) < 0.72 && lvl > 0.78 && lvl < 2.22;
                            if (inWin) v = kGlassPane;
                            else if (frame) v = kTrim;
                        }
                    }
                    put(x, yv - br.y0, z, v);
                }
                if (!flat) {
                    put(x, roofV + 1 - br.y0, z, roofC);
                } else {
                    put(x, eavesV + 4 - br.y0, z, kTrim);
                }
            } else {
                // the roof's shell over the room (2 voxels) -- or the flat roof's slab
                if (flat) {
                    put(x, eavesV - br.y0, z, roofC);
                    put(x, eavesV - 1 - br.y0, z, roofC);
                } else {
                    put(x, roofV - br.y0, z, roofC);
                    put(x, roofV + 1 - br.y0, z, roofC);
                }
            }
            // the chimney: 0.6 m square, a metre over the roof where it stands
            // (from the roof up -- it ran up through the middle of the room from the floor)
            if (chimney && std::fabs(a - chimA) < 0.3 && std::fabs(b - chimB) < 0.3)
                for (int yv = std::max(floorV, roofV - 1); yv < roofV + 12; ++yv) put(x, yv - br.y0, z, kBrick);
        }
    // -- ITS ROOMS' THINGS (user 2026-11-17: "make sure all the houses have interior"): a house's and a cabin's -- a bed
    // with its blanket and pillow, a table and two chairs, a couch, a kitchen counter -- laid along its long axis inside
    // the walls, each where it fits (every voxel of it inside the outline, clear of the walls by 30 cm)
    if (kind == 0 || kind == 2 || kind == 7) {
        auto inside = [&](double wx, double wz) {
            bool in = false;
            double dE = 1e30;
            for (size_t k = 0; k < n; ++k) {
                const auto [ax, az] = P(k);
                const auto [bx, bz] = P(k + 1);
                if (((az > wz) != (bz > wz)) && (wx < (bx - ax) * (wz - az) / (bz - az) + ax)) in = !in;
                const double dx = bx - ax, dz = bz - az, L2 = dx * dx + dz * dz;
                const double t = L2 > 1e-12 ? std::clamp(((wx - ax) * dx + (wz - az) * dz) / L2, 0.0, 1.0) : 0.0;
                dE = std::min(dE, std::hypot(wx - (ax + dx * t), wz - (az + dz * t)));
            }
            return in && dE > 0.3;
        };
        // a box of furniture in the house's (a along, b across) frame, metres; y over the floor in voxels
        auto box = [&](double a0, double a1, double b0, double b1, int y0v, int y1v, uint8_t v, bool test) -> bool {
            for (int pass = test ? 0 : 1; pass < 2; ++pass)
                for (double aa = a0; aa <= a1 + 1e-6; aa += VOXEL_M * 0.5)
                    for (double bb = b0; bb <= b1 + 1e-6; bb += VOXEL_M * 0.5) {
                        const double wx = cx + aa * ux - bb * uz, wz = cz + aa * uz + bb * ux;
                        if (pass == 0) {
                            if (!inside(wx, wz)) return false;
                            continue;
                        }
                        const int x = int(std::floor(wx / VOXEL_M)) - int(br.i0), z = int(std::floor(wz / VOXEL_M)) - int(br.j0);
                        for (int y = y0v; y < y1v; ++y) put(x, floorV - br.y0 + y, z, v);
                    }
            return true;
        };
        const double Ai = A - 0.5, Bi = B - 0.5;
        if (Ai > 2.0 && Bi > 1.4) {
            // the bed, at the far end (+a): its frame, the blanket, a pillow at its head
            const double ba1 = Ai, ba0 = Ai - 2.0;
            if (box(ba0, ba1, -Bi + 0.1, -Bi + 1.5, 0, 3, kDoorWood, true)) {
                box(ba0, ba1, -Bi + 0.1, -Bi + 1.5, 3, 5, kBlanket, false);
                box(ba1 - 0.45, ba1, -Bi + 0.25, -Bi + 1.35, 5, 6, kPillow, false);
            }
            // the table and two chairs, in the middle
            const double ta = -0.2 * Ai;
            if (box(ta - 0.6, ta + 0.6, -0.4, 0.4, 7, 8, kFloorWood, true)) {
                box(ta - 0.55, ta - 0.45, -0.35, -0.25, 0, 7, kDoorWood, false);
                box(ta + 0.45, ta + 0.55, -0.35, -0.25, 0, 7, kDoorWood, false);
                box(ta - 0.55, ta - 0.45, 0.25, 0.35, 0, 7, kDoorWood, false);
                box(ta + 0.45, ta + 0.55, 0.25, 0.35, 0, 7, kDoorWood, false);
                for (const double cb : {-0.75, 0.75}) {
                    if (box(ta - 0.2, ta + 0.2, cb - 0.2, cb + 0.2, 4, 5, kDoorWood, true)) {
                        box(ta - 0.2, ta - 0.1, cb - 0.2, cb + 0.2, 0, 4, kDoorWood, false);
                        box(ta + 0.1, ta + 0.2, cb - 0.2, cb + 0.2, 0, 4, kDoorWood, false);
                        box(ta - 0.2, ta + 0.2, cb - 0.2, cb + 0.2, 4, 5, kDoorWood, false);
                        box(ta - 0.2, ta + 0.2, cb + (cb > 0 ? 0.1 : -0.2), cb + (cb > 0 ? 0.2 : -0.1), 5, 10, kDoorWood, false);
                    }
                }
            }
            // the couch, against the far side (+b), toward the near end
            const double ca = -0.65 * Ai;
            if (box(ca - 1.0, ca + 1.0, Bi - 0.9, Bi - 0.1, 0, 4, kCouch, true)) {
                box(ca - 1.0, ca + 1.0, Bi - 0.9, Bi - 0.1, 0, 4, kCouch, false);
                box(ca - 1.0, ca + 1.0, Bi - 0.3, Bi - 0.1, 4, 8, kCouch, false);
                box(ca - 1.0, ca - 0.85, Bi - 0.9, Bi - 0.1, 4, 6, kCouch, false);
                box(ca + 0.85, ca + 1.0, Bi - 0.9, Bi - 0.1, 4, 6, kCouch, false);
            }
            // the kitchen counter, along the near end (-a)
            if (box(-Ai, -Ai + 0.6, -Bi + 0.3, -Bi + 2.2, 0, 9, kCounter, true)) {
                box(-Ai, -Ai + 0.6, -Bi + 0.3, -Bi + 2.2, 0, 9, kCounter, false);
                box(-Ai, -Ai + 0.65, -Bi + 0.3, -Bi + 2.2, 9, 10, kCounterTop, false);
            }
        }
    }
    return true;
}
}   // namespace

void ForestApp::loadBridges() {
    bridges_.clear();
    if (std::getenv("V2_NO_BRIDGES") || !clip_.ok || world_.levelOn() || opt_.clipDem.empty()) return;
    std::string path = opt_.clipDem;
    const size_t dot = path.rfind('.');
    if (dot != std::string::npos) path = path.substr(0, dot);
    const std::string housePath = path + ".vbhouses";
    path += ".vbbridges";
    std::error_code ec;
    const auto t0 = std::chrono::steady_clock::now();
    // (no bridges: the houses may still be -- see below; an empty bridge file is read as none)
    FILE *f = std::filesystem::exists(path, ec) ? std::fopen(path.c_str(), "rb") : nullptr;
    char magic[8] = {};
    int32_t n = 0;
    if (f && (std::fread(magic, 1, 8, f) != 8 || std::memcmp(magic, "VBBRIDG2", 8) != 0 || std::fread(&n, 4, 1, f) != 1 || n < 0 ||
              n > 100000)) {
        std::printf("  bridges  %s: not a VBBRIDG2 file -- none\n", path.c_str());
        n = 0;
    }
    if (!f) n = 0;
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
    if (f) std::fclose(f);
    const size_t nBridges = bridges_.size();

    VoxModel tm;   // (the tiles' shared palette)
    for (int e = 1; e < kBridgePalN; ++e)
        tm.pal[size_t(e - 1)] = {kBridgePal[e - 1][0], kBridgePal[e - 1][1], kBridgePal[e - 1][2], 255};
    size_t voxels = 0, tiles = 0;
    // THE HOUSES (<map>.vbhouses, tools/osm_buildings.py -- see buildHouse): built first, tiled with the bridges below
    size_t nHouses = 0, housesWet = 0;
    if (!std::getenv("V2_NO_HOUSES") && std::filesystem::exists(housePath, ec)) {
        if (FILE *hf = std::fopen(housePath.c_str(), "rb")) {
            char hm[8] = {};
            int32_t hn = 0;
            if (std::fread(hm, 1, 8, hf) == 8 && std::memcmp(hm, "VBHOUSE1", 8) == 0 && std::fread(&hn, 4, 1, hf) == 1 && hn >= 0 &&
                hn < 2000000) {
                const float datum = clip_.demDatumAsl();
                for (int k = 0; k < hn; ++k) {
                    int32_t hdrI[3] = {};
                    float hdrF[3] = {};
                    int32_t tail[2] = {};
                    if (std::fread(hdrI, 4, 3, hf) != 3 || std::fread(hdrF, 4, 3, hf) != 3 || std::fread(tail, 4, 2, hf) != 2) break;
                    if (hdrI[0] < 3 || hdrI[0] > 100000) break;
                    HouseRec hr;
                    hr.xz.resize(size_t(hdrI[0]) * 2);
                    if (std::fread(hr.xz.data(), 4, hr.xz.size(), hf) != hr.xz.size()) break;
                    hr.kind = hdrI[1], hr.roof = hdrI[2], hr.height = hdrF[0], hr.footLo = hdrF[1], hr.footHi = hdrF[2];
                    hr.seed = uint32_t(tail[0]), hr.levels = tail[1];
                    // NOT IN THE WATER (user 2026-11-18, a white block standing in Diablo Lake off the beach: "remove houses out
                    // of water"): OSM's footprint where the lake is (a drowned building, a boathouse, a footprint traced
                    // against an older shoreline) -- its middle on water, or 40% or more of its outline (corners and the
                    // middles of its sides): left out. A house at the shore with its feet on dry ground stays
                    {
                        const size_t nv = hr.xz.size() / 2;
                        double cx = 0.0, cz = 0.0;
                        for (size_t q = 0; q < nv; ++q) cx += hr.xz[2 * q], cz += hr.xz[2 * q + 1];
                        cx /= double(nv), cz /= double(nv);
                        const auto wet = [&](double wx, double wz) {
                            const int i = int(std::floor((wx - clip_.originX) / VOXEL_M)), j = int(std::floor((wz - clip_.originZ) / VOXEL_M));
                            return clip_.lakeTopVox(i, j) != ClipGround::kNoLake;
                        };
                        int pts = 0, wetN = 0;
                        for (size_t q = 0; q < nv; ++q) {
                            const double ax = hr.xz[2 * q], az = hr.xz[2 * q + 1];
                            const double bx = hr.xz[2 * ((q + 1) % nv)], bz = hr.xz[2 * ((q + 1) % nv) + 1];
                            wetN += wet(ax, az) ? 1 : 0;
                            wetN += wet(0.5 * (ax + bx), 0.5 * (az + bz)) ? 1 : 0;
                            pts += 2;
                        }
                        if (wet(cx, cz) || wetN * 10 >= pts * 4) {
                            ++housesWet;
                            continue;
                        }
                    }
                    // (ONLY ITS BOX NOW -- the Rockies' 15,067 buildings built at the load were most of a minute of it; its
                    //  voxels come with its first wanted tile, buildBridgeTile)
                    Bridge house;
                    if (buildHouse(house, hr, datum, /*boxOnly=*/true)) {
                        house.hxz = std::move(hr.xz);
                        house.hKind = hr.kind, house.hRoof = hr.roof, house.hLevels = hr.levels;
                        house.hH = hr.height, house.hLo = hr.footLo, house.hHi = hr.footHi, house.hDatum = datum, house.hSeed = hr.seed;
                        bridges_.push_back(std::move(house)), ++nHouses;
                    }
                }
            }
            std::fclose(hf);
        }
        if (housesWet) std::printf("v2: houses -- %zu standing in water left out\n", housesWet), std::fflush(stdout);
    }
    for (size_t bi = 0; bi < bridges_.size(); ++bi) {
        Bridge &br = bridges_[bi];
        if (bi >= nBridges) goto tiles;   // (a house: its voxels are in -- only its tiles below)
        {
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
        }
    tiles:
        // -- DRAWN IN TILES: each kBridgeTile columns a side, as tall as what is in it
        // (A HOUSE IN ONE TILE: turned on the lattice and padded for its eaves, an ordinary house's box is just over a
        //  bridge tile's 19.2 m -- it came out as FOUR tiles, the Smokies' 8,072 houses as 31,000, and 512 slots drew
        //  ~130 houses. A house's tile is 38.4 m)
        const int kTile = br.hKind >= 0 ? 2 * kBridgeTile : kBridgeTile;
        for (int tz = 0; tz < br.nz; tz += kTile)
            for (int tx = 0; tx < br.nx; tx += kTile) {
                // (+1: each tile takes its +x and +z neighbours' first voxels too -- the seams' faces coincide, the same
                //  colour, so nothing shows; without it the float corners left hairline gaps a ray fell through)
                const int sx = std::min(kTile + 1, br.nx - tx), sz = std::min(kTile + 1, br.nz - tz);
                int lo = br.ny, hi = -1;
                if (br.col.empty()) lo = 0, hi = br.ny - 1;   // (a house not built yet: its whole box)
                else
                for (int z = tz; z < tz + sz; ++z)
                    for (int x = tx; x < tx + sx; ++x) {
                        const int c = br.col[size_t(x) + size_t(z) * size_t(br.nx)];
                        if (c <= 0) continue;
                        hi = std::max(hi, c - 1);
                        lo = std::min(lo, int(br.colLo[size_t(x) + size_t(z) * size_t(br.nx)]));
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
    bridgeSlotOwner_.assign(size_t(kBridgeSlots), std::pair<int, int>(-1, -1));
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
            if (br.hKind >= 0) continue;   // (a house's trees are taken off its footprint in the bake -- osm_buildings.py)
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
    std::printf("  bridges  %s: %zu bridges + %zu houses, %zu tiles (built near you, %d at most -- tickBridges), %.0f ms\n",
                path.c_str(), nBridges, nHouses, tiles, kBridgeSlots,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

// ONE TILE'S VOXELS, cut from its bridge's (read only -- a worker's)
size_t ForestApp::cutBridgeTile(const Bridge &br, const Bridge::Tile &t, VoxModel *out) {
    VoxModel &m = *out;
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
    return got;
}

// THE BRIDGES' TEMPLATE (2026-11-20): one model holding every entry of their palette under their forced colours (the
// houses' glass too) -- each tile is put in as a clone of it with its own mesh (cloneFlyerMesh), and meshed with its
// table (bridgeTplIds_). -1 until the first tile is wanted
static int gBridgeTpl = -1;
static std::vector<uint8_t> gBridgeTplIds;
static int gBridgeJobs = 0;   // (tiles on the workers now -- at most kBridgeJobs at once)
// THE HOUSES' OWN WORKERS, FOUR AT ONCE TOO (user 2026-11-24, "are you watching my game for hitches": 10 of 20-170 ms in
// tickBridges with nothing added, standing still) -- a house's voxels were started on a thread of their own for EVERY
// wanted house the frame it came into the list, uncounted: hundreds at once on every core, the main thread starved.
// Counted by the thread itself (it ends it), so one whose tile left the list still gives its place back
static std::atomic<int> gHouseJobs{0};
static constexpr int kHouseJobs = 4;
static int gHouseStarts = 0, gCutStarts = 0;   // (this frame's -- the hitch line)
// (and every bridge/house worker under the game's own threads: they wait, the frame does not)
static void bridgeWorkerLow() {
#ifdef _WIN32
    ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
}

// ...AND ONE MADE NOW, ON THIS THREAD (a bite into a house: houseChip re-meshes the tiles it reached at once)
bool ForestApp::buildBridgeTileNow(Bridge &br, Bridge::Tile &t) {
    VoxModel m;
    if (!cutBridgeTile(br, t, &m)) {
        t.model = -2;
        return false;
    }
    const size_t forcedWas = world_.forcedColour_.size();
    if (const uint8_t glass = world_.behaviourMtl(6)) world_.forceModelColour(kCarGlassRgb[0], kCarGlassRgb[1], kCarGlassRgb[2], glass);
    t.model = world_.addFlyerModel(m, "bridge", &t.sx, &t.sy, &t.sz, /*keepVoxels=*/false, /*matchTol=*/0);
    world_.forcedColour_.resize(forcedWas);
    if (t.model < 0) t.model = -2;
    return t.model >= 0;
}

// ONE TILE STARTED: a house's voxels made here the first time (they are the bridge's own, so on this thread), then the
// cut and the mesh on a worker. false: nothing to build (t.model -2)
bool ForestApp::buildBridgeTile(Bridge &br, Bridge::Tile &t) {
    if (br.hKind >= 0 && br.col.empty()) {   // (a house's voxels, the first time it is wanted -- see loadBridges)
        // ...ON A WORKER (Bridge::HouseOut): started the first time, taken in when done -- until then the tile waits
        // (true, no job: asked again next frame). V2_HOUSE_SYNC=1: made here, as before
        static const bool kSync = std::getenv("V2_HOUSE_SYNC") != nullptr;
        HouseRec hr;
        hr.xz = br.hxz;
        hr.kind = br.hKind, hr.roof = br.hRoof, hr.levels = br.hLevels;
        hr.height = br.hH, hr.footLo = br.hLo, hr.footHi = br.hHi, hr.seed = br.hSeed;
        if (kSync) {
            if (!buildHouse(br, hr, br.hDatum) || br.col.empty()) {
                t.model = -2;
                return false;
            }
        } else if (!br.houseJob) {
            if (gHouseJobs.load(std::memory_order_acquire) >= kHouseJobs) return true;   // (four already: asked again later)
            auto hj = std::make_shared<Bridge::HouseOut>();
            br.houseJob = hj;
            const float datum = br.hDatum;
            gHouseJobs.fetch_add(1, std::memory_order_acq_rel);
            ++gHouseStarts;
            std::thread([hj, hr, datum]() {
                bridgeWorkerLow();
                hj->ok = buildHouse(*hj, hr, datum) && !hj->col.empty();
                hj->done.store(true, std::memory_order_release);
                gHouseJobs.fetch_sub(1, std::memory_order_acq_rel);
            }).detach();
            return true;
        } else if (!br.houseJob->done.load(std::memory_order_acquire)) {
            return true;   // (still being made)
        } else {
            const std::shared_ptr<Bridge::HouseOut> hj = std::move(br.houseJob);
            if (!hj->ok) {
                t.model = -2;
                return false;
            }
            // (the box is the load's -- buildHouse's boxOnly made the same numbers -- so only the voxels come in)
            br.i0 = hj->i0, br.j0 = hj->j0, br.y0 = hj->y0, br.nx = hj->nx, br.ny = hj->ny, br.nz = hj->nz;
            br.half = hj->half, br.flags = hj->flags;
            br.vox = std::move(hj->vox);
            br.colLo = std::move(hj->colLo);
            br.col = std::move(hj->col);
        }
    }
    if (gBridgeTpl < 0 || !world_.flyerEntryIds(gBridgeTpl)) {
        VoxModel m;
        for (int e = 1; e < kBridgePalN; ++e)
            m.pal[size_t(e - 1)] = {kBridgePal[e - 1][0], kBridgePal[e - 1][1], kBridgePal[e - 1][2], 255};
        m.sx = kBridgePalN - 1, m.sy = 1, m.sz = 1;
        m.m.resize(size_t(m.sx));
        for (int e = 0; e < m.sx; ++e) m.m[size_t(e)] = uint8_t(e + 1);
        const size_t forcedWas = world_.forcedColour_.size();
        if (const uint8_t glass = world_.behaviourMtl(6)) world_.forceModelColour(kCarGlassRgb[0], kCarGlassRgb[1], kCarGlassRgb[2], glass);
        int sx = 0, sy = 0, sz = 0;
        gBridgeTpl = world_.addFlyerModel(m, "bridge template", &sx, &sy, &sz, /*keepVoxels=*/false, /*matchTol=*/0);
        world_.forcedColour_.resize(forcedWas);
        if (gBridgeTpl < 0) {
            t.model = -2;
            return false;
        }
        world_.assignModelTables();
        gBridgeTplIds = *world_.flyerEntryIds(gBridgeTpl);   // (COPIED: flyers_ grows under it)
    }
    auto job = std::make_shared<Bridge::Tile::Job>();
    t.job = job;
    ++gBridgeJobs;
    const Bridge *bp = &br;
    Bridge::Tile geo = t;
    geo.job.reset();
    const std::vector<uint8_t> ids = gBridgeTplIds;
    ++gCutStarts;
    std::thread([bp, geo, ids, job]() {
        bridgeWorkerLow();
        VoxModel m;
        job->got = cutBridgeTile(*bp, geo, &m);
        if (job->got) {
            const VoxAsset a = toWorldWhole(m);
            job->sx = a.sx, job->sy = a.sy, job->sz = a.sz;
            if (a.sx > 0) job->mesh = meshAsset(a, ids, VOXEL_M);
        }
        job->done.store(true, std::memory_order_release);
    }).detach();
    return true;
}

static uint64_t gBridgeBytes = 0;   // the built tiles' structures, bytes (tickBridges' budget)
static bool gBridgeCount = true;    // (counted again at the next tick)
static bool gBridgeTight = false;   // (the card within kBridgeRoomGB of its budget: no new tile, the far ones let go)
void ForestApp::tickBridges() {
    if (bridges_.empty() || !clip_.ok) return;
    const bool show = !world_.levelOn();
    constexpr float kBridgeDrawM = 3000.0f, kBridgeKeepM = 3600.0f;
    // (V2_HITCH_LIVE: the parts of a slow one -- user 2026-11-24, a 419 ms jet frame here)
    const auto bt0 = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point bt1 = bt0, bt2 = bt0;
    int brReleased = 0, brAdded = 0;
    size_t brTiles = 0;
    gHouseStarts = 0, gCutStarts = 0;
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
                // (a house counts twice as far for its place in the near list -- 2026-11-27 night, a bridge cut short: a
                //  town's houses round it filled the kBridgeSlots before the bridge's own far tiles got in)
                if (d2 <= kBridgeDrawM * kBridgeDrawM) cands.emplace_back(br.hKind >= 0 ? 4.0f * d2 : d2, bi, ti);
                else if (t.model >= 0 && d2 > kBridgeKeepM * kBridgeKeepM) {
                    world_.releaseFlyerModel(t.model);   // (no slot wears it: it left the near list before it got this far)
                    t.model = -1;
                    ++brReleased;
                }
                ++brTiles;
            }
        }
        const size_t keep = std::min(cands.size(), size_t(kBridgeSlots));
        std::partial_sort(cands.begin(), cands.begin() + ptrdiff_t(keep), cands.end());
        bridgeWant_.clear();
        for (size_t k = 0; k < keep; ++k) bridgeWant_.emplace_back(std::get<1>(cands[k]), std::get<2>(cands[k]));
        // A TILE KEEPS ITS SLOT (user 2026-11-17, v2_edit_010: "the houses are glitching" -- a house missing one frame,
        // smeared the next): the built tiles of the near list used to be dealt into the slots IN LIST ORDER every frame,
        // so each re-sort by distance (every 20 frames) and each newly built tile renumbered every slot after it -- a
        // slot's instance jumped from one house to another, and the denoiser dragged each across the screen. Now a
        // tile owns its slot from the frame it is first drawn until it leaves the near list; only then is it handed on
        for (Bridge &br : bridges_)
            for (Bridge::Tile &t : br.tiles) t.want = false;
        for (const auto &w : bridgeWant_) bridges_[size_t(w.first)].tiles[size_t(w.second)].want = true;
        // ...AND A BUILT ONE NO LONGER WANTED GIVES ITS MODEL BACK NOW (user 2026-11-24: the game at 4 fps, 12.5 of 10.3 GB --
        // "v2::blasSlab 5250 MB", 4954 MB of it live -- after a x12 flight over the bridges and houses: every tile built kept
        // its structure until 3.6 km behind, the big ones 100+ MB each). Its slot is let go just below; the model goes
        // kFlyerReleaseFrames later (releaseFlyerModel), when nothing draws it. V2_BRIDGE_KEEP_OLD=1: kept to 3.6 km
        static const bool kKeepOld = std::getenv("V2_BRIDGE_KEEP_OLD") != nullptr;
        // (a margin past the near list's edge, kBridgeMarginM, so one hovering at the edge does not build and drop the same
        // tile over and over)
        constexpr float kBridgeMarginM = 300.0f;
        const float edgeM = (keep > 0 && keep == size_t(kBridgeSlots) ? std::sqrt(std::get<0>(cands[keep - 1])) : kBridgeDrawM) + kBridgeMarginM;
        if (!kKeepOld)
            for (Bridge &br : bridges_)
                for (Bridge::Tile &t : br.tiles)
                    if (t.model >= 0 && !t.want) {   // (its slot, if any, goes dark on the hold model just below)
                        const Vec3 q = midOf(br, t) - pos_;
                        if (!gBridgeTight && q.x * q.x + q.z * q.z <= edgeM * edgeM) continue;
                        world_.releaseFlyerModel(t.model);
                        t.model = -1;
                        ++brReleased;
                    }
        // A JOB WHOSE TILE LEFT THE LIST IS COLLECTED HERE (2026-11-24, found in the A/B on the user's route: the finished
        // jobs were taken only off the near list, so one whose tile fell out of it while on a worker -- a jet does that in
        // seconds -- held its place in kBridgeJobs for ever; four of them, and no house or bridge was built again)
        for (Bridge &br : bridges_)
            for (Bridge::Tile &t : br.tiles)
                if (!t.want && t.job && t.job->done.load(std::memory_order_acquire)) {
                    t.job.reset();
                    --gBridgeJobs;
                }
        gBridgeCount = true;   // (counted again below)
        for (int s = 0; s < kBridgeSlots; ++s) {
            auto &own = bridgeSlotOwner_[size_t(s)];
            if (own.first < 0) continue;
            Bridge::Tile &t = bridges_[size_t(own.first)].tiles[size_t(own.second)];
            if (t.want && t.model >= 0) continue;
            t.slot = -1;
            own = {-1, -1};
            if (bridgeHoldModel_ >= 0)   // (dark, on the hold model -- a hidden instance still needs a living structure)
                world_.publishProp(kBridgeSlot0 + s, false, bridgeHoldModel_, 1, 1, 1, Vec3(0.0f, -1000.0f, 0.0f), Vec3(1, 0, 0),
                                   Vec3(0, 1, 0), Vec3(0, 0, 1), /*flush=*/false);
        }
    }
    bt1 = std::chrono::steady_clock::now();
    // BUILT ON WORKERS, NEAREST FIRST (2026-11-20, "the game is hitching in general" -- a tile's model was 100-470 ms of the
    // main thread): each wanted tile's voxels are cut and meshed on a worker (buildBridgeTile -- at most kBridgeJobs at
    // once), and the finished ones go in as models of their own with the bridges' template's colour table, their
    // structures recorded in ONE flyer batch a frame and COMPACTED by its drain (World::addFlyerMesh -- as clones they kept
    // the uncompacted structures, ~2.5 GB over budget: "my game says 20 fps"), the batch ended without a wait on the device
    // (endFlyerBatchLazy -- these are flyer-band slots only), ~4 ms of them a frame
    {
        constexpr int kBridgeJobs = 4;
        const auto t0 = std::chrono::steady_clock::now();
        bool batch = false;
        // ...WITHIN A BUDGET OF VIDEO MEMORY (the same 12.5 GB): the built tiles' structures counted (every scan, and as
        // each goes in); past kBridgeBudgetMB no new tile is built -- the near list is nearest first, so the nearest are
        // in. V2_BRIDGE_BUDGET_MB=0: no budget
        static const double kBridgeBudgetMB = std::getenv("V2_BRIDGE_BUDGET_MB") ? std::atof(std::getenv("V2_BRIDGE_BUDGET_MB")) : 768.0;
        if (gBridgeCount) {
            gBridgeCount = false;
            gBridgeBytes = 0;
            for (const Bridge &br : bridges_)
                for (const Bridge::Tile &t : br.tiles)
                    if (t.model >= 0) gBridgeBytes += world_.flyerBlasBytes(t.model);
        }
        // ...AND WITHIN WHAT THE CARD HAS LEFT (the A/B on the user's route, 2026-11-24: the world alone at 10.1-10.3 of
        // 10.5 GB, so 768 MB of houses still put it over): past kBridgeRoomGB of the budget Windows gives the game, no
        // new tile -- but the nearest kBridgeFloorMB always. Asked every 20 frames
        static const double kBridgeRoomGB = std::getenv("V2_BRIDGE_ROOM_GB") ? std::atof(std::getenv("V2_BRIDGE_ROOM_GB")) : 0.4;
        constexpr double kBridgeFloorMB = 128.0;
        if (bridgeTickN_ % 20 == 1) {
            const double use = vramUsedGB(), bud = vramBudgetGB();
            gBridgeTight = bud > 0.0 && use > bud - kBridgeRoomGB;
        }
        const double brMB = double(gBridgeBytes) / 1048576.0;
        const bool overBudget = (kBridgeBudgetMB > 0.0 && brMB > kBridgeBudgetMB) || (gBridgeTight && brMB > kBridgeFloorMB);
        // ...BUT A BRIDGE IS BUILT WHOLE (user 2026-11-27 night: "BRIDGE ISNT LOADING IN" -- the deck stopped dead over the water
        // at a tile's edge: the game at 10.2-10.4 of 9.96 GB, so tight, and the 128 MB floor went on the houses round it, some
        // 100+ MB a house): when tight, a bridge's tile (hKind -1, a few MB of deck) still goes in, up to kBridgeBudgetMB; only
        // the houses wait for room
        const bool hardBudget = kBridgeBudgetMB > 0.0 && brMB > kBridgeBudgetMB;
        for (const auto &w : bridgeWant_) {
            Bridge &br = bridges_[size_t(w.first)];
            Bridge::Tile &t = br.tiles[size_t(w.second)];
            if (t.model != -1) continue;   // (built, or nothing to build)
            if (hardBudget) break;         // (the budget spent: the rest wait for room -- nearest first)
            if (overBudget && br.hKind >= 0) continue;   // (tight: a house waits; a bridge goes on)
            if (!t.job) {
                if (gBridgeJobs < kBridgeJobs) buildBridgeTile(br, t);
                continue;
            }
            if (!t.job->done.load(std::memory_order_acquire)) continue;
            if (batch && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() > (!bootShown_ ? 30.0 : 4.0)) break;
            const std::shared_ptr<Bridge::Tile::Job> job = std::move(t.job);
            --gBridgeJobs;
            if (!job->got || job->mesh.triCount() == 0) {
                t.model = -2;   // (nothing in it: never asked again)
                continue;
            }
            if (!batch) world_.beginFlyerBatch(), world_.setLazyMaterials(true), batch = true;
            t.model = world_.addFlyerMesh(gBridgeTpl, job->mesh, job->sx, job->sy, job->sz);
            ++brAdded;
            if (t.model >= 0) gBridgeBytes += world_.flyerBlasBytes(t.model);
            if (t.model < 0) {
                t.model = -2;
                continue;
            }
            t.sx = job->sx, t.sy = job->sy, t.sz = job->sz;
        }
        if (batch) world_.endFlyerBatchLazy(), world_.setLazyMaterials(false);
    }
    bt2 = std::chrono::steady_clock::now();
    // DRAWN: each built tile of the near list in ITS OWN slot (see the near list above) -- a free one taken the first
    // frame it is built, nearest first
    int freeAt = 0;
    for (const auto &w : bridgeWant_) {
        Bridge &br = bridges_[size_t(w.first)];
        Bridge::Tile &t = br.tiles[size_t(w.second)];
        if (t.model < 0) continue;
        if (t.slot < 0) {
            while (freeAt < kBridgeSlots && bridgeSlotOwner_[size_t(freeAt)].first >= 0) ++freeAt;
            if (freeAt >= kBridgeSlots) continue;   // (every slot owned: it waits for one to come free)
            t.slot = freeAt;
            bridgeSlotOwner_[size_t(freeAt)] = {w.first, w.second};
        }
        world_.publishProp(kBridgeSlot0 + t.slot, show, t.model, t.sx, t.sy, t.sz, midOf(br, t), Vec3(1, 0, 0), Vec3(0, 1, 0),
                           Vec3(0, 0, 1), /*flush=*/false);
    }
    world_.flushFlyerInstances();   // (the vines flush before this is called: its own slots go up here)
    bridgesShown_ = show;
    if (static const bool kLive = std::getenv("V2_HITCH_LIVE") != nullptr; kLive) {
        auto ms = [](std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b) {
            return std::chrono::duration<double, std::milli>(b - a).count();
        };
        const auto bt3 = std::chrono::steady_clock::now();
        if (ms(bt0, bt3) > 20.0)
            std::printf("hitch-bridges: %.1f ms -- the near list %.1f (%zu tiles looked at, %d models given back) | built ones in %.1f "
                        "(%d added; started %d houses, %d tiles -- %d houses on workers) | drawn + flush %.1f%c",
                        ms(bt0, bt3), ms(bt0, bt1), brTiles, brReleased, ms(bt1, bt2), brAdded, gHouseStarts, gCutStarts,
                        gHouseJobs.load(), ms(bt2, bt3), 10);
    }
}

bool ForestApp::houseRay(const Vec3 &from, const Vec3 &dir, float reachM, Vec3 *at, float *dist) const {
    if (bridges_.empty() || !clip_.ok || world_.levelOn()) return false;
    const double ox = double(from.x) + clip_.originX, oz = double(from.z) + clip_.originZ;
    float best = reachM + 1.0f;
    for (const Bridge &br : bridges_) {
        if (br.hKind < 0 || br.col.empty() || br.nx <= 0) continue;
        // (its box, grown by the reach)
        const double bx0 = double(br.i0) * VOXEL_M, bz0 = double(br.j0) * VOXEL_M;
        if (ox < bx0 - reachM || oz < bz0 - reachM || ox > bx0 + double(br.nx) * VOXEL_M + reachM ||
            oz > bz0 + double(br.nz) * VOXEL_M + reachM)
            continue;
        const float by0 = clip_.datumY + float(br.y0) * VOXEL_M;
        // a march a quarter voxel a step (a house's walls are 2 voxels thick -- nothing is stepped over)
        const float step = 0.25f * VOXEL_M;
        for (float t = 0.0f; t <= reachM && t < best; t += step) {
            const int x = int(std::floor((ox + double(dir.x) * t) / VOXEL_M)) - int(br.i0);
            const int z = int(std::floor((oz + double(dir.z) * t) / VOXEL_M)) - int(br.j0);
            const int y = int(std::floor((from.y + dir.y * t - by0) / VOXEL_M));
            if (x < 0 || z < 0 || y < 0 || x >= br.nx || z >= br.nz || y >= br.ny) continue;
            if (br.vox.get(x, y, z)) {
                best = t;
                break;
            }
        }
    }
    if (best > reachM) return false;
    if (at) *at = from + dir * best;
    if (dist) *dist = best;
    return true;
}

int ForestApp::houseChip(const Vec3 &at, const Vec3 &dir, int radiusVox) {
    if (bridges_.empty() || !clip_.ok || world_.levelOn()) return 0;
    const Vec3 p = at + dir * (0.5f * VOXEL_M);   // (into the struck voxel)
    const double wx = double(p.x) + clip_.originX, wz = double(p.z) + clip_.originZ;
    const int r = std::clamp(radiusVox, 1, 14);
    for (size_t bi = 0; bi < bridges_.size(); ++bi) {
        Bridge &br = bridges_[bi];
        if (br.hKind < 0 || br.col.empty() || br.nx <= 0) continue;
        const int cx = int(std::floor(wx / VOXEL_M)) - int(br.i0), cz = int(std::floor(wz / VOXEL_M)) - int(br.j0);
        const int cy = int(std::floor((p.y - clip_.datumY) / VOXEL_M)) - br.y0;
        if (cx < -r || cz < -r || cy < -r || cx >= br.nx + r || cz >= br.nz + r || cy >= br.ny + r) continue;
        // (NO WORKER STILL CUTTING ONE OF ITS TILES -- they read br.vox, which the bite is about to change)
        for (Bridge::Tile &wt : br.tiles)
            if (wt.job)
                while (!wt.job->done.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::microseconds(200));
        // THE BITE: a ball of r voxels, what it held kept as the body's own cube (x, z, then up -- World::carveLevel's)
        const int sn = 2 * r + 1;
        std::vector<uint8_t> spoil(size_t(sn) * size_t(sn) * size_t(sn), mat::AIR);
        int n = 0;
        for (int dy = -r; dy <= r; ++dy)
            for (int dz = -r; dz <= r; ++dz)
                for (int dx = -r; dx <= r; ++dx) {
                    if (dx * dx + dy * dy + dz * dz > r * r + r) continue;
                    const int x = cx + dx, y = cy + dy, z = cz + dz;
                    if (x < 0 || z < 0 || y < 0 || x >= br.nx || z >= br.nz || y >= br.ny) continue;
                    const uint8_t v = br.vox.get(x, y, z);
                    if (!v) continue;
                    // (its colour as a world material -- the nearest the world holds, asked once an entry)
                    if (v < 64 && !houseMat_[v] && v < kBridgePalN) {
                        const std::array<uint8_t, 4> c = {kBridgePal[v - 1][0], kBridgePal[v - 1][1], kBridgePal[v - 1][2], 255};
                        uint8_t id = world_.palette.nearestModelColor(c, 450, /*avoidFoliage=*/true, /*greyOnGrey=*/true);
                        if (!id) id = world_.palette.nearestModelColor(c, 450, /*avoidFoliage=*/false, /*greyOnGrey=*/false);
                        houseMat_[v] = id ? id : uint8_t(mat::ROCK);
                    }
                    spoil[size_t(dx + r) + size_t(dz + r) * size_t(sn) + size_t(dy + r) * size_t(sn) * size_t(sn)] =
                        v < 64 && houseMat_[v] ? houseMat_[v] : uint8_t(mat::ROCK);
                    br.vox.set(x, y, z, 0);
                    ++n;
                }
        if (!n) continue;
        // its columns' tops, where the bite took them (what is stood on)
        for (int z = std::max(0, cz - r); z <= std::min(br.nz - 1, cz + r); ++z)
            for (int x = std::max(0, cx - r); x <= std::min(br.nx - 1, cx + r); ++x) {
                int16_t &c = br.col[size_t(x) + size_t(z) * size_t(br.nx)];
                while (c > 0 && !br.vox.get(x, c - 1, z)) --c;
            }
        // its tiles the bite reaches: meshed again, each in the slot it holds; the old model let go after
        for (size_t ti = 0; ti < br.tiles.size(); ++ti) {
            Bridge::Tile &t = br.tiles[ti];
            if (cx + r < t.x0 || cz + r < t.z0 || cx - r >= t.x0 + t.w || cz - r >= t.z0 + t.d) continue;
            if (t.model == -1) continue;   // (not built now: it is cut from the carved voxels when it is)
            const int old = t.model;
            t.model = -1;
            gBridgeCount = true;   // (its structure changes size: tickBridges counts again)
            world_.beginFlyerBatch(), world_.setLazyMaterials(true);
            buildBridgeTileNow(br, t);
            world_.endFlyerBatchLazy(), world_.setLazyMaterials(false);
            world_.assignModelTables();
            if (t.slot >= 0) {
                const Vec3 corner(float(double(br.i0 + t.x0) * VOXEL_M - clip_.originX), clip_.datumY + float(double(br.y0 + t.y0) * VOXEL_M),
                                  float(double(br.j0 + t.z0) * VOXEL_M - clip_.originZ));
                const Vec3 mid = corner + Vec3(0.5f * float(t.w) * VOXEL_M, 0.5f * float(t.h) * VOXEL_M, 0.5f * float(t.d) * VOXEL_M);
                if (t.model >= 0)
                    world_.publishProp(kBridgeSlot0 + t.slot, !world_.levelOn(), t.model, t.sx, t.sy, t.sz, mid, Vec3(1, 0, 0), Vec3(0, 1, 0),
                                       Vec3(0, 0, 1), /*flush=*/false);
                else if (bridgeHoldModel_ >= 0) {   // (nothing left of it)
                    world_.publishProp(kBridgeSlot0 + t.slot, false, bridgeHoldModel_, 1, 1, 1, Vec3(0.0f, -1000.0f, 0.0f), Vec3(1, 0, 0),
                                       Vec3(0, 1, 0), Vec3(0, 0, 1), /*flush=*/false);
                    bridgeSlotOwner_[size_t(t.slot)] = {-1, -1};
                    t.slot = -1;
                }
                world_.flushFlyerInstances();
            }
            if (old >= 0) world_.releaseFlyerModel(old);
        }
        // what came out: a loose body, as the ground's and a tree's chunks are
        const Vec3 centre(float((double(br.i0 + cx) + 0.5) * VOXEL_M - clip_.originX), clip_.datumY + (float(br.y0 + cy) + 0.5f) * VOXEL_M,
                          float((double(br.j0 + cz) + 0.5) * VOXEL_M - clip_.originZ));
        if (world_.debrisFree() < 1) world_.makeRoomForBodies(physics_, 1, n);
        const Vec3 kNone{0.0f, 0.0f, 0.0f};
        world_.spawnDebris(physics_, spoil, sn, centre, kNone, kNone, simMs_, 0.0f, nullptr, uint8_t(kDebrisStone), kArrowAbsorbM);
        static int told = 0;
        if (told < 6) ++told, std::printf("v2: house -- a bite of %d voxels out of a building%c", n, 10);
        return n;
    }
    return 0;
}

void ForestApp::bridgeSolids(std::vector<Solid> *out, float reachM, const Vec3 &at) const {
    if (bridges_.empty() || !clip_.ok || world_.levelOn()) return;
    for (const Bridge &br : bridges_) {
        if (br.nx <= 0 || br.col.empty()) continue;   // (a house not built yet: nothing there)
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


// (see houseBlocksAt in app_bridge.inl -- user 2026-11-18: "I saw a deer go right through a house")
bool ForestApp::houseBlocksAt(float x, float z, float pad) {
    constexpr double kCell = 64.0;
    if (houseGridOf_ != bridges_.size()) {   // (the houses in or changed: the grid again)
        houseGrid_.clear();
        houseGridOf_ = bridges_.size();
        for (size_t b = 0; b < bridges_.size(); ++b) {
            const std::vector<float> &xz = bridges_[b].hxz;
            if (xz.size() < 6) continue;
            double x0 = 1e30, z0 = 1e30, x1 = -1e30, z1 = -1e30;
            for (size_t q = 0; q + 1 < xz.size(); q += 2)
                x0 = std::min(x0, double(xz[q])), x1 = std::max(x1, double(xz[q])), z0 = std::min(z0, double(xz[q + 1])),
                z1 = std::max(z1, double(xz[q + 1]));
            for (int64_t cz = int64_t(std::floor((z0 - 2.0) / kCell)); cz <= int64_t(std::floor((z1 + 2.0) / kCell)); ++cz)
                for (int64_t cx = int64_t(std::floor((x0 - 2.0) / kCell)); cx <= int64_t(std::floor((x1 + 2.0) / kCell)); ++cx)
                    houseGrid_[(cx << 32) ^ (cz & 0xFFFFFFFFll)].push_back(int(b));
        }
    }
    if (houseGrid_.empty() || !clip_.ok) return false;
    const double wx = double(x) + clip_.originX, wz = double(z) + clip_.originZ;
    const int64_t cx = int64_t(std::floor(wx / kCell)), cz = int64_t(std::floor(wz / kCell));
    const auto it = houseGrid_.find((cx << 32) ^ (cz & 0xFFFFFFFFll));
    if (it == houseGrid_.end()) return false;
    for (const int b : it->second) {
        const std::vector<float> &xz = bridges_[size_t(b)].hxz;
        const size_t n = xz.size() / 2;
        bool in = false;
        double near2 = 1e30;
        for (size_t q = 0, r = n - 1; q < n; r = q++) {
            const double ax = xz[2 * q], az = xz[2 * q + 1], bx = xz[2 * r], bz = xz[2 * r + 1];
            if (((az > wz) != (bz > wz)) && (wx < (bx - ax) * (wz - az) / (bz - az) + ax)) in = !in;
            const double ex = bx - ax, ez = bz - az, el2 = std::max(1e-9, ex * ex + ez * ez);
            const double t = std::clamp(((wx - ax) * ex + (wz - az) * ez) / el2, 0.0, 1.0);
            const double dx = ax + ex * t - wx, dz = az + ez * t - wz;
            near2 = std::min(near2, dx * dx + dz * dz);
        }
        if (in || near2 < double(pad) * double(pad)) return true;
    }
    return false;
}

}   // namespace v2
