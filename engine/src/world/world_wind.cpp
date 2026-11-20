// ---------------------------------------------------------------------------
// world_wind.cpp -- NVIDIA Flow driving the wind round the player. See
// world_wind.h for what and why; the recipe is Flow's own StandaloneTest.cpp
// (source/nvfloweditor), proved first in a standalone probe on 2026-10-05.
// ---------------------------------------------------------------------------
#include "world/world_wind.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include "core/noise.h"

#if V2_HAS_FLOW
#include "NvFlowLoader.h"
#define PNANOVDB_C
#include "nanovdb/PNanoVDB.h"
#endif

namespace v2 {

namespace {

// THE BOX: 64 x 32 x 64 cells of 1 m, from 8 m under the centre to 24 m over it
constexpr int kNX = 64, kNY = 32, kNZ = 64;
constexpr float kCell = 1.0f;
constexpr float kBelow = 8.0f;
constexpr float kStepsPerSecond = 30.0f;
// THE PREVAILING WIND: a steady trade-wind breeze, ~5 m/s gusting to ~8, its
// direction wandering +-20 degrees about kBaseDir (radians in the x-z plane,
// the way the air MOVES: cos -> x, sin -> z)
constexpr float kBaseSpeed = 5.0f;
constexpr float kBaseDir = 3.93f;
// THE GROUND: 16 x 16 boxes of 4 m, the box's footprint, each from its column's
// height down 30 m
constexpr int kGroundN = 24;
constexpr float kGroundCell = 4.0f;
constexpr int kPuffs = 4;
constexpr float kHalo = 1.5f;   // the simulated box, as a multiple of the sampled one
// V2_WIND_HZ / V2_WIND_HALO override the step rate and the halo, for the 1% lows
// A/B (2026-10-08): Flow runs on a Vulkan device of its own, and every step it
// submits takes GPU time slices from whichever D3D12 pass is running -- with the
// wind off the slowest 1% lost +2.2 ms of trace and +0.8 of reconstruction.
float windHz() {
    static const float h = std::getenv("V2_WIND_HZ") ? float(std::atof(std::getenv("V2_WIND_HZ"))) : kStepsPerSecond;
    return h > 0.5f ? h : kStepsPerSecond;
}
float windHalo() {
    static const float h = std::getenv("V2_WIND_HALO") ? float(std::atof(std::getenv("V2_WIND_HALO"))) : kHalo;
    return h >= 1.0f ? h : kHalo;
}

struct Field {
    std::vector<float> v;   // kNX * kNY * kNZ * 3
    float ox = 0, oy = 0, oz = 0;   // world position of cell (0,0,0)'s corner
    bool ok = false;
    uint64_t step = 0;
};

struct State {
    std::atomic<bool> run{false};
    std::thread worker;
    WindField::HeightFn ground;
    std::atomic<float> cx{0.f}, cy{0.f}, cz{0.f};
    std::atomic<bool> haveCentre{false};
    std::atomic<float> prevX{0.f}, prevZ{0.f};   // the prevailing wind now
    mutable std::mutex mu;
    std::shared_ptr<const Field> front;           // what sample() reads -- the pointer under mu, the field never changes
    std::atomic<double> stepMs{0.0};
    std::atomic<uint64_t> steps{0};
    std::atomic<uint64_t> nanoBytes{0};
    // THE FIRE (WindField::addExplosion / setBurner / fireCells)
    std::mutex fireMu;
    std::vector<Vec3> fireAdd;                                  // bursts asked for, not yet taken (under fireMu)
    std::atomic<bool> burnerOn{false};
    std::atomic<float> burnerThrottle{0.f};
    std::shared_ptr<const WindField::FireCells> fireFront;     // under mu
};

State &st() {
    static State s;
    return s;
}

// a smooth 1-D value noise, -1..1, for the gusts and the wander
float noise1(float t, uint32_t salt) {
    const float i = std::floor(t), f = t - i;
    const float a = hashUnit(uint32_t(int(i)) ^ salt, 0x51A7u) * 2.f - 1.f;
    const float b = hashUnit(uint32_t(int(i) + 1) ^ salt, 0x51A7u) * 2.f - 1.f;
    const float u = f * f * (3.f - 2.f * f);
    return a + (b - a) * u;
}

#if V2_HAS_FLOW
void flowLog(NvFlowLogLevel level, const char *format, ...) {
    if (level != eNvFlowLogLevel_error) return;
    char buf[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buf, sizeof buf, format, args);
    va_end(args);
    std::printf("wind: Flow error: %s\n", buf);
    std::fflush(stdout);
}
void flowLoaderError(const char *str, void *) {
    std::printf("wind: Flow did not load -- %s\n", str);
    std::fflush(stdout);
}

void fillField(const uint8_t *data, uint64_t size, Field *f) {
    pnanovdb_buf_t buf = pnanovdb_make_buf((pnanovdb_uint32_t *)data, size / 4u);
    pnanovdb_grid_handle_t grid = {pnanovdb_address_null()};
    const pnanovdb_uint32_t type = pnanovdb_grid_get_grid_type(buf, grid);
    if (type != PNANOVDB_GRID_TYPE_VEC3F && type != PNANOVDB_GRID_TYPE_VEC4F) return;
    pnanovdb_tree_handle_t tree = pnanovdb_grid_get_tree(buf, grid);
    pnanovdb_root_handle_t root = pnanovdb_tree_get_root(buf, tree);
    pnanovdb_readaccessor_t acc;
    pnanovdb_readaccessor_init(PNANOVDB_REF(acc), root);
    f->v.assign(size_t(kNX) * kNY * kNZ * 3, 0.f);
    for (int k = 0; k < kNZ; ++k)
        for (int j = 0; j < kNY; ++j)
            for (int i = 0; i < kNX; ++i) {
                pnanovdb_vec3_t wp = {f->ox + (float(i) + .5f) * kCell, f->oy + (float(j) + .5f) * kCell,
                                      f->oz + (float(k) + .5f) * kCell};
                pnanovdb_vec3_t ip = pnanovdb_grid_world_to_indexf(buf, grid, PNANOVDB_REF(wp));
                pnanovdb_coord_t c = {int(std::floor(ip.x)), int(std::floor(ip.y)), int(std::floor(ip.z))};
                pnanovdb_address_t a =
                    pnanovdb_readaccessor_get_value_address(type, buf, PNANOVDB_REF(acc), PNANOVDB_REF(c));
                float *o = &f->v[(size_t(k) * kNY * kNX + size_t(j) * kNX + size_t(i)) * 3];
                o[0] = pnanovdb_read_float(buf, a);
                o[1] = pnanovdb_read_float(buf, pnanovdb_address_offset(a, 4));
                o[2] = pnanovdb_read_float(buf, pnanovdb_address_offset(a, 8));
            }
    f->ok = true;
}


// ONE SCALAR NanoVDB (a fire grid's temperature or smoke readback), read at world points
struct VdbScalar {
    pnanovdb_buf_t buf{};
    pnanovdb_grid_handle_t grid{};
    pnanovdb_readaccessor_t acc{};
    pnanovdb_uint32_t type = 0;
    bool ok = false;
    void init(const uint8_t *d, uint64_t size) {
        ok = false;
        if (!d || size < 64) return;
        buf = pnanovdb_make_buf((pnanovdb_uint32_t *)d, size / 4u);
        grid.address = pnanovdb_address_null();
        type = pnanovdb_grid_get_grid_type(buf, grid);
        if (type != PNANOVDB_GRID_TYPE_FLOAT) {
            static int told = 0;
            if (told++ < 2) std::printf("fire: a readback of grid type %u, not float -- skipped\n", unsigned(type)), std::fflush(stdout);
            return;
        }
        pnanovdb_tree_handle_t tree = pnanovdb_grid_get_tree(buf, grid);
        pnanovdb_root_handle_t root = pnanovdb_tree_get_root(buf, tree);
        pnanovdb_readaccessor_init(PNANOVDB_REF(acc), root);
        ok = true;
    }
    float at(float x, float y, float z) {
        if (!ok) return 0.f;
        pnanovdb_vec3_t wp = {x, y, z};
        pnanovdb_vec3_t ip = pnanovdb_grid_world_to_indexf(buf, grid, PNANOVDB_REF(wp));
        pnanovdb_coord_t c = {int(std::floor(ip.x)), int(std::floor(ip.y)), int(std::floor(ip.z))};
        pnanovdb_address_t a = pnanovdb_readaccessor_get_value_address(type, buf, PNANOVDB_REF(acc), PNANOVDB_REF(c));
        return pnanovdb_read_float(buf, a);
    }
};

// startup stages, timed -- V2_WIND_LOG only
void windStage(const char *what) {
    static const bool log = std::getenv("V2_WIND_LOG") != nullptr;
    static const auto t0 = std::chrono::steady_clock::now();
    if (!log) return;
    std::printf("wind: %-22s %.0f ms\n", what,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    std::fflush(stdout);
}

// -- THE FIRE (WindField::addExplosion / setBurner) ---------------------------------------------------------------------
// Two grids of their own on the wind's device, made the first time either is wanted:
//   THE EXPLOSIONS, in the world: each a sphere of fuel and heat for its first kBurstS -- Flow burns it (combustion: the
//   fuel burns where it is hot, the burn heats and makes smoke), the heat rises (buoyancy up +y -- Flow's own default is
//   +z up) and cools, the smoke drifts and thins. Up to kMaxBursts at once, each read back kBurstLifeS.
//   THE AFTERBURNER, in the jet's frame: the nozzle at the origin blowing hot fuel down +z at the throttle's speed --
//   no gravity, no buoyancy (the plume lies along the jet's line whatever it does), cooling fast so it is a cone.
// Every other step the latest readback of each is cut into cells (a box round each burst, the plume's box) the game makes
// voxels of: white-hot, fire, smoke -- the plume's cooler fire is blue.
namespace fire {
constexpr int kMaxBursts = 3;
constexpr float kBurstS = 0.8f, kBurstLifeS = 4.0f;   // (bigger and longer -- user 2026-11-14: "I cant clearly see explosions from the missles")
constexpr float kBoomCell = 0.5f;                         // the explosions' cells
// a burst's box, READ AT 0.75 m (the sim's 0.5 m cells: 120,000 of them a 13 m fireball, a mesh that filled the triangle
// pool -- a stale black shape where the fire was): 40 x 45 x 40 of them, 30 x 34 x 30 m, from 3 m under it
constexpr float kReadCell = 0.75f;
// ...AND 64 HIGH SINCE 2026-11-16 (user: "the explosion from the rockets and planes exploding gets cut off at the top"):
// the fireball rises on its buoyancy and its top went out through the box's lid at 31 m -- a flat-topped fire. 64 x 0.75 m
// reaches 45 m over the blast; the grid's own room (the holding sphere below) was raised with it. V2_FIRE_TALL=0: as before
const bool kFireTall = !(std::getenv("V2_FIRE_TALL") && std::atoi(std::getenv("V2_FIRE_TALL")) == 0);
constexpr int kBX = 40, kBZ = 40;
const int kBY = kFireTall ? 64 : 45;
constexpr float kBurnCell = 0.15f;                    // the afterburner's cells
constexpr int kPX = 16, kPY = 16, kPZ = 48;           // its box: 2.4 x 2.4 x 7.2 m behind the nozzle
// lift: how far the burst's read box and its room have been raised to follow the fire up (2026-11-16, "the explosion ...
// gets cut off at the top": the fireball rises on its heat, ~40 m in 2 s, and a box fixed over the blast -- 31 m, then
// 45 m -- was always left through its lid). Raised so its top stays kFireHeadM over the highest cell read; never lowered
struct Burst { float x, y, z; double t0; float lift = 0.f; };
constexpr float kFireHeadM = 9.f, kFireLiftMax = 40.f;   // (at most 40 m up: the box then reaches 85 m over the blast)
struct Grid {
    NvFlowGrid *grid = nullptr;
    NvFlowGridParamsNamed *named = nullptr;
    NvFlowGridParams *gp = nullptr;
    NvFlowGridSimulateLayerParams sim = NvFlowGridSimulateLayerParams_default;
    NvFlowGridOffscreenLayerParams off = NvFlowGridOffscreenLayerParams_default;
    NvFlowGridRenderLayerParams ren = NvFlowGridRenderLayerParams_default;
    std::vector<NvFlowEmitterSphereParams> sph;
    std::vector<NvFlowEmitterSphereParams *> sphPtr;
    NvFlowUint64 version = 1;
};
Grid gBoom, gBurn;
std::vector<Burst> gBursts;
bool gMade = false;
uint64_t gStep = 0;
}   // namespace fire

// (the burst's fuel: 6 burned on for seconds once nothing cut the fire off -- V2_FIRE_FUEL=<x> to try another)
float fireFuel() {
    static const float f = std::getenv("V2_FIRE_FUEL") ? float(std::atof(std::getenv("V2_FIRE_FUEL"))) : (fire::kFireTall ? 2.5f : 6.f);
    return f;
}

float fireCool() {
    static const float c = std::getenv("V2_FIRE_COOL") ? float(std::atof(std::getenv("V2_FIRE_COOL")))
                          : (fire::kFireTall ? 1.6f : 0.7f);
    return c;
}

float fireBuoy() {
    static const float b = std::getenv("V2_FIRE_BUOY") ? float(std::atof(std::getenv("V2_FIRE_BUOY")))
                          : (fire::kFireTall ? 0.45f : 1.5f);
    return b;
}

void makeFireGrid(NvFlowLoader &loader, NvFlowContextInterface &ci, NvFlowContext *ctx, fire::Grid &g, const char *name,
                  float cell, int spheres, bool rises) {
    NvFlowGridDesc gd = NvFlowGridDesc_default;
    gd.maxLocations = rises ? 1024u : 128u;
    gd.maxLocationsIsosurface = 16u;
    g.grid = loader.gridInterface.createGrid(&ci, ctx, loader.opList_orig, loader.extOpList_orig, &gd);
    g.named = loader.gridParamsInterface.createGridParamsNamed(name);
    g.gp = loader.gridParamsInterface.mapGridParamsNamed(g.named);
    g.sim.densityCellSize = cell;
    g.sim.stepsPerSecond = windHz();
    g.sim.maxStepsPerSimulate = 1u;
    g.sim.physicsCollisionEnabled = NV_FLOW_FALSE;
    g.sim.advection.combustionEnabled = NV_FLOW_TRUE;
    g.sim.advection.gravity = NvFlowFloat3{0.f, rises ? -100.f : 0.f, 0.f};   // (buoyancy pushes against it: up +y)
    // (THE RISE SLOWED, 2026-11-16 -- the same "cut off at the top": at 1.5 the fireball's heat shot it past 45 m in 1.3 s, a
    //  column of fire leaving its box and the grid's room whatever their size. Measured top over the blast (V2_FIRE_LOG):
    //  kFireBuoy below. V2_FIRE_BUOY=<x> to try another)
    g.sim.advection.buoyancyPerTemp = rises ? fireBuoy() : 0.f;
    // (...and it COOLS faster when the box follows it up: with no lid to cut it off, at 0.7 the fireball went on burning and
    //  climbing -- 68,000 cells and 90 m up at 2.7 s. V2_FIRE_COOL=<x> to try another)
    g.sim.advection.coolingRate = rises ? fireCool() : 2.5f;   // (the plume: gone a few metres out -- a cone, not a trail)
    if (rises) {   // (the smoke hangs and thins slowly -- Flow's default fades it in ~2 s)
        g.sim.advection.smoke.damping = 0.0f;
        g.sim.advection.smoke.fade = 0.03f;
    }
    g.sim.nanoVdbExport.enabled = NV_FLOW_TRUE;
    g.sim.nanoVdbExport.readbackEnabled = NV_FLOW_TRUE;
    g.sim.nanoVdbExport.temperatureEnabled = NV_FLOW_TRUE;
    g.sim.nanoVdbExport.smokeEnabled = rises ? NV_FLOW_TRUE : NV_FLOW_FALSE;
    g.sim.nanoVdbExport.velocityEnabled = NV_FLOW_FALSE;
    g.sph.assign(size_t(spheres), NvFlowEmitterSphereParams_default);
    g.sphPtr.resize(size_t(spheres));
    for (int k = 0; k < spheres; ++k) {
        NvFlowEmitterSphereParams &e = g.sph[size_t(k)];
        e.enabled = NV_FLOW_FALSE;
        e.velocityIsWorldSpace = NV_FLOW_TRUE;
        e.radiusIsWorldSpace = NV_FLOW_TRUE;
        e.temperature = e.fuel = e.burn = e.smoke = 0.f;
        e.coupleRateVelocity = e.coupleRateDivergence = 0.f;
        e.coupleRateTemperature = e.coupleRateFuel = e.coupleRateBurn = e.coupleRateSmoke = 0.f;
        g.sphPtr[size_t(k)] = &e;
    }
}

// one grid's step: its params in, simulated, and the newest readback the device has finished (temperature, smoke)
bool simulateFireGrid(NvFlowLoader &loader, NvFlowContextInterface &ci, NvFlowContext *ctx, fire::Grid &g, double t,
                      VdbScalar *temp, VdbScalar *smoke) {
    NvFlowGridSimulateLayerParams *pSim = &g.sim;
    NvFlowGridOffscreenLayerParams *pOff = &g.off;
    NvFlowGridRenderLayerParams *pRen = &g.ren;
    ++g.version;
    NvFlowDatabaseTypeSnapshot ts[4] = {
        {g.version, &NvFlowGridSimulateLayerParams_NvFlowReflectDataType, (NvFlowUint8 **)&pSim, 1u},
        {g.version, &NvFlowGridEmitterSphereParams_NvFlowReflectDataType, (NvFlowUint8 **)g.sphPtr.data(), NvFlowUint64(g.sph.size())},
        {g.version, &NvFlowGridOffscreenLayerParams_NvFlowReflectDataType, (NvFlowUint8 **)&pOff, 1u},
        {g.version, &NvFlowGridRenderLayerParams_NvFlowReflectDataType, (NvFlowUint8 **)&pRen, 1u},
    };
    NvFlowDatabaseSnapshot snap = {g.version, ts, 4u};
    NvFlowGridParamsDescSnapshot gs = {snap, t, 1.f / windHz(), NV_FLOW_FALSE, nullptr, 0u};
    loader.gridParamsInterface.commitParams(g.gp, &gs);
    NvFlowGridParamsDesc desc = {};
    NvFlowGridRenderData rd = {};
    NvFlowGridParamsSnapshot *ps = loader.gridParamsInterface.getParamsSnapshot(g.gp, t, 0llu);
    if (!loader.gridParamsInterface.mapParamsDesc(g.gp, ps, &desc)) return false;
    loader.gridInterface.simulate(ctx, g.grid, &desc, NV_FLOW_FALSE);
    loader.gridInterface.getRenderData(ctx, g.grid, &rd);
    loader.gridParamsInterface.unmapParamsDesc(g.gp, ps);
    const NvFlowUint64 done = ci.getLastFrameCompleted(ctx);
    for (NvFlowUint64 k = rd.nanoVdb.readbackCount; k-- > 0;) {
        const auto *rb = rd.nanoVdb.readbacks + k;
        if (done < rb->globalFrameCompleted || !rb->temperatureNanoVdbReadback) continue;
        temp->init(rb->temperatureNanoVdbReadback, rb->temperatureNanoVdbReadbackSize);
        if (smoke) smoke->init(rb->smokeNanoVdbReadback, rb->smokeNanoVdbReadbackSize);
        return temp->ok;
    }
    return false;
}

void stepFire(NvFlowLoader &loader, NvFlowContextInterface &ci, NvFlowContext *ctx, NvFlowDeviceQueue *queue, double t) {
    using namespace fire;
    State &s = st();
    {
        std::lock_guard<std::mutex> lk(s.fireMu);
        for (const Vec3 &p : s.fireAdd) {
            if (int(gBursts.size()) >= kMaxBursts) gBursts.erase(gBursts.begin());   // (the oldest makes room)
            gBursts.push_back({p.x, p.y, p.z, t, 0.f});
        }
        s.fireAdd.clear();
    }
    while (!gBursts.empty() && t - gBursts.front().t0 > kBurstLifeS) gBursts.erase(gBursts.begin());
    const bool burner = s.burnerOn.load();
    static double lastFireT = 0.0;
    if (gBursts.empty() && !burner) {
        if (gStep != 0) {   // (all out: say so once -- the game hides the voxels)
            auto none = std::make_shared<WindField::FireCells>();
            none->step = ++gStep;
            std::lock_guard<std::mutex> lk(s.mu);
            s.fireFront = std::move(none);
            gStep = 0;
        }
        // ...AND THE GRIDS GIVEN BACK once it has been out a while (user 2026-11-15: "when flying in a jet the games fps gets
        // dropped alot"): made at the first fire -- the afterburner, a crash, a missile -- they held ~630 MB of video memory
        // for the rest of the session (the census's "outside Falcor" 1583 -> 2217 MB, never back), and with the rest of a
        // 4K session that ran the card to its budget, where the frame time went from ~40 to 55-90 ms. Made again at the next
        // fire (a few ms, on this thread)
        constexpr double kFireIdleS = 20.0;
        if (gMade && t - lastFireT > kFireIdleS) {
            loader.deviceInterface.waitIdle(queue);
            for (Grid *g : {&gBoom, &gBurn})
                if (g->grid) {
                    loader.gridInterface.destroyGrid(ctx, g->grid);
                    loader.gridParamsInterface.destroyGridParamsNamed(g->named);
                    g->grid = nullptr, g->named = nullptr, g->gp = nullptr;
                }
            gMade = false;
            std::printf("fire: NVIDIA Flow fire grids given back (out %.0f s)\n", t - lastFireT);
            std::fflush(stdout);
        }
        return;
    }
    lastFireT = t;
    if (!gMade) {
        gMade = true;
        makeFireGrid(loader, ci, ctx, gBoom, "v2fire", kBoomCell, kMaxBursts * 2, true);
        makeFireGrid(loader, ci, ctx, gBurn, "v2burner", kBurnCell, 2, false);
        std::printf("fire: NVIDIA Flow fire grids made (explosions %.2f m cells, afterburner %.2f m)\n", double(kBoomCell), double(kBurnCell));
        std::fflush(stdout);
    }
    // THE EXPLOSIONS' EMITTERS: [2k] the burst itself for its first kBurstS -- fuel and heat, thrown outward; [2k+1] a
    // bigger sphere that only HOLDS the grid there (no couple) while the fire rises and the smoke spreads
    for (int k = 0; k < kMaxBursts; ++k) {
        NvFlowEmitterSphereParams &e = gBoom.sph[size_t(2 * k)], &h = gBoom.sph[size_t(2 * k + 1)];
        const bool live = k < int(gBursts.size());
        const float age = live ? float(t - gBursts[size_t(k)].t0) : 1e9f;
        e.enabled = live && age < kBurstS ? NV_FLOW_TRUE : NV_FLOW_FALSE;
        h.enabled = live ? NV_FLOW_TRUE : NV_FLOW_FALSE;
        if (!live) continue;
        const Burst &b = gBursts[size_t(k)];
        e.position = NvFlowFloat3{b.x, b.y + 1.f, b.z};
        e.radius = 3.f + 6.f * std::min(1.f, age / kBurstS);   // (the fireball swelling, to 9 m -- 13 was a 30 m wall)
        e.temperature = 3.5f, e.fuel = fireFuel(), e.smoke = 0.f;   // (no smoke of its own: a smoky shell hid the fire inside it)
        e.coupleRateTemperature = e.coupleRateFuel = 12.f, e.coupleRateSmoke = 4.f;
        e.divergence = 12.f, e.coupleRateDivergence = 3.f;   // (it blows outward)
        e.allocationScale = 2.5f;                            // (room round it for the ball to swell into)
        // (its room: to 34 m over the blast before 2026-11-16, and the fire rising past it was simply not simulated --
        //  the other half of the flat top. Now to 52 m, the read box's 45 and a margin -- and at scale 1, not 1.5: Flow's
        //  room for a sphere is a box of radius x scale, and 32 x 1.5 for three bursts was past the grid's 1024 blocks.
        //  26 m round a point 26 m up: from the blast to 52 m, 52 m across -- fewer blocks than the old 66 m cube)
        h.position = NvFlowFloat3{b.x, b.y + (kFireTall ? 26.f + b.lift : 12.f), b.z};   // (the room follows the box up -- Burst::lift)
        h.radius = kFireTall ? 26.f : 22.f;
        h.allocationScale = kFireTall ? 1.0f : 1.5f;
        h.coupleRateSmoke = 0.001f;   // (a touch, so the grid counts it as live and keeps the room the smoke rises in)
    }
    // THE AFTERBURNER'S: [0] the nozzle, [1] the plume's room
    {
        const float th = std::clamp(s.burnerThrottle.load(), 0.f, 1.f);
        NvFlowEmitterSphereParams &e = gBurn.sph[0], &h = gBurn.sph[1];
        e.enabled = h.enabled = burner ? NV_FLOW_TRUE : NV_FLOW_FALSE;
        e.position = NvFlowFloat3{0.f, 0.f, 0.25f};
        e.radius = 0.42f;
        e.velocity = NvFlowFloat3{0.f, 0.f, 18.f + 22.f * th};   // (a cell or two a step -- 90 m/s skipped the grid)
        e.coupleRateVelocity = 20.f;
        e.temperature = 3.f + 2.f * th, e.fuel = 0.8f + 0.8f * th;
        e.coupleRateTemperature = e.coupleRateFuel = 20.f;
        h.position = NvFlowFloat3{0.f, 0.f, 3.6f};
        h.radius = 4.f;
    }
    VdbScalar bt, bs, pt;
    const bool boomOk = !gBursts.empty() && simulateFireGrid(loader, ci, ctx, gBoom, t, &bt, &bs);
    const bool burnOk = burner && simulateFireGrid(loader, ci, ctx, gBurn, t, &pt, nullptr);
    NvFlowUint64 flushed = 0;
    loader.deviceInterface.flush(queue, &flushed, nullptr, nullptr);
    // CUT INTO CELLS, every third step (10 a second: each one a new mesh, the old kept a few frames)
    if ((++gStep % 3) != 0) return;
    static const bool log = std::getenv("V2_FIRE_LOG") != nullptr;
    auto cells = std::make_shared<WindField::FireCells>();
    cells->step = gStep;
    float maxT = 0.f, maxS = 0.f;
    if (boomOk) {
        for (Burst &b : gBursts) {
            const float age = float(t - b.t0);
            const float u = std::clamp((age - 1.0f) / 2.5f, 0.0f, 1.0f);
            const float burnOut = kFireTall ? 1.0f + 4.0f * u * u * (3.0f - 2.0f * u) : 1.0f;
            WindField::FireBox box;
            box.cell = kReadCell, box.nx = kBX, box.ny = kBY, box.nz = kBZ;
            box.ox = b.x - 0.5f * kBX * kReadCell, box.oy = b.y - 3.f + b.lift, box.oz = b.z - 0.5f * kBZ * kReadCell;
            box.v.assign(size_t(kBX) * kBY * kBZ, 0);
            for (int y = 0; y < kBY; ++y)
                for (int z = 0; z < kBZ; ++z)
                    for (int x = 0; x < kBX; ++x) {
                        const float wx = box.ox + (x + .5f) * kReadCell, wy = box.oy + (y + .5f) * kReadCell, wz = box.oz + (z + .5f) * kReadCell;
                        // (BURNING OUT: from 1 s the fire needs more heat to be drawn, five times as much by 3.5 s -- the
                        //  cooler edges and the top go first, the core last. With the box following it up nothing cuts the
                        //  fireball off any more, and the sim's own fire keeps burning and climbing for seconds -- the lid
                        //  used to end it, flat. kFireTall only)
                        const float T = bt.at(wx, wy, wz) / burnOut;
                        maxT = std::max(maxT, T);
                        uint8_t v = 0;
                        // MOTTLED (2026-11-14: one flat orange mass -- the burst holds its gas at 1.0, so nothing passed a 1.1
                        // white-hot): the hottest a mix of yellow and orange, the body orange, the cooling edge broken into dark
                        uint32_t mh = uint32_t(x) * 2654435761u ^ uint32_t(y) * 40503u ^ uint32_t(z) * 97u ^ uint32_t(gStep / 3) * 0x9E3779B9u;
                        mh ^= mh >> 15, mh *= 0x2c1b3c6du, mh ^= mh >> 12;
                        const uint32_t r8 = mh & 255u;
                        if (T > 0.9f) v = r8 < 110u ? 1 : 2;
                        else if (T > 0.35f) v = r8 < 20u ? 1 : 2;
                        // (...THE COOLING EDGE PART RED -- user 2026-11-19: first "more orange then red", then "NOW THERES NO red in
                        //  the explosions... add red in there": class 5, the red ember, on ~40% of the cooling edge's flame --
                        //  an orange body with red where it cools)
                        else if (T > 0.12f) v = r8 < 50u ? 5 : r8 < 120u ? 2 : (r8 < 200u ? 3 : 0);
                        else if (bs.ok) {
                            const float S = bs.at(wx, wy, wz);
                            maxS = std::max(maxS, S);
                            // (SPARSE: a little under half the smoke's cells drawn, by a hash of where -- whole, the
                            //  opaque shell of it hid the fire inside; with gaps the fire glows through, as through smoke)
                            uint32_t hsh = uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ uint32_t(z) * 83492791u ^ uint32_t(gStep / 6) * 2654435761u;
                            hsh ^= hsh >> 13, hsh *= 0x5bd1e995u, hsh ^= hsh >> 15;
                            // (NOT DRAWN -- user 2026-11-14, a shot of the sky full of specks: "THERES STUFF FLOATING IN THE
                            //  AIR": the sparse smoke voxels rose and drifted for seconds as scattered cubes. The smoke is
                            //  the particles' column now; this stays to measure it)
                            (void)hsh;
                        }
                        if (v) box.v[size_t(x) + size_t(z) * kBX + size_t(y) * kBX * kBZ] = v, ++box.count;
                    }
            {   // THE BOX FOLLOWS THE FIRE UP (see Burst::lift): its top kept kFireHeadM over the highest cell
                int hi = -1;
                for (size_t q = box.v.size(); q-- > 0;)
                    if (box.v[q]) { hi = int(q / size_t(kBX * kBZ)); break; }
                const float topM = hi < 0 ? 0.f : -3.f + b.lift + float(hi + 1) * kReadCell;   // (over the blast)
                if (kFireTall) b.lift = std::min(kFireLiftMax, std::max(b.lift, topM + kFireHeadM - (float(kBY) * kReadCell - 3.f)));
                if (log) {   // (what reaches the box's top layer: anything there is cut off)
                    int top = 0;
                    for (int z = 0; z < kBZ; ++z)
                        for (int x = 0; x < kBX; ++x) top += box.v[size_t(x) + size_t(z) * kBX + size_t(kBY - 1) * kBX * kBZ] != 0;
                    std::printf("fire: burst %.1f s old -- %d cells, %d in the box's top layer, the highest %.1f m over the blast, the box lifted %.1f m%c",
                                t - b.t0, box.count, top, double(topM), double(b.lift), 10);
                }
            }
            cells->bursts.push_back(std::move(box));
        }
    }
    float maxP = 0.f;
    if (burnOk) {
        WindField::FireBox &box = cells->burner;
        box.cell = kBurnCell, box.nx = kPX, box.ny = kPY, box.nz = kPZ;
        box.ox = -0.5f * kPX * kBurnCell, box.oy = -0.5f * kPY * kBurnCell, box.oz = 0.f;
        box.v.assign(size_t(kPX) * kPY * kPZ, 0);
        for (int y = 0; y < kPY; ++y)
            for (int z = 0; z < kPZ; ++z)
                for (int x = 0; x < kPX; ++x) {
                    const float T = pt.at(box.ox + (x + .5f) * kBurnCell, box.oy + (y + .5f) * kBurnCell, box.oz + (z + .5f) * kBurnCell);
                    maxP = std::max(maxP, T);
                    // BLUE, A SMALL YELLOW CORE (user 2026-11-14: "make sure the burner on the jet is blue like it was before"):
                    // the plume's body sits at 0.8..1.2 -- drawn blue from 0.85, yellow only where it is hottest -- inside a
                    // cone from the nozzle (0.55 m round it, widening 9 cm a metre), so it is a jet's flame, not a column
                    const float px = box.ox + (x + .5f) * kBurnCell, py = box.oy + (y + .5f) * kBurnCell, pz = (z + .5f) * kBurnCell;
                    const bool inCone = px * px + py * py <= (0.55f + 0.09f * pz) * (0.55f + 0.09f * pz);
                    const uint8_t v = !inCone ? 0 : T > 2.6f ? 1 : T > 0.85f ? 4 : 0;
                    if (v) box.v[size_t(x) + size_t(z) * kPX + size_t(y) * kPX * kPZ] = v, ++box.count;
                }
    }
    if (log) {
        static double atT = 0.0;
        if (t >= atT) {
            atT = t + 1.0;
            int n = 0;
            for (const auto &b : cells->bursts) n += b.count;
            std::printf("fire: t %.1f s -- %zu burst(s) %d cells (max temperature %.2f, smoke %.2f), afterburner %d cells (max %.2f)\n",
                        t, cells->bursts.size(), n, double(maxT), double(maxS), cells->burner.count, double(maxP));
            std::fflush(stdout);
        }
    }
    std::lock_guard<std::mutex> lk(s.mu);
    s.fireFront = std::move(cells);
}

// Flow's world: the game's x and z, and y up -- Flow's grid is axis-free, so the
// positions go in as they are.
void workerMain() {
    State &s = st();
    windStage("thread started");
    NvFlowLoader loader = {};
    NvFlowLoaderInitDeviceAPI(&loader, flowLoaderError, nullptr, eNvFlowContextApi_vulkan);
    windStage("dlls loaded");
    if (!loader.module_nvflow || !loader.module_nvflowext) {
        s.run = false;
        return;
    }
    NvFlowDeviceManager *mgr = loader.deviceInterface.createDeviceManager(NV_FLOW_FALSE, nullptr, 0u);
    windStage("device manager");
    NvFlowDeviceDesc dd = {};
    dd.deviceIndex = 0u;
    dd.logPrint = flowLog;
    NvFlowDevice *dev = mgr ? loader.deviceInterface.createDevice(mgr, &dd) : nullptr;
    windStage("device");
    if (!dev) {
        std::printf("wind: no Vulkan device for Flow -- a still day\n");
        std::fflush(stdout);
        if (mgr) loader.deviceInterface.destroyDeviceManager(mgr);
        NvFlowLoaderDestroy(&loader);
        s.run = false;
        return;
    }
    NvFlowDeviceQueue *queue = loader.deviceInterface.getDeviceQueue(dev);
    NvFlowContextInterface ci = {};
    NvFlowContextInterface_duplicate(&ci, loader.deviceInterface.getContextInterface(queue));
    NvFlowContext *ctx = loader.deviceInterface.getContext(queue);
    // ROOM FOR OUR BOX, NOT FOR A VOLCANO (2026-10-05, the Frame Generation
    // hang): the default reserves 4096 block locations twice over (the second
    // set for an isosurface nothing here draws), and the Vulkan device took the
    // D3D12 side's budget from 11.0 to 10.1 GB -- a walk then ran OVER budget,
    // Windows evicted, and DLSS-G's pacer read an evicted address and hung the
    // GPU (DRED). The box is 96 x 48 x 96 cells: ~54 blocks of 32x16x16, and a
    // margin for the 2 m snapping.
    NvFlowGridDesc gd = NvFlowGridDesc_default;
    gd.maxLocations = 256u;
    gd.maxLocationsIsosurface = 16u;
    NvFlowGrid *grid = loader.gridInterface.createGrid(&ci, ctx, loader.opList_orig, loader.extOpList_orig, &gd);
    windStage("grid");
    NvFlowGridParamsNamed *named = loader.gridParamsInterface.createGridParamsNamed("v2wind");
    NvFlowGridParams *gp = loader.gridParamsInterface.mapGridParamsNamed(named);

    // -- THE SIMULATION: air, not fire -- no combustion, no buoyancy, no smoke
    static NvFlowGridSimulateLayerParams sim = NvFlowGridSimulateLayerParams_default;
    sim.densityCellSize = kCell;
    sim.stepsPerSecond = windHz();
    sim.maxStepsPerSimulate = 1u;
    sim.physicsCollisionEnabled = NV_FLOW_TRUE;
    sim.advection.combustionEnabled = NV_FLOW_FALSE;
    sim.advection.buoyancyPerTemp = 0.f;
    sim.advection.buoyancyPerSmoke = 0.f;
    sim.advection.gravity = NvFlowFloat3{0.f, 0.f, 0.f};
    sim.nanoVdbExport.enabled = NV_FLOW_TRUE;
    sim.nanoVdbExport.readbackEnabled = NV_FLOW_TRUE;
    sim.nanoVdbExport.velocityEnabled = NV_FLOW_TRUE;
    sim.nanoVdbExport.smokeEnabled = NV_FLOW_FALSE;
    static NvFlowGridOffscreenLayerParams off = NvFlowGridOffscreenLayerParams_default;
    static NvFlowGridRenderLayerParams ren = NvFlowGridRenderLayerParams_default;

    // -- THE EMITTERS: [0] the prevailing wind over the box, [1..kPuffs] puffs,
    //    then the ground's collision boxes
    const int nBoxes = 1 + kPuffs + kGroundN * kGroundN;
    static std::vector<NvFlowEmitterBoxParams> boxes;
    static std::vector<NvFlowEmitterBoxParams *> boxPtrs;
    boxes.assign(size_t(nBoxes), NvFlowEmitterBoxParams_default);
    boxPtrs.resize(size_t(nBoxes));
    for (int b = 0; b < nBoxes; ++b) {
        NvFlowEmitterBoxParams &e = boxes[size_t(b)];
        e.temperature = e.fuel = e.smoke = e.burn = 0.f;
        e.coupleRateTemperature = e.coupleRateFuel = e.coupleRateSmoke = e.coupleRateBurn = 0.f;
        e.velocityIsWorldSpace = NV_FLOW_TRUE;
        boxPtrs[size_t(b)] = &e;
    }
    // BIGGER THAN THE PART WE READ, and coupled hard. Flow's grid exists only
    // where an emitter allocates it, and its edges are walls: a uniform wind
    // blowing into a closed box is cancelled by the pressure solve (measured
    // 2026-10-05: 0.5 m/s everywhere against 5 m/s asked, even 15 m up). So the
    // box reaches kHalo past the sampled field on every side, and the field is
    // pulled hard toward the prevailing wind; the ground, the puffs and the
    // pressure solve add the local structure on top.
    boxes[0].halfSize = NvFlowFloat3{0.5f * kNX * kCell * windHalo(), 0.5f * kNY * kCell * windHalo(), 0.5f * kNZ * kCell * windHalo()};
    boxes[0].coupleRateVelocity = 2.0f;
    for (int p = 1; p <= kPuffs; ++p) {
        boxes[size_t(p)].halfSize = NvFlowFloat3{3.f, 2.f, 3.f};
        boxes[size_t(p)].coupleRateVelocity = 3.f;
    }
    for (int g = 1 + kPuffs; g < nBoxes; ++g) {
        boxes[size_t(g)].isPhysicsCollision = NV_FLOW_TRUE;
        boxes[size_t(g)].coupleRateVelocity = 100.f;
        boxes[size_t(g)].velocity = NvFlowFloat3{0.f, 0.f, 0.f};
    }

    NvFlowGridSimulateLayerParams *pSim = &sim;
    NvFlowGridOffscreenLayerParams *pOff = &off;
    NvFlowGridRenderLayerParams *pRen = &ren;
    NvFlowUint64 version = 1;
    float gx = 1e30f, gz = 1e30f;   // where the ground boxes were last laid
    const auto t0 = std::chrono::steady_clock::now();
    auto next = t0;
    std::printf("wind: NVIDIA Flow running on Vulkan -- %dx%dx%d m round the player\n", kNX, kNY, kNZ);
    std::fflush(stdout);

    while (s.run.load()) {
        next += std::chrono::microseconds(int64_t(1e6 / windHz()));
        std::this_thread::sleep_until(next);
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (!s.haveCentre.load()) continue;
        // snapped to 2 m: the box moves in whole cells, and only when you do
        const float cx = std::round(s.cx.load() / 2.f) * 2.f, cy = std::round(s.cy.load() / 2.f) * 2.f,
                    cz = std::round(s.cz.load() / 2.f) * 2.f;
        const float midY = cy - kBelow + 0.5f * kNY * kCell;

        // -- THE PREVAILING WIND: gusting strength, wandering direction
        const float gust = 1.f + 0.35f * noise1(float(t) * 0.25f, 0x6A57u) + 0.15f * noise1(float(t) * 1.1f, 0x6A58u);
        const float dir = kBaseDir + 0.35f * noise1(float(t) * 0.03f, 0xD1E0u);
        const float sp = kBaseSpeed * gust;
        const float wx = std::cos(dir) * sp, wz = std::sin(dir) * sp;
        s.prevX = wx, s.prevZ = wz;
        boxes[0].position = NvFlowFloat3{cx, midY, cz};
        boxes[0].velocity = NvFlowFloat3{wx, 0.f, wz};

        // -- THE PUFFS: each drifts downwind across the box and comes round
        //    again, a burst half again the wind's speed -- the gusts you see
        //    roll across a field
        for (int p = 1; p <= kPuffs; ++p) {
            const float period = 9.f + 3.f * float(p);
            const float ph = std::fmod(float(t) / period + 0.25f * float(p), 1.f);
            const float side = (hashUnit(uint32_t(int(float(t) / period + 0.25f * float(p))), 0xF00Du + uint32_t(p)) - .5f) * 40.f;
            const float along = (ph - .5f) * 64.f;
            const float ux = std::cos(dir), uz = std::sin(dir);
            boxes[size_t(p)].position = NvFlowFloat3{cx + ux * along - uz * side, cy + 1.f, cz + uz * along + ux * side};
            const float strength = std::sin(ph * 3.14159f);
            boxes[size_t(p)].velocity = NvFlowFloat3{wx * (1.f + 0.6f * strength), 0.f, wz * (1.f + 0.6f * strength)};
            boxes[size_t(p)].enabled = strength > 0.1f ? NV_FLOW_TRUE : NV_FLOW_FALSE;
        }

        // -- THE GROUND, re-laid when the box has moved 4 m
        if (s.ground && (std::fabs(cx - gx) >= kGroundCell || std::fabs(cz - gz) >= kGroundCell)) {
            gx = cx, gz = cz;
            for (int j = 0; j < kGroundN; ++j)
                for (int i = 0; i < kGroundN; ++i) {
                    const float x = cx + (float(i) - 0.5f * kGroundN + 0.5f) * kGroundCell;
                    const float z = cz + (float(j) - 0.5f * kGroundN + 0.5f) * kGroundCell;
                    const float h = s.ground(x, z);
                    NvFlowEmitterBoxParams &e = boxes[size_t(1 + kPuffs + j * kGroundN + i)];
                    e.position = NvFlowFloat3{x, h - 15.f, z};
                    e.halfSize = NvFlowFloat3{0.5f * kGroundCell, 15.f, 0.5f * kGroundCell};
                }
        }

        ++version;
        NvFlowDatabaseTypeSnapshot ts[4] = {
            {version, &NvFlowGridSimulateLayerParams_NvFlowReflectDataType, (NvFlowUint8 **)&pSim, 1u},
            {version, &NvFlowGridEmitterBoxParams_NvFlowReflectDataType, (NvFlowUint8 **)boxPtrs.data(),
             NvFlowUint64(nBoxes)},
            {version, &NvFlowGridOffscreenLayerParams_NvFlowReflectDataType, (NvFlowUint8 **)&pOff, 1u},
            {version, &NvFlowGridRenderLayerParams_NvFlowReflectDataType, (NvFlowUint8 **)&pRen, 1u},
        };
        NvFlowDatabaseSnapshot snap = {version, ts, 4u};
        NvFlowGridParamsDescSnapshot gs = {snap, t, 1.f / windHz(), NV_FLOW_FALSE, nullptr, 0u};
        loader.gridParamsInterface.commitParams(gp, &gs);

        const auto ts0 = std::chrono::steady_clock::now();
        NvFlowGridParamsDesc desc = {};
        NvFlowGridRenderData rd = {};
        NvFlowGridParamsSnapshot *ps = loader.gridParamsInterface.getParamsSnapshot(gp, t, 0llu);
        if (loader.gridParamsInterface.mapParamsDesc(gp, ps, &desc)) {
            loader.gridInterface.simulate(ctx, grid, &desc, NV_FLOW_FALSE);
            loader.gridInterface.getRenderData(ctx, grid, &rd);
            loader.gridParamsInterface.unmapParamsDesc(gp, ps);
        }
        NvFlowUint64 flushed = 0;
        if (loader.deviceInterface.flush(queue, &flushed, nullptr, nullptr)) {
            std::printf("wind: Flow's device was reset -- the wind stops\n");
            std::fflush(stdout);
            break;
        }
        // the newest readback that is safe to read (a frame or two behind)
        const NvFlowUint64 done = ci.getLastFrameCompleted(ctx);
        for (NvFlowUint64 k = rd.nanoVdb.readbackCount; k-- > 0;) {
            const auto *rb = rd.nanoVdb.readbacks + k;
            if (done >= rb->globalFrameCompleted && rb->velocityNanoVdbReadback && rb->velocityNanoVdbReadbackSize) {
                Field f;
                f.ox = cx - 0.5f * kNX * kCell, f.oy = cy - kBelow, f.oz = cz - 0.5f * kNZ * kCell;
                fillField(rb->velocityNanoVdbReadback, rb->velocityNanoVdbReadbackSize, &f);
                if (f.ok) {
                    f.step = s.steps.load() + 1;
                    auto made = std::make_shared<const Field>(std::move(f));
                    std::lock_guard<std::mutex> lk(s.mu);
                    s.front = std::move(made);
                }
                s.nanoBytes = rb->velocityNanoVdbReadbackSize;
                break;
            }
        }
        stepFire(loader, ci, ctx, queue, t);
        if (s.steps.fetch_add(1) == 0) windStage("first step");
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts0).count();
        s.stepMs = 0.9 * s.stepMs.load() + 0.1 * ms;
    }

    loader.deviceInterface.waitIdle(queue);
    for (fire::Grid *g : {&fire::gBoom, &fire::gBurn})
        if (g->grid) {
            loader.gridInterface.destroyGrid(ctx, g->grid);
            loader.gridParamsInterface.destroyGridParamsNamed(g->named);
            g->grid = nullptr;
        }
    fire::gMade = false;
    loader.gridInterface.destroyGrid(ctx, grid);
    loader.gridParamsInterface.destroyGridParamsNamed(named);
    NvFlowUint64 f = 0;
    loader.deviceInterface.flush(queue, &f, nullptr, nullptr);
    loader.deviceInterface.waitIdle(queue);
    loader.deviceInterface.destroyDevice(mgr, dev);
    loader.deviceInterface.destroyDeviceManager(mgr);
    NvFlowLoaderDestroy(&loader);
}
#endif

}  // namespace

bool WindField::start(HeightFn ground) {
#if V2_HAS_FLOW
    State &s = st();
    if (s.run.load()) return true;
    s.ground = std::move(ground);
    s.prevX = std::cos(kBaseDir) * kBaseSpeed, s.prevZ = std::sin(kBaseDir) * kBaseSpeed;
    s.run = true;
    s.worker = std::thread(workerMain);
    return true;
#else
    (void)ground;
    return false;
#endif
}

void WindField::stop() {
    State &s = st();
    s.run = false;
    if (s.worker.joinable()) s.worker.join();
}

bool WindField::running() const { return st().run.load(); }

void WindField::setCentre(const Vec3 &p) {
    State &s = st();
    s.cx = p.x, s.cy = p.y, s.cz = p.z;
    s.haveCentre = true;
}

Vec3 WindField::prevailing() const { return Vec3(st().prevX.load(), 0.f, st().prevZ.load()); }

bool WindField::ready() const {
    State &s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    return s.front && s.front->ok;
}

WindField::View WindField::view() const {
    State &s = st();
    View v;
    {
        std::lock_guard<std::mutex> lk(s.mu);
        v.field = s.front;
    }
    v.px = s.prevX.load(), v.pz = s.prevZ.load();
    return v;
}

Vec3 WindField::sample(float x, float y, float z) const { return view().sample(x, y, z); }

Vec3 WindField::View::sample(float x, float y, float z) const {
    const Field *fp = static_cast<const Field *>(field.get());
    if (!fp || !fp->ok) return Vec3(px, 0.f, pz);
    const Field &f = *fp;
    // cell centres at origin + (i + .5)
    const float fx = (x - f.ox) / kCell - .5f, fy = (y - f.oy) / kCell - .5f, fz = (z - f.oz) / kCell - .5f;
    if (fx < 0.f || fy < 0.f || fz < 0.f || fx > float(kNX - 1) || fy > float(kNY - 1) || fz > float(kNZ - 1))
        return Vec3(px, 0.f, pz);
    const int i = std::min(int(fx), kNX - 2), j = std::min(int(fy), kNY - 2), k = std::min(int(fz), kNZ - 2);
    const float u = fx - float(i), v = fy - float(j), w = fz - float(k);
    float out[3] = {0, 0, 0};
    for (int c = 0; c < 3; ++c) {
        auto at = [&](int a, int b, int d) { return f.v[(size_t(d) * kNY * kNX + size_t(b) * kNX + size_t(a)) * 3 + c]; };
        const float x00 = at(i, j, k) + (at(i + 1, j, k) - at(i, j, k)) * u;
        const float x10 = at(i, j + 1, k) + (at(i + 1, j + 1, k) - at(i, j + 1, k)) * u;
        const float x01 = at(i, j, k + 1) + (at(i + 1, j, k + 1) - at(i, j, k + 1)) * u;
        const float x11 = at(i, j + 1, k + 1) + (at(i + 1, j + 1, k + 1) - at(i, j + 1, k + 1)) * u;
        const float y0 = x00 + (x10 - x00) * v, y1 = x01 + (x11 - x01) * v;
        out[c] = y0 + (y1 - y0) * w;
    }
    return Vec3(out[0], out[1], out[2]);
}

void WindField::describe(const Vec3 &p, char *out, int n) const {
    State &s = st();
    const Vec3 w = sample(p.x, p.y, p.z), pr = prevailing();
    auto speed = [&](float up) {
        const Vec3 a = sample(p.x, p.y + up, p.z);
        return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    };
    std::snprintf(out, size_t(n), "wind: %s, %llu steps, %.2f ms a step, field %llu bytes | here (%.1f %.1f %.1f) m/s, "
                  "prevailing (%.1f %.1f) m/s | speed at -1/+0/+3/+8/+15 m: %.1f %.1f %.1f %.1f %.1f",
                  running() ? (ready() ? "Flow live" : "Flow warming") : "off", (unsigned long long)s.steps.load(),
                  s.stepMs.load(), (unsigned long long)s.nanoBytes.load(), w.x, w.y, w.z, pr.x, pr.z, speed(-1.f),
                  speed(0.f), speed(3.f), speed(8.f), speed(15.f));
}

void WindField::addExplosion(const Vec3 &at) {
    State &s = st();
    if (!s.run.load()) return;
    std::lock_guard<std::mutex> lk(s.fireMu);
    s.fireAdd.push_back(at);
}

void WindField::setBurner(bool on, float throttle) {
    State &s = st();
    s.burnerOn = on && s.run.load();
    s.burnerThrottle = throttle;
}

std::shared_ptr<const WindField::FireCells> WindField::fireCells() const {
    State &s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    return s.fireFront;
}

WindField &windField() {
    static WindField w;
    return w;
}

}  // namespace v2
