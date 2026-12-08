// ---------------------------------------------------------------------------
// world_campflame.cpp -- the campfires' flames, NVIDIA Flow on a thread and a Vulkan device of their own. See
// world_campflame.h. The recipe is the wind's and the explosions' (world_wind.cpp), proved there since 2026-10-05.
// ---------------------------------------------------------------------------
#ifndef NOMINMAX
#define NOMINMAX   // (NvFlowLoader.h brings in windows.h)
#endif
#include "world/world_campflame.h"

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

#if V2_HAS_FLOW
#include "NvFlowLoader.h"
#define PNANOVDB_C
#include "nanovdb/PNanoVDB.h"
#endif

namespace v2 {
// THE FIRE AS BIG AS ITS PILE (user 2026-12-07: "as theres less logs, the fire gets smaller"): each asked fire's strength,
// set by the caller (ui/app_room.cpp, tickCampfires: the logs in its pile) -- 1 a full pile of four, less for fewer
float gCampFlameGain[8] = {1, 1, 1, 1, 1, 1, 1, 1};

namespace {

// THE SIM: 5 cm cells (half a voxel -- the flame's tongues are a cell or two across, read back on the 10 cm lattice),
// 30 steps a second; each fire kFireGapM apart along x in the one grid
constexpr float kStepsPerSecond = 24.0f;   // (30, read every other step = 15 a second, until user 2026-12-03: "make it 24" -- 24, every step read)
constexpr float kFireGapM = 6.0f;
constexpr double kIdleS = 20.0;   // no fire this long: the grid given back

float envF(const char *name, float def) {
    const char *v = std::getenv(name);
    return v && *v ? float(std::atof(v)) : def;
}
// THE TUNABLES (V2_CAMP_*), read when the grid is made. MEASURED 2026-12-03 (a standalone run of this file, one fire of
// 0.9 m logs 0.3 m high, the flame = cells over 0.3): Flow's defaults gave a 30 cm column at full heat to the box's lid
// (~10 m/s, the gas burning all the way up); damping 3 a still 0.4 m stub; these: the top 0.7..1.3 m, a different height
// every readback, tapered and leaning -- a campfire's flame. 0.8 ms a step
float campCell() { return envF("V2_CAMP_CELL", 0.05f); }   // the sim's cell, m (V2_CAMP_CELL -- the 10 cm A/B, 2026-12-07)
float campBuoy() { return envF("V2_CAMP_BUOY", 2.0f); }        // buoyant force per unit temperature (gravity 9.81 down)
float campCool() { return envF("V2_CAMP_COOL", 6.0f); }        // exponential cooling, 1/s
float campTemp() { return envF("V2_CAMP_TEMP", 0.8f); }        // the heat the logs give the air in them
float campFuel() { return envF("V2_CAMP_FUEL", 1.2f); }        // the wood's gas, burned where it is hot
float campVort() { return envF("V2_CAMP_VORT", 4.0f); }        // vorticity confinement -- the licking
float campRise() { return envF("V2_CAMP_RISE", 0.5f); }        // the draught up through the logs, m/s
float campFpb() { return envF("V2_CAMP_FPB", 1.0f); }        // the wood's gas used up per unit burned -- how high the flame reaches
float campTpb() { return envF("V2_CAMP_TPB", 5.0f); }         // the heat a unit of burning gives
float campDamp() { return envF("V2_CAMP_DAMP", 0.2f); }       // the air's drag on the rising gas (Flow's velocity damping)

// a hash to [0, 1), and a smooth 1-D value noise -1..1 (the gas a log gives off comes and goes)
float hash01(uint32_t a, uint32_t b) {
    uint32_t h = a * 0x9E3779B9u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu;
    h ^= h >> 16, h *= 0x7FEB352Du, h ^= h >> 15, h *= 0x846CA68Bu, h ^= h >> 16;
    return float(h >> 8) * (1.0f / 16777216.0f);
}
float noise1(float t, uint32_t salt) {
    const float i = std::floor(t), f = t - i;
    const float a = hash01(uint32_t(int(i)), salt) * 2.f - 1.f, b = hash01(uint32_t(int(i) + 1), salt) * 2.f - 1.f;
    const float u = f * f * (3.f - 2.f * f);
    return a + (b - a) * u;
}

struct State {
    std::atomic<bool> run{false};
    std::thread worker;
    std::mutex mu;
    std::vector<CampFlameAsk> ask;                 // under mu
    std::shared_ptr<const CampFlames> front;      // under mu
    std::atomic<uint64_t> steps{0};
    std::atomic<double> stepMs{0.0};
    std::atomic<bool> gridLive{false};
    std::atomic<bool> failed{false};
};
// ON THE HEAP AND NEVER FREED: a thread may still be in here as the process exits (campFlameStop not reached)
State &st() {
    static State *s = new State;
    return *s;
}

#if V2_HAS_FLOW
void flowLog(NvFlowLogLevel level, const char *format, ...) {
    if (level != eNvFlowLogLevel_error) return;
    char buf[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buf, sizeof buf, format, args);
    va_end(args);
    std::printf("campfire flame: Flow error: %s\n", buf);
    std::fflush(stdout);
}
void flowLoaderError(const char *str, void *) {
    std::printf("campfire flame: Flow did not load -- %s\n", str);
    std::fflush(stdout);
}

// ONE SCALAR NanoVDB (the temperature readback), read at points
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
        if (type != PNANOVDB_GRID_TYPE_FLOAT) return;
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

// EACH FIRE'S EMITTERS (spheres): [0] the bed of embers in the middle of the logs -- heat, the wood's gas and the
// draught up through them; [1..kTongues] smaller pockets among the logs whose gas comes and goes (a log catching, a knot
// flaring) -- what makes one side burn taller a moment, then the other; [kRoom] the flame's room above it (no couple: it
// only keeps the grid allocated where the flame rises). And one BOX: a steak over it, an obstacle
constexpr int kTongues = 3;
constexpr int kRoom = 1 + kTongues;
constexpr int kSph = kRoom + 1;

struct Grid {
    NvFlowGrid *grid = nullptr;
    NvFlowGridParamsNamed *named = nullptr;
    NvFlowGridParams *gp = nullptr;
    NvFlowGridSimulateLayerParams sim = NvFlowGridSimulateLayerParams_default;
    NvFlowGridOffscreenLayerParams off = NvFlowGridOffscreenLayerParams_default;
    NvFlowGridRenderLayerParams ren = NvFlowGridRenderLayerParams_default;
    std::vector<NvFlowEmitterSphereParams> sph;
    std::vector<NvFlowEmitterSphereParams *> sphPtr;
    std::vector<NvFlowEmitterBoxParams> box;
    std::vector<NvFlowEmitterBoxParams *> boxPtr;
    NvFlowUint64 version = 1;
};

void makeGrid(NvFlowLoader &loader, NvFlowContextInterface &ci, NvFlowContext *ctx, Grid &g) {
    NvFlowGridDesc gd = NvFlowGridDesc_default;
    // (a fire's room: ~2.4 x 2.4 x 2.4 m of 5 cm cells = ~3 x 6 x 6 blocks of 32 x 16 x 16, with a margin; eight fires)
    gd.maxLocations = 1024u;
    gd.maxLocationsIsosurface = 16u;
    g.grid = loader.gridInterface.createGrid(&ci, ctx, loader.opList_orig, loader.extOpList_orig, &gd);
    g.named = loader.gridParamsInterface.createGridParamsNamed("v2campfire");
    g.gp = loader.gridParamsInterface.mapGridParamsNamed(g.named);
    g.sim.densityCellSize = campCell();
    g.sim.stepsPerSecond = kStepsPerSecond;
    g.sim.maxStepsPerSimulate = 1u;
    g.sim.physicsCollisionEnabled = NV_FLOW_TRUE;   // (the steak)
    g.sim.advection.combustionEnabled = NV_FLOW_TRUE;
    g.sim.advection.gravity = NvFlowFloat3{0.f, -9.81f, 0.f};   // (Flow's default is -100 along z; ours is metres, y up)
    g.sim.advection.buoyancyPerTemp = campBuoy();
    g.sim.advection.coolingRate = campCool();
    g.sim.advection.smoke.damping = 0.3f;
    g.sim.advection.smoke.fade = 0.65f;
    g.sim.vorticity.forceScale = campVort();
    g.sim.advection.velocity.damping = campDamp();
    g.sim.advection.fuelPerBurn = campFpb();
    g.sim.advection.tempPerBurn = campTpb();
    g.sim.nanoVdbExport.enabled = NV_FLOW_TRUE;
    g.sim.nanoVdbExport.readbackEnabled = NV_FLOW_TRUE;
    g.sim.nanoVdbExport.temperatureEnabled = NV_FLOW_TRUE;
    g.sim.nanoVdbExport.smokeEnabled = NV_FLOW_FALSE;
    g.sim.nanoVdbExport.velocityEnabled = NV_FLOW_FALSE;
    const int ns = kCampFlameMax * kSph;
    g.sph.assign(size_t(ns), NvFlowEmitterSphereParams_default);
    g.sphPtr.resize(size_t(ns));
    for (int k = 0; k < ns; ++k) {
        NvFlowEmitterSphereParams &e = g.sph[size_t(k)];
        e.enabled = NV_FLOW_FALSE;
        e.velocityIsWorldSpace = NV_FLOW_TRUE;
        e.radiusIsWorldSpace = NV_FLOW_TRUE;
        e.temperature = e.fuel = e.burn = e.smoke = 0.f;
        e.coupleRateVelocity = e.coupleRateDivergence = 0.f;
        e.coupleRateTemperature = e.coupleRateFuel = e.coupleRateBurn = e.coupleRateSmoke = 0.f;
        g.sphPtr[size_t(k)] = &e;
    }
    g.box.assign(size_t(kCampFlameMax), NvFlowEmitterBoxParams_default);
    g.boxPtr.resize(size_t(kCampFlameMax));
    for (int k = 0; k < kCampFlameMax; ++k) {
        NvFlowEmitterBoxParams &b = g.box[size_t(k)];
        b.enabled = NV_FLOW_FALSE;
        b.velocityIsWorldSpace = NV_FLOW_TRUE;
        b.temperature = b.fuel = b.burn = b.smoke = 0.f;
        b.coupleRateTemperature = b.coupleRateFuel = b.coupleRateBurn = b.coupleRateSmoke = 0.f;
        b.isPhysicsCollision = NV_FLOW_TRUE;   // (a solid: the flame goes round it)
        b.coupleRateVelocity = 100.f;
        b.velocity = NvFlowFloat3{0.f, 0.f, 0.f};
        g.boxPtr[size_t(k)] = &b;
    }
}

void freeGrid(NvFlowLoader &loader, NvFlowContext *ctx, Grid &g) {
    if (!g.grid) return;
    loader.gridInterface.destroyGrid(ctx, g.grid);
    loader.gridParamsInterface.destroyGridParamsNamed(g.named);
    g.grid = nullptr, g.named = nullptr, g.gp = nullptr;
}

// one step: the params in, simulated, and the newest temperature readback the device has finished
bool simulate(NvFlowLoader &loader, NvFlowContextInterface &ci, NvFlowContext *ctx, Grid &g, double t, VdbScalar *temp) {
    NvFlowGridSimulateLayerParams *pSim = &g.sim;
    NvFlowGridOffscreenLayerParams *pOff = &g.off;
    NvFlowGridRenderLayerParams *pRen = &g.ren;
    ++g.version;
    NvFlowDatabaseTypeSnapshot ts[5] = {
        {g.version, &NvFlowGridSimulateLayerParams_NvFlowReflectDataType, (NvFlowUint8 **)&pSim, 1u},
        {g.version, &NvFlowGridEmitterSphereParams_NvFlowReflectDataType, (NvFlowUint8 **)g.sphPtr.data(), NvFlowUint64(g.sph.size())},
        {g.version, &NvFlowGridEmitterBoxParams_NvFlowReflectDataType, (NvFlowUint8 **)g.boxPtr.data(), NvFlowUint64(g.box.size())},
        {g.version, &NvFlowGridOffscreenLayerParams_NvFlowReflectDataType, (NvFlowUint8 **)&pOff, 1u},
        {g.version, &NvFlowGridRenderLayerParams_NvFlowReflectDataType, (NvFlowUint8 **)&pRen, 1u},
    };
    NvFlowDatabaseSnapshot snap = {g.version, ts, 5u};
    NvFlowGridParamsDescSnapshot gs = {snap, t, 1.f / kStepsPerSecond, NV_FLOW_FALSE, nullptr, 0u};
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
        return temp->ok;
    }
    return false;
}

// THE FIRES' EMITTERS for this step, each in its own place in the grid (x = k kFireGapM)
void layEmitters(Grid &g, const std::vector<CampFlameAsk> &ask, double t) {
    for (int k = 0; k < kCampFlameMax; ++k) {
        const bool on = k < int(ask.size());
        NvFlowEmitterSphereParams *e = &g.sph[size_t(k * kSph)];
        for (int q = 0; q < kSph; ++q) e[q].enabled = on ? NV_FLOW_TRUE : NV_FLOW_FALSE;
        NvFlowEmitterBoxParams &b = g.box[size_t(k)];
        b.enabled = NV_FLOW_FALSE;
        if (!on) continue;
        const CampFlameAsk &a = ask[size_t(k)];
        const float X = float(k) * kFireGapM;
        const float r = std::max(0.12f, 0.42f * std::min(a.halfX, a.halfZ));
        const float lean = 0.35f;   // (how much of the wind the draught takes -- the rest is the room's air, still)
        // [0] THE BED: low among the logs, the whole fire's heat and gas, breathing a little
        const float breathe = 1.0f + 0.12f * noise1(float(t) * 1.7f, 0x51u + uint32_t(k));
        e[0].position = NvFlowFloat3{X, a.logTop * 0.45f, 0.f};
        e[0].radius = r;
        e[0].temperature = campTemp() * breathe, e[0].fuel = campFuel() * breathe;
        e[0].coupleRateTemperature = e[0].coupleRateFuel = 6.f;
        e[0].velocity = NvFlowFloat3{a.leanX * lean, campRise(), a.leanZ * lean};
        e[0].coupleRateVelocity = 2.f;
        e[0].allocationScale = 1.5f;
        // [1..] THE POCKETS: each wanders among the logs and flares and dies on its own slow noise
        for (int p = 1; p <= kTongues; ++p) {
            const uint32_t salt = 0x9100u + uint32_t(k) * 16u + uint32_t(p);
            const float ang = 6.2831853f * (float(p) / float(kTongues)) + 0.8f * noise1(float(t) * 0.35f, salt);
            const float rr = 0.55f * r * (0.6f + 0.4f * noise1(float(t) * 0.5f, salt ^ 0x33u));
            const float flare = std::max(0.0f, noise1(float(t) * (1.1f + 0.3f * float(p)), salt ^ 0x77u));   // 0..1, half the time 0
            NvFlowEmitterSphereParams &pe = e[p];
            pe.position = NvFlowFloat3{X + rr * std::cos(ang), a.logTop * 0.6f, rr * std::sin(ang)};
            // A LOG, NOT A RING OF LOGS (user 2026-12-07: "I want you to have a fire animation on each log"): a long footprint
            // (the log -- 9 x 3 voxels) had its pockets in a ring 4 cm round its middle, one thin tongue; now they lie ALONG
            // it, end to middle to end, each wandering a little, and never quite die -- the whole log burns
            const bool longLog = a.halfX > 1.6f * a.halfZ && a.steakY < 0.0f;
            float flareFloor = 0.0f;
            if (longLog) {
                const float u = -1.0f + 2.0f * float(p - 1) / float(std::max(1, kTongues - 1));   // -1, 0, 1
                pe.position = NvFlowFloat3{X + u * 0.62f * a.halfX + 0.05f * noise1(float(t) * 0.5f, salt ^ 0x33u),
                                           a.logTop * 0.6f, 0.35f * a.halfZ * noise1(float(t) * 0.4f, salt ^ 0x55u)};
                flareFloor = 0.45f;
            }
            // A STEAK ON IT (user 2026-12-03: "when I put steak over the fire, have the flames come up around it, like it was
            // before"): the pockets out at its rim, just past its edges, so they lick up round it -- under the middle the
            // steak (the box below) holds the flame down
            if (a.steakY >= 0.0f) {
                const float c = std::cos(ang), sn = std::sin(ang);
                const float edge = 1.0f / std::max(std::fabs(c) / (a.steakHalfX + 0.07f), std::fabs(sn) / (a.steakHalfZ + 0.07f));
                pe.position = NvFlowFloat3{X + edge * c, a.steakY * 0.8f, edge * sn};
            }
            if (longLog) {   // (steady, and as wide as the log is deep -- and as big as its pile, gCampFlameGain)
                const float gain = std::clamp(gCampFlameGain[k], 0.2f, 1.5f);
                const float fl = flareFloor + (1.0f - flareFloor) * flare;
                pe.radius = std::max(0.12f, 0.9f * a.halfZ) * (0.8f + 0.3f * fl) * (0.6f + 0.4f * gain);
                pe.temperature = campTemp() * (0.8f + 0.6f * fl) * gain, pe.fuel = campFuel() * (0.8f + 0.8f * fl) * gain;
                pe.coupleRateTemperature = pe.coupleRateFuel = 4.f * fl;
                pe.velocity = NvFlowFloat3{a.leanX * lean, campRise() * (1.0f + fl), a.leanZ * lean};
                pe.coupleRateVelocity = 1.5f * fl;
                pe.allocationScale = 1.0f;
                continue;
            }
            pe.radius = 0.35f * r + 0.25f * r * flare;
            pe.temperature = campTemp() * (0.6f + 0.8f * flare), pe.fuel = campFuel() * (0.4f + 1.2f * flare);
            pe.coupleRateTemperature = pe.coupleRateFuel = 4.f * flare;
            pe.velocity = NvFlowFloat3{a.leanX * lean, campRise() * (1.0f + flare), a.leanZ * lean};
            pe.coupleRateVelocity = 1.5f * flare;
            pe.allocationScale = 1.0f;
        }
        // [kRoom] THE FLAME'S ROOM: from the logs to ~2 m up, nothing put in
        NvFlowEmitterSphereParams &h = e[kRoom];
        h.position = NvFlowFloat3{X, 1.0f, 0.f};
        h.radius = 1.1f;
        h.allocationScale = envF("V2_CAMP_ROOM", 1.0f);
        h.coupleRateSmoke = 0.001f;   // (a touch, so the grid keeps it as live room)
        // THE STEAK: a thin solid over the fire
        if (a.steakY >= 0.0f) {
            b.enabled = NV_FLOW_TRUE;
            b.position = NvFlowFloat3{X, a.steakY + 0.05f, 0.f};
            b.halfSize = NvFlowFloat3{a.steakHalfX, 0.05f, a.steakHalfZ};
        }
    }
}

// EACH FIRE'S BOX READ: each 10 cm cell the mean of the 8 sim cells in it
CampFlameCells readFire(VdbScalar &vt, const CampFlameAsk &a, int k) {
    CampFlameCells c;
    c.nx = std::max(1, a.nx), c.ny = std::max(1, a.ny), c.nz = std::max(1, a.nz);
    c.cell = 0.1f;
    c.temp.assign(size_t(c.nx) * size_t(c.ny) * size_t(c.nz), 0.0f);
    const float X = float(k) * kFireGapM;
    const float ox = X - 0.5f * float(c.nx) * c.cell, oz = -0.5f * float(c.nz) * c.cell;
    for (int y = 0; y < c.ny; ++y)
        for (int z = 0; z < c.nz; ++z)
            for (int x = 0; x < c.nx; ++x) {
                float s = 0.0f;
                for (int q = 0; q < 8; ++q)
                    s += vt.at(ox + (float(x) + 0.25f + 0.5f * float(q & 1)) * c.cell, (float(y) + 0.25f + 0.5f * float((q >> 1) & 1)) * c.cell,
                               oz + (float(z) + 0.25f + 0.5f * float(q >> 2)) * c.cell);
                s *= 0.125f;
                c.temp[size_t(x) + size_t(z) * size_t(c.nx) + size_t(y) * size_t(c.nx) * size_t(c.nz)] = s;
                c.maxT = std::max(c.maxT, s);
            }
    return c;
}

void workerMain() {
    State &s = st();
    NvFlowLoader loader = {};
    NvFlowLoaderInitDeviceAPI(&loader, flowLoaderError, nullptr, eNvFlowContextApi_vulkan);
    if (!loader.module_nvflow || !loader.module_nvflowext) {
        s.failed = true, s.run = false;
        return;
    }
    NvFlowDeviceManager *mgr = loader.deviceInterface.createDeviceManager(NV_FLOW_FALSE, nullptr, 0u);
    NvFlowDeviceDesc dd = {};
    dd.deviceIndex = 0u;
    dd.logPrint = flowLog;
    NvFlowDevice *dev = mgr ? loader.deviceInterface.createDevice(mgr, &dd) : nullptr;
    if (!dev) {
        std::printf("campfire flame: no Vulkan device for Flow -- the campfires burn without a flame\n");
        std::fflush(stdout);
        if (mgr) loader.deviceInterface.destroyDeviceManager(mgr);
        NvFlowLoaderDestroy(&loader);
        s.failed = true, s.run = false;
        return;
    }
    NvFlowDeviceQueue *queue = loader.deviceInterface.getDeviceQueue(dev);
    NvFlowContextInterface ci = {};
    NvFlowContextInterface_duplicate(&ci, loader.deviceInterface.getContextInterface(queue));
    NvFlowContext *ctx = loader.deviceInterface.getContext(queue);
    std::printf("campfire flame: NVIDIA Flow on its own Vulkan device -- %.0f cm cells, %.0f steps a second\n", double(campCell() * 100.f),
                double(kStepsPerSecond));
    std::fflush(stdout);

    Grid g;
    const auto t0 = std::chrono::steady_clock::now();
    auto next = t0;
    double lastFireT = -1e9;
    uint64_t readStep = 0;
    while (s.run.load()) {
        next += std::chrono::microseconds(int64_t(1e6 / kStepsPerSecond));
        std::this_thread::sleep_until(next);
        const auto ts0 = std::chrono::steady_clock::now();
        const double t = std::chrono::duration<double>(ts0 - t0).count();
        std::vector<CampFlameAsk> ask;
        {
            std::lock_guard<std::mutex> lk(s.mu);
            ask = s.ask;
        }
        if (int(ask.size()) > kCampFlameMax) ask.resize(size_t(kCampFlameMax));
        if (ask.empty()) {
            if (g.grid && t - lastFireT > kIdleS) {
                loader.deviceInterface.waitIdle(queue);
                freeGrid(loader, ctx, g);
                s.gridLive = false;
                std::lock_guard<std::mutex> lk(s.mu);
                s.front.reset();
                std::printf("campfire flame: no fire for %.0f s -- the Flow grid given back\n", t - lastFireT);
                std::fflush(stdout);
            }
            if (!g.grid) continue;
        } else {
            lastFireT = t;
        }
        if (!g.grid) {
            makeGrid(loader, ci, ctx, g);
            s.gridLive = true;
        }
        layEmitters(g, ask, t);
        VdbScalar vt;
        const bool ok = simulate(loader, ci, ctx, g, t, &vt);
        NvFlowUint64 flushed = 0;
        if (loader.deviceInterface.flush(queue, &flushed, nullptr, nullptr)) {
            std::printf("campfire flame: Flow's device was reset -- the flames stop\n");
            std::fflush(stdout);
            s.failed = true;
            break;
        }
        // READ EVERY STEP: 24 a second, a new mesh each (user 2026-12-03: "make it 24" -- it was every other of 30, 15)
        if (ok) {
            auto out = std::make_shared<CampFlames>();
            out->step = ++readStep;
            out->fire.reserve(ask.size());
            for (int k = 0; k < int(ask.size()); ++k) out->fire.push_back(readFire(vt, ask[size_t(k)], k));
            std::lock_guard<std::mutex> lk(s.mu);
            s.front = std::move(out);
        }
        s.steps.fetch_add(1);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts0).count();
        s.stepMs = 0.9 * s.stepMs.load() + 0.1 * ms;
    }
    loader.deviceInterface.waitIdle(queue);
    freeGrid(loader, ctx, g);
    NvFlowUint64 f = 0;
    loader.deviceInterface.flush(queue, &f, nullptr, nullptr);
    loader.deviceInterface.waitIdle(queue);
    loader.deviceInterface.destroyDevice(mgr, dev);
    loader.deviceInterface.destroyDeviceManager(mgr);
    NvFlowLoaderDestroy(&loader);
}
#endif

}  // namespace

void campFlameAsk(const std::vector<CampFlameAsk> &fires) {
#if V2_HAS_FLOW
    State &s = st();
    if (s.failed.load()) return;
    {
        std::lock_guard<std::mutex> lk(s.mu);
        s.ask = fires;
    }
    // THE THREAD AND ITS DEVICE ONLY ONCE A FIRE BURNS (most sessions never light one)
    if (!fires.empty() && !s.run.load() && !s.worker.joinable()) {
        if (std::getenv("V2_NO_CAMP_FLOW")) return;
        s.run = true;
        s.worker = std::thread(workerMain);
    }
#else
    (void)fires;
#endif
}

std::shared_ptr<const CampFlames> campFlames() {
    State &s = st();
    std::lock_guard<std::mutex> lk(s.mu);
    return s.front;
}

void campFlameStop() {
    State &s = st();
    s.run = false;
    if (s.worker.joinable()) s.worker.join();
}

void campFlameDescribe(char *out, int n) {
    State &s = st();
    std::snprintf(out, size_t(n), "campfire flame: %s, %llu steps, %.2f ms a step, grid %s", s.failed.load() ? "FAILED" : (s.run.load() ? "Flow live" : "off"),
                  (unsigned long long)s.steps.load(), s.stepMs.load(), s.gridLive.load() ? "made" : "none");
}

}  // namespace v2
