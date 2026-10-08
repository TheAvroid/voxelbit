// ---------------------------------------------------------------------------
// world_wind.cpp -- NVIDIA Flow driving the wind round the player. See
// world_wind.h for what and why; the recipe is Flow's own StandaloneTest.cpp
// (source/nvfloweditor), proved first in a standalone probe on 2026-10-05.
// ---------------------------------------------------------------------------
#include "world/world_wind.h"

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


// startup stages, timed -- V2_WIND_LOG only
void windStage(const char *what) {
    static const bool log = std::getenv("V2_WIND_LOG") != nullptr;
    static const auto t0 = std::chrono::steady_clock::now();
    if (!log) return;
    std::printf("wind: %-22s %.0f ms\n", what,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    std::fflush(stdout);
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
        if (s.steps.fetch_add(1) == 0) windStage("first step");
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts0).count();
        s.stepMs = 0.9 * s.stepMs.load() + 0.1 * ms;
    }

    loader.deviceInterface.waitIdle(queue);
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

WindField &windField() {
    static WindField w;
    return w;
}

}  // namespace v2
