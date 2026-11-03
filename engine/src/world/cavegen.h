// ---------------------------------------------------------------------------
// cavegen.h -- THE CAVES (user 2026-10-26: "we need caves to our terrain. We need natural caves. caves that are lush and
// green with light sources. caves full of life ... we attempted caves in the past but failed" -> "yes" to ONE prototype
// cave near spawn, judged in motion before any spread; then "make the cave twice as big. make the entrance have 2x the
// current circumference" and "put mushrooms in the caves").
//
// WHY A MODEL AND NOT THE GROUND: the streamed ground (world/clipground.h) is a HEIGHT per 10 cm column -- a dig only
// ever lowers it -- so it cannot hold a roof over air, and that is all a cave is. (The 09-10 caves were a carve field in
// the old chunk world; the terrain rip took that world away.) So a cave is ONE VOXEL MODEL in the flyer band, as [B]'s
// cottage is, and the ground lets it be seen:
//   * a ROOF column -- the cave lies under it -- keeps the ground's own top (its grass, colours, snow and trees) and holds
//     a HOLLOW, [lo, hi) voxels above the datum the ground tracer takes as air (TraceGround.slang, gCaveVoid); the model
//     is only the rock SHELL round the air in it, a few voxels past the hollow every way, so no ray in the cave can meet
//     the ground's own face flush with the model's;
//   * a FULL column -- where the cave comes out: the mouth, the skylight shaft, and a ring round them -- is dug to the
//     cave's bottom for real (ClipGround::carveColumns) and the model is the whole column, up to the ground's top or the
//     CAP (a little over the cave's highest roof) if that is lower -- over the cap a shaft is a plain hole in the ground.
// (The first cut was the model whole under every column, its own top the hillside's -- 10 cm stairs lit white and
// blue, a patch laid over the hill. The ground stays on top now.)
//
// THE SHAPE: a rock shelter scooped into the foot of a steep face, a passage winding down from it into a chamber under
// the hill, a side gallery, and a SKYLIGHT shaft from the chamber's roof to the surface -- the sunbeam a lush cave lives
// on. Each piece a distance (a tube with a flat floor, a squashed ellipsoid, a near-vertical shaft); the union cut where
// the distance plus 3D noise is under zero -- the noise is what bulges the walls and pinches the passages like rock.
//
// THE DRESSING, all voxels of the model: granite walls (three greys, quartz specks, darker and wet low down), moss on
// the floors and creeping up the walls where light reaches (the skylight, the mouth), ferns on the moss, MUSHROOMS in
// clumps (browns, tans, a few red-and-white), vines round the shaft, roots through the passage's roof, GLOW WORMS on the
// dark roofs (a silk thread and a green emitter tip -- behaviourMtl(4), the night eyes' glow), glow lichen, GLOW
// MUSHROOMS in clusters (the sparks' warm emitter, behaviourMtl(0)) -- and a light (a bulb, ForestApp::publishCaveLights)
// on every glowing cluster: an emitter only glows itself, a bulb lights the walls.
//
// The ground is read through two functions so this file needs nothing of the engine's: the column's top (10 cm voxels
// above the datum, INT_MIN for water) and its colour.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <cstdio>
#include <cstring>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/FastNoiseLite.h"
#include "core/noise.h"
#include "voxel/vox.h"
#include "world/place.h"   // inCanyon: a canyon cave's colours

namespace v2 {
// the trees' orb web (world/treestream.cpp): 17 x 1 x 17, x out from what it hangs on, z up, entry 1 the silk
VoxModel orbWebModel(int *silk, int *hubU, int *hubV);
namespace cave {

// THE PALETTE (1-based entries of the model's own table)
enum : uint8_t {
    kGraniteA = 1, kGraniteB, kGraniteC, kGraniteWet, kQuartz, kSoil, kGravel, kMossDark, kMoss, kMossBright,
    kFern, kFernLight, kVine, kVineLeaf, kRoot, kGlowWorm, kThread, kStem, kGlowCap, kDrip,
    kShroomStem, kShroomBrown, kShroomTan, kShroomRed, kShroomSpot,
    kGlowBerry, kBlossomPink, kBlossomLight, kBlossomLeaf, kBlossomBud,
    // THE ORE AND THE CRYSTAL (user 2026-10-27: "put iron and coal into the caves. make it somewhat obvious that the ore
    // is there, and not hidden away ... can you put amethyst in the caves? shards")
    kCoal = 31, kCoalShine, kIronRust, kIronOrange, kIronDark, kAmethystDark, kAmethyst, kAmethystLight, kAmethystTip,
    // THE STALACTITES IN THE IRON'S TAN (user 2026-10-27: "make the stalagtites the same color as the iron") -- entries of
    // their own, so a stalactite is stone and never ore (the fist's rule, caveIsOre)
    kStalTan = 40, kStalTanDark,
    // ...and its texture (user 2026-10-27: "add more texture to the stalagtites"): a pale, wet sheen and a deep mineral
    kStalTanLight, kStalTanDeep,
    kWebSilk,        // the spider webs' silk -- the trees' orb's own cream (orbWebModel's palette entry 1)
    // GOLD, DEEP DOWN (user 2026-10-27: "I want you to put gold ore deeper down in the caves"): the metal, its bright
    // glint and its darker body -- ore (caveIsOre: the pick's, never the fist's)
    kGold, kGoldShine, kGoldDark,
    // DIAMONDS, DEEPEST OF ALL (user 2026-10-28: "start putting in diamonds deeper in the caves. make them glow a cyan
    // color" -> "make the diamond ore look more like real diamond ore. keep it glowing though"): KIMBERLITE, the dark
    // blue-grey pipe rock diamonds come up in, with small glassy gems set through it and a few proud of the face -- the
    // gems polished, the brightest glowing
    kDiamondDark /* kimberlite */, kDiamond /* gem */, kDiamondLight /* gem, pale */, kDiamondTip /* gem, glowing */,
    kSurface0 = 52   // ...the ground's own colours from here, kSurfaceN of them
};
constexpr int kSurfaceN = 24;
constexpr int kShroomPal0 = kSurface0 + kSurfaceN;   // ...and the forest's mushrooms' from here to the table's end (build)
// the glowing ones' colours -- ForestApp sends them to their emitters (World::forceModelColour) while the model loads
inline constexpr uint8_t kGlowWormRgb[3] = {70, 255, 120};    // = kNightEyeGreenRgb: behaviourMtl(4)
inline constexpr uint8_t kGlowCapRgb[3] = {255, 176, 72};     // the sparks' warm ember: behaviourMtl(0)
inline constexpr uint8_t kGlowBerryRgb[3] = {255, 150, 40};   // the glow berries' (Minecraft's lush caves): behaviourMtl(0) too
// the amethyst's tips (user 2026-10-27: "yes make the crystal tips glow"): their own violet emitter, which lights nothing
// (ForestApp::caveAmethystMtl_) -- a colour nothing else in the game wears
inline constexpr uint8_t kAmethystGlowRgb[3] = {226, 198, 254};
// ...and the crystals' three, polished (loadCaves) -- reserved on the palette at the start of the load (app_load.cpp,
// beside the hand's), or the wood's models have filled it by the time the cave asks
inline constexpr uint8_t kAmethystRgb[3][3] = {{84, 40, 140}, {138, 78, 210}, {186, 140, 246}};
// ...THE DIAMOND ORE'S (2026-10-28): the kimberlite, then the gem and its paler face (those two polished -- loadCaves),
// and the glowing gem's own emitter
inline constexpr uint8_t kDiamondRgb[3][3] = {{58, 70, 80}, {150, 226, 242}, {216, 248, 255}};
inline constexpr uint8_t kDiamondGlowRgb[3] = {196, 255, 255};

inline void fillPalette(VoxModel *m, const uint8_t surface[kSurfaceN][3]) {
    static const uint8_t base[][3] = {
        {170, 164, 154}, {138, 132, 124}, {108, 104, 98}, {74, 72, 68}, {214, 210, 200}, {92, 72, 52}, {122, 112, 100},
        {44, 82, 30}, {68, 116, 40}, {100, 146, 54}, {56, 112, 38}, {86, 144, 54}, {42, 78, 28}, {68, 108, 38},
        {104, 78, 52}, {kGlowWormRgb[0], kGlowWormRgb[1], kGlowWormRgb[2]}, {206, 214, 208}, {222, 214, 196},
        {kGlowCapRgb[0], kGlowCapRgb[1], kGlowCapRgb[2]}, {196, 190, 176},
        {232, 224, 206}, {128, 82, 46}, {184, 146, 98}, {190, 38, 30}, {244, 240, 230},
        {kGlowBerryRgb[0], kGlowBerryRgb[1], kGlowBerryRgb[2]}, {226, 92, 156}, {246, 156, 200}, {74, 124, 46}, {178, 54, 112},
        {28, 27, 29}, {104, 104, 118},                    // coal: near black, and its glint
        // iron (user 2026-10-27: "MAKE THE IRON ORE THIS COLOR: #c5a483"): that tan, a lighter and a darker of it
        {197, 164, 131}, {216, 188, 158}, {150, 122, 94},
        {kAmethystRgb[0][0], kAmethystRgb[0][1], kAmethystRgb[0][2]},   // amethyst: deep, violet, lilac (polished --
        {kAmethystRgb[1][0], kAmethystRgb[1][1], kAmethystRgb[1][2]},   //  ForestApp::loadCaves)
        {kAmethystRgb[2][0], kAmethystRgb[2][1], kAmethystRgb[2][2]},
        {kAmethystGlowRgb[0], kAmethystGlowRgb[1], kAmethystGlowRgb[2]},   // ...and the glowing tip
        {197, 164, 131}, {150, 122, 94},   // the stalactites: the iron's #c5a483, and its darker at the root
        {224, 198, 168}, {118, 92, 68},   // ...its wet sheen and its mineral streaks
        {240, 236, 220},                    // the webs' silk (build sets it from the orb's own when it has one)
        {212, 168, 44}, {250, 216, 92}, {150, 108, 26},   // gold: the metal, its glint, its shadowed body
        {kDiamondRgb[0][0], kDiamondRgb[0][1], kDiamondRgb[0][2]},   // diamond ore: the kimberlite, the gem, its pale face
        {kDiamondRgb[1][0], kDiamondRgb[1][1], kDiamondRgb[1][2]},
        {kDiamondRgb[2][0], kDiamondRgb[2][1], kDiamondRgb[2][2]},
        {kDiamondGlowRgb[0], kDiamondGlowRgb[1], kDiamondGlowRgb[2]}};   // ...and the glowing tip
    for (size_t i = 0; i < sizeof(base) / sizeof(base[0]); ++i) m->pal[i] = {base[i][0], base[i][1], base[i][2], 255};
    for (int i = 0; i < kSurfaceN; ++i) m->pal[size_t(kSurface0 - 1 + i)] = {surface[i][0], surface[i][1], surface[i][2], 255};
}

// 3D VALUE NOISE: trilinear smoothstep over the integer hash (core/noise.h's ihash3), 0..1, one unit a cell
inline float vnoise3(float x, float y, float z) {
    const float fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const int32_t ix = int32_t(fx), iy = int32_t(fy), iz = int32_t(fz);
    float tx = x - fx, ty = y - fy, tz = z - fz;
    tx = tx * tx * (3 - 2 * tx), ty = ty * ty * (3 - 2 * ty), tz = tz * tz * (3 - 2 * tz);
    auto L = [](float a, float b, float t) { return a + (b - a) * t; };
    const float c00 = L(ihash3(ix, iy, iz), ihash3(ix + 1, iy, iz), tx), c10 = L(ihash3(ix, iy + 1, iz), ihash3(ix + 1, iy + 1, iz), tx);
    const float c01 = L(ihash3(ix, iy, iz + 1), ihash3(ix + 1, iy, iz + 1), tx);
    const float c11 = L(ihash3(ix, iy + 1, iz + 1), ihash3(ix + 1, iy + 1, iz + 1), tx);
    return L(L(c00, c10, ty), L(c01, c11, ty), tz);
}

// THE SHAPE, in the cave's own frame: u metres INTO the hill from the mouth, v metres to its left, y metres above the
// mouth's ground
struct Tube {   // a passage: a floor line a..b, an elliptic bore (rh across, rv up) standing on it
    float ua, va, fa, ub, vb, fb, rh, rv;
};
struct Room {   // a chamber: a squashed ellipsoid, its floor flat at `floor`
    float u, v, y, ru, rv, ry, floor;
};
struct Shaft {  // a skylight: a near-vertical bore from y0 up past the surface
    float u0, v0, y0, u1, v1, y1, r;
};
// A REAL CAVE'S SCAN (user 2026-10-26: "Convert one or two real scans (Elaphes first) into voxels as cave shapes ... instead
// of the shapes I generated"): tools/cave_scan.py's .vbcave -- the scan's AIR at its own cell, x along the cave, y across,
// z up -- and how far each column is from the nearest air column (the `across` test)
struct Scan {
    int nx = 0, ny = 0, nz = 0;
    float cell = 0.1f;               // metres a cell, as scanned
    std::vector<uint8_t> air;        // x + y*nx + z*nx*ny: 1 air
    std::vector<float> foot;         // x + y*nx: cells to the nearest column holding air (0 in one)
    int zLo = 0, zHi = 0;            // the air's lowest and one past its highest cell
    bool at(int x, int y, int z) const {
        return x >= 0 && y >= 0 && z >= 0 && x < nx && y < ny && z < nz && air[size_t(x) + size_t(y) * nx + size_t(z) * nx * ny] != 0;
    }
};
// 'VBCAVE01' | int32 nx ny nz | float32 cell | float32 ox oy oz | int32 nPal | nPal*3 | cells (0 rock, 1 air, 2+ wall)
inline bool loadScan(const std::string &path, Scan *s) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8];
    int32_t dims[3] = {0, 0, 0}, npal = 0;
    float cell = 0.0f, org[3];
    bool ok = std::fread(magic, 1, 8, f) == 8 && std::memcmp(magic, "VBCAVE01", 8) == 0 && std::fread(dims, 4, 3, f) == 3 &&
              std::fread(&cell, 4, 1, f) == 1 && std::fread(org, 4, 3, f) == 3 && std::fread(&npal, 4, 1, f) == 1 && npal >= 0 &&
              npal < 256 && std::fseek(f, long(npal) * 3, SEEK_CUR) == 0;
    if (ok) {
        s->nx = dims[0], s->ny = dims[1], s->nz = dims[2], s->cell = cell;
        const size_t n = size_t(s->nx) * size_t(s->ny) * size_t(s->nz);
        s->air.resize(n);
        ok = s->nx > 0 && s->ny > 0 && s->nz > 0 && std::fread(s->air.data(), 1, n, f) == n;
        for (uint8_t &c : s->air) c = c == 1 ? 1 : 0;
    }
    std::fclose(f);
    if (!ok) return false;
    // the footprint's distance, cells (two-pass chamfer, 1 and 1.414)
    const int nx = s->nx, ny = s->ny;
    s->foot.assign(size_t(nx) * size_t(ny), 1e9f);
    s->zLo = s->nz, s->zHi = 0;
    for (int z = 0; z < s->nz; ++z)
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x)
                if (s->air[size_t(x) + size_t(y) * nx + size_t(z) * nx * ny]) {
                    s->foot[size_t(x) + size_t(y) * nx] = 0.0f;
                    s->zLo = std::min(s->zLo, z), s->zHi = std::max(s->zHi, z + 1);
                }
    auto F = [&](int x, int y) -> float & { return s->foot[size_t(x) + size_t(y) * nx]; };
    for (int y = 0; y < ny; ++y)
        for (int x = 0; x < nx; ++x) {
            float &d = F(x, y);
            if (x > 0) d = std::min(d, F(x - 1, y) + 1.0f);
            if (y > 0) d = std::min(d, F(x, y - 1) + 1.0f);
            if (x > 0 && y > 0) d = std::min(d, F(x - 1, y - 1) + 1.4142f);
            if (x + 1 < nx && y > 0) d = std::min(d, F(x + 1, y - 1) + 1.4142f);
        }
    for (int y = ny - 1; y >= 0; --y)
        for (int x = nx - 1; x >= 0; --x) {
            float &d = F(x, y);
            if (x + 1 < nx) d = std::min(d, F(x + 1, y) + 1.0f);
            if (y + 1 < ny) d = std::min(d, F(x, y + 1) + 1.0f);
            if (x + 1 < nx && y + 1 < ny) d = std::min(d, F(x + 1, y + 1) + 1.4142f);
            if (x > 0 && y + 1 < ny) d = std::min(d, F(x - 1, y + 1) + 1.4142f);
        }
    return true;
}
// ...LAID IN THE FRAME (tools/cave_sites.py's line): its entry cell (ex, ey -- as scanned) at u0 along the way in, on the
// frame's middle line; its cell z 0 at yfloor metres over the mouth's ground; `scale` times its size; turned half round
// (rot180) when its far end is the one toward the mouth
struct ScanPlace {
    const Scan *scan = nullptr;
    float u0 = 0.0f, yfloor = 0.0f, scale = 1.0f, ex = 0.0f, ey = 0.0f;
    bool rot180 = false;
    float cs() const { return scan ? scan->cell * scale : 1.0f; }
    // frame metres -> the scan's continuous cell coordinates (cell middles at +0.5)
    void toScan(float u, float v, float y, float *x, float *yy, float *z) const {
        const float exr = rot180 ? float(scan->nx - 1) - ex : ex, eyr = rot180 ? float(scan->ny - 1) - ey : ey;
        float xr = exr + 0.5f + (u - u0) / cs(), yr = eyr + 0.5f + v / cs();
        if (rot180) xr = float(scan->nx) - xr, yr = float(scan->ny) - yr;
        *x = xr, *yy = yr, *z = (y - yfloor) / cs();
    }
    // ...and back: a cell's middle in the frame
    void toFrame(float x, float y, float z, float *u, float *v, float *yy) const {
        const float exr = rot180 ? float(scan->nx - 1) - ex : ex, eyr = rot180 ? float(scan->ny - 1) - ey : ey;
        const float xr = rot180 ? float(scan->nx - 1) - x : x, yr = rot180 ? float(scan->ny - 1) - y : y;
        *u = u0 + (xr - exr) * cs(), *v = (yr - eyr) * cs(), *yy = yfloor + (z + 0.5f) * cs();
    }
    // how much of the air is at a frame point, 0..1 -- trilinear over the cells, so a cell blown up `scale` times is not
    // a staircase of cubes
    float occ(float u, float v, float y) const {
        float x, yy, z;
        toScan(u, v, y, &x, &yy, &z);
        x -= 0.5f, yy -= 0.5f, z -= 0.5f;
        const int x0 = int(std::floor(x)), y0 = int(std::floor(yy)), z0 = int(std::floor(z));
        if (x0 < -1 || y0 < -1 || z0 < -1 || x0 >= scan->nx || y0 >= scan->ny || z0 >= scan->nz) return 0.0f;
        const float fx = x - float(x0), fy = yy - float(y0), fz = z - float(z0);
        float o = 0.0f;
        for (int c = 0; c < 8; ++c) {
            const int dx = c & 1, dy = (c >> 1) & 1, dz = (c >> 2) & 1;
            if (scan->at(x0 + dx, y0 + dy, z0 + dz)) o += (dx ? fx : 1 - fx) * (dy ? fy : 1 - fy) * (dz ? fz : 1 - fz);
        }
        return o;
    }
    // metres from the frame column (u, v) to the nearest column with air
    float footM(float u, float v) const {
        float x, yy, z;
        toScan(u, v, 0.0f, &x, &yy, &z);
        const float cx = std::clamp(x, 0.0f, float(scan->nx - 1)), cy = std::clamp(yy, 0.0f, float(scan->ny - 1));
        const float out = std::sqrt((x - cx) * (x - cx) + (yy - cy) * (yy - cy));
        return (out + scan->foot[size_t(int(cx)) + size_t(int(cy)) * scan->nx]) * cs();
    }
};
// THE NOISE-LAID CAVE (user 2026-10-27, asked whether a library could make the caves' shapes: "go with bullet point 2" --
// the noise decides where the passages and chambers GO, not only how their walls bend). FastNoiseLite (core/FastNoiseLite.h,
// Jordan Peck, MIT -- FastNoise2's single-header sibling: the same OpenSimplex2 and domain warp, nothing of its own to
// build) lays a field over a box under the hill, on a half-metre grid in the cave's frame (noiseShape):
//   * WORMS -- two noises' zero sheets cross along winding lines, and where both are near zero is a passage. The height is
//     squashed first (kSquash) so they wander level more than they climb, as water-cut passages do;
//   * ROOMS -- a slower third noise's highs, flatter still: chambers where the worms meet, or alone;
//   * all of it domain-warped first, so nothing runs straight.
// Then ONLY WHAT THE WAY IN REACHES is kept -- a flood over the grid from the mouth's shelter and trunk through cells with
// half a metre of air round them (a passage you fit through); the rest is rock again -- and never nearer the hillside
// than coverM (no holes in the ground over it: the skylight's lesson). The heart (the deepest air of the biggest room) is
// where /tp cave in stands you.
struct Net {
    bool on = false;
    float u0 = 0.0f, v0 = 0.0f, y0 = 0.0f, cell = 0.5f;
    int nu = 0, nv = 0, ny = 0;
    float coverM = 4.0f;          // rock kept between its air and the hillside over it
    std::vector<float> d;         // metres to the wall at each grid point, < 0 air (u + v*nu + y*nu*nv)
    long kept = 0, dropped = 0;   // air cells the way in reached, and the cut-off ones turned back to rock
    float u1() const { return u0 + float(nu - 1) * cell; }
    float v1() const { return v0 + float(nv - 1) * cell; }
    float y1() const { return y0 + float(ny - 1) * cell; }
    bool covers(float u, float v) const { return on && u >= u0 && u <= u1() && v >= v0 && v <= v1(); }
    // trilinear between the grid's points; well clear of everything outside the box
    float at(float u, float v, float y) const {
        const float fu = (u - u0) / cell, fv = (v - v0) / cell, fy = (y - y0) / cell;
        if (!(fu >= 0.0f && fv >= 0.0f && fy >= 0.0f && fu <= float(nu - 1) && fv <= float(nv - 1) && fy <= float(ny - 1))) return 1e9f;
        const int iu = std::min(int(fu), nu - 2), iv = std::min(int(fv), nv - 2), iy = std::min(int(fy), ny - 2);
        const float tu = fu - float(iu), tv = fv - float(iv), ty = fy - float(iy);
        auto D = [&](int a, int b, int c) { return d[size_t(iu + a) + size_t(iv + b) * nu + size_t(iy + c) * nu * nv]; };
        auto L = [](float a, float b, float t) { return a + (b - a) * t; };
        return L(L(L(D(0, 0, 0), D(1, 0, 0), tu), L(D(0, 1, 0), D(1, 1, 0), tu), tv),
                 L(L(D(0, 0, 1), D(1, 0, 1), tu), L(D(0, 1, 1), D(1, 1, 1), tu), tv), ty);
    }
};
struct Shape {
    std::vector<Tube> tubes;
    std::vector<Room> rooms;
    std::vector<Shaft> shafts;
    float u0 = -8, u1 = 48, v0 = -18, v1 = 18;   // where any of it can be (the frame's rectangle)
    ScanPlace scan;                              // a real cave's air (scanShape), or none
    Net net;                                     // the noise-laid passages and rooms (noiseShape), or none
    float hallU = -1.0f;                         // how far in the cave's heart is (the dressing's dark), -1: rooms.front()'s
    float tpU = 0.0f, tpV = 0.0f, tpFloor = 0.0f;   // where /tp cave in stands you (the frame; the floor over the mouth)
    // THE QUIET BOX (the cave kit, 2026-10-28): the walls' noise faded to nothing over the last 1.5 m to its edges -- 1
    // inside it (a kit piece: every opening the same bore, so any two pieces meet), 2 outside it (the way in up to the
    // first piece's opening)
    int quiet = 0;
    float qu0 = 0, qu1 = 0, qv0 = 0, qv1 = 0;
    // CAVES 2 (fieldShape): the net is the MAP'S cave field, sampled by the caller once the ground over the frame is read
    // (ForestApp::caveGrow -- the field needs every column's ground) -- empty until then
    bool fieldNet = false;
};

// THE PIECES' DISTANCE at a frame point, metres (< 0 inside one): the tubes (flat floors), the rooms (flat floors), the
// shafts -- the hand-laid part of a shape, before any noise
inline float shapeD(const Shape &S, float u, float v, float y) {
    float d = 1e9f;
    for (const Tube &t : S.tubes) {
        const float du = t.ub - t.ua, dv = t.vb - t.va, L2 = du * du + dv * dv;
        const float s = std::clamp(((u - t.ua) * du + (v - t.va) * dv) / std::max(L2, 1e-6f), 0.0f, 1.0f);
        const float cu = t.ua + du * s, cv = t.va + dv * s, fl = t.fa + (t.fb - t.fa) * s;
        const float dh = std::sqrt((u - cu) * (u - cu) + (v - cv) * (v - cv)), dy = y - (fl + 0.85f * t.rv);
        float k = (std::sqrt((dh / t.rh) * (dh / t.rh) + (dy / t.rv) * (dy / t.rv)) - 1.0f) * std::min(t.rh, t.rv);
        k = std::max(k, fl - y);   // (its floor flat)
        d = std::min(d, k);
    }
    for (const Room &r : S.rooms) {
        const float a = (u - r.u) / r.ru, b = (v - r.v) / r.rv, c = (y - r.y) / r.ry;
        float k = (std::sqrt(a * a + b * b + c * c) - 1.0f) * std::min(r.ru, std::min(r.rv, r.ry));
        k = std::max(k, r.floor - y);
        d = std::min(d, k);
    }
    for (const Shaft &h : S.shafts) {
        if (y < h.y0 - 2.0f || y > h.y1) continue;
        const float t = std::clamp((y - h.y0) / (h.y1 - h.y0), 0.0f, 1.0f);
        const float cu = h.u0 + (h.u1 - h.u0) * t, cv = h.v0 + (h.v1 - h.v0) * t;
        const float r = h.r * (1.0f + 0.35f * t);
        d = std::min(d, std::max(std::sqrt((u - cu) * (u - cu) + (v - cv) * (v - cv)) - r, h.y0 - 2.0f - y));
    }
    return d;
}

// THE FIRST CAVE'S SHAPE, at `k` times its first size (user 2026-10-26: "make the cave twice as big. make the entrance
// have 2x the current circumference" -- every length doubled, the shelter's mouth with it): a ROCK SHELTER at the foot of
// the face (an alcove scooped into the hill, open in front, its back under an overhang), a passage winding gently down
// into the chamber (rooms.front(): /tp cave in) under the hill, a gallery off its left side ending in a small room, and a
// skylight shaft from the chamber's roof up past the face
inline Shape firstShape(float k = 2.0f) {
    Shape s;
    s.tubes = {{4.0f, 0.0f, -0.7f, 9.0f, 0.9f, -1.0f, 1.9f, 1.7f},
               {9.0f, 0.9f, -1.0f, 15.0f, -1.2f, -1.4f, 1.8f, 1.6f},
               {15.0f, -1.2f, -1.4f, 22.0f, 0.4f, -1.9f, 1.9f, 1.7f},
               {22.0f, 0.4f, -1.9f, 27.0f, 0.0f, -2.2f, 2.3f, 2.0f},
               {31.0f, 6.0f, -2.0f, 35.0f, 11.0f, -1.4f, 1.7f, 1.6f},     // the gallery
               {35.0f, 11.0f, -1.4f, 39.0f, 15.0f, -0.8f, 1.5f, 1.4f}};
    s.rooms = {{31.0f, 0.0f, 1.4f, 10.0f, 8.5f, 4.3f, -2.3f},             // the chamber
               {2.6f, 0.0f, 0.9f, 3.6f, 3.4f, 2.5f, -0.6f},               // the shelter at the mouth
               {39.5f, 15.5f, -0.1f, 3.2f, 3.0f, 2.0f, -0.9f}};         // the gallery's end, a small room
    // (NO SKYLIGHT since 2026-10-26 -- user: "theres a hole in the ground above the cave which should not be there"; it was
    //  {28.5, -3.0, 4.0, 27.0, -4.5, 48.0, 1.7}: a shaft from the chamber's roof out through the hill. The cave is shut
    //  but for its mouth, and dressed as dark past the mouth's light)
    s.shafts = {};
    s.u0 = -6.0f;
    for (Tube &t : s.tubes) t.ua *= k, t.va *= k, t.fa *= k, t.ub *= k, t.vb *= k, t.fb *= k, t.rh *= k, t.rv *= k;
    for (Room &r : s.rooms) r.u *= k, r.v *= k, r.y *= k, r.ru *= k, r.rv *= k, r.ry *= k, r.floor *= k;
    for (Shaft &h : s.shafts) h.u0 *= k, h.v0 *= k, h.y0 *= k, h.u1 *= k, h.v1 *= k, h.r *= k, h.y1 = 120.0f;   // (to well past the face)
    s.u0 *= k, s.u1 *= k, s.v0 *= k, s.v1 *= k;
    return s;
}

// A SCANNED CAVE'S SHAPE: the scan laid as `pl` says, and from the mouth the first cave's ROCK SHELTER (k times its first
// size) and a walkable passage from it to the scan's entry and on into its first cells (a real cave's entry is often a
// crawl), its floor following the scan's. tpU/tpV/tpFloor: the scan's biggest room, where it is tallest
inline Shape scanShape(const ScanPlace &pl, float k = 1.5f) {
    Shape s;
    s.scan = pl;
    const Scan &sc = *pl.scan;
    const float cs = pl.cs();
    s.rooms = {{2.6f * k, 0.0f, 0.9f * k, 3.6f * k, 3.4f * k, 2.5f * k, -0.6f * k}};   // the shelter at the mouth
    // the passage: the shelter's back, the entry, then 6 m on along the scan's own floor
    auto floorAt = [&](float u) {   // the scan's lowest air within a metre of the middle line at u (frame metres)
        float best = 1e9f;
        for (float v = -1.0f; v <= 1.0f; v += cs)
            for (int z = sc.zLo; z < sc.zHi; ++z) {
                float x, yy, zz;
                pl.toScan(u, v, pl.yfloor + (float(z) + 0.5f) * cs, &x, &yy, &zz);
                if (sc.at(int(std::floor(x)), int(std::floor(yy)), z)) {
                    best = std::min(best, pl.yfloor + float(z) * cs);
                    break;
                }
            }
        return best;
    };
    float fEntry = floorAt(pl.u0 + 0.5f), fIn = floorAt(pl.u0 + 6.0f);
    if (fEntry > 1e8f) fEntry = -0.7f * k;
    if (fIn > 1e8f) fIn = fEntry;
    s.tubes = {{4.0f * k, 0.0f, -0.7f * k, pl.u0, 0.0f, fEntry, 1.6f, 1.9f},
               {pl.u0, 0.0f, fEntry, pl.u0 + 6.0f, 0.0f, fIn, 1.5f, 1.8f}};
    // the frame's rectangle: the shelter, the passage, and the scan's whole footprint
    float umin = -6.0f, umax = pl.u0 + 8.0f, vmin = -8.0f, vmax = 8.0f;
    for (int c = 0; c < 4; ++c) {
        float u, v, y;
        pl.toFrame((c & 1) ? float(sc.nx - 1) : 0.0f, (c & 2) ? float(sc.ny - 1) : 0.0f, 0.0f, &u, &v, &y);
        umin = std::min(umin, u), umax = std::max(umax, u), vmin = std::min(vmin, v), vmax = std::max(vmax, v);
    }
    s.u0 = umin - 3.0f, s.u1 = umax + 3.0f, s.v0 = vmin - 3.0f, s.v1 = vmax + 3.0f;
    // THE HEART: the slice across with the most air; in it the tallest column; its floor
    int bestX = 0;
    size_t bestN = 0;
    for (int x = 0; x < sc.nx; ++x) {
        size_t n = 0;
        for (int z = sc.zLo; z < sc.zHi; ++z)
            for (int y = 0; y < sc.ny; ++y) n += sc.air[size_t(x) + size_t(y) * sc.nx + size_t(z) * sc.nx * sc.ny];
        if (n > bestN) bestN = n, bestX = x;
    }
    int bestY = 0, bestH = -1, bestZ = 0;
    for (int y = 0; y < sc.ny; ++y) {
        int zl = -1, zh = -1;
        for (int z = sc.zLo; z < sc.zHi; ++z)
            if (sc.at(bestX, y, z)) zh = z, zl = zl < 0 ? z : zl;
        if (zl >= 0 && zh - zl > bestH) bestH = zh - zl, bestY = y, bestZ = zl;
    }
    float tu, tv, ty;
    pl.toFrame(float(bestX), float(bestY), float(bestZ), &tu, &tv, &ty);
    s.hallU = tu;
    s.tpU = tu, s.tpV = tv, s.tpFloor = ty - 0.5f * cs;
    return s;
}

// THE NOISE-LAID SHAPE (Net, above): the first cave's way in -- its shelter at the mouth and the passage's first two legs,
// on to a small junction room -- and from there whatever the noise lays in the box under the hill that the way in reaches.
// `seed` picks the cave (V2_CAVE_SEED)
// (MUCH LARGER TUNNELS, user 2026-10-29: "the caves have really small tunnels. restore the previous caves with much larger
//  tunnels that go deeper into the ground" -- a passage twice as wide and high (was 2 / 3 m), the rooms near twice, the
//  cells 25 m across (was 17) so the rock between passages keeps its share)
// THE FLOOD from the way in (six faces), through cells with passM of air round them -- the rest is rock (a cell beside
// the reached air keeps its own value: the walls the flood stopped at). And THE HEART: the reached cell deepest in air
// past 40 m in, its floor under it (/tp cave in; the dressing's dark). prim: the hand-laid pieces' distance per grid point
// (shapeD), < 0 the way in. noiseShape's, and caves 2's (ForestApp::caveFillFieldNet) on the map's field
inline void netFlood(Shape &s, const std::vector<float> &prim, float passM) {
    Net &n = s.net;
    const size_t N = n.d.size();
    std::vector<uint8_t> seen(N, 0);
    std::vector<size_t> stack;
    for (size_t i = 0; i < N; ++i)
        if (prim[i] < 0.0f) seen[i] = 1, stack.push_back(i);
    const size_t plane = size_t(n.nu) * size_t(n.nv);
    while (!stack.empty()) {
        const size_t i = stack.back();
        stack.pop_back();
        const int a = int(i % size_t(n.nu)), b = int((i / size_t(n.nu)) % size_t(n.nv)), c = int(i / plane);
        auto go = [&](size_t j) {
            if (!seen[j] && (n.d[j] < -passM || prim[j] < 0.0f)) seen[j] = 1, stack.push_back(j);
        };
        if (a > 0) go(i - 1);
        if (a + 1 < n.nu) go(i + 1);
        if (b > 0) go(i - size_t(n.nu));
        if (b + 1 < n.nv) go(i + size_t(n.nu));
        if (c > 0) go(i - plane);
        if (c + 1 < n.ny) go(i + plane);
    }
    int ha = -1, hb = 0, hc = 0;
    float hd = 0.0f;
    for (size_t i = 0; i < N; ++i) {
        if (n.d[i] >= 0.0f) continue;
        const int a = int(i % size_t(n.nu)), b = int((i / size_t(n.nu)) % size_t(n.nv)), c = int(i / plane);
        if (!seen[i] && prim[i] >= 0.0f) {
            const bool edge = (a > 0 && seen[i - 1]) || (a + 1 < n.nu && seen[i + 1]) || (b > 0 && seen[i - size_t(n.nu)]) ||
                              (b + 1 < n.nv && seen[i + size_t(n.nu)]) || (c > 0 && seen[i - plane]) || (c + 1 < n.ny && seen[i + plane]);
            if (!edge) n.d[i] = 2.0f, ++n.dropped;
            continue;
        }
        ++n.kept;
        if (n.u0 + float(a) * n.cell > 40.0f && prim[i] >= 0.0f && n.d[i] < hd) hd = n.d[i], ha = a, hb = b, hc = c;
    }
    if (ha >= 0) {
        int c = hc;
        while (c > 0 && n.d[size_t(ha) + size_t(hb) * n.nu + size_t(c - 1) * plane] < 0.0f) --c;
        s.tpU = n.u0 + float(ha) * n.cell, s.tpV = n.v0 + float(hb) * n.cell, s.tpFloor = n.y0 + float(c) * n.cell;
    } else if (s.rooms.size() > 1) {   // (nothing past the junction: stand in it)
        s.tpU = s.rooms[1].u, s.tpV = s.rooms[1].v, s.tpFloor = s.rooms[1].floor;
    }
    s.hallU = s.tpU;
}

struct NetTune {   // (the knobs, metres and cycles a metre)
    float cellF = 0.04f;                           // the passages' cells: ~1/cellF metres across
    float warpF = 0.02f, warpM = 6.0f;             // the domain warp: how slow, how far it bends the passages
    float leanF = 0.08f, leanM = 3.0f;             // ...and a faster one WITH the height: walls lean and twist as they rise
    float roofF = 0.11f, roofM = 0.4f;             // the ceiling rises and dips along a passage (+-roofM of its height): domes
    float passR = 4.0f, passH = 6.0f;              // a passage's half-width and height
    float roomF = 0.035f, roomT = 0.3f, roomR = 7.0f, roomH = 6.0f;   // the chambers: a noise's highs widen it so much more
    float keepF = 0.045f, keepT = -0.2f;           // a passage only where a third noise is over keepT: dead ends, branches
    float floorF = 0.02f, floorM = 2.0f, floor0 = -3.4f;   // the floor: the junction's, wandering up and down floorM
    // ...AND GOING DOWN (user 2026-10-27: "make the caves go much deeper ... longer, but also ... deeper downwards into the
    // ground"): past descendFrom metres in, the floor drops `descent` a metre on -- 0.4 is 22 degrees, which with the
    // floor's own wander (~0.25) stays under the walk's 40-degree slide, so the way back out is a climb, not a wall
    float descent = 0.4f, descendFrom = 30.0f;
    float passM = 0.5f;                            // the flood goes through cells with this much air round them
};
inline Shape noiseShape(int seed = 1, const NetTune &T = NetTune{}) {
    Shape s;
    constexpr float k = 2.0f;   // (the first cave's size, as firstShape's default)
    s.rooms = {{2.6f * k, 0.0f, 0.9f * k, 3.6f * k, 3.4f * k, 2.5f * k, -0.6f * k},   // the shelter at the mouth
               {34.0f, -2.0f, 0.5f, 8.0f, 7.0f, 4.5f, -3.4f}};                         // the junction, inside the box
    // THE WAYS ON DOWN OUT OF THE ENTRANCE, DOUBLED (user 2026-10-27: "double the size of the entrances within the main
    // cave entrance. the holes that go further down" -> "make the holes deeper in the cave entrance double wide and tall.
    // dont make the main entrance bigger"): the first leg, from the mouth, as it was; the second leg and the way into the
    // junction twice as wide and twice as high (kTubeX) -- and the trunk on down from there (noiseShape's trunk)
    constexpr float kTubeX = 2.0f;
    s.tubes = {{4.0f * k, 0.0f, -0.7f * k, 9.0f * k, 0.9f * k, -1.0f * k, 1.9f * k, 1.7f * k},
               {9.0f * k, 0.9f * k, -1.0f * k, 15.0f * k, -1.2f * k, -1.4f * k, 1.8f * k * kTubeX, 1.6f * k * kTubeX},
               {30.0f, -2.4f, -2.8f, 34.0f, -2.0f, -3.4f, 3.4f * kTubeX, 3.0f * kTubeX}};
    // THE BOX: 14..140 m in, 20 m either side, 66 m under the mouth's ground to 12 m over it (the hill rises behind the
    // face, and coverM keeps the air under it; the floor's descent takes the far end ~50 m down -- user 2026-10-27: "keep
    // the caves going deeper and deeper into the ground"; was 14..96 and 36 m, ~28 m down). The frame's rectangle with the
    // shelter: its tiles stay under kCaveSlots
    // ...TWICE AS DEEP (user 2026-10-28: "make the caves keep going downwards twice as deep in the ground"): the box goes
    // to 120 m under the mouth's ground, and the trunk DOUBLES BACK under itself at the far end (its second leg, below)
    // -- the same 22 degree floor all the way, so the deep end is ~90 m down and still walked out of
    // ...AND DEEPER STILL (user 2026-10-29, "much larger tunnels that go deeper into the ground"): a THIRD leg turns back
    // under the second at its near end and runs out to the far end again -- ~125 m down; the box 136 m under the mouth's
    // ground and 48 m across (was 120 and 40) for the wider bores
    Net &n = s.net;
    n.on = true, n.cell = 0.5f, n.u0 = 14.0f, n.v0 = -24.0f, n.y0 = -136.0f;
    n.nu = int(126.0f / n.cell) + 1, n.nv = int(48.0f / n.cell) + 1, n.ny = int(148.0f / n.cell) + 1;
    s.u0 = -12.0f, s.u1 = n.u1(), s.v0 = n.v0, s.v1 = n.v1();
    // THE FIELDS, over the plan (u, v): the passages are the EDGES of warped Voronoi cells -- cellular noise's F2 - F1 is
    // zero on an edge and grows ~2 cell-units a cell-unit off it, so (F2 - F1) / 2 / cellF is metres to the nearest one, and
    // edges always meet in a connected net (a maze no noise's zero sheets give: tried first, they lay as flat slabs); then
    // which edges are cut (keep), where they swell into chambers (room) and how high the floor runs (floor)
    // (user 2026-10-27, on the first look -- chamber walls standing straight up, grooved top to bottom, as a plan-only
    // field must: "yes" to walls that lean and ceilings that dome) -- `lean` warps the plan point by its height too, so
    // a wall's line moves as it rises
    FastNoiseLite warp(seed), lean(seed + 7), cells(seed + 11), room(seed + 23), keep(seed + 37), floorN(seed + 51), roof(seed + 63);
    roof.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2), roof.SetFrequency(T.roofF);
    warp.SetDomainWarpType(FastNoiseLite::DomainWarpType_OpenSimplex2);
    warp.SetFrequency(T.warpF), warp.SetDomainWarpAmp(T.warpM);
    lean.SetDomainWarpType(FastNoiseLite::DomainWarpType_OpenSimplex2);
    lean.SetFrequency(T.leanF), lean.SetDomainWarpAmp(T.leanM);
    cells.SetNoiseType(FastNoiseLite::NoiseType_Cellular), cells.SetFrequency(T.cellF);
    cells.SetCellularDistanceFunction(FastNoiseLite::CellularDistanceFunction_Euclidean);
    cells.SetCellularReturnType(FastNoiseLite::CellularReturnType_Distance2Sub), cells.SetCellularJitter(1.0f);
    room.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2), room.SetFrequency(T.roomF);
    keep.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2), keep.SetFrequency(T.keepF);
    floorN.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2), floorN.SetFrequency(T.floorF);
    auto smooth = [](float a, float b, float x) {
        const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    // THE TRUNK (user 2026-10-27: "keep the caves going deeper and deeper into the ground" -- the box went to 140 m in and
    // 66 m down, but the keep noise had cut the net into islands: two thirds of its air never reached from the way in, the
    // heart ~40 m in and ~6 m down): ONE passage the keep noise never cuts, from the junction to the box's far end along a
    // winding line (two sines, the seed's phases), on the same descending floor -- so every cave reaches its deep end, and
    // the net's branches hang off it
    const float trunkPh1 = float((uint32_t(seed) * 2654435761u) % 6283u) * 0.001f;
    const float trunkPh2 = float((uint32_t(seed) * 40503u + 977u) % 6283u) * 0.001f;
    auto trunkV = [&](float u) {   // (out of the junction room's middle -- v -2 at u 34 -- then winding from 50 m in)
        const float w = std::clamp((u - 34.0f) / 16.0f, 0.0f, 1.0f);
        // (5 and 2 m sways, was 7 and 3: the wider bore stays inside the box's sides)
        return -2.0f + w * (5.0f * std::sin(0.045f * u + trunkPh1) + 2.0f * std::sin(0.11f * u + trunkPh2) -
                            5.0f * std::sin(0.045f * 34.0f + trunkPh1) - 2.0f * std::sin(0.11f * 34.0f + trunkPh2));
    };
    const float trunkU0 = 28.0f, trunkU1 = n.u1() - 4.0f;
    // THE SECOND LEG (twice as deep, 2026-10-28): from the far end back toward the mouth, right under the first along the
    // same winding line, its floor going on down at the same rate -- a hairpin where they meet (the two floors one ramp
    // there), ~0.8 m apart more for every metre back, so past ~12 m they are two passages, one over the other.
    // THE THIRD (2026-10-29): the same again at the second's near end (u 40), back out under it to the far end
    const float leg2U0 = 40.0f;
    auto floorTrunk = [&](float u) { return T.floor0 - T.descent * std::max(0.0f, u - T.descendFrom); };
    auto floorLeg2 = [&](float u) { return floorTrunk(trunkU1) - T.descent * std::max(0.0f, trunkU1 - std::max(u, leg2U0)); };
    auto floorLeg3 = [&](float u) { return floorLeg2(leg2U0) - T.descent * std::max(0.0f, u - leg2U0); };
    // ...EACH TURN BESIDE THE LEG IT TURNS UNDER, NOT IN IT (user 2026-10-29: "when it goes deeper it drops off a little
    // clip and goes the opposite direction further down and I cant get back up to the upper layer"): a leg run straight
    // under the one above it had its roof eat that one's floor for the last ~12 m before the turn (0.8 m apart a metre
    // back, a bore ~10 m tall) -- the upper floor ended in a drop of up to 10 m into the lower leg, and nothing led back up
    // (a walk over the net, 0.95 m steps: a quarter to half of every cave's floor was a one-way trip). Now the lower leg
    // runs kTurnW to the side for its first kTurnA metres -- a U in plan, a cross passage at the turn joining the two on
    // one ramp (pushed with the side tunnels, below) -- and only then slides back under, ~20 m down, clear of the floor
    // over it. Each leg's floor noise fades out near its turns (turnFade), so the two floors meet level
    constexpr float kTurnW = 17.0f, kTurnA = 24.0f, kTurnB = 36.0f;
    auto turnSide = [&](float uT) { return trunkV(uT) > 0.5f * (n.v0 + n.v1()) ? -1.0f : 1.0f; };
    const float side2 = turnSide(trunkU1), side3 = turnSide(leg2U0);
    auto turnShift = [&](float d) { return kTurnW * (1.0f - smooth(kTurnA, kTurnB, d)); };
    auto legV = [&](int leg, float u) {   // (leg 1 the trunk; 2 and 3 off to the side near their turns)
        const float w = leg == 2 ? side2 * turnShift(trunkU1 - u) : leg == 3 ? side3 * turnShift(u - leg2U0) : 0.0f;
        return std::clamp(trunkV(u) + w, n.v0 + 8.0f, n.v1() - 8.0f);
    };
    auto turnFade = [&](float d) { return smooth(2.0f, 12.0f, d); };
    // (a leg's bore: the trunk's is 1.5 a passage's -- 2x until 2026-10-29, when the passage itself doubled)
    constexpr float kTrunkX = 1.5f;
    // SIDE TUNNELS OFF THE MAIN ONE (user 2026-10-28: "also create other tunnels off of the main tunnel"): every 14-20 m
    // along both legs, one leaving at 40-80 degrees to the trunk's way, left or right as the seed falls, 10-22 m long --
    // kept 3 m inside the box -- its floor from the trunk's going gently up or down, half of them ending in a little room
    struct Branch { float ua, va, ub, vb, fa, fb, rh, rv, room; };
    std::vector<Branch> branches;
    {
        uint32_t h = uint32_t(seed) * 2654435761u + 0x9E37u;
        auto rndB = [&h]() { h ^= h << 13, h ^= h >> 17, h ^= h << 5; return float(h & 0xFFFFFFu) / float(0x1000000); };
        for (int leg = 0; leg < 3; ++leg)
            for (float u = 42.0f + 6.0f * rndB(); u < trunkU1 - 10.0f; u += 14.0f + 6.0f * rndB()) {
                const float v = legV(leg + 1, u);
                const float dirU = leg == 1 ? -1.0f : 1.0f;              // (the leg's own way on)
                const float side = rndB() < 0.5f ? -1.0f : 1.0f;
                const float ang = (40.0f + 40.0f * rndB()) * 0.0174533f;
                const float du = dirU * std::cos(ang), dv = side * std::sin(ang);
                float len = 10.0f + 12.0f * rndB();
                // (kept 3 m inside the box: shortened, or skipped when too little is left)
                for (; len > 6.0f; len -= 1.0f) {
                    const float ub = u + du * len, vb = v + dv * len;
                    if (ub > n.u0 + 3.0f && ub < n.u1() - 3.0f && vb > n.v0 + 3.0f && vb < n.v1() - 3.0f) break;
                }
                if (len <= 6.0f) continue;
                const float fa = leg == 0 ? floorTrunk(u) : leg == 1 ? floorLeg2(u) : floorLeg3(u);
                const float fb = fa + (rndB() - 0.6f) * 0.3f * len;   // (mostly a little down, some a little up)
                const float rh = T.passR + 0.3f, rv = (T.passH + 0.2f) / 1.85f;
                branches.push_back({u, v, u + du * len, v + dv * len, fa, fb, rh, rv, rndB() < 0.5f ? 5.5f + 2.5f * rndB() : 0.0f});
            }
        // THE TWO TURNS' CROSS PASSAGES (see kTurnW): 2 m back from each turn, from the upper leg's line across to the
        // lower's, its floor one ramp from the upper's to the lower's -- a leg's bore, not a side tunnel's
        const float crh = kTrunkX * (T.passR + 0.6f), crv = kTrunkX * (T.passH + 0.4f) / 1.85f;
        const float uc2 = trunkU1 - 2.0f, uc3 = leg2U0 + 2.0f;
        branches.push_back({uc2, legV(1, uc2), uc2, legV(2, uc2), floorTrunk(uc2), floorLeg2(uc2), crh, crv, 0.0f});
        branches.push_back({uc3, legV(2, uc3), uc3, legV(3, uc3), floorLeg2(uc3), floorLeg3(uc3), crh, crv, 0.0f});
    }
    const size_t N = size_t(n.nu) * size_t(n.nv) * size_t(n.ny);
    n.d.assign(N, 0.0f);
    std::vector<float> prim(N);   // (the way in's own distance: where the flood starts)
    // (ON EVERY CORE, a row of v a thread at a time -- each cell its own; 2026-10-28, "make it instant": 0.6 s on one core)
    auto netRow = [&](int b) {
        for (int a = 0; a < n.nu; ++a) {
            const float u = n.u0 + float(a) * n.cell, v = n.v0 + float(b) * n.cell;
            float x = u, z = v;
            warp.DomainWarp(x, z);
            const float swell = smooth(T.roomT, T.roomT + 0.25f, room.GetNoise(u, v));
            const float kept = smooth(T.keepT - 0.1f, T.keepT + 0.1f, keep.GetNoise(u, v));
            const float rh = (T.passR + swell * T.roomR) * std::max(kept, swell);
            const float rv = (T.passH + swell * T.roomH) / 1.85f;   // (a tube's air stands 1.85 rv over its floor)
            const float rvTop = rv * (1.0f + T.roofM * roof.GetNoise(u, v));   // (the half over the bore's middle: domes)
            const float fl = T.floor0 + T.floorM * floorN.GetNoise(u, v) - T.descent * std::max(0.0f, u - T.descendFrom);
            // (rock within 2 m of the box's sides, so nothing is cut flat against them)
            const float side = std::max({n.u0 + 2.0f - u, u - (n.u1() - 2.0f), n.v0 + 2.0f - v, v - (n.v1() - 2.0f)});
            // (the side tunnels near this column: how far across, how far along, and its floor there)
            struct Near { const Branch *b; float d, fl, tEnd; };
            Near nearB[8];
            int nNear = 0;
            for (const Branch &br : branches) {
                const float du = br.ub - br.ua, dv = br.vb - br.va, L2 = du * du + dv * dv;
                const float t = std::clamp(((u - br.ua) * du + (v - br.va) * dv) / std::max(L2, 1e-6f), 0.0f, 1.0f);
                const float pu = br.ua + du * t - u, pv = br.va + dv * t - v;
                const float d = std::sqrt(pu * pu + pv * pv);
                const float L = std::sqrt(L2);
                if (d < std::max(br.rh, br.room) + 1.0f && nNear < 8) nearB[nNear++] = {&br, d, br.fa + (br.fb - br.fa) * t, (1.0f - t) * L};
            }
            for (int c = 0; c < n.ny; ++c) {
                const float y = n.y0 + float(c) * n.cell;
                float bore = 1e9f;
                if (rh > 0.6f) {   // the passage's bore, as a Tube's: flat-floored, edgeM across
                    float lx = x, ly = y, lz = z;
                    lean.DomainWarp(lx, ly, lz);
                    const float edgeM = (cells.GetNoise(lx, lz) + 1.0f) * 0.5f / T.cellF;
                    const float dy = y - (fl + 0.85f * rv), ry = dy > 0.0f ? rvTop : rv;
                    bore = (std::sqrt((edgeM / rh) * (edgeM / rh) + (dy / ry) * (dy / ry)) - 1.0f) * std::min(rh, ry);
                    bore = std::max(bore, fl - y);
                }
                if (u >= trunkU0 && u <= trunkU1) {   // THE TRUNK's bore (see trunkV): never cut, a little wider than a passage
                    // (bigger than a passage -- the hole that goes on down, user 2026-10-27: "double wide and tall")
                    const float tr = kTrunkX * (T.passR + 0.6f) + 0.5f * swell * T.roomR;
                    const float tv = (kTrunkX * (T.passH + 0.4f) + 0.5f * swell * T.roomH) / 1.85f, tvTop = tv * (1.0f + T.roofM * roof.GetNoise(u, v));
                    const float ends = u - trunkU0;   // (its first metres narrow from the junction; the far end turns -- leg 2)
                    const float trh = tr * std::clamp(ends / 3.0f + 0.3f, 0.3f, 1.0f);
                    // (the net's floor, its noise faded out toward the turn -- see turnFade)
                    const float flT = floorTrunk(u) + T.floorM * floorN.GetNoise(u, v) * turnFade(trunkU1 - u);
                    const float dyT = y - (flT + 0.85f * tv), ryT = dyT > 0.0f ? tvTop : tv;
                    const float across = (v - trunkV(u)) / trh;
                    float t = (std::sqrt(across * across + (dyT / ryT) * (dyT / ryT)) - 1.0f) * std::min(trh, ryT);
                    t = std::max(t, flT - y);
                    bore = std::min(bore, t);
                }
                // THE SECOND LEG, under the first, and THE THIRD under it (the same bore; the third a dead end at the far end)
                for (int leg = 2; leg <= 3; ++leg) {
                    const float ua = leg2U0 - 2.0f, ub = leg == 2 ? trunkU1 + 2.0f : trunkU1;
                    if (u < ua || u > ub) continue;
                    const float dTurn = leg == 2 ? std::min(trunkU1 - u, u - leg2U0) : u - leg2U0;   // (from its nearer turn)
                    const float fl2 = (leg == 2 ? floorLeg2(u) : floorLeg3(u)) +
                                      T.floorM * floorN.GetNoise(u + (leg == 2 ? 211.0f : 433.0f), v) * turnFade(dTurn);
                    const float tr = kTrunkX * (T.passR + 0.6f) + 0.5f * swell * T.roomR;
                    const float tv = (kTrunkX * (T.passH + 0.4f) + 0.5f * swell * T.roomH) / 1.85f, tvTop = tv * (1.0f + T.roofM * roof.GetNoise(u, v));
                    const float trh = leg == 2 ? tr : tr * std::clamp((trunkU1 - u) / 3.0f + 0.3f, 0.3f, 1.0f);
                    const float dyT = y - (fl2 + 0.85f * tv), ryT = dyT > 0.0f ? tvTop : tv;
                    const float across = (v - legV(leg, u)) / trh;
                    float t = (std::sqrt(across * across + (dyT / ryT) * (dyT / ryT)) - 1.0f) * std::min(trh, ryT);
                    t = std::max(t, fl2 - y);
                    bore = std::min(bore, t);
                }
                for (int q = 0; q < nNear; ++q) {   // THE SIDE TUNNELS (and their end rooms)
                    const Near &nb = nearB[q];
                    const Branch &br = *nb.b;
                    const float brh = br.rh * std::clamp(nb.tEnd / 3.0f + 0.35f, 0.35f, 1.0f);   // (narrowing to its end)
                    const float dy = y - (nb.fl + 0.85f * br.rv);
                    float t = (std::sqrt((nb.d / brh) * (nb.d / brh) + (dy / br.rv) * (dy / br.rv)) - 1.0f) * std::min(brh, br.rv);
                    t = std::max(t, nb.fl - y);
                    if (br.room > 0.0f) {   // (a little room at its far end: a squat dome on the tunnel's floor)
                        const float eu = u - br.ub, ev = v - br.vb, ey = (y - br.fb) / (0.8f * br.room);
                        const float r = (std::sqrt((eu * eu + ev * ev) / (br.room * br.room) + ey * ey) - 1.0f) * br.room * 0.8f;
                        t = std::min(t, std::max(r, br.fb - y));
                    }
                    bore = std::min(bore, t);
                }
                const float box = std::max({side, n.y0 + 2.0f - y, y - (n.y1() - 2.0f)});
                const size_t i = size_t(a) + size_t(b) * n.nu + size_t(c) * n.nu * n.nv;
                n.d[i] = std::max(bore, box);
                prim[i] = shapeD(s, u, v, y);
            }
        }
    };
    {
        std::atomic<int> nextB{0};
        std::vector<std::thread> ts;
        const unsigned nt = std::max(2u, std::thread::hardware_concurrency());
        for (unsigned t = 0; t < nt; ++t)
            ts.emplace_back([&] {
                for (int b; (b = nextB++) < n.nv;) netRow(b);
            });
        for (auto &t : ts) t.join();
    }
    netFlood(s, prim, T.passM);
    return s;
}

struct Out {
    VoxModel model;                       // x, y (world z), z (height) -- MagicaVoxel's order, for addFlyerModel
    std::vector<uint8_t> walk;            // the walk's voxels, VoxAsset order (x + z*sx + y*sx*sz): 1 solid
    std::vector<int16_t> colTop;          // ...each column's highest walk voxel + 1 (0 none), x + z*sx
    std::vector<int> surf;                // ...each column's own ground top before the cave (INT_MIN: not the cave's)
    std::vector<std::pair<int64_t, int64_t>> owned;   // the WORLD columns the cave owns (the walk's cut, inside)
    std::vector<std::pair<int64_t, int64_t>> dug;     // ...those whose ground is dug to its bottom (FULL)
    std::vector<std::pair<int64_t, int64_t>> rocky;   // ...and the columns the rocky mouth's boulders and flagstones stand on
    std::vector<uint32_t> hollow;         // ...over the model's box (x + z*sx): lo | hi << 16 voxels above the datum, 0 none
    int64_t ci0 = 0, cj0 = 0;             // the model's corner column (x 0, z 0), world
    int sx = 0, sy = 0, sz = 0;           // VoxAsset dims: sy the height
    int baseVox = 0;                      // the model's bottom, 10 cm voxels above the datum
    std::vector<std::array<double, 3>> lights;   // a glow-mushroom cluster's light: world x, voxels above the datum, world z
    long carved = 0, glowWorms = 0, ferns = 0, vines = 0, mushrooms = 0;
    long sealed = 0;                      // air voxels the way in never reached, turned back to rock
    long islandVox = 0;                   // rock voxels held up by nothing (the walls' noise), turned to air
    long headLifted = 0;
    long dugShort = 0;                    // dug columns whose ground stood over the cap (the model short of it), and by how much
    int dugShortMax = 0;                  // air voxels lifted into low ceilings for the body's headroom (build's HEADROOM)
    long coal = 0, iron = 0, amethyst = 0, diamonds = 0;   // the deposits laid (cavegen's ore pass)
    long floorShaved = 0, floorFilled = 0;                   // ...and the floors' voxels smoothed (shaved off, filled in)
    long gold = 0;                           // ...and the gold veins, deep down
    std::string laps;                        // build's own steps, ms each (the log's -- where a cave's growing goes)
    long webs = 0;                           // ...and the spider webs hung
    long floorLowered = 0;                   // ...columns past the mouth whose floor went down under the sealed roof
    int floorLoweredMax = 0;                 //    (voxels, the most)
    int floorLoweredMouth = 0;               //    ...the most in front of the mouth's line (a step in from outside)
    long mouthBoulders = 0, mouthRock = 0;   // ...and the rocky mouth's boulders, and its voxels (with the flagstones)
    long mouthLoose = 0;                     // ...and its voxels left out, joined to no rock or ground (they would float)
    std::vector<std::array<int, 7>> deposits;   // ...each: model voxels x y z, kind (0 coal, 1 iron, 2 amethyst, 3 gold, 4 diamond), the air's way
    // ITS LIFE'S PLACES (user 2026-10-26: "add ... mice and bats to the insides of caves. let the bats stick to cielings
    // and hang upside down"), model voxels (x, height, z): a roost is a bare ceiling voxel in the dark with 2 m of air
    // under it (the bat hangs from its underside); a run a floor voxel with air over it (the mice scurry between them)
    std::vector<std::array<int, 3>> roosts, runs;
    // ...AND WHERE WATER DRIPS (user 2026-10-26: "add water that drips from the caves cieling"): the air voxel under a
    // stalactite's tip, or under a bare stretch of ceiling with 1.5 m of air below it
    std::vector<std::array<int, 3>> drips;
    // ...AND EACH MUSHROOM'S HITBOX (user 2026-10-26: "the mushrooms dont seem to have hitboxes. they should be the same
    // mushrooms in the pine forest"): its footprint's corner (model voxels x0, z0), w x d columns, the floor it stands on
    // (y0) and each column's top over that (x + z*w, 0 none) -- ForestApp::caveSolids makes the forest's standable,
    // bouncy Solid of it (TreeStream::mushroomsNear's)
    struct Shroom {
        int x0 = 0, z0 = 0, w = 0, d = 0, y0 = 0, h = 0;
        std::vector<int16_t> top;
        std::vector<uint8_t> vol;   // ...and its voxels, x + z*w + y*w*d (2026-10-28: a hitbox that hugs the stem and the cap)
    };
    std::vector<Shroom> shrooms;
    // ...AND EVERY PLANT AS ITS OWN PIECE (user 2026-10-26: "give the vines and the foilage in the caves motion sway like
    // the leaves of the trees ... the mushrooms in the caves should have foilage sway too"): a vine, a fern, a mushroom or
    // a blossom's voxels (model voxels x, height, z, palette entry) -- taken back OUT of the model, so ForestApp draws
    // each as its own swaying instance -- and the voxel it swings about (a hanger's top, a plant's foot)
    // (kFloraCrystal: a geode's amethyst, its own piece -- on polished entries of its own (ForestApp::loadCaves), the
    //  rock's lining on the stone's; dug as a plant is; it never sways. User 2026-10-27: glass -> "Polished crystal")
    // (kFloraWeb: a spider web, the trees' orb -- user 2026-10-27; a blow takes it whole, as string)
    enum FloraKind : uint8_t { kFloraVine = 0, kFloraFern, kFloraShroom, kFloraBlossom, kFloraCrystal, kFloraWeb };
    struct Flora {
        uint8_t kind = 0;
        int px = 0, py = 0, pz = 0;
        std::vector<std::array<int, 4>> cells;
    };
    std::vector<Flora> flora;
    long blossoms = 0, berries = 0;
};

// topVox(ci, cj): the WORLD column's ground top, voxels above the datum (INT_MIN: water -- never cut)
// look(ci, cj): its colour as the ground draws it, an index 0..kSurfaceN-1 into `surface`
// mouth (wx, wz) world metres, (ux, uz) the unit direction into the hill
// THE FRAME'S RECTANGLE, as world columns [bi0, bi0 + bw) x [bj0, bj0 + bd): every column build asks topVox and look of --
// what a caller copies the ground over before it builds off the main thread (ForestApp's cave streaming)
// CAVES 2 -- THE MAP'S OWN CAVES (user 2026-10-28: "when I teleport to a cave, it takes a second to generate... can we make it
// generate like everything else?"; 2026-11-02: "go ahead with the whole caves 2 plan"): no layout of its own -- the way in
// (noiseShape's shelter and first two legs, so the flood from the mouth has a door to come in by) and a box the caller
// fills from ONE field over the whole map (world/cavefield.h: caverns, tunnels, noodles, long galleries -- the same field
// wherever it is asked, so two caves' air is one air where they meet). The box: 6..106 m in, 24 m either side, 70 m
// under the mouth's ground to 12 m over it, at 1 m (the field is smooth at that scale; build's walls noise does the rest)
inline Shape fieldShape() {
    Shape s;
    constexpr float k = 2.0f;
    s.rooms = {{2.6f * k, 0.0f, 0.9f * k, 3.6f * k, 3.4f * k, 2.5f * k, -0.6f * k}};   // the shelter at the mouth
    s.tubes = {{4.0f * k, 0.0f, -0.7f * k, 9.0f * k, 0.9f * k, -1.0f * k, 1.9f * k, 1.7f * k},
               {9.0f * k, 0.9f * k, -1.0f * k, 15.0f * k, -1.2f * k, -1.4f * k, 3.6f * k, 3.2f * k}};
    Net &n = s.net;
    // (100 m in and 70 m down, not 134 and 100: the first field cave, its 77k m3 meshed, was 11.5 M triangles -- 2.5x the
    //  old caves' -- on a 12 GB card that is too much for one cave)
    n.on = true, n.cell = 1.0f, n.u0 = 6.0f, n.v0 = -24.0f, n.y0 = -70.0f;
    n.nu = int(100.0f / n.cell) + 1, n.nv = int(48.0f / n.cell) + 1, n.ny = int(82.0f / n.cell) + 1;
    s.u0 = -12.0f, s.u1 = n.u1(), s.v0 = n.v0, s.v1 = n.v1();
    s.fieldNet = true;
    // (where /tp cave in stands you and the dressing's dark begins: the way in's end, until the field says more)
    s.hallU = 30.0f;
    s.tpU = 30.0f, s.tpV = -2.4f, s.tpFloor = -2.8f;
    return s;
}

inline void frameRect(double wx, double wz, float ux, float uz, const Shape &S, int64_t *bi0, int64_t *bj0, int *bw, int *bd) {
    constexpr double kVox = 0.1;
    const float lx = -uz, lz = ux;
    double xmin = 1e30, xmax = -1e30, zmin = 1e30, zmax = -1e30;
    for (int c = 0; c < 4; ++c) {
        const float u = (c & 1) ? S.u1 : S.u0, v = (c & 2) ? S.v1 : S.v0;
        const double x = wx + u * ux + v * lx, z = wz + u * uz + v * lz;
        xmin = std::min(xmin, x), xmax = std::max(xmax, x), zmin = std::min(zmin, z), zmax = std::max(zmax, z);
    }
    *bi0 = int64_t(std::floor(xmin / kVox)), *bj0 = int64_t(std::floor(zmin / kVox));
    *bw = int(std::ceil(xmax / kVox)) - int(*bi0), *bd = int(std::ceil(zmax / kVox)) - int(*bj0);
}

inline bool build(double wx, double wz, float ux, float uz, const std::function<int(int64_t, int64_t)> &topVox,
                  const std::function<int(int64_t, int64_t)> &look, const uint8_t surface[kSurfaceN][3], Out *o,
                  const Shape &S = firstShape(), const std::vector<VoxModel> *shrooms = nullptr, const VoxModel *web = nullptr) {
    constexpr double kVox = 0.1;
    // DILATE: the ring round where the cave comes out (FULL columns); WALL / SHELL: the cave's rock across / up and down
    // (2 m since 2026-10-27, was DILATE / 10 -- see the owned columns below); MARGIN: the hollow's rock left inside it
    constexpr int DILATE = 4, WALL = 20, SHELL = 20, MARGIN = 2;
    const float lx = -uz, lz = ux;   // the frame's v axis: to the left looking in
    const int64_t mci = int64_t(std::floor(wx / kVox)), mcj = int64_t(std::floor(wz / kVox));
    const int mouthTop = topVox(mci, mcj);
    if (mouthTop == INT_MIN || S.rooms.empty()) return false;
    const double mouthY = double(mouthTop) * kVox;   // the frame's y 0, metres above the datum
    // the frame's rectangle, as world columns
    int64_t bi0 = 0, bj0 = 0;
    int bw = 0, bd = 0;
    frameRect(wx, wz, ux, uz, S, &bi0, &bj0, &bw, &bd);
    std::vector<int> top(size_t(bw) * size_t(bd));
    for (int j = 0; j < bd; ++j)
        for (int i = 0; i < bw; ++i) top[size_t(j) * bw + i] = topVox(bi0 + i, bj0 + j);
    auto lapT = std::chrono::steady_clock::now();
    auto lap = [&](const char *name) {
        const auto now = std::chrono::steady_clock::now();
        char b[64];
        std::snprintf(b, sizeof b, "%s %.0f, ", name, std::chrono::duration<double, std::milli>(now - lapT).count());
        o->laps += b, lapT = now;
    };
    // THE CARVE: < 0 is air. Metres, the frame's own; the noise bends every wall up to ~0.9 m. ceilY: the frame height
    // the noise-laid air stays under in this column (coverM under its ground)
    constexpr float kNoiseM = 0.9f;
    auto carve = [&](float u, float v, float y, float ceilY) {
        // THE SCAN'S AIR is air, exactly as scanned -- no noise on a real wall
        if (S.scan.scan && S.scan.occ(u, v, y) > 0.5f) return -1.0f;
        float d = shapeD(S, u, v, y);
        if (S.net.on) d = std::min(d, std::max(S.net.at(u, v, y), y - ceilY));
        if (d > 1.2f) return d;   // (nowhere near: no noise)
        float n = 0.62f * (vnoise3(u * 0.42f, y * 0.55f, v * 0.42f) - 0.5f) * 2.0f +
                  0.24f * (vnoise3(u * 1.15f + 17.3f, y * 1.3f, v * 1.15f - 5.1f) - 0.5f) * 2.0f;
        if (S.quiet) {   // (the kit's: no noise at a piece's edges)
            const float e = S.quiet == 1 ? std::min(std::min(u - S.qu0, S.qu1 - u), std::min(v - S.qv0, S.qv1 - v))
                                         : std::hypot(std::max({S.qu0 - u, 0.0f, u - S.qu1}), std::max({S.qv0 - v, 0.0f, v - S.qv1}));
            n *= std::clamp((e - 0.3f) / 1.5f, 0.0f, 1.0f);
        }
        return d + n;
    };
    // ...AND HOW NEAR A COLUMN COMES TO ANY OF IT, across (metres; > 0 is clear of every piece) -- the columns far from
    // the cave are never walked up
    auto across = [&](float u, float v) {
        float d = 1e9f;
        for (const Tube &t : S.tubes) {
            const float du = t.ub - t.ua, dv = t.vb - t.va, L2 = du * du + dv * dv;
            const float s = std::clamp(((u - t.ua) * du + (v - t.va) * dv) / std::max(L2, 1e-6f), 0.0f, 1.0f);
            d = std::min(d, std::sqrt((u - t.ua - du * s) * (u - t.ua - du * s) + (v - t.va - dv * s) * (v - t.va - dv * s)) - t.rh);
        }
        for (const Room &r : S.rooms) {
            const float a = (u - r.u) / r.ru, b = (v - r.v) / r.rv;
            d = std::min(d, (std::sqrt(a * a + b * b) - 1.0f) * std::min(r.ru, r.rv));
        }
        if (S.scan.scan) d = std::min(d, S.scan.footM(u, v));
        if (S.net.covers(u, v)) d = std::min(d, 0.0f);   // (the noise can lay air anywhere in its box)
        for (const Shaft &h : S.shafts) {   // (it leans: the segment its axis sweeps, at its widest)
            const float du = h.u1 - h.u0, dv = h.v1 - h.v0, L2 = du * du + dv * dv;
            const float s = std::clamp(((u - h.u0) * du + (v - h.v0) * dv) / std::max(L2, 1e-6f), 0.0f, 1.0f);
            d = std::min(d, std::sqrt((u - h.u0 - du * s) * (u - h.u0 - du * s) + (v - h.v0 - dv * s) * (v - h.v0 - dv * s)) - 1.35f * h.r);
        }
        return d;
    };
    auto frame = [&](int64_t ci, int64_t cj, float *u, float *v) {
        const double x = (double(ci) + 0.5) * kVox - wx, z = (double(cj) + 0.5) * kVox - wz;
        *u = float(x * ux + z * uz), *v = float(x * lx + z * lz);
    };
    // THE VERTICAL RANGE: from 2 m under the lowest floor to the CAP -- SHELL over the highest roof of anything but a
    // shaft (a shaft over the cap is a hole in the ground, not the model's)
    float floorLo = 1e9f, roofHi = -1e9f;
    for (const Tube &t : S.tubes) floorLo = std::min(floorLo, std::min(t.fa, t.fb)), roofHi = std::max(roofHi, std::max(t.fa, t.fb) + 1.85f * t.rv);
    for (const Room &r : S.rooms) floorLo = std::min(floorLo, r.floor), roofHi = std::max(roofHi, r.y + r.ry);
    if (S.scan.scan) {
        floorLo = std::min(floorLo, S.scan.yfloor + float(S.scan.scan->zLo) * S.scan.cs());
        roofHi = std::max(roofHi, S.scan.yfloor + float(S.scan.scan->zHi) * S.scan.cs());
    }
    if (S.net.on) floorLo = std::min(floorLo, S.net.y0), roofHi = std::max(roofHi, S.net.y1());
    const int lo = mouthTop + int(std::floor((floorLo - kNoiseM) / kVox)) - 2;
    const int capVox = mouthTop + int(std::ceil((roofHi + kNoiseM) / kVox)) + SHELL;
    const int bh = capVox - lo;
    if (bh <= 0) return false;
    // THE AIR, A BIT A VOXEL over the box, rows on every core
    const size_t nAir = size_t(bw) * size_t(bd) * size_t(bh);
    std::vector<uint64_t> air((nAir + 63) / 64, 0);
    auto airIdx = [&](int i, int j, int k) { return size_t(i) + size_t(j) * bw + size_t(k - lo) * bw * bd; };
    std::vector<int> colLow(size_t(bw) * size_t(bd), INT_MAX), colHigh(size_t(bw) * size_t(bd), INT_MIN);
    {
        std::atomic<int> next{0};
        std::vector<std::thread> ts;
        const unsigned nt = std::max(2u, std::thread::hardware_concurrency());
        // (a row's bits are its own words only if a row is a whole number of words: rows taken a layer-plane apart
        //  share words -- so each thread owns whole ROWS of j and sets its bits with an atomic or)
        auto setBit = [&](size_t b) {
            reinterpret_cast<std::atomic<uint64_t> *>(&air[b >> 6])->fetch_or(uint64_t(1) << (b & 63), std::memory_order_relaxed);
        };
        for (unsigned t = 0; t < nt; ++t)
            ts.emplace_back([&] {
                for (int j; (j = next++) < bd;)
                    for (int i = 0; i < bw; ++i) {
                        const int T = top[size_t(j) * bw + i];
                        if (T == INT_MIN) continue;
                        float u, v;
                        frame(bi0 + i, bj0 + j, &u, &v);
                        if (u < S.u0 || u > S.u1 || v < S.v0 || v > S.v1 || across(u, v) > kNoiseM + 0.3f) continue;
                        const float ceilY = float(double(T) * kVox - mouthY) - S.net.coverM;
                        // (EVERY OTHER VOXEL up the column, the one between asked only when the two round it are near a
                        //  wall or on either side of one -- carve is metres to the rock give or take its noise, which
                        //  moves under 0.35 m in a voxel; 2026-10-28, "make the caves generate like the rest of the world")
                        auto yAt = [&](int k) { return float(double(k) * kVox + 0.5 * kVox - mouthY); };
                        // (never under SHELL + 4 voxels over the datum -- the deep caves, 2026-10-29: a mouth low on the map
                        //  reaches 130 m down, and the hollow and the model's bottom are heights over the datum, never under)
                        auto mark = [&](int k) {
                            if (k < SHELL + 4) return;
                            setBit(airIdx(i, j, k));
                            colLow[size_t(j) * bw + i] = std::min(colLow[size_t(j) * bw + i], k);
                            colHigh[size_t(j) * bw + i] = std::max(colHigh[size_t(j) * bw + i], k);
                        };
                        const int kEnd = std::min(T, capVox);
                        float ca = lo < kEnd ? carve(u, v, yAt(lo), ceilY) : 1.0f;
                        for (int k = lo; k < kEnd; k += 2) {
                            if (ca < 0.0f) mark(k);
                            if (k + 1 >= kEnd) break;
                            const bool haveB = k + 2 < kEnd;
                            const float cb = haveB ? carve(u, v, yAt(k + 2), ceilY) : 1.0f;
                            const bool sure = haveB && (ca < 0.0f) == (cb < 0.0f) && std::fabs(ca) > 0.35f && std::fabs(cb) > 0.35f;
                            if (sure ? ca < 0.0f : carve(u, v, yAt(k + 1), ceilY) < 0.0f) mark(k + 1);
                            ca = cb;
                        }
                    }
            });
        for (auto &t : ts) t.join();
    }
    lap("air");
    // ONLY THE AIR THE WAY IN REACHES (the noise cave, 2026-10-27): a flood from the shelter's air (frame u < 4 m) through
    // the six faces -- a bubble the walls' noise pinched off is rock again (no faces inside the rock to draw, no roost or
    // light in a pocket nobody can reach), and each column's lowest and highest air counted again from what it reached
    {
        const size_t plane = size_t(bw) * size_t(bd);
        auto bit = [](const std::vector<uint64_t> &b, size_t q) { return (b[q >> 6] >> (q & 63) & 1u) != 0; };
        std::vector<uint64_t> seen(air.size(), 0);
        std::vector<size_t> stack;
        auto go = [&](size_t q) {
            if (bit(air, q) && !bit(seen, q)) seen[q >> 6] |= uint64_t(1) << (q & 63), stack.push_back(q);
        };
        for (int j = 0; j < bd; ++j)
            for (int i = 0; i < bw; ++i) {
                float u, v;
                frame(bi0 + i, bj0 + j, &u, &v);
                if (u < 4.0f && colLow[size_t(j) * bw + i] != INT_MAX)
                    for (int k = colLow[size_t(j) * bw + i]; k <= colHigh[size_t(j) * bw + i]; ++k) go(airIdx(i, j, k));
            }
        if (!stack.empty()) {   // (no shelter air: leave it all -- nothing to judge "reached" by)
            std::fill(colLow.begin(), colLow.end(), INT_MAX), std::fill(colHigh.begin(), colHigh.end(), INT_MIN);
            while (!stack.empty()) {
                const size_t q = stack.back();
                stack.pop_back();
                const int i = int(q % size_t(bw)), j = int((q / size_t(bw)) % size_t(bd)), k = lo + int(q / plane);
                int &cl = colLow[size_t(j) * bw + i], &ch = colHigh[size_t(j) * bw + i];
                cl = std::min(cl, k), ch = std::max(ch, k);
                if (i > 0) go(q - 1);
                if (i + 1 < bw) go(q + 1);
                if (j > 0) go(q - size_t(bw));
                if (j + 1 < bd) go(q + size_t(bw));
                if (k > lo) go(q - plane);
                if (k + 1 < capVox) go(q + plane);
            }
            for (size_t w = 0; w < air.size(); ++w) o->sealed += long(std::bitset<64>(air[w] & ~seen[w]).count()), air[w] &= seen[w];
        }
    }
    lap("flood");
    // HEADROOM (user 2026-10-27: "make the entrance of caves deeper within the caves have a higher ceiling? the player cant
    // fit into it"): over every floor the cave's air stands on, kHeadVox of air at least -- a ceiling the noise pressed
    // lower (the walls' wobble, coverM under a low hill) is lifted to it, never into the coverM under the ground
    {
        constexpr int kHeadVox = 26;   // 2.6 m: the body's 2.0 (collide.h kBodyHeightM) and a jump's room
        const int coverVox = int(std::lround(double(S.net.coverM) / kVox));
        auto isAirBit = [&](int i, int j, int k) {
            if (k < lo || k >= capVox) return false;
            const size_t b = airIdx(i, j, k);
            return (air[b >> 6] >> (b & 63) & 1u) != 0;
        };
        long lifted = 0;
        for (int j = 0; j < bd; ++j)
            for (int i = 0; i < bw; ++i) {
                const size_t c = size_t(j) * bw + i;
                if (colLow[c] == INT_MAX || top[c] == INT_MIN) continue;
                const int lim = std::min(capVox, top[c] - coverVox);
                for (int k = colLow[c]; k <= colHigh[c]; ++k) {
                    if (!isAirBit(i, j, k) || isAirBit(i, j, k - 1)) continue;   // (a floor: air over rock)
                    int e = k;
                    while (e < capVox && isAirBit(i, j, e)) ++e;                  // (the first rock over it)
                    const int want = std::min(k + kHeadVox, lim);
                    for (int q = e; q < want; ++q) {
                        const size_t b = airIdx(i, j, q);
                        air[b >> 6] |= uint64_t(1) << (b & 63);
                        ++lifted;
                    }
                    colHigh[c] = std::max(colHigh[c], want - 1);
                    k = std::max(e, want);
                }
            }
        o->headLifted = lifted;
    }
    // NO HOLE IN THE HILL BUT THE MOUTH (user 2026-10-27, a shot from over a cave: "CAN YOU REMOVE THIS patch" -- the
    // shelter's roof and the first leg's broke out through the hilltop behind the mouth wherever the hill stood lower than
    // they do, an open pit there; then "patch the area above the cave entrance with regular grass and shrubery or trees").
    // Past kMouthU in from the mouth, a column whose air comes within kRoofVox of its ground is SEALED -- the air cleared
    // to kRoofVox under the ground, so it stays a roof column: the hill's own grass, shrubs and trees on it -- wherever
    // that still leaves kHeadVox over the floor under it. Where it would not (the first cut cleared them all: "now the cave
    // top is much too low ... the player cant even fit through it. raise it back to what it was before but with rocks"),
    // the air stays as it was and a ROCK ROOF is built up over it out of the hill (roofTop, below)
    constexpr float kMouthU = 3.0f;
    constexpr int kRoofVox = 10;   // (1 m of rock under the ground)
    // THE SHELTER'S FOOTPRINT (S.rooms.front(), the room at the mouth) and a margin: not sealed -- "the entrance opening
    // still has not changed; MAKE IT much larger like it was before" (user 2026-10-27): the seal took the shelter's roof
    // down under the hill and left the mouth a slot. Its full height stays; where it stands out of the hill, the DOME
    // closes it over (THE ROCKY MOUTH)
    const Room shelter = S.rooms.front();
    constexpr float kDomeThick = 0.24f;   // (the dome's shell, of the shelter's own radii)
    auto inShelter = [&](float u, float v, int T) {   // ...only where the DOME will stand over this column's ground
        const float a = (u - shelter.u) / shelter.ru, b = (v - shelter.v) / shelter.rv;
        if (a * a + b * b >= 1.0f) return false;
        const float domeTop = shelter.y + shelter.ry * (std::sqrt(1.0f - a * a - b * b) + kDomeThick);
        return float(double(T) * kVox - mouthY) < domeTop;
    };
    {
        constexpr int kHeadKeep = 26;
        constexpr float kRampVox = 0.5f;   // (the lowered floor's slope: half a voxel a column, 27 degrees -- the walk's slide is 40)
        auto bit = [&](int i, int j, int k) {
            const size_t q = airIdx(i, j, k);
            return (air[q >> 6] >> (q & 63) & 1u) != 0;
        };
        auto runFloor = [&](int i, int j, size_t c) {   // the lowest air of the run under the column's highest
            int f = colHigh[c];
            while (f - 1 >= colLow[c] && bit(i, j, f - 1)) --f;
            return f;
        };
        // 1. SEALED: each column past the mouth with air within kRoofVox of its ground -- the floor it would need (tgt)
        //    where the roof leaves less than kHeadKeep
        std::vector<float> G(size_t(bw) * size_t(bd), 1e9f);
        for (int j = 0; j < bd; ++j)
            for (int i = 0; i < bw; ++i) {
                const size_t c = size_t(j) * bw + i;
                const int T = top[c];
                if (T == INT_MIN || colLow[c] == INT_MAX || colHigh[c] < T - kRoofVox) continue;
                float u, v;
                frame(bi0 + i, bj0 + j, &u, &v);
                if (u <= kMouthU || inShelter(u, v, T)) continue;   // (the shelter keeps its height -- its DOME, below)
                const int f = runFloor(i, j, c);
                // (too thin for that over the floor as it is: the FLOOR goes down instead, kHeadKeep under the new roof --
                //  the ground stays the hill's, grass and trees on it, and the body still fits: "now the cave top is much
                //  too low ... raise it back" then "patch the area above the cave entrance with regular grass and shrubery")
                const int want = std::max(lo, T - kRoofVox - kHeadKeep);
                if (want < f) G[c] = float(want);
                for (int k = std::max(lo, T - kRoofVox); k <= std::min(capVox - 1, colHigh[c]); ++k) {
                    const size_t q = airIdx(i, j, k);
                    air[q >> 6] &= ~(uint64_t(1) << (q & 63));
                }
                int h = std::min(colHigh[c], T - kRoofVox - 1);
                while (h >= colLow[c] && !bit(i, j, h)) --h;
                if (h < colLow[c]) colLow[c] = INT_MAX, colHigh[c] = INT_MIN;
                else colHigh[c] = h;
            }
        // 2. ...AS A RAMP, NEVER A PIT (a floor 3.5 m down beside one as it was is a hole you cannot climb out of): the
        //    floor every air column may keep is the lowered ones' plus kRampVox a column away from them -- two chamfer
        //    sweeps through the air's columns
        const float d1 = kRampVox, d2 = kRampVox * 1.41421356f;
        for (int pass = 0; pass < 2; ++pass) {
            for (int j = 0; j < bd; ++j)
                for (int i = 0; i < bw; ++i) {
                    const size_t c = size_t(j) * bw + i;
                    if (colLow[c] == INT_MAX) continue;
                    float g = G[c];
                    if (i > 0) g = std::min(g, G[c - 1] + d1);
                    if (j > 0) {
                        g = std::min(g, G[c - size_t(bw)] + d1);
                        if (i > 0) g = std::min(g, G[c - size_t(bw) - 1] + d2);
                        if (i + 1 < bw) g = std::min(g, G[c - size_t(bw) + 1] + d2);
                    }
                    G[c] = g;
                }
            for (int j = bd - 1; j >= 0; --j)
                for (int i = bw - 1; i >= 0; --i) {
                    const size_t c = size_t(j) * bw + i;
                    if (colLow[c] == INT_MAX) continue;
                    float g = G[c];
                    if (i + 1 < bw) g = std::min(g, G[c + 1] + d1);
                    if (j + 1 < bd) {
                        g = std::min(g, G[c + size_t(bw)] + d1);
                        if (i + 1 < bw) g = std::min(g, G[c + size_t(bw) + 1] + d2);
                        if (i > 0) g = std::min(g, G[c + size_t(bw) - 1] + d2);
                    }
                    G[c] = g;
                }
        }
        // 3. each air column's floor down to it
        for (int j = 0; j < bd; ++j)
            for (int i = 0; i < bw; ++i) {
                const size_t c = size_t(j) * bw + i;
                if (colLow[c] == INT_MAX || G[c] > 1e8f) continue;
                const int f = runFloor(i, j, c);
                const int g = std::max(lo, int(std::ceil(G[c])));
                if (g >= f) continue;
                ++o->floorLowered, o->floorLoweredMax = std::max(o->floorLoweredMax, f - g);
                {
                    float uu, vv;
                    frame(bi0 + i, bj0 + j, &uu, &vv);
                    if (uu <= 0.0f) o->floorLoweredMouth = std::max(o->floorLoweredMouth, f - g);   // (at the doorway's front)
                }
                for (int k = g; k < f; ++k) {
                    const size_t q = airIdx(i, j, k);
                    air[q >> 6] |= uint64_t(1) << (q & 63);
                }
                colLow[c] = std::min(colLow[c], g);
            }
    }
    lap("headroom");
    // NO FLOATING ROCK (user 2026-10-28, a photo: "im seeing floating rocks in caves"): the walls' noise leaves lumps of
    // rock with the cave's air all round them. Rock outside a column's air span (under its lowest air, over its highest
    // and under its ground, or a column with no air) is the hill's; a flood through the rock INSIDE the spans from what
    // touches the hill's finds every lump held up -- what it never reaches is air
    {
        const size_t plane = size_t(bw) * size_t(bd);
        auto isAirQ = [&](size_t q) { return (air[q >> 6] >> (q & 63) & 1u) != 0; };
        // (ONLY THIN ROCK is judged: a run of rock between two of a column's air no taller than kLumpVox -- a lump the
        //  noise left is a metre or three; a thicker slab between two levels is the hill's. The flood through every
        //  span's rock took 2.6 s)
        constexpr int kLumpVox = 40;
        // (rows of j on every core, as the air's: bits shared across rows go in with an atomic or)
        auto rows = [&](const std::function<void(int, unsigned)> &fn) {
            std::atomic<int> next{0};
            std::vector<std::thread> ts;
            const unsigned nt = std::max(2u, std::thread::hardware_concurrency());
            for (unsigned t = 0; t < nt; ++t)
                ts.emplace_back([&, t] {
                    for (int j; (j = next++) < bd;) fn(j, t);
                });
            for (auto &t : ts) t.join();
            return nt;
        };
        const unsigned nThreads = std::max(2u, std::thread::hardware_concurrency());
        auto setBitOf = [](std::vector<uint64_t> &v, size_t q) {
            reinterpret_cast<std::atomic<uint64_t> *>(&v[q >> 6])->fetch_or(uint64_t(1) << (q & 63), std::memory_order_relaxed);
        };
        std::vector<uint64_t> cand(air.size(), 0);
        rows([&](int j, unsigned) {
            for (int i = 0; i < bw; ++i) {
                const size_t c = size_t(j) * bw + i;
                if (colLow[c] == INT_MAX || top[c] == INT_MIN) continue;
                const int kEnd = std::min(colHigh[c], capVox - 1);
                for (int k = colLow[c]; k <= kEnd;) {
                    if (isAirQ(airIdx(i, j, k))) { ++k; continue; }
                    int e = k;
                    while (e <= kEnd && !isAirQ(airIdx(i, j, e))) ++e;
                    if (e - k <= kLumpVox)
                        for (int h = k; h < e; ++h) setBitOf(cand, airIdx(i, j, h));
                    k = e;
                }
            }
        });
        // -1 sky or water, 0 the cave's air, 1 thin rock in a span (to judge), 2 the hill's rock
        auto kind = [&](int i, int j, int k) {
            if (i < 0 || j < 0 || i >= bw || j >= bd || k < lo) return 2;
            const size_t c = size_t(j) * bw + i;
            const int T = top[c];
            if (T == INT_MIN || k >= T) return -1;
            if (k >= capVox || colLow[c] == INT_MAX || k < colLow[c] || k > colHigh[c]) return 2;
            const size_t q = airIdx(i, j, k);
            return isAirQ(q) ? 0 : (cand[q >> 6] >> (q & 63) & 1u) ? 1 : 2;
        };
        std::vector<uint64_t> held(air.size(), 0);
        std::vector<size_t> stack;
        static const int kN6[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        std::vector<std::vector<size_t>> seeds(nThreads);
        rows([&](int j, unsigned t) {
            for (int i = 0; i < bw; ++i) {
                const size_t c = size_t(j) * bw + i;
                if (colLow[c] == INT_MAX || top[c] == INT_MIN) continue;
                for (int k = colLow[c]; k <= std::min(colHigh[c], capVox - 1); ++k) {
                    if (kind(i, j, k) != 1) continue;
                    bool anchor = false;
                    for (const auto &d : kN6) anchor = anchor || kind(i + d[0], j + d[1], k + d[2]) == 2;
                    if (anchor) seeds[t].push_back(airIdx(i, j, k));
                }
            }
        });
        for (const auto &sv : seeds)
            for (const size_t q : sv)
                if (!(held[q >> 6] >> (q & 63) & 1u)) held[q >> 6] |= uint64_t(1) << (q & 63), stack.push_back(q);
        while (!stack.empty()) {
            const size_t q = stack.back();
            stack.pop_back();
            const int i = int(q % size_t(bw)), j = int((q / size_t(bw)) % size_t(bd)), k = lo + int(q / plane);
            for (const auto &d : kN6) {
                const int a = i + d[0], b = j + d[1], h = k + d[2];
                if (kind(a, b, h) != 1) continue;
                const size_t n = airIdx(a, b, h);
                if (held[n >> 6] >> (n & 63) & 1u) continue;
                held[n >> 6] |= uint64_t(1) << (n & 63), stack.push_back(n);
            }
        }
        std::vector<std::vector<size_t>> lumps(nThreads);
        rows([&](int j, unsigned t) {
            for (int i = 0; i < bw; ++i) {
                const size_t c = size_t(j) * bw + i;
                if (colLow[c] == INT_MAX || top[c] == INT_MIN) continue;
                for (int k = colLow[c]; k <= std::min(colHigh[c], capVox - 1); ++k) {
                    if (kind(i, j, k) != 1) continue;
                    const size_t q = airIdx(i, j, k);
                    if (!(held[q >> 6] >> (q & 63) & 1u)) lumps[t].push_back(q);
                }
            }
        });
        for (const auto &lv : lumps)
            for (const size_t q : lv) air[q >> 6] |= uint64_t(1) << (q & 63), ++o->islandVox;
    }
    auto airAt = [&](int i, int j, int k) {
        if (i < 0 || j < 0 || i >= bw || j >= bd || k < lo || k >= capVox) return false;
        const size_t b = airIdx(i, j, k);
        return (air[b >> 6] >> (b & 63) & 1u) != 0;
    };
    lap("islands");
    // THE COLUMNS THE CAVE OWNS: every one within WALL of a column with air under its ground -- and the air's lowest and
    // highest over that square (nbLow/nbHigh: the shell each needs), two separable passes of a sliding min/max.
    // WALL was DILATE (4 voxels) until 2026-10-27 (user: "hitting stone doesnt work in every area of the caves, its
    // inconsistent"): past 0.4 m into a wall a blow met the hill's own ground, a height a column, which no blow digs
    // sideways -- the cave's rock is 2 m thick every way now, all of it the tools'
    std::vector<uint8_t> own(size_t(bw) * size_t(bd), 0);
    std::vector<int> nbLowOf(size_t(bw) * size_t(bd), INT_MAX), nbHighOf(size_t(bw) * size_t(bd), INT_MIN);
    int lowest = INT_MAX;
    {
        std::vector<int> rl(size_t(bw) * size_t(bd), INT_MAX), rh(size_t(bw) * size_t(bd), INT_MIN);
        for (int j = 0; j < bd; ++j)
            for (int i = 0; i < bw; ++i) {
                int lo2 = INT_MAX, hi2 = INT_MIN;
                for (int a = std::max(0, i - WALL); a <= std::min(bw - 1, i + WALL); ++a)
                    lo2 = std::min(lo2, colLow[size_t(j) * bw + a]), hi2 = std::max(hi2, colHigh[size_t(j) * bw + a]);
                rl[size_t(j) * bw + i] = lo2, rh[size_t(j) * bw + i] = hi2;
            }
        for (int j = 0; j < bd; ++j)
            for (int i = 0; i < bw; ++i) {
                int lo2 = INT_MAX, hi2 = INT_MIN;
                for (int b = std::max(0, j - WALL); b <= std::min(bd - 1, j + WALL); ++b)
                    lo2 = std::min(lo2, rl[size_t(b) * bw + i]), hi2 = std::max(hi2, rh[size_t(b) * bw + i]);
                const size_t c = size_t(j) * bw + i;
                nbLowOf[c] = lo2, nbHighOf[c] = hi2;
                if (lo2 != INT_MAX && top[c] != INT_MIN) own[c] = 1;
                if (colLow[c] != INT_MAX) lowest = std::min(lowest, colLow[c]);
            }
    }
    if (lowest == INT_MAX) return false;
    // WHERE THE CAVE COMES OUT -- OPEN: the cave's air within 8 voxels of this column's ground, its own or any within
    // DILATE (on a slope a neighbour's air can stand level with this column's top), or a SHAFT going on up past the cap
    // under it. FULL: those and a ring of DILATE round them; every other owned column a ROOF. (Every air within DILATE of
    // a roof column then lies inside its hollow with rock to spare.)
    std::vector<uint8_t> full(size_t(bw) * size_t(bd), 0);
    for (int j = 0; j < bd; ++j)
        for (int i = 0; i < bw; ++i) {
            const int T = top[size_t(j) * bw + i];
            if (T == INT_MIN) continue;
            bool open = false;
            // (a neighbour's air only AT THE MOUTH -- user 2026-10-27, "patch the area above the cave entrance with regular
            //  grass": past it, on a hillside of 45 degrees or more, the column up the slope had its sealed air within 8
            //  voxels of THIS one's ground, so 18 000 columns behind the mouth were dug open, the hill's grass and trees gone)
            float uHere, vHere;
            frame(bi0 + i, bj0 + j, &uHere, &vHere);
            const int reach = uHere <= kMouthU ? DILATE : 0;
            for (int b = std::max(0, j - reach); b <= std::min(bd - 1, j + reach) && !open; ++b)
                for (int a = std::max(0, i - reach); a <= std::min(bw - 1, i + reach) && !open; ++a) {
                    const int h = colHigh[size_t(b) * bw + a];
                    // (the cap's rule is a SHAFT's -- one going on up out of the ground. Without one, air at the cap under a
                    //  hill standing higher is still under the hill: marked open, its column was dug from the cap up to
                    //  the ground, the pit by the mouth)
                    open = h != INT_MIN && (h >= T - 8 || (h >= capVox - 1 && !S.shafts.empty()));
                }
            if (!open) continue;
            // (...NEVER A RING COLUMN WHOSE GROUND STANDS OVER THE CAP -- user 2026-10-27, "theres a chunk missing here":
            //  a full column is dug to the cave's bottom and its model only goes up to the cap, so on a steep face beside
            //  the mouth the hill between the cap and its ground stood dug out, a flat-floored, flat-walled pit. Such a
            //  column stays a roof, its ground drawn, the cave hollowed under it)
            for (int b = std::max(0, j - DILATE); b <= std::min(bd - 1, j + DILATE); ++b)
                for (int a = std::max(0, i - DILATE); a <= std::min(bw - 1, i + DILATE); ++a)
                    if (top[size_t(b) * bw + a] != INT_MIN && (a - i) * (a - i) + (b - j) * (b - j) <= DILATE * DILATE &&
                        (top[size_t(b) * bw + a] <= capVox || (a == i && b == j)))
                        full[size_t(b) * bw + a] = own[size_t(b) * bw + a] = 1;
        }
    if (std::getenv("V2_CAVE_DUG_LOG")) {   // (a test's: the dug columns past the mouth, and why)
        long n = 0, nWithAir = 0, nOwnAir = 0;
        float uMax = -1e9f;
        for (int j = 0; j < bd; ++j)
            for (int i = 0; i < bw; ++i) {
                const size_t c = size_t(j) * bw + i;
                if (!full[c]) continue;
                float u, v;
                frame(bi0 + i, bj0 + j, &u, &v);
                if (u <= kMouthU) continue;
                ++n, uMax = std::max(uMax, u);
                if (colHigh[c] != INT_MIN) ++nWithAir;
                if (colHigh[c] != INT_MIN && colHigh[c] >= top[c] - 8) ++nOwnAir;
            }
        std::printf("  cavegen  dug past the mouth: %ld columns (to u %.1f m), %ld with air, %ld with air within 8 of the ground\n", n,
                    double(uMax), nWithAir, nOwnAir);
    }
    const int base = lowest - SHELL - 2;   // SHELL of rock under the lowest floor, and a little
    // EACH OWNED COLUMN'S MODEL VOXELS [kLo, kHi): a full one from the bottom to its top or the cap; a roof one the
    // shell its neighbourhood's air needs (WALL across, SHELL up and down) -- and its hollow MARGIN inside that
    std::vector<int> kLoOf(size_t(bw) * size_t(bd), 0), kHiOf(size_t(bw) * size_t(bd), 0);
    int oi0 = INT_MAX, oj0 = INT_MAX, oi1 = INT_MIN, oj1 = INT_MIN, maxHi = INT_MIN;
    for (int j = 0; j < bd; ++j)
        for (int i = 0; i < bw; ++i) {
            const size_t c = size_t(j) * bw + i;
            if (!own[c]) continue;
            const int T = top[c];
            if (full[c]) {
                kLoOf[c] = base, kHiOf[c] = std::min(T, capVox);
                if (T > capVox) ++o->dugShort, o->dugShortMax = std::max(o->dugShortMax, T - capVox);
            } else {
                const int nbLow = nbLowOf[c], nbHigh = nbHighOf[c];
                if (nbLow == INT_MAX) { own[c] = 0; continue; }
                kLoOf[c] = std::max(base, nbLow - SHELL), kHiOf[c] = std::min(T - 3, nbHigh + SHELL + 1);
                if (kHiOf[c] <= kLoOf[c]) { own[c] = 0; continue; }   // (a column whose ground stands under that air: not the cave's)
            }
            oi0 = std::min(oi0, i), oi1 = std::max(oi1, i), oj0 = std::min(oj0, j), oj1 = std::max(oj1, j);
            maxHi = std::max(maxHi, kHiOf[c]);
        }
    lap("owned");
    // THE ROCKY MOUTH (user 2026-10-27: "fix the exterior of the cave entrance. make it a rocky entrance" -- with a photo:
    // an arch of big mossy boulders round the opening, a floor of flagstones before it). The opening as seen from in front,
    // a 20 cm cell (v across, y up) each, marched in along u from the frame's front: OPEN where the march meets the cave's
    // air before the hill, else faceU is where the hill stopped it. Boulders on the hill's face round the opening's rim --
    // never on the threshold under it -- every voxel over its column's ground (the ground drawn under it), never in front
    // of the opening where it would be walked into; flagstones one voxel over the ground before the threshold. All rock
    // to the walk; the columns kept clear of the woods' streamed things (Out::rocky)
    std::vector<std::array<int, 4>> rocky;   // frame columns i, j, voxel k, palette entry
    {
        constexpr float kOC = 0.2f, kOV0 = -14.0f, kOY0 = -3.0f;
        constexpr int OW = 140, OH = 80;
        std::vector<uint8_t> opn(size_t(OW) * OH, 0);
        std::vector<float> faceU(size_t(OW) * OH, 1e9f);
        auto colOf = [&](float u, float v, int *i, int *j) {
            const double x = wx + double(u) * ux + double(v) * lx, z = wz + double(u) * uz + double(v) * lz;
            *i = int(std::floor(x / kVox) - double(bi0)), *j = int(std::floor(z / kVox) - double(bj0));
            return *i >= 0 && *j >= 0 && *i < bw && *j < bd;
        };
        for (int b = 0; b < OH; ++b)
            for (int a = 0; a < OW; ++a) {
                const float v = kOV0 + (float(a) + 0.5f) * kOC, y = kOY0 + (float(b) + 0.5f) * kOC;
                const int k = int(std::floor((mouthY + double(y)) / kVox));
                for (float u = S.u0; u < 20.0f; u += 0.1f) {
                    int i = 0, j = 0;
                    if (!colOf(u, v, &i, &j)) continue;
                    const int T = top[size_t(j) * bw + i];
                    if (T == INT_MIN || k >= T) continue;   // (water, or the open sky over the ground here)
                    opn[size_t(b) * OW + a] = airAt(i, j, k) ? 1 : 0;
                    faceU[size_t(b) * OW + a] = u;
                    break;
                }
            }
        auto isOpen = [&](int a, int b) { return a >= 0 && b >= 0 && a < OW && b < OH && opn[size_t(b) * OW + a] != 0; };
        // the opening's floor under each v (its lowest open cell), its middle, and its threshold (the floor row's)
        std::vector<int> bottom(OW, INT_MAX);
        double sv = 0.0, sy = 0.0;
        int nOpen = 0, bMin = INT_MAX;
        for (int b = 0; b < OH; ++b)
            for (int a = 0; a < OW; ++a)
                if (isOpen(a, b)) bottom[a] = std::min(bottom[a], b), sv += a, sy += b, ++nOpen, bMin = std::min(bMin, b);
        if (nOpen >= 40) {
            const float vc = kOV0 + (float(sv / nOpen) + 0.5f) * kOC, yc = kOY0 + (float(sy / nOpen) + 0.5f) * kOC;
            // (an open cell walked through: 2.8 m over the opening's floor there, or more than 0.6 m in from its rim)
            auto keepClear = [&](int a, int b) {
                if (!isOpen(a, b)) return false;
                if (float(b - bottom[a]) * kOC < 2.8f) return true;
                for (int db = -3; db <= 3; ++db)
                    for (int da = -3; da <= 3; ++da)
                        if (!isOpen(a + da, b + db)) return false;
                return true;
            };
            float vL = 1e9f, vR = -1e9f, uDoor = 1e9f;
            for (int a = 0; a < OW; ++a)
                if (bottom[a] != INT_MAX && bottom[a] <= bMin + 4) {
                    const float v = kOV0 + (float(a) + 0.5f) * kOC;
                    vL = std::min(vL, v), vR = std::max(vR, v), uDoor = std::min(uDoor, faceU[size_t(bottom[a]) * OW + a]);
                }
            // THE BOULDERS: on the rim's cells, 1.3 m apart at least, in the hash's order
            struct Boulder { float u, v, y, ru, rv, ry; uint32_t seed; };
            std::vector<Boulder> bs;
            std::vector<std::array<int, 2>> rim;
            for (int b = 0; b < OH; ++b)
                for (int a = 0; a < OW; ++a) {
                    if (isOpen(a, b) || faceU[size_t(b) * OW + a] > 19.0f) continue;
                    bool nearO = false, under = false;
                    for (int db = -2; db <= 2 && !nearO; ++db)
                        for (int da = -2; da <= 2 && !nearO; ++da) nearO = isOpen(a + da, b + db);
                    for (int db = 1; db <= 6 && nearO && !under; ++db) under = isOpen(a, b + db);   // (the threshold: open straight over it)
                    if (nearO && !under && b >= bMin) rim.push_back({a, b});
                }
            std::sort(rim.begin(), rim.end(), [](const auto &p, const auto &q) {
                return hashUnit(uint32_t(p[0]) * 7919u, uint32_t(p[1]) + 0xB0u) < hashUnit(uint32_t(q[0]) * 7919u, uint32_t(q[1]) + 0xB0u);
            });
            // (NO RIM BOULDERS since the dome, 2026-10-27: round the slot the seal left they hung across the opening --
            //  "the entrance opening still has not changed; MAKE IT much larger". The dome is the arch now)
            constexpr bool kRimBoulders = false;
            for (const auto &rc : rim) {
                if (!kRimBoulders) break;
                const float v = kOV0 + (float(rc[0]) + 0.5f) * kOC, y = kOY0 + (float(rc[1]) + 0.5f) * kOC;
                bool room = true;
                for (const Boulder &q : bs) room = room && (q.v - v) * (q.v - v) + (q.y - y) * (q.y - y) >= 1.3f * 1.3f;
                if (!room || bs.size() >= 48) continue;
                const uint32_t h = uint32_t(rc[0]) * 92821u + uint32_t(rc[1]) * 68917u;
                const float hiF = std::clamp((y - yc) / 4.0f, 0.0f, 1.0f);   // (smaller up over the arch)
                const float r = (0.8f + 0.9f * hashUnit(h, 1u)) * (1.0f - 0.35f * hiF);
                float ov = v - vc, oy = y - yc;
                const float ol = std::max(0.01f, std::sqrt(ov * ov + oy * oy));
                ov /= ol, oy /= ol;
                const Boulder bo{faceU[size_t(rc[1]) * OW + rc[0]] - 0.15f * r, v + 0.3f * r * ov, y + 0.3f * r * oy,
                                 r * (0.8f + 0.3f * hashUnit(h, 2u)), r * (0.9f + 0.4f * hashUnit(h, 3u)), r * (0.7f + 0.3f * hashUnit(h, 4u)), h};
                bs.push_back(bo);
                if (hashUnit(h, 5u) < 0.6f) {   // (a second one behind it and out: a pile, not a ring)
                    const float r2 = 0.7f * r;
                    bs.push_back({bo.u + 0.5f * r, bo.v + 0.6f * r * ov, bo.y + 0.6f * r * oy + 0.3f * r, r2 * 0.9f, r2 * 1.1f, r2 * 0.8f, h ^ 0x9E37u});
                }
            }
            // ...AND THE DOORWAY'S FLANKS: three big ones stacked down each side of the threshold, on the ground (the photo's
            // two heaps the arch stands on)
            if (vL < vR && uDoor < 19.0f) {
                const float yFloor = kOY0 + (float(bMin) + 0.5f) * kOC;
                for (int sgn = -1; sgn <= 1; sgn += 2)
                    for (int n = 0; n < 3; ++n) {
                        const uint32_t h = uint32_t(sgn + 7) * 40503u + uint32_t(n) * 2654435u;
                        const float r = (1.6f - 0.3f * float(n)) * (0.85f + 0.3f * hashUnit(h, 6u));
                        bs.push_back({uDoor - 0.4f + 0.5f * float(n), (sgn < 0 ? vL : vR) + float(sgn) * (0.6f + 0.6f * r + 1.3f * float(n)),
                                      yFloor + 0.35f * r + 0.4f * float(n), r * 0.9f, r * 1.1f, r * 0.8f, h});
                    }
            }
            // their voxels, over the ground only, never where the way in is kept clear
            std::unordered_map<uint64_t, uint8_t> rput;
            auto key = [](int i, int j, int k) { return uint64_t(uint32_t(i)) | uint64_t(uint32_t(j)) << 21 | uint64_t(uint32_t(k)) << 42; };
            for (const Boulder &bo : bs) {
                const float R = std::max(bo.ru, bo.rv) * 1.4f;
                const double cx = wx + double(bo.u) * ux + double(bo.v) * lx, cz = wz + double(bo.u) * uz + double(bo.v) * lz;
                const int i0 = int(std::floor((cx - R) / kVox) - double(bi0)), i1 = int(std::ceil((cx + R) / kVox) - double(bi0));
                const int j0 = int(std::floor((cz - R) / kVox) - double(bj0)), j1 = int(std::ceil((cz + R) / kVox) - double(bj0));
                const int k0 = int(std::floor((mouthY + double(bo.y - 1.4f * bo.ry)) / kVox));
                const int k1 = int(std::ceil((mouthY + double(bo.y + 1.4f * bo.ry)) / kVox));
                const float sd = float(bo.seed % 997u) * 0.37f;
                for (int j = std::max(0, j0); j <= std::min(bd - 1, j1); ++j)
                    for (int i = std::max(0, i0); i <= std::min(bw - 1, i1); ++i) {
                        const int T = top[size_t(j) * bw + i];
                        if (T == INT_MIN) continue;
                        float u, v;
                        frame(bi0 + i, bj0 + j, &u, &v);
                        for (int k = std::max(k0, T); k <= k1; ++k) {
                            const float yy = float(double(k) * kVox + 0.5 * kVox - mouthY);
                            const float du = (u - bo.u) / bo.ru, dv = (v - bo.v) / bo.rv, dy = (yy - bo.y) / bo.ry;
                            const float q = std::sqrt(du * du + dv * dv + dy * dy) + 0.5f * (vnoise3(u * 1.1f + sd, yy * 1.1f, v * 1.1f) - 0.5f) +
                                            0.15f * (vnoise3(u * 3.3f, yy * 3.3f + sd, v * 3.3f) - 0.5f);
                            if (q >= 1.0f) continue;
                            const int a = int(std::floor((v - kOV0) / kOC)), b = int(std::floor((yy - kOY0) / kOC));
                            if (isOpen(a, b) && u < faceU[size_t(b) * OW + a] + 0.5f && keepClear(a, b)) continue;
                            rput[key(i, j, k)] = 1;
                        }
                    }
            }
            // THE DOME (user 2026-10-27: "MAKE IT much larger like it was before" -- with the rocks asked for over it): the
            // shelter's own ellipsoid, a shell of rock 1-1.5 m thick and lumpy, wherever it stands over the hill's ground --
            // the room's full height under it -- cut open at the front (kDomeCut in from the mouth, a ragged edge): one big
            // rock arch, the hill closed over behind it. Its voxels go in with the boulders' (their colours: moss on top)
            {
                const Room &R = shelter;
                constexpr float kDomeCut = 0.5f, kThick = kDomeThick;
                const float reachN = 1.0f + kThick + 0.15f;
                const int kTop = int(std::ceil((mouthY + double(R.y + R.ry * reachN)) / kVox));
                for (int j = 0; j < bd; ++j)
                    for (int i = 0; i < bw; ++i) {
                        const int T = top[size_t(j) * bw + i];
                        if (T == INT_MIN || T >= kTop) continue;
                        float u, v;
                        frame(bi0 + i, bj0 + j, &u, &v);
                        const float a = (u - R.u) / R.ru, b = (v - R.v) / R.rv;
                        if (a * a + b * b > reachN * reachN) continue;
                        const float cut = kDomeCut + 0.9f * (vnoise3(v * 0.7f, 2.0f, 9.0f) - 0.5f);
                        // (a column the SEAL left to the dome -- inShelter: its air may come right up to its ground -- is
                        //  CLOSED up to the seal's own dome top whatever the shell's noise says: where the lumpy outside
                        //  dipped under it, the shelter broke out behind the arch, a hole in the hill -- user 2026-10-28,
                        //  "theres also a gap in the top of the cave entrance")
                        const bool sealLeft = u > kMouthU && inShelter(u, v, T);
                        const float sealTop = sealLeft ? shelter.y + shelter.ry * (std::sqrt(std::max(0.0f, 1.0f - a * a - b * b)) + kDomeThick) : -1e9f;
                        for (int k = T; k < kTop; ++k) {
                            const float yy = float(double(k) * kVox + 0.5 * kVox - mouthY);
                            if (yy < R.floor) continue;
                            const float cN = (yy - R.y) / R.ry;
                            const float q = std::sqrt(a * a + b * b + cN * cN);
                            const float qIn = 1.0f + 0.06f * (vnoise3(u * 1.3f, yy * 1.3f, v * 1.3f) - 0.5f);
                            const float qOut = 1.0f + kThick + 0.3f * (vnoise3(u * 0.8f + 4.0f, yy * 0.8f, v * 0.8f) - 0.5f) +
                                               0.08f * (vnoise3(u * 2.9f, yy * 2.9f + 7.0f, v * 2.9f) - 0.5f);
                            if (sealLeft && yy < sealTop && q >= qIn) { rput[key(i, j, k)] = 1; continue; }   // (the lid, above)
                            if (q < qIn || q > qOut) continue;
                            if (u < cut + 0.6f * (vnoise3(yy * 0.8f, v * 0.8f, 3.0f) - 0.5f)) continue;   // (the arch's ragged front)
                            rput[key(i, j, k)] = 1;
                        }
                    }
            }
            // THE FLAGSTONES: before the threshold, out 6 m and fanning, a voxel over the ground -- stones ~0.7 m (the
            // nearest of jittered points), moss and soil in the joints, a stone missing here and there
            if (vL < vR && uDoor < 19.0f)
                for (int j = 0; j < bd; ++j)
                    for (int i = 0; i < bw; ++i) {
                        float u, v;
                        frame(bi0 + i, bj0 + j, &u, &v);
                        if (u > uDoor + 0.5f || u < uDoor - 4.5f) continue;
                        const float outF = std::clamp((uDoor - u) / 6.0f, 0.0f, 1.0f);
                        const float half = std::min(0.5f * (vR - vL), 1.8f) + 0.5f * outF + 0.5f * (vnoise3(u * 0.9f, 7.0f, v * 0.9f) - 0.5f);
                        if (std::fabs(v - 0.5f * (vL + vR)) > half) continue;
                        const int T = top[size_t(j) * bw + i];
                        if (T == INT_MIN || airAt(i, j, T - 1) || airAt(i, j, T - 2)) continue;   // (the cave under: the threshold's own)
                        constexpr float kStone = 0.7f;
                        const int gu = int(std::floor(u / kStone)), gv = int(std::floor(v / kStone));
                        float d1 = 1e9f, d2 = 1e9f;
                        uint32_t id = 0;
                        for (int dg = -1; dg <= 1; ++dg)
                            for (int dh = -1; dh <= 1; ++dh) {
                                const uint32_t ch = uint32_t(gu + dg) * 73856093u ^ uint32_t(gv + dh) * 19349663u;
                                const float pu = (float(gu + dg) + 0.15f + 0.7f * hashUnit(ch, 11u)) * kStone;
                                const float pv = (float(gv + dh) + 0.15f + 0.7f * hashUnit(ch, 12u)) * kStone;
                                const float d = std::sqrt((u - pu) * (u - pu) + (v - pv) * (v - pv));
                                if (d < d1) d2 = d1, d1 = d, id = ch;
                                else if (d < d2) d2 = d;
                            }
                        if (hashUnit(id, 13u) < 0.08f + 0.45f * outF * outF) continue;   // (a stone missing: the ground)
                        const bool joint = d2 - d1 < 0.12f;
                        const float hs = hashUnit(id, 14u);
                        const uint8_t m = joint ? (hashUnit(uint32_t(i), uint32_t(j) + 15u) < 0.6f ? kMossDark : kSoil)
                                                : (hs < 0.45f ? kGraniteC : hs < 0.93f ? kGraniteWet : kMossDark);   // (the sun makes the cave's greys white)
                        rput.emplace(key(i, j, T), uint8_t(m + 100));   // (+100: a stone's own colour, not a boulder's)
                    }
            // THE BOULDERS' COLOURS: granite as the cave's, wet at the foot, moss over their tops
            for (const auto &kv : rput) {
                const int i = int(kv.first & 0x1FFFFFu), j = int(kv.first >> 21 & 0x1FFFFFu), k = int(kv.first >> 42);
                uint8_t m = kv.second;
                if (m >= 100) {
                    m = uint8_t(m - 100);
                } else {
                    float u, v;
                    frame(bi0 + i, bj0 + j, &u, &v);
                    const float yy = float(double(k) * kVox - mouthY);
                    const bool topOpen = !rput.count(key(i, j, k + 1)), top2 = !rput.count(key(i, j, k + 2));
                    const float n = vnoise3(u * 0.8f, yy * 0.8f, v * 0.8f), mn = vnoise3(u * 0.5f + 11.0f, yy * 0.5f, v * 0.5f);
                    const uint32_t hh = uint32_t(i) * 7919u + uint32_t(k);
                    if ((topOpen && mn > 0.3f) || (top2 && mn > 0.55f && hashUnit(hh, uint32_t(j) + 21u) < 0.6f)) {
                        const float t2 = vnoise3(u * 1.7f, yy * 1.7f + 3.0f, v * 1.7f);
                        m = t2 < 0.5f ? kMossDark : t2 < 0.85f ? kMoss : kMossBright;
                    } else {
                        m = n < 0.45f ? kGraniteWet : n < 0.85f ? kGraniteC : kGraniteB;   // (darker than the cave's: in the sun)
                        if (k - top[size_t(j) * bw + i] < 3 && hashUnit(hh, uint32_t(j) + 22u) < 0.5f) m = kGraniteWet;
                        if (hashUnit(hh, uint32_t(j) + 23u) < 0.02f) m = kQuartz;
                    }
                }
                rocky.push_back({i, j, k, int(m)});
            }
            std::sort(rocky.begin(), rocky.end());
            std::vector<uint8_t> seenCol(size_t(bw) * size_t(bd), 0);
            for (const auto &r : rocky) {
                oi0 = std::min(oi0, r[0]), oi1 = std::max(oi1, r[0]), oj0 = std::min(oj0, r[1]), oj1 = std::max(oj1, r[1]);
                maxHi = std::max(maxHi, r[2] + 1);
                uint8_t &sc = seenCol[size_t(r[1]) * bw + r[0]];
                if (!sc) sc = 1, o->rocky.push_back({bi0 + r[0], bj0 + r[1]});
            }
            o->mouthBoulders = long(bs.size()), o->mouthRock = long(rocky.size());
        }
    }
    lap("rocky mouth");
    o->ci0 = bi0 + oi0, o->cj0 = bj0 + oj0;
    o->sx = oi1 - oi0 + 1, o->sz = oj1 - oj0 + 1, o->sy = maxHi - base;
    o->baseVox = base;
    const int SX = o->sx, SY = o->sy, SZ = o->sz;
    // the model's volume, VoxAsset order (x + z*SX + y*SX*SZ) -- which is MagicaVoxel's too with its y = SZ
    std::vector<uint8_t> vol(size_t(SX) * size_t(SY) * size_t(SZ), 0);
    auto at = [&](int x, int y, int z) -> uint8_t & { return vol[size_t(x) + size_t(z) * SX + size_t(y) * SX * SZ]; };
    auto isAir = [&](int x, int y, int z) {   // air INSIDE the cave (not the sky over the ground)
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return false;
        return airAt(x + oi0, z + oj0, y + base);
    };
    o->hollow.assign(size_t(SX) * size_t(SZ), 0u);
    o->surf.assign(size_t(SX) * size_t(SZ), INT_MIN);
    o->walk.assign(vol.size(), 0);
    o->colTop.assign(size_t(SX) * size_t(SZ), 0);
    // (ON EVERY CORE, a row of z a thread at a time -- user 2026-10-27: "when teleporting to a cave, the cave generation was
    //  still very delayed": this pass was a second of the growing on one core. Each row's owned and dug columns its own
    //  list, joined in z order after, so the lists are what they were)
    std::vector<std::vector<std::pair<int64_t, int64_t>>> ownedZ(static_cast<size_t>(SZ)), dugZ(static_cast<size_t>(SZ));
    std::atomic<long> carvedN{0};
    auto fillRow = [&](int z) {
        long carvedHere = 0;
        for (int x = 0; x < SX; ++x) {
            const int i = x + oi0, j = z + oj0;
            const size_t c = size_t(j) * bw + i;
            if (!own[c]) continue;
            ownedZ[size_t(z)].push_back({bi0 + i, bj0 + j});
            const int T = top[c], kLo = kLoOf[c], kHi = kHiOf[c];
            o->surf[size_t(x) + size_t(z) * SX] = T;
            if (full[c]) {
                dugZ[size_t(z)].push_back({bi0 + i, bj0 + j});
                // ...ITS CAVE AIR A HOLLOW TOO (user 2026-10-28: "there are hard shadows at the entrance of the cave"):
                // the tracer asks the hollow whether a point is in the cave's air (inCaveHollow) -- the mouth's sky
                // through its window (cavePortalShare), the cave's own ray rules -- and a dug column had none, so the
                // floor under the entrance's arch, dug open, had no sky but the rare bounce out: black, edged sharp
                // where the hollow columns began. Its own air only (lowest to highest under its ground): the ground
                // here is dug under it, so the ground's walk never meets it
                if (colLow[c] != INT_MAX && colHigh[c] + 1 > colLow[c])
                    o->hollow[size_t(x) + size_t(z) * SX] = uint32_t(colLow[c]) | uint32_t(std::min(colHigh[c] + 1, T)) << 16;
            } else if (kHi - MARGIN > kLo + MARGIN)
                o->hollow[size_t(x) + size_t(z) * SX] = uint32_t(kLo + MARGIN) | uint32_t(kHi - MARGIN) << 16;
            const int surfC = std::clamp(look(bi0 + i, bj0 + j), 0, kSurfaceN - 1);
            float u, v;
            frame(bi0 + i, bj0 + j, &u, &v);
            for (int k = kLo; k < kHi; ++k) {
                const int y = k - base;
                if (isAir(x, y, z)) {
                    ++carvedHere;
                    continue;
                }
                // (the walk's: the same rock -- the plants laid below are never in it)
                o->walk[size_t(x) + size_t(z) * SX + size_t(y) * SX * SZ] = 1;
                o->colTop[size_t(x) + size_t(z) * SX] = int16_t(y + 1);
                uint8_t m;
                if (full[c] && k >= T - 2) {
                    m = uint8_t(kSurface0 + surfC);
                } else {
                    const float yy = float(double(k) * kVox - mouthY);
                    const float n = vnoise3(u * 0.6f, yy * 0.9f, v * 0.6f);
                    m = n < 0.36f ? kGraniteC : n < 0.66f ? kGraniteB : kGraniteA;
                    if (hashUnit(uint32_t(i * 7919 + k), uint32_t(j * 104729)) < 0.025f) m = kQuartz;
                }
                at(x, y, z) = m;
            }
        }
        carvedN += carvedHere;
    };
    {
        std::atomic<int> nextZ{0};
        std::vector<std::thread> ts;
        const unsigned nt = std::max(2u, std::thread::hardware_concurrency());
        for (unsigned t = 0; t < nt; ++t)
            ts.emplace_back([&] {
                for (int z; (z = nextZ++) < SZ;) fillRow(z);
            });
        for (auto &t : ts) t.join();
        for (int z = 0; z < SZ; ++z) {
            o->owned.insert(o->owned.end(), ownedZ[size_t(z)].begin(), ownedZ[size_t(z)].end());
            o->dug.insert(o->dug.end(), dugZ[size_t(z)].begin(), dugZ[size_t(z)].end());
        }
        o->carved += carvedN.load();
    }
    lap("fill");
    // (the rocky mouth's voxels, over the ground: rock to the walk)
    // ...NONE OF IT FLOATING (user 2026-10-28: "theres a rock floating in the middle of an cave entrace"): the dome and the
    // boulders stand from each column's OLD ground up, and over a column dug open that ground is gone -- a piece of the
    // dome's ragged front was left hanging in the doorway. Kept: what joins (6 ways) a voxel touching the cave's rock, or
    // one sat on ground still there (its column's top, with no cave air under it); the rest is never put
    std::vector<uint8_t> rockyKeep(rocky.size(), 0);
    {
        auto rkey = [](int i, int j, int k) { return uint64_t(uint32_t(i)) | uint64_t(uint32_t(j)) << 21 | uint64_t(uint32_t(k)) << 42; };
        std::unordered_map<uint64_t, size_t> rIdx;
        rIdx.reserve(rocky.size() * 2);
        for (size_t q = 0; q < rocky.size(); ++q) rIdx.emplace(rkey(rocky[q][0], rocky[q][1], rocky[q][2]), q);
        auto modelRock = [&](int i, int j, int k) {   // (the cave's own rock there, before the mouth's went in)
            const int x = i - oi0, z = j - oj0, y = k - base;
            return x >= 0 && z >= 0 && y >= 0 && x < SX && z < SZ && y < SY && at(x, y, z) != 0;
        };
        static const int d6[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        std::vector<size_t> todo;
        for (size_t q = 0; q < rocky.size(); ++q) {
            const int i = rocky[q][0], j = rocky[q][1], k = rocky[q][2];
            bool held = false;
            if (i >= 0 && j >= 0 && i < bw && j < bd) {
                const int T = top[size_t(j) * bw + i];
                held = T != INT_MIN && k == T && !airAt(i, j, T - 1);
            }
            for (int d = 0; d < 6 && !held; ++d) held = modelRock(i + d6[d][0], j + d6[d][1], k + d6[d][2]);
            if (held) rockyKeep[q] = 1, todo.push_back(q);
        }
        while (!todo.empty()) {
            const size_t q = todo.back();
            todo.pop_back();
            for (int d = 0; d < 6; ++d) {
                const auto it = rIdx.find(rkey(rocky[q][0] + d6[d][0], rocky[q][1] + d6[d][1], rocky[q][2] + d6[d][2]));
                if (it != rIdx.end() && !rockyKeep[it->second]) rockyKeep[it->second] = 1, todo.push_back(it->second);
            }
        }
        for (size_t q = 0; q < rocky.size(); ++q) o->mouthLoose += rockyKeep[q] ? 0 : 1;
    }
    for (size_t q = 0; q < rocky.size(); ++q) {
        const auto &r = rocky[q];
        const int x = r[0] - oi0, z = r[1] - oj0, y = r[2] - base;
        if (!rockyKeep[q]) continue;
        if (x < 0 || z < 0 || y < 0 || x >= SX || z >= SZ || y >= SY || at(x, y, z) != 0) continue;
        at(x, y, z) = uint8_t(r[3]);
        o->walk[size_t(x) + size_t(z) * SX + size_t(y) * SX * SZ] = 1;
        int16_t &ct = o->colTop[size_t(x) + size_t(z) * SX];
        ct = int16_t(std::max(int(ct), y + 1));
    }
    lap("stamp");
    // -- THE DRESSING ---------------------------------------------------------------------------------------------
    const float hallU = S.hallU > 0.0f ? S.hallU : S.rooms.front().u;   // (the cave's heart, how far in)
    auto light = [&](float u, float v, float y) {   // how much daylight reaches here, 0..1: the mouth's, and any shaft's
        float L = 0.8f * std::exp(-std::max(0.0f, u + 2.0f) / 9.0f);
        for (const Shaft &sky : S.shafts) {
            const float t = std::clamp((y - sky.y0) / (sky.y1 - sky.y0), 0.0f, 1.0f);
            const float su = sky.u0 + (sky.u1 - sky.u0) * t, sv = sky.v0 + (sky.v1 - sky.v0) * t;
            const float ds = std::sqrt((u - su) * (u - su) + (v - sv) * (v - sv));
            L += std::exp(-ds / (6.5f * sky.r / 3.4f));
        }
        return std::clamp(L, 0.0f, 1.0f);
    };
    auto rnd = [](int x, int y, int z, uint32_t salt) {
        return hashUnit(uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ salt, uint32_t(z) * 83492791u + salt);
    };
    const float deep = 0.55f * hallU;   // past this far in it is the cave's dark: glow worms, glow mushrooms
    // A COLUMN'S AIR SPAN, model voxels: the lowest and highest of the cave's air in it and the four beside it, a voxel
    // either way -- the only heights the dressing and the plants can touch (a voxel with no air over, under or beside it
    // is skipped by both). The loops keep their order, z x then y, within it: the box's whole height a column was a
    // stride of a plane a step, seconds of the growing (user 2026-10-27, "the cave generation was still very delayed")
    auto airSpan = [&](int x, int z, int *ya, int *yb) {
        int lo2 = INT_MAX, hi2 = INT_MIN;
        const int nx[5] = {x, x + 1, x - 1, x, x}, nz[5] = {z, z, z, z + 1, z - 1};
        for (int q = 0; q < 5; ++q) {
            const int i = nx[q] + oi0, j = nz[q] + oj0;
            if (i < 0 || j < 0 || i >= bw || j >= bd) continue;
            const size_t c = size_t(j) * bw + i;
            if (colLow[c] == INT_MAX) continue;
            lo2 = std::min(lo2, colLow[c]), hi2 = std::max(hi2, colHigh[c]);
        }
        if (lo2 == INT_MAX) return false;
        *ya = std::max(1, lo2 - base - 1), *yb = std::min(SY - 2, hi2 - base + 1);
        return *ya <= *yb;
    };
    // THE FLOORS SMOOTHED (user 2026-10-28: "Im still getting stuck on the terrain within the caves. just make the player
    // be able to traverse the cave easier and smoother while walking and running on the ground"): the carve's noise roughs
    // the floors as it does the walls -- single-voxel spikes and pits underfoot, ledges the step catches on. Three passes:
    // a floor voxel higher than all eight round it is shaved, one lower than all eight filled (2.5 m of air kept over it),
    // and one standing 2 or more over (under) their mean shaved (filled) -- a voxel a pass, so a ledge becomes a ramp.
    // Plain rock only (never an ore, a plant, the mouth's stones); the walk and the cave's air with it
    {
        auto setAir = [&](int x, int y, int z, bool on) {
            const int i = x + oi0, j = z + oj0, k = y + base;
            if (i < 0 || j < 0 || i >= bw || j >= bd || k < lo || k >= capVox) return;
            const size_t b = airIdx(i, j, k);
            if (on) air[b >> 6] |= uint64_t(1) << (b & 63);
            else air[b >> 6] &= ~(uint64_t(1) << (b & 63));
        };
        auto plainRock = [&](uint8_t m) { return m >= kGraniteA && m <= kGravel; };
        auto floorNear = [&](int x, int y, int z) {   // the floor in column (x, z) within 6 voxels of y: rock with air over it
            for (int d = 0; d <= 6; ++d)
                for (int sgn = 1; sgn >= -1; sgn -= 2) {
                    const int yy = y + sgn * d;
                    if (yy >= 1 && yy < SY - 1 && at(x, yy, z) && isAir(x, yy + 1, z)) return yy;
                    if (d == 0) break;
                }
            return INT_MIN;
        };
        long shaved = 0, filled = 0;
        for (int pass = 0; pass < 3; ++pass) {
            std::vector<std::vector<std::array<int, 4>>> editsZ(static_cast<size_t>(SZ));
            std::atomic<int> nextZ{1};
            std::vector<std::thread> ts;
            const unsigned nt = std::max(2u, std::thread::hardware_concurrency());
            for (unsigned t = 0; t < nt; ++t)
                ts.emplace_back([&] {
                    for (int z; (z = nextZ++) < SZ - 1;)
                        for (int x = 1; x < SX - 1; ++x) {
                            int ya = 0, yb = -1;
                            if (!airSpan(x, z, &ya, &yb)) continue;
                            for (int y = ya; y <= yb; ++y) {
                                if (!at(x, y, z) || !isAir(x, y + 1, z) || !isAir(x, y + 2, z)) continue;
                                int n = 0, over = 0, under = 0, sum = 0;
                                for (int dz = -1; dz <= 1; ++dz)
                                    for (int dx = -1; dx <= 1; ++dx) {
                                        if (!dx && !dz) continue;
                                        const int h = floorNear(x + dx, y, z + dz);
                                        if (h == INT_MIN) continue;
                                        ++n, sum += h, over += h > y, under += h < y;
                                    }
                                if (n < 6) continue;   // (a floor's edge, at a wall: left)
                                const float mean = float(sum) / float(n);
                                if ((under == n || mean <= float(y) - 2.0f) && plainRock(at(x, y, z))) {
                                    editsZ[size_t(z)].push_back({x, y, z, -1});
                                } else if (over == n || mean >= float(y) + 2.0f) {
                                    bool room = true;   // (2.5 m of air left over the filled voxel)
                                    for (int d = 2; d <= 26 && room; ++d) room = isAir(x, y + d, z);
                                    if (room) editsZ[size_t(z)].push_back({x, y, z, 1});
                                }
                            }
                        }
                });
            for (auto &t : ts) t.join();
            for (const auto &row : editsZ)
                for (const auto &e : row) {
                    const int x = e[0], y = e[1], z = e[2];
                    const size_t wi = size_t(x) + size_t(z) * SX;
                    if (e[3] < 0) {
                        if (!at(x, y, z)) continue;
                        at(x, y, z) = 0, o->walk[wi + size_t(y) * SX * SZ] = 0, setAir(x, y, z, true), ++shaved;
                        if (o->colTop[wi] == int16_t(y + 1)) {   // (it was the column's top: the next rock down)
                            int t = y;
                            while (t > 0 && !o->walk[wi + size_t(t - 1) * SX * SZ]) --t;
                            o->colTop[wi] = int16_t(t);
                        }
                    } else {
                        if (at(x, y + 1, z) || !isAir(x, y + 1, z)) continue;
                        at(x, y + 1, z) = kGraniteC, o->walk[wi + size_t(y + 1) * SX * SZ] = 1, setAir(x, y + 1, z, false), ++filled;
                        o->colTop[wi] = int16_t(std::max(int(o->colTop[wi]), y + 2));
                    }
                }
        }
        o->floorShaved = shaved, o->floorFilled = filled;
    }
    lap("floors");
    std::vector<std::array<int, 3>> shroomSpots;
    std::vector<std::array<int, 6>> oreSpots;   // a bare face voxel the ore may come out of: x y z, and the air's way dx dy dz
    // (ON EVERY CORE, a z row a thread at a time -- each voxel reads only the air and recolours only itself; each row's
    //  finds in lists of its own, joined in z order after, so they are what they were. 2026-10-28: the twice-as-deep cave
    //  spent 1.3 s here on one core)
    struct DressRow {
        std::vector<std::array<int, 3>> runs, shrooms, roosts;
        std::vector<std::array<int, 6>> ores;
    };
    std::vector<DressRow> dressZ(static_cast<size_t>(SZ));
    auto dressRow = [&](int z) {
        DressRow &R = dressZ[size_t(z)];
        for (int x = 1; x < SX - 1; ++x) {
            int ya = 0, yb = -1;
            if (!airSpan(x, z, &ya, &yb)) continue;
            for (int y = ya; y <= yb; ++y) {
                const uint8_t m = at(x, y, z);
                if (!m || m >= kSurface0) continue;   // (the hillside's own top is left alone)
                // (the air round it asked FIRST -- a voxel with none is never dressed, and the rock is most of the box:
                //  its frame and light were three seconds of the growing, user 2026-10-27 "still very delayed")
                const bool airUp = isAir(x, y + 1, z), airDown = isAir(x, y - 1, z);
                const bool airSide = isAir(x + 1, y, z) || isAir(x - 1, y, z) || isAir(x, y, z + 1) || isAir(x, y, z - 1);
                if (!airUp && !airDown && !airSide) continue;
                float u, v;
                frame(o->ci0 + x, o->cj0 + z, &u, &v);
                const float yy = float(double(y + base) * kVox - mouthY);
                const float L = light(u, v, yy);
                if (airUp) {   // A FLOOR
                    const float moss = 0.5f + 0.9f * L + 0.3f * (vnoise3(u * 0.8f, 0.0f, v * 0.8f) - 0.5f);
                    const bool mossy = rnd(x, y, z, 1) < moss;
                    if (mossy) {
                        const float s = vnoise3(u * 1.7f, 3.0f, v * 1.7f);
                        at(x, y, z) = s < 0.35f ? kMossDark : s < 0.75f ? kMoss : kMossBright;
                    } else {
                        at(x, y, z) = rnd(x, y, z, 2) < 0.5f ? kSoil : kGravel;
                    }
                    if (u > 2.0f && rnd(x, y, z, 51) < 0.003f && isAir(x, y + 2, z) && isAir(x, y + 3, z))
                        R.runs.push_back({x, y + 1, z});   // (a mouse's run: room over it)
                    // ...THE MUSHROOMS' CLUMPS (user 2026-10-26: "put mushrooms in the caves"): on the damp moss, more of
                    // them in the half-light than in the sun or the dark (a quarter as many since -- "reduce the mushrom
                    // frequency by 50% in caves", then "reduce the mushrooms by another 50%", the same day)
                    if (mossy && rnd(x, y, z, 7) < 0.0004f * (0.4f + std::min(1.0f, 2.0f * L) * (1.2f - L)))
                        R.shrooms.push_back({x, y + 1, z});
                    if (u > 6.0f && rnd(x, y, z, 61) < 0.0015f) R.ores.push_back({x, y, z, 0, 1, 0});
                } else if (airDown) {   // A ROOF
                    at(x, y, z) = (vnoise3(u * 0.7f, yy, v * 0.7f) < 0.5f) ? kGraniteB : kGraniteC;
                    if (u > 6.0f && rnd(x, y, z, 62) < 0.0015f) R.ores.push_back({x, y, z, 0, -1, 0});
                    if (u > 0.35f * hallU && L < 0.6f && rnd(x, y, z, 50) < 0.004f) {   // ...a bat's roost?
                        bool open = true;
                        for (int d = 1; d <= 20 && open; ++d) open = isAir(x, y - d, z);
                        if (open) R.roosts.push_back({x, y, z});
                    }
                } else if (airSide) {   // A WALL: wet and dark low down, moss creeping up it in the light
                    float fl = 0.0f;   // how far over the floor below
                    for (int d = 1; d < 30 && (isAir(x + 1, y - d, z) || isAir(x - 1, y - d, z) || isAir(x, y - d, z + 1) || isAir(x, y - d, z - 1)); ++d)
                        fl = float(d) * 0.1f;
                    if (fl < 0.35f) at(x, y, z) = kGraniteWet;
                    const float creep = (fl < 0.9f ? 0.45f : fl < 2.5f ? 0.18f : 0.04f) + 0.8f * L;
                    if (rnd(x, y, z, 4) < creep * vnoise3(u * 0.5f, yy * 0.5f, v * 0.5f) * 1.6f)
                        at(x, y, z) = rnd(x, y, z, 5) < 0.5f ? kMoss : kMossDark;
                    if (u > 6.0f && fl > 0.3f && rnd(x, y, z, 60) < 0.003f) {   // (an ore's face: the air's side of it)
                        const int ax = isAir(x + 1, y, z) ? 1 : isAir(x - 1, y, z) ? -1 : 0;
                        const int az = ax ? 0 : isAir(x, y, z + 1) ? 1 : -1;
                        R.ores.push_back({x, y, z, ax, 0, az});
                    }
                    // (no glow lichen since 2026-10-26: "remove the green emmisive lights in the cave and replace them
                    //  with emmisve glowberries hanging off the vines")
                }
            }
        }
    };
    {
        std::atomic<int> nextZ{1};
        std::vector<std::thread> ts;
        const unsigned nt = std::max(2u, std::thread::hardware_concurrency());
        for (unsigned t = 0; t < nt; ++t)
            ts.emplace_back([&] {
                for (int z; (z = nextZ++) < SZ - 1;) dressRow(z);
            });
        for (auto &t : ts) t.join();
        for (int z = 1; z < SZ - 1; ++z) {
            DressRow &R = dressZ[size_t(z)];
            o->runs.insert(o->runs.end(), R.runs.begin(), R.runs.end());
            shroomSpots.insert(shroomSpots.end(), R.shrooms.begin(), R.shrooms.end());
            o->roosts.insert(o->roosts.end(), R.roosts.begin(), R.roosts.end());
            oreSpots.insert(oreSpots.end(), R.ores.begin(), R.ores.end());
        }
    }
    lap("dressing");
    // THE PLANT BEING MADE (Out::Flora): put() hands it every voxel it lays, while one is open
    Out::Flora floraNow;
    bool floraOn = false;
    // THE PLANTS' OWN VOXELS (user 2026-10-30: "Im seeing floating stalagtites in the caves"): every plant -- a web, a
    // vine, a blossom's petals -- leaves the cave's model for a swaying model of its own (app_cave), so NOTHING may hang
    // from one: a stalactite (or a vine, or a blossom) laid under a web's lower edge or a petal that spread into the next
    // column stayed in the rock's model with its host gone -- hanging in the air. Marked as they are laid (and the ones
    // already made), and the hangers below take rock only.
    std::vector<uint8_t> plantVox(vol.size(), 0);
    for (const Out::Flora &f : o->flora)
        for (const auto &c : f.cells) plantVox[size_t(c[0]) + size_t(c[2]) * SX + size_t(c[1]) * SX * SZ] = 1;
    auto put = [&](int x, int y, int z, uint8_t m) {
        if (isAir(x, y, z) && at(x, y, z) == 0) {
            at(x, y, z) = m;
            if (floraOn) floraNow.cells.push_back({x, y, z, int(m)}), plantVox[size_t(x) + size_t(z) * SX + size_t(y) * SX * SZ] = 1;
        }
    };
    auto floraBegin = [&](uint8_t kind, int px, int py, int pz) {
        floraNow = Out::Flora{};
        floraNow.kind = kind, floraNow.px = px, floraNow.py = py, floraNow.pz = pz;
        floraOn = true;
    };
    auto floraEnd = [&]() {
        floraOn = false;
        if (!floraNow.cells.empty()) o->flora.push_back(std::move(floraNow));
    };
    // ...A STONE ONE: put, and SOLID to the walk (user 2026-10-27: "by walking into the walls of the cave I got stuck in
    // the walls and only saw black" -- the walk is the rock as it was before the dressing, so the thick stalactites, the
    // ore's lumps and the amethyst were walked into and the eye stood inside them)
    auto putSolid = [&](int x, int y, int z, uint8_t m) {
        if (!isAir(x, y, z) || at(x, y, z) != 0) return;
        put(x, y, z, m);
        o->walk[size_t(x) + size_t(z) * SX + size_t(y) * SX * SZ] = 1;
        int16_t &ct = o->colTop[size_t(x) + size_t(z) * SX];
        ct = int16_t(std::max(int(ct), y + 1));
    };
    // A SPIKE (user 2026-10-27: the stalactites "stringy ... more of a thicker point ... more of a shard", and the
    // amethyst "looks like grass and is stringy. make the shards thicker"): a cone from (x, y, z) along (dx, dy, dz), `len`
    // voxels, R voxels round at its root and narrowing to a point -- into the cave's air only, solid (putSolid)
    auto spike = [&](int x, int y, int z, float dx, float dy, float dz, int len, float R, auto colourAt) {
        for (int t = 0; t < len; ++t) {
            const float w = R * (1.0f - float(t) / float(len));
            const int wi = int(std::ceil(w));
            const int px = x + int(std::lround(dx * float(t))), py = y + int(std::lround(dy * float(t))), pz = z + int(std::lround(dz * float(t)));
            for (int c = -wi; c <= wi; ++c)
                for (int b = -wi; b <= wi; ++b)
                    for (int a = -wi; a <= wi; ++a)
                        if (float(a * a + b * b + c * c) <= w * w + 0.3f)
                            putSolid(px + a, py + b, pz + c, colourAt(t, len, px + a, py + b, pz + c));   // (each voxel its own)
        }
    };
    for (int z = 1; z < SZ - 1; ++z)
        for (int x = 1; x < SX - 1; ++x) {
            int ya = 0, yb = -1;
            if (!airSpan(x, z, &ya, &yb)) continue;
            for (int y = ya; y <= yb; ++y) {
                const uint8_t m = at(x, y, z);
                if (!m) continue;
                if (!isAir(x, y + 1, z) && !isAir(x, y - 1, z)) continue;   // (neither a fern's nor a hanger's: skipped first)
                // (a plant holds nothing up -- above; V2_CAVE_PLANT_HOSTS=1 is a TEST knob: the old way, to A/B the floating count)
                static const bool kPlantHosts = std::getenv("V2_CAVE_PLANT_HOSTS") != nullptr;
                if (!kPlantHosts && plantVox[size_t(x) + size_t(z) * SX + size_t(y) * SX * SZ]) continue;
                float u, v;
                frame(o->ci0 + x, o->cj0 + z, &u, &v);
                const float yy = float(double(y + base) * kVox - mouthY);
                const float L = light(u, v, yy);
                // FERNS on the moss: a stem and its fronds leaning out four ways
                if ((m == kMoss || m == kMossBright) && isAir(x, y + 1, z) && rnd(x, y, z, 10) < 0.018f * (0.3f + L)) {
                    floraBegin(Out::kFloraFern, x, y + 1, z);
                    const int h = 3 + int(rnd(x, y, z, 11) * 5.0f);
                    for (int k = 1; k <= h; ++k) {
                        put(x, y + k, z, kFern);
                        if (k >= 2) {
                            const int r = std::min(3, (h - k) / 2 + 1);
                            for (int q = 1; q <= r; ++q) {
                                const uint8_t c = (k + q) % 2 ? kFernLight : kFern;
                                put(x + q, y + k - (q > 1), z, c), put(x - q, y + k - (q > 1), z, c);
                                put(x, y + k - (q > 1), z + q, c), put(x, y + k - (q > 1), z - q, c);
                            }
                        }
                    }
                    floraEnd();
                    ++o->ferns;
                }
                if (!isAir(x, y - 1, z)) continue;
                // A ROOF'S HANGERS: vines down from it all through the cave -- half of them hung with GLOW BERRIES (user
                // 2026-10-26: "I want glow berries to be hanging off the vines in the caves ... and the vines are hanging
                // off the cieling"; they took the glow worms' place) -- roots through the passage's roof, now and then a
                // pink BLOSSOM ("add a pink lotus flower in the caves like minecraft has": its spore blossom), and a
                // drip of stone
                const float r0 = rnd(x, y, z, 20);
                if ((L > 0.25f && r0 < 0.05f * L) || (u > 0.5f && r0 > 0.40f && r0 < 0.4016f)) {
                    const int n = 6 + int(rnd(x, y, z, 21) * 36.0f);
                    const bool berried = rnd(x, y, z, 25) < 0.55f;
                    floraBegin(Out::kFloraVine, x, y - 1, z);
                    int lit = 0;
                    for (int k = 1; k <= n && isAir(x, y - k - 3, z); ++k) {
                        put(x, y - k, z, kVine);
                        const int sx = (k / 3) % 2 ? 1 : -1;
                        if (k % 3 == 0) put(x + sx, y - k, z + (k % 2), kVineLeaf);
                        // the berries: on the vine's other side, every few voxels down its lower two thirds, now and
                        // then two together
                        if (berried && k > n / 3 && (k + int(x)) % 4 == 1) {
                            put(x - sx, y - k, z, kGlowBerry);
                            if ((k & 4) != 0) put(x - sx, y - k - 1, z, kGlowBerry);
                            ++o->berries, lit = k;
                        }
                    }
                    floraEnd();
                    // (a berried vine's light, among its berries: the bulbs go to the nearest -- publishCaveLights)
                    if (lit > 0)
                        o->lights.push_back({(double(o->ci0 + x) + 0.5) * kVox, double(base + y - lit), (double(o->cj0 + z) + 0.5) * kVox});
                    ++o->vines;
                } else if (u > 3.0f && r0 > 0.60f && r0 < 0.6003f && isAir(x, y - 12, z)) {
                    // THE BLOSSOM: a little rosette of leaves against the rock, eight pink petals fanning out and down
                    // from it, the bud in the middle
                    floraBegin(Out::kFloraBlossom, x, y - 1, z);
                    for (int a = -1; a <= 1; ++a)
                        for (int b = -1; b <= 1; ++b) put(x + a, y - 1, z + b, (a == 0 && b == 0) ? kBlossomBud : kBlossomLeaf);
                    for (int dx = -1; dx <= 1; ++dx)
                        for (int dz = -1; dz <= 1; ++dz) {
                            if (!dx && !dz) continue;
                            for (int k = 1; k <= 3; ++k)
                                put(x + dx * (k + 1), y - 1 - (k >= 2) - (k == 3), z + dz * (k + 1), k == 3 ? kBlossomLight : kBlossomPink);
                        }
                    put(x, y - 2, z, kBlossomBud), put(x, y - 3, z, kBlossomPink);
                    floraEnd();
                    ++o->blossoms;
                } else if (u > 1.0f && r0 > 0.5f && r0 < 0.5012f) {
                    // A STALACTITE: a thick stone point (no roots since 2026-10-27 -- "the stalagtites that are brown
                    // strings hanging off the cave cieling ... make them more of a thicker point ... more of a shard"):
                    // 0.6-2.2 m, 0.3-0.6 m across at the roof, as long as the air under it allows with ROOM FOR YOU under
                    // its tip (user 2026-10-27: "the player cant fit into it" -- it was a metre, the body is 2: 2.6 m now)
                    int room = 0;
                    while (room < 50 && isAir(x, y - room - 1, z)) ++room;
                    const int n = std::min(6 + int(rnd(x, y, z, 24) * 17.0f), room - 26);
                    if (n >= 6) {
                        // ITS SURFACE (user 2026-10-27: "add more texture to the stalagtites"): growth RINGS round it, each
                        // wobbling a voxel or two (vnoise3), a shade darker; drip STREAKS down it, a column at a time, pale
                        // or deep; flecks of mineral; the root darker, the last of the tip wet and pale
                        spike(x, y - 1, z, 0.0f, -1.0f, 0.0f, n, 1.5f + rnd(x, y, z, 23) * 1.6f, [&](int t, int len2, int X, int Y, int Z) {
                            if (t + 2 >= len2) return uint8_t(kStalTanLight);
                            const float streak = rnd(X, 0, Z, 26);
                            if (streak < 0.10f) return uint8_t(kStalTanDeep);
                            if (streak > 0.86f) return uint8_t(kStalTanLight);
                            if (rnd(X, Y, Z, 27) < 0.05f) return uint8_t(kStalTanDeep);
                            const float ring = float(t) + 2.2f * (vnoise3(float(X) * 0.45f, float(Y) * 0.2f, float(Z) * 0.45f) - 0.5f);
                            const bool band = (int(std::floor(ring / 3.0f)) & 1) != 0;
                            if (t * 3 < len2) return uint8_t(band ? kStalTanDeep : kStalTanDark);
                            return uint8_t(band ? kStalTanDark : kStalTan);
                        });
                        o->drips.push_back({x, y - n - 1, z});   // (the water runs down it and off its tip)
                    }
                } else if (u > 2.0f && rnd(x, y, z, 52) < 0.0025f) {
                    bool open = true;
                    for (int d = 1; d <= 15 && open; ++d) open = isAir(x, y - d, z);
                    if (open) o->drips.push_back({x, y - 1, z});
                }
            }
        }
    lap("flora");
    // THE FOREST'S OWN MUSHROOMS (user 2026-10-26: "for the mushroom use the same assets from the pine forest terrain"):
    // plantgen's fly agarics, kings, slippery jacks and honey tufts (`shrooms`, grown by the caller as the forest's), their
    // colours from kShroomPal0 on -- each model's entries to the cave's own, one entry a colour
    std::vector<std::array<uint8_t, 256>> shroomMap;
    std::vector<std::array<uint8_t, 3>> shroomPal;
    if (shrooms)
        for (const VoxModel &m : *shrooms) {
            std::array<uint8_t, 256> mp{};
            for (uint8_t v : m.m) {
                if (!v || mp[v]) continue;
                const auto &c = m.pal[size_t(v) - 1];
                size_t e = 0;
                while (e < shroomPal.size() && !(shroomPal[e][0] == c[0] && shroomPal[e][1] == c[1] && shroomPal[e][2] == c[2])) ++e;
                if (e == shroomPal.size()) {
                    if (shroomPal.size() >= size_t(256 - kShroomPal0)) {   // (full -- every age of every kind since 2026-10-27:
                        int best = INT_MAX;                                //  the nearest colour already in, never a hole)
                        for (size_t q = 0; q < shroomPal.size(); ++q) {
                            const int dr = shroomPal[q][0] - c[0], dg = shroomPal[q][1] - c[1], db = shroomPal[q][2] - c[2];
                            if (dr * dr + dg * dg + db * db < best) best = dr * dr + dg * dg + db * db, e = q;
                        }
                        if (shroomPal.empty()) continue;
                    } else {
                        shroomPal.push_back({c[0], c[1], c[2]});
                    }
                }
                mp[v] = uint8_t(kShroomPal0 + int(e));
            }
            shroomMap.push_back(mp);
        }
    // ONE OF THEM stood on the floor at (x, y, z), a quarter turn by the hash; a glowing one's cap tops (each column's
    // highest voxel in the model's upper half) the ember's. Its top row back.
    // ...AND WHETHER IT FITS THERE (user 2026-10-26: "your also spawning brown mushrooms inside of brown mushrooms"): every
    // voxel of it in the cave's empty air, a voxel clear of anything already put -- a cap through a neighbour's is refused
    auto fits = [&](int x, int y, int z, int mi, uint32_t h) {
        const VoxModel &m = (*shrooms)[size_t(mi)];
        const int turn = int(h & 3u);
        for (int mz = 0; mz < m.sz; ++mz)
            for (int my = 0; my < m.sy; ++my)
                for (int mx = 0; mx < m.sx; ++mx) {
                    if (!m.at(mx, my, mz)) continue;
                    const int a = mx - m.sx / 2, b = my - m.sy / 2;
                    const int dx = turn == 0 ? a : turn == 1 ? -b : turn == 2 ? -a : b;
                    const int dz = turn == 0 ? b : turn == 1 ? a : turn == 2 ? -b : -a;
                    const int X = x + dx, Y = y + mz, Z = z + dz;
                    if (!isAir(X, Y, Z) || at(X, Y, Z) != 0) return false;
                    for (int q = 0; q < 4; ++q) {   // (a voxel clear round it, across -- the floor under it may touch)
                        const int nx = X + (q == 0) - (q == 1), nz = Z + (q == 2) - (q == 3);
                        if (isAir(nx, Y, nz) && at(nx, Y, nz) != 0) return false;
                    }
                }
        return true;
    };
    auto stamp = [&](int x, int y, int z, int mi, bool glow, uint32_t h) {
        const VoxModel &m = (*shrooms)[size_t(mi)];
        const std::array<uint8_t, 256> &mp = shroomMap[size_t(mi)];
        const int turn = int(h & 3u);
        std::vector<std::array<int, 3>> cells;   // (where it went: its hitbox, below)
        for (int mz = 0; mz < m.sz; ++mz)
            for (int my = 0; my < m.sy; ++my)
                for (int mx = 0; mx < m.sx; ++mx) {
                    const uint8_t v = m.at(mx, my, mz);
                    if (!v || !mp[v]) continue;
                    const int a = mx - m.sx / 2, b = my - m.sy / 2;
                    const int dx = turn == 0 ? a : turn == 1 ? -b : turn == 2 ? -a : b;
                    const int dz = turn == 0 ? b : turn == 1 ? a : turn == 2 ? -b : -a;
                    const bool capTop = glow && mz * 2 >= m.sz && !m.at(mx, my, mz + 1);
                    put(x + dx, y + mz, z + dz, capTop ? uint8_t(kGlowCap) : mp[v]);
                    cells.push_back({x + dx, mz, z + dz});
                }
        if (!cells.empty()) {
            Out::Shroom sh;
            int x0 = 1 << 30, z0 = 1 << 30, x1 = -(1 << 30), z1 = -(1 << 30);
            for (const auto &c : cells) x0 = std::min(x0, c[0]), x1 = std::max(x1, c[0]), z0 = std::min(z0, c[2]), z1 = std::max(z1, c[2]);
            sh.x0 = x0, sh.z0 = z0, sh.w = x1 - x0 + 1, sh.d = z1 - z0 + 1, sh.y0 = y;
            sh.top.assign(size_t(sh.w) * size_t(sh.d), 0);
            for (const auto &c : cells) {
                int16_t &t = sh.top[size_t(c[0] - x0) + size_t(c[2] - z0) * size_t(sh.w)];
                t = int16_t(std::max(int(t), c[1] + 1));
                sh.h = std::max(sh.h, c[1] + 1);
            }
            sh.vol.assign(size_t(sh.w) * size_t(sh.d) * size_t(sh.h), 0);
            for (const auto &c : cells)
                sh.vol[size_t(c[0] - x0) + size_t(c[2] - z0) * size_t(sh.w) + size_t(c[1]) * size_t(sh.w) * size_t(sh.d)] = 1;
            o->shrooms.push_back(std::move(sh));
        }
        return y + m.sz;
    };
    // A CLUSTER: n mushrooms within `spread` voxels of a spot, each down to the floor there -- a stem and a cap
    auto clump = [&](const std::array<int, 3> &c, int n, int spread, bool glow, uint32_t salt) {
        int capY = c[1];
        for (int q = 0; q < n; ++q) {
            const int x = c[0] + int((rnd(c[0], q, c[2], salt + 2) - 0.5f) * float(2 * spread));
            const int z = c[2] + int((rnd(c[0], q, c[2], salt + 3) - 0.5f) * float(2 * spread));
            int y = c[1] + 3;   // down to the floor here
            // (down through ANY air -- a vine's tip, a fern or a web put there before is no floor: user 2026-10-29, "I
            //  found a floating mushroom" -- it stopped on the first voxel already put, and a hanging glow-berry vine's
            //  lowest voxel, once the plants left the rock for their own swaying pieces, held it up in mid-air)
            while (y > 1 && isAir(x, y - 1, z)) --y;
            if (!isAir(x, y, z) || y < c[1] - 6) continue;
            if (isAir(x, y - 1, z)) continue;   // (ROCK under its foot -- the carve's own: not air -- nothing else)
            if (!shroomMap.empty()) {   // the forest's -- where one fits (fits), else none
                const int mi = std::min(int(shroomMap.size()) - 1, int(rnd(x, q, z, salt + 7) * float(shroomMap.size())));
                const uint32_t h = uint32_t(rnd(x, q, z, salt + 8) * 4096.0f);
                if (!fits(x, y, z, mi, h)) continue;
                floraBegin(Out::kFloraShroom, x, y, z);
                capY = std::max(capY, stamp(x, y, z, mi, glow, h));
                floraEnd();
                if (!glow) ++o->mushrooms;
                continue;
            }
            const float sz = rnd(x, q, z, salt + 4);
            const int h = 2 + int(sz * (glow ? 5.0f : 4.0f)), r = h > 4 ? 2 : 1;
            for (int k = 0; k < h; ++k) put(x, y + k, z, glow ? kStem : kShroomStem);
            // THE CAP: a glowing one's the ember's; else a brown, a tan, or now and then a red one spotted white
            const float kind = rnd(x, q, z, salt + 5);
            const uint8_t cap = glow ? kGlowCap : kind < 0.45f ? kShroomBrown : kind < 0.85f ? kShroomTan : kShroomRed;
            for (int a = -r; a <= r; ++a)
                for (int b = -r; b <= r; ++b)
                    if (a * a + b * b <= r * r + (r > 1)) {
                        const bool spot = cap == kShroomRed && ((a + b) & 1) && rnd(x + a, y + h, z + b, salt + 6) < 0.6f;
                        put(x + a, y + h, z + b, spot ? kShroomSpot : cap);
                    }
            put(x, y + h + 1, z, cap);
            capY = std::max(capY, y + h + 1);
            if (!glow) ++o->mushrooms;
        }
        return capY;
    };
    // (NO GLOW MUSHROOMS since 2026-10-27 -- user: "YOUR STILL SPAWNING brown mushrooms with emmisve lights on top. remove
    //  them from the caves": the forest's models with their cap tops the ember's, clusters of them in the dark with a
    //  light over each. The cave's light is its glow berries alone now; clump's `glow` stays for a later use)
    // THE MUSHROOMS, clumps of three to nine over the moss
    for (const auto &p : shroomSpots) clump(p, 3 + int(rnd(p[0], p[1], p[2], 40) * 7.0f), 5, false, 41);
    lap("mushrooms");
    // THE ORE AND THE AMETHYST (user 2026-10-27: "put iron and coal into the caves. make it somewhat obvious that the ore
    // is there, and not hidden away. make them into chards. also can you put amethyst in the caves? shards"): coal and iron
    // a seam through the wall with lumps proud of it (shards first, then "more natural instead of shards"), amethyst a
    // geode's lining with crystals out into the air -- seen from across a passage, not only up close. Coal anywhere, iron
    // more the deeper you go, amethyst geodes in the deep half only. Never two within 2.5 m
    {
        std::sort(oreSpots.begin(), oreSpots.end(), [&](const auto &a, const auto &b) { return rnd(a[0], a[1], a[2], 70) < rnd(b[0], b[1], b[2], 70); });
        auto rock = [&](uint8_t m) {   // (the stone and the floor's cover a deposit may take over -- never a plant)
            return (m >= kGraniteA && m <= kGravel) || m == kMossDark || m == kMoss || m == kMossBright;
        };
        std::vector<std::array<int, 3>> placed;
        for (const auto &sp : oreSpots) {
            const int x = sp[0], y = sp[1], z = sp[2];
            bool crowded = false;
            for (const auto &q : placed)
                if ((x - q[0]) * (x - q[0]) + (y - q[1]) * (y - q[1]) + (z - q[2]) * (z - q[2]) < 25 * 25) { crowded = true; break; }
            if (crowded) continue;
            const float downM = -float(double(y + base) * kVox - mouthY);           // metres under the mouth
            const float depth = std::clamp(downM / 30.0f, 0.0f, 1.0f);   // 0 at the mouth, 1 at 30 m down
            // 0 coal, 1 iron, 2 amethyst: past 9 m down 30% are geodes; the rest iron 20% at the mouth to 60% at 30 m
            // ...3 GOLD past 30 m down, a third of the spots there (user 2026-10-27: "put gold ore deeper down" -> "make the gold DEEPER")
            // ...4 DIAMONDS past 55 m down, a third of the spots there (2026-10-28: the deepest -- the caves go to ~90 m now)
            const int kind = (downM > 55.0f && rnd(x, y, z, 94) < 0.33f) ? 4
                             : (downM > 30.0f && rnd(x, y, z, 93) < 0.35f) ? 3
                             : (depth > 0.3f && rnd(x, y, z, 71) < 0.30f) ? 2 : rnd(x, y, z, 82) < 0.2f + 0.4f * depth ? 1 : 0;
            const long have = kind == 0 ? o->coal : kind == 1 ? o->iron : kind == 2 ? o->amethyst : kind == 3 ? o->gold : o->diamonds;
            if (have >= (kind == 0 ? 70 : kind == 1 ? 50 : kind == 2 ? 30 : kind == 3 ? 25 : 20)) continue;
            placed.push_back({x, y, z});
            o->deposits.push_back({x, y, z, kind, sp[3], sp[4], sp[5]});
            if (kind != 2) {
                // (GOLD as a vein too: thinner than iron's, in a halo of milky QUARTZ -- gold's own rock in granite -- with
                //  small nuggets proud of the face)
                const bool gold = kind == 3;
                // COAL AND IRON AS THE ROCK HOLDS THEM (user 2026-10-27: "can you make the iron and coal look more natural
                // instead of shards"): a SEAM through the wall -- coal a near-level bed, iron a vein at any slant --
                // wavering a couple of voxels either way and thinning to its ends; iron stains the rock round it; and a
                // few rounded LUMPS of it standing a hand proud of the face where the seam comes out, so it still reads
                // from across a passage
                const bool coal = kind == 0;
                // (DIAMOND ORE IN CHUNKS as the coal and the iron are -- user 2026-10-28: "make the diamonds look like chunks
                //  like the coal and iron ore": a vein broken into nodules of the gem, glowing ones among them, in a thin
                //  halo of dark kimberlite as the gold's is of quartz)
                const bool dia = kind == 4;
                float nx = rnd(x, y, z, 83) - 0.5f, ny = rnd(x, y, z, 84) - 0.5f, nz = rnd(x, y, z, 85) - 0.5f;
                if (coal) nx *= 0.6f, ny = 1.0f, nz *= 0.6f;   // (a bed: tilted a little)
                const float nl = std::max(1e-3f, std::sqrt(nx * nx + ny * ny + nz * nz));
                nx /= nl, ny /= nl, nz /= nl;
                const int R = coal ? 12 + int(rnd(x, y, z, 86) * 9.0f) : gold ? 7 + int(rnd(x, y, z, 86) * 6.0f)
                            : dia ? 8 + int(rnd(x, y, z, 86) * 6.0f) : 8 + int(rnd(x, y, z, 86) * 7.0f);
                const float th = coal ? 1.4f + rnd(x, y, z, 87) * 1.4f : gold ? 0.6f + rnd(x, y, z, 87) * 0.7f
                               : dia ? 0.8f + rnd(x, y, z, 87) * 0.8f : 0.9f + rnd(x, y, z, 87) * 1.0f;
                std::vector<std::array<int, 3>> face;   // (the seam's voxels with air beside them: where a lump can sit)
                for (int c = -R; c <= R; ++c)
                    for (int b = -R; b <= R; ++b)
                        for (int a = -R; a <= R; ++a) {
                            const int r2 = a * a + b * b + c * c;
                            if (r2 > R * R) continue;
                            const int X = x + a, Y = y + b, Z = z + c;
                            if (X < 1 || Y < 1 || Z < 1 || X >= SX - 1 || Y >= SY - 1 || Z >= SZ - 1 || isAir(X, Y, Z) || !rock(at(X, Y, Z)))
                                continue;
                            const float off = std::abs(float(a) * nx + float(b) * ny + float(c) * nz +
                                                       4.4f * (vnoise3(float(X) * 0.17f, float(Y) * 0.17f, float(Z) * 0.17f) - 0.5f));
                            const float thr = th * (0.35f + 0.65f * std::sqrt(1.0f - float(r2) / float(R * R)));
                            const float q = rnd(X, Y, Z, 73);
                            // ...IN SEPARATE CHUNKS ALONG IT, not one solid piece (user 2026-10-27: "CAN YOU HAVE THE coal as
                            // seperated chunks, not one solid peice. same thing for the iron ... and gold"): a third noise
                            // breaks the seam into nodules -- each a little fatter than the seam was -- with the plain rock
                            // between them
                            const bool node = vnoise3(float(X) * 0.3f + 11.3f, float(Y) * 0.3f, float(Z) * 0.3f - 7.1f) > 0.52f;
                            if (off < thr * 1.6f && node) {
                                at(X, Y, Z) = coal ? (q < 0.85f ? kCoal : kCoalShine)
                                            : gold ? (q < 0.55f ? kGold : q < 0.8f ? kGoldDark : kGoldShine)
                                            : dia  ? (q < 0.5f ? kDiamond : q < 0.8f ? kDiamondLight : kDiamondTip)
                                                   : (q < 0.5f ? kIronRust : q < 0.8f ? kIronOrange : kIronDark);
                                if (isAir(X + 1, Y, Z) || isAir(X - 1, Y, Z) || isAir(X, Y + 1, Z) || isAir(X, Y - 1, Z) ||
                                    isAir(X, Y, Z + 1) || isAir(X, Y, Z - 1))
                                    face.push_back({X, Y, Z});
                            } else if (gold && off < thr + 1.8f && q < 0.7f) {
                                at(X, Y, Z) = kQuartz;     // (the quartz the gold runs in)
                            } else if (dia && off < thr + 1.6f && q < 0.75f) {
                                at(X, Y, Z) = kDiamondDark;   // (the kimberlite the diamonds come up in)
                            } else if (!coal && !gold && off < thr + 1.6f && q < 0.45f) {
                                at(X, Y, Z) = kIronDark;   // (the rust bleeding into the rock beside the vein)
                            }
                        }
                // ...STANDING OUT OF THE ROCK (user 2026-10-28: "make all the ores pop out of the stone walls more instead
                // of being flush with it to make it more obvious to see"): every ore voxel of the seam's face grows a voxel
                // or two out into the passage -- out of a wall or down from a roof, never up off a floor (the walk: a floor
                // stays flush, nothing to trip on)
                auto oreOut = [&](uint8_t v) { return v == kQuartz || v == kDiamondDark ? false : (v >= kCoal && v <= kIronDark) ||
                                                                                                  (v >= kGold && v <= kGoldDark) ||
                                                                                                  (v >= kDiamond && v <= kDiamondTip); };
                // (DIAMONDS out of the FLOOR too, and further -- user 2026-10-28: "the diamonds still dont look like chunks
                //  popping out of the ground": they are rare, a handful a cave, so their chunks stand up off the floor as
                //  well, two or three voxels proud)
                static const int kOutDir[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, 1, 0}};
                for (const auto &f : face) {
                    const uint8_t v = at(f[0], f[1], f[2]);
                    if (!oreOut(v)) continue;
                    for (int di = 0; di < (dia ? 6 : 5); ++di) {
                        const int *d = kOutDir[di];
                        const int X = f[0] + d[0], Y = f[1] + d[1], Z = f[2] + d[2];
                        if (!isAir(X, Y, Z) || at(X, Y, Z) != 0 || rnd(X, Y, Z, 96) > 0.8f) continue;
                        putSolid(X, Y, Z, v);
                        const int more = dia ? 1 + int(rnd(X, Y, Z, 97) * 2.0f) : (rnd(X, Y, Z, 97) < 0.4f ? 1 : 0);
                        for (int m = 1; m <= more && isAir(X + d[0] * m, Y + d[1] * m, Z + d[2] * m); ++m)
                            putSolid(X + d[0] * m, Y + d[1] * m, Z + d[2] * m, v);
                    }
                }
                // THE LUMPS: round, 2-4 voxels, on the seam's own face -- more of them, bigger (the same ask) -- never on a
                // floor (a face with air only over it)
                const int lumps = face.empty() ? 0 : (dia ? 8 : 6) + int(rnd(x, y, z, 88) * 5.0f);
                for (int k = 0; k < lumps; ++k) {
                    const auto &f = face[size_t(rnd(x, k, z, 89) * float(face.size())) % face.size()];
                    if (!dia && !isAir(f[0] + 1, f[1], f[2]) && !isAir(f[0] - 1, f[1], f[2]) && !isAir(f[0], f[1], f[2] + 1) &&
                        !isAir(f[0], f[1], f[2] - 1) && !isAir(f[0], f[1] - 1, f[2]))
                        continue;   // (a floor's: never for the common ores -- the walk)
                    const int lr = gold ? 1 + int(rnd(x, k, z, 90) * 3.0f) : dia ? 2 + int(rnd(x, k, z, 90) * 2.0f)
                                        : 2 + int(rnd(x, k, z, 90) * 3.0f);   // (nuggets smaller; diamond chunks 2-3)
                    for (int c = -lr; c <= lr; ++c)
                        for (int b = -lr; b <= lr; ++b)
                            for (int a = -lr; a <= lr; ++a)
                                if (a * a + b * b + c * c <= lr * lr - (rnd(f[0] + a, f[1] + b, f[2] + c, 91) < 0.3f)) {
                                    const float q = rnd(f[0] + a, f[1] + b, f[2] + c, 92);
                                    putSolid(f[0] + a, f[1] + b, f[2] + c,
                                             coal ? (q < 0.75f ? kCoal : kCoalShine)
                                             : gold ? (q < 0.5f ? kGold : q < 0.8f ? kGoldShine : kGoldDark)
                                             : dia  ? (q < 0.45f ? kDiamond : q < 0.75f ? kDiamondLight : kDiamondTip)
                                                    : (q < 0.55f ? kIronRust : q < 0.85f ? kIronOrange : kIronDark));
                                }
                }
                ++(coal ? o->coal : gold ? o->gold : dia ? o->diamonds : o->iron);
                continue;
            }
            // THE AMETHYST'S GEODE: the face's rock within 4-7 voxels its lining -- big enough to read from across a
            // passage in the berries' warm light, which turns every grey the same amber (A DIAMOND'S the same, in cyan)
            const bool dia = kind == 4;
            const uint8_t gDark = dia ? kDiamondDark : kAmethystDark, gMid = dia ? kDiamond : kAmethyst;
            const uint8_t gLight = dia ? kDiamondLight : kAmethystLight, gTip = dia ? kDiamondTip : kAmethystTip;
            const int pr = 4 + int(rnd(x, y, z, 72) * 4.0f);
            for (int c = -pr; c <= pr; ++c)
                for (int b = -pr; b <= pr; ++b)
                    for (int a = -pr; a <= pr; ++a) {
                        if (a * a + b * b + c * c > pr * pr) continue;
                        const int X = x + a, Y = y + b, Z = z + c;
                        if (X < 0 || Y < 0 || Z < 0 || X >= SX || Y >= SY || Z >= SZ || isAir(X, Y, Z) || !rock(at(X, Y, Z))) continue;
                        at(X, Y, Z) = rnd(X, Y, Z, 73) < 0.6f ? gDark : gMid;
                    }
            // THE CRYSTALS out of it, leaning off the face's way
            // (a quarter of the first count: "decrase the amethyst shards by 50%", then "DECREASE THE amthsyst crystals by
            //  another 50%" -- 2026-10-27)
            const int n = 2 + int(rnd(x, y, z, 74) * 4.0f);
            floraBegin(Out::kFloraCrystal, x, y, z);   // (the geode's crystals one piece: drawn as glass -- Out::Flora)
            for (int k = 0; k < n; ++k) {
                const float j1 = rnd(x, k, z, 75) - 0.5f, j2 = rnd(x, k, z, 76) - 0.5f, j3 = rnd(x, k, z, 77) - 0.5f;
                float dx = float(sp[3]) + j1 * 1.1f, dy = float(sp[4]) + j2 * 1.1f, dz = float(sp[5]) + j3 * 1.1f;
                const float L = std::sqrt(dx * dx + dy * dy + dz * dz);
                dx /= L, dy /= L, dz /= L;
                // (its root somewhere in the patch, across the face)
                const int bx = x + int((rnd(x, k, z, 78) - 0.5f) * float(2 * pr)) * (sp[3] == 0);
                const int by = y + int((rnd(x, k, z, 79) - 0.5f) * float(2 * pr)) * (sp[4] == 0);
                const int bz = z + int((rnd(x, k, z, 80) - 0.5f) * float(2 * pr)) * (sp[5] == 0);
                // (a fat point, not a blade -- "the amethyst looks like grass and is stringy. make the shards thicker":
                //  0.25-0.45 m across at its root; from the face's first air along its lean)
                const int len = 6 + int(rnd(x, k, z, 81) * 11.0f);
                int sx2 = bx, sy2 = by, sz2 = bz;
                for (int s = 0; s < 6 && !isAir(sx2, sy2, sz2); ++s)
                    sx2 += int(std::lround(dx)), sy2 += int(std::lround(dy)), sz2 += int(std::lround(dz));
                if (!isAir(sx2, sy2, sz2)) continue;
                spike(sx2, sy2, sz2, dx, dy, dz, len, 1.3f + rnd(x, k, z, 82) * 1.0f, [&](int t, int len2, int, int, int) {
                    return uint8_t(t + 2 >= len2 ? gTip : t * 3 < len2 ? gDark : t * 3 < 2 * len2 ? gMid : gLight);
                });
            }
            floraEnd();
            ++(dia ? o->diamonds : o->amethyst);
        }
    }
    lap("ore");
    // SPIDER WEBS (user 2026-10-27: "add spider webs to the caves" -> "same ones on the trees"): the trees' orb (`web`,
    // orbWebModel), standing out from a wall as it stands out from the bark -- its x 0 edge on the rock, its plane across
    // the face and up -- where every voxel of it is the cave's free air, never two within 4 m, in from the mouth's light
    if (web && web->sx > 0) {
        std::sort(oreSpots.begin(), oreSpots.end(), [&](const auto &a, const auto &b) { return rnd(a[0], a[1], a[2], 90) < rnd(b[0], b[1], b[2], 90); });
        std::vector<std::array<int, 3>> hung;
        const int R = web->sz / 2;
        for (const auto &sp : oreSpots) {
            if (o->webs >= 11) break;   // (21 hung under the first cap of 24 -- "reduce the spider webs in half", 2026-10-27)
            if (sp[4] != 0) continue;   // (a wall's: its air sideways)
            const int x = sp[0], y = sp[1], z = sp[2], ax = sp[3], az = sp[5];
            float u, v;
            frame(o->ci0 + x, o->cj0 + z, &u, &v);
            if (u < 10.0f) continue;
            bool crowded = false;
            for (const auto &q : hung)
                if ((x - q[0]) * (x - q[0]) + (y - q[1]) * (y - q[1]) + (z - q[2]) * (z - q[2]) < 40 * 40) { crowded = true; break; }
            if (crowded) continue;
            // (its voxel (wu, wv): wu out from the rock along the air's way, wv up from the spot less R -- not wx/wz, which
            //  are build()'s own: the mouth's world metres)
            auto webCell = [&](int wu, int wv, int *X, int *Y, int *Z) { *X = x + ax * (wu + 1), *Y = y + wv - R, *Z = z + az * (wu + 1); };
            bool clear = true;
            for (int wv = 0; wv < web->sz && clear; ++wv)
                for (int wu = 0; wu < web->sx && clear; ++wu) {
                    if (!web->at(wu, 0, wv)) continue;
                    int X, Y, Z;
                    webCell(wu, wv, &X, &Y, &Z);
                    clear = isAir(X, Y, Z) && at(X, Y, Z) == 0;
                }
            if (!clear) continue;
            hung.push_back({x, y, z});
            floraBegin(Out::kFloraWeb, x + ax, y, z + az);
            for (int wv = 0; wv < web->sz; ++wv)
                for (int wu = 0; wu < web->sx; ++wu)
                    if (web->at(wu, 0, wv)) {
                        int X, Y, Z;
                        webCell(wu, wv, &X, &Y, &Z);
                        put(X, Y, Z, kWebSilk);
                    }
            floraEnd();
            ++o->webs;
        }
    }
    // THE PLANTS OUT OF THE MODEL: each is drawn as its own swaying piece (Out::flora)
    for (const Out::Flora &f : o->flora)
        for (const auto &c : f.cells) at(c[0], c[1], c[2]) = 0;
    // ...AND NOTHING LEFT HANGING BY THEM (see plantVox): a stalactite's voxel with the cave's air over it, now the plants
    // are out, is one hanging from nothing -- said, so a regression shows in the log (user 2026-10-30: floating stalactites)
    // A STALACTITE is a connected piece of its four tans; it hangs when one of its voxels touches (a face) any other solid
    // voxel of the model -- the rock. A piece touching none is floating.
    {
        auto stal = [&](uint8_t m) { return m == kStalTan || m == kStalTanDark || m == kStalTanLight || m == kStalTanDeep; };
        std::vector<uint8_t> seen(vol.size(), 0);
        long pieces = 0, floatPieces = 0, floatVox = 0;
        int shown = 0;
        std::vector<size_t> stack, piece;
        for (size_t i0 = 0; i0 < vol.size(); ++i0) {
            if (seen[i0] || !stal(vol[i0])) continue;
            ++pieces;
            bool held = false;
            long n = 0;
            int ex = 0, ey = 0, ez = 0;
            stack.assign(1, i0);
            piece.clear();
            seen[i0] = 1;
            while (!stack.empty()) {
                const size_t i = stack.back();
                stack.pop_back();
                piece.push_back(i);
                ++n;
                const int x = int(i % size_t(SX)), z = int((i / size_t(SX)) % size_t(SZ)), y = int(i / (size_t(SX) * size_t(SZ)));
                ex = x, ey = y, ez = z;
                const int nb[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
                for (const auto &d : nb) {
                    const int X = x + d[0], Y = y + d[1], Z = z + d[2];
                    if (X < 0 || Y < 0 || Z < 0 || X >= SX || Y >= SY || Z >= SZ) { held = true; continue; }   // (the model's edge: the ground)
                    const size_t j = size_t(X) + size_t(Z) * SX + size_t(Y) * SX * SZ;
                    const uint8_t mj = vol[j];
                    if (!mj) {
                        if (!isAir(X, Y, Z)) held = true;   // (not the cave's air: the hill's own ground)
                        continue;
                    }
                    if (!stal(mj)) { held = true; continue; }
                    if (!seen[j]) seen[j] = 1, stack.push_back(j);
                }
            }
            if (!held) {
                ++floatPieces, floatVox += n;
                if (shown++ < 4)
                    std::printf("cave: a floating stalactite, %ld voxels, at model (%d %d %d) -- world (%.1f, %.1f, %.1f) m\n", n, ex, ey, ez,
                                (double(o->ci0 + ex) + 0.5) * kVox, double(ey + base) * kVox, (double(o->cj0 + ez) + 0.5) * kVox);
                // ...AND TAKEN OUT: NOTHING FLOATS (the world's rule) -- whatever still hangs from nothing goes
                for (const size_t i : piece) vol[i] = 0, o->walk[i] = 0;   // (and not walked into: putSolid made them solid)
            }
        }
        std::printf("cave: %ld stalactites, %ld floating taken out (%ld voxels)\n", pieces, floatPieces, floatVox), std::fflush(stdout);
        // ...AND THE WATER DRIPS OFF THEIR TIPS ONLY (user 2026-10-31: "have water drip off the stalagtites tip"): a drip
        // point is kept when the voxel over it is a stalactite's (its tip) -- the bare-ceiling points, and the tips of the
        // pieces just taken out, are dropped, so every drop forms on a point and falls from it
        size_t kept = 0;
        for (const auto &q : o->drips) {
            const int x = q[0], y = q[1] + 1, z = q[2];
            if (x < 0 || z < 0 || y < 0 || x >= SX || z >= SZ || y >= SY) continue;
            if (stal(vol[size_t(x) + size_t(z) * SX + size_t(y) * SX * SZ])) o->drips[kept++] = q;
        }
        o->drips.resize(kept);
        std::printf("cave: %zu drip points, every one a stalactite's tip\n", kept), std::fflush(stdout);
    }
    // THE MODEL in MagicaVoxel's order (x, y = world z, z = height) -- which, laid out x + y*sx + z*sx*sy with sy = SZ,
    // is the very same bytes: moved, not copied
    o->model.sx = SX, o->model.sy = SZ, o->model.sz = SY;
    o->model.m = std::move(vol);
    fillPalette(&o->model, surface);
    // A CANYON'S CAVE (user 2026-10-31: "create canyon style caves to put in the canyons biome. same style but just change
    // the color of the inner cave to match the canyon terrain"): its mouth in the Grand Canyon (place.h inCanyon -- a
    // canyon map, or the canyon's square in a bigger one) -- the same cave, its rock the canyon's: the granite's three
    // shades the walls' orange, burnt orange and maroon (TraceGround's canyonStrata), the wet rock a dark red, the quartz
    // the Coconino's pale cream sandstone, the soil and gravel red, the stalactites a redder tan
    if (inCanyon(wx, wz)) {
        static const uint8_t kCanyonRock[][4] = {
            {kGraniteA, 200, 120, 62}, {kGraniteB, 172, 92, 48}, {kGraniteC, 128, 58, 38}, {kGraniteWet, 92, 44, 30},
            {kQuartz, 226, 196, 150}, {kSoil, 120, 72, 44}, {kGravel, 150, 104, 72},
            {kStalTan, 206, 150, 104}, {kStalTanDark, 158, 100, 66}, {kStalTanLight, 230, 186, 140}, {kStalTanDeep, 120, 72, 48}};
        for (const auto &e : kCanyonRock) o->model.pal[size_t(e[0]) - 1] = {e[1], e[2], e[3], 255};
        std::printf("cave: in the Grand Canyon -- its rock in the canyon's colours\n"), std::fflush(stdout);
    }
    if (web && web->sx > 0) o->model.pal[size_t(kWebSilk) - 1] = web->pal[0];   // (the orb's own silk, exactly)
    for (size_t e = 0; e < shroomPal.size(); ++e)
        o->model.pal[size_t(kShroomPal0 - 1) + e] = {shroomPal[e][0], shroomPal[e][1], shroomPal[e][2], 255};
    lap("the rest");
    return true;
}

}   // namespace cave
}   // namespace v2
