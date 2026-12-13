// =====================================================================================================================
// REDSTONE.BAT -- the lever, the red wire and the lightbulb on the white deck. What it is and why: ui/redstone.h.
// Only under V2_REDSTONE (".bat files/redstone.bat"); every other launcher never reaches any of this.
// =====================================================================================================================
#include "platform/app_unit.h"
#include "ui/redstone.h"
#include "voxel/vox.h"
#include "core/assetroot.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace v2 {

int craftableIndexOf(const char *key);   // (ui/app_room.cpp: a kCraftables entry by its key, spaces as '_'; -1 none)

namespace {

// THE ROW, in the deck's 1 m cells (the rules are every 10th voxel from the deck's corner, so cell k's floor runs from
// k + 0.1 to k + 1.0 m and its middle is k + 0.55): the lever in cell 4, the wire, the bulb -- all on row 8, the middle of
// the 16 m deck
constexpr int kLeverCell = 4, kBulbCell = 14, kRowCell = 8;
constexpr float kCellMid = 0.55f;

// THE BULB at x 11.25 (11.1..11.4, on the voxel grid) -- a third nearer than the first 14.55 (user 2026-12-12: "reduce the
// distance of the bulb by a third": lever to bulb 10 m -> 6.7 m)
constexpr float kBulbMidX = 11.25f;   // (the bulb's middle, m from the deck's corner)
constexpr int kWireW = 1;   // voxels across (1 x 1: one voxel wide, one high -- user 2026-12-12 "make the wire 1x1")
// ...ONE VOXEL AT A TIME (user 2026-12-12: "make the lit up wire travel one voxel at a time, not in chunks"): the wire is
// kWireN voxels, from the lever base's end (x 4.8) to the bulb's screw (x 11.2 -- the bulb is 11.1..11.4 and its screw the
// middle voxel; the old 4-voxel end stub ran under it and out the back), each voxel its own state. Drawn as RUNS -- each
// stretch of one state in pieces of 1, 2, 4 ... 64 voxels (kRunLens), so a run is at most 7 slots. (Not one voxel stretched:
// the tracer does not normalise a hit's normal, so a scaled instance would light its end faces wrong.)
constexpr float kWireX0 = 4.8f;
constexpr int kWireN = 64;
constexpr int kRunLens[7] = {1, 2, 4, 8, 16, 32, 64};
// THE MODELS AS THIS CODE MAKES THEM. kRsVer is compiled in; gRsMadeVer is a static -- a reload binds it to the running
// game's copy (only a NEW static starts fresh), so it remembers what the rig was made by, and a reload whose kRsVer differs
// makes the rig over. BUMP kRsVer WHEN THE MODELS' SHAPES CHANGE. (2026-12-12: a bool set on make did it once, and then
// two more reloads kept the old 4-voxel end stub.)
// ...AND THE WIRE IN FIXED CELLS (user 2026-12-12, v2_edit_000: "still not clean" -- the dark wire just ahead of the power
// smeared into blocks): the runs above re-cut the wire every step, so a SLOT jumped along it from one piece to the next and
// place() read that jump as MOTION -- Ray Reconstruction dragged the old picture along it (the deck tree's lesson, 11-28).
// Now 32 cells of 2 voxels, each slot ALWAYS at its own cell; a cell only swaps between four models -- off/off, lit/off,
// off/lit, lit/lit (bit 0 the lever-side voxel) -- so nothing moves and the power still goes a voxel a step. (gRsRun kept:
// a running game's run models are given back by it.)
constexpr int kCellVox = 2, kCellN = 64 / kCellVox;
static int gRsPair[4] = {-1, -1, -1, -1};
constexpr int kRsVer = 2;
static int gRsMadeVer = 0;
static int gRsRun[2][7] = {{-1, -1, -1, -1, -1, -1, -1}, {-1, -1, -1, -1, -1, -1, -1}};   // [lit][kRunLens index] -> model

// THE COLOURS. Redstone dust's own: a dark, dull red unpowered and a bright red powered -- each its OWN exact colour
// (addFlyerModel with matchTol 0), so the lit one's material is nothing else's and only the wire glows by it.
constexpr std::array<uint8_t, 4> kWireOffRgb{98, 9, 6, 255}, kWireOnRgb{255, 38, 14, 255};
constexpr std::array<uint8_t, 4> kBulbGlowRgb{255, 231, 146, 255};
// ...and how bright they burn (the tracer's emitter radiance: the car's tail light is 4.0, 0.33, 0.22)
const Vec3 kWireGlow(1.9f, 0.06f, 0.02f), kBulbGlow(6.0f, 4.9f, 2.4f);

// THE LIT BULB IS A LAMP (user 2026-12-12: "the objects are noisy, just like in the past" -- "happening when the lever is
// turned on with the lightbulb"): as an every-bounce emitter it lit the deck only where a random bounce happened to find
// its few glass voxels -- grain on everything round it. Now it is the tracer's point light, as a level's pendants are (one
// sample straight at it and one shadow ray -- TraceLights), its glass drawn by the bulb-material test at the same radiance
const Vec3 kBulbLamp(10.0f, 8.6f, 6.0f);
constexpr float kBulbLampR = 0.12f;    // the glass, ~3 voxels across
constexpr float kBulbLampY = 0.30f;    // the glass's middle over the floor (its layers 1..4 of 5)
// THE HANDLE SET DEEPER IN ITS BASE (user 2026-12-12: "put the handle deeper inthe the base"): its foot a voxel down into
// the slab rather than standing on top of it -- HALF a voxel ("do half a voxel")
constexpr float kHandleSinkM = 0.05f;
constexpr float kTilt = 0.70f;        // the handle's lean either way, radians (~40 degrees, as Minecraft's)
constexpr float kFlipRate = 14.0f;    // radians a second -- a flip takes ~0.1 s

double tickSeconds() {
    static const double t = [] {
        const char *e = std::getenv("V2_REDSTONE_TICK");
        const double v = e ? std::atof(e) : 0.1;
        return v > 0.005 ? v : 0.1;
    }();
    return t;
}

double voxelSeconds() { return tickSeconds() / 10.0; }   // (one voxel's step -- a tick is a metre, 10 voxels)

double nowS() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

VoxModel strip(int len, const std::array<uint8_t, 4> &rgb) {
    VoxModel m;
    m.sx = len, m.sy = kWireW, m.sz = 1;   // (.vox axes: x across, y the depth -- world z --, z up)
    m.m.assign(size_t(len) * size_t(kWireW), 1);
    m.pal[0] = rgb;
    return m;
}

// The voxels of `src` in [x0,x1) x [y0,y1) x [z0,z1) whose layer test passes, cropped to their own box
template <class Keep>
VoxModel cropOf(const VoxModel &src, Keep keep, bool swapXY) {
    int lo[3] = {1 << 30, 1 << 30, 1 << 30}, hi[3] = {-1, -1, -1};
    for (int z = 0; z < src.sz; ++z)
        for (int y = 0; y < src.sy; ++y)
            for (int x = 0; x < src.sx; ++x)
                if (src.at(x, y, z) && keep(x, y, z)) {
                    lo[0] = std::min(lo[0], x), lo[1] = std::min(lo[1], y), lo[2] = std::min(lo[2], z);
                    hi[0] = std::max(hi[0], x), hi[1] = std::max(hi[1], y), hi[2] = std::max(hi[2], z);
                }
    VoxModel out;
    out.pal = src.pal;
    if (hi[0] < 0) return out;
    const int nx = hi[0] - lo[0] + 1, ny = hi[1] - lo[1] + 1, nz = hi[2] - lo[2] + 1;
    out.sx = swapXY ? ny : nx, out.sy = swapXY ? nx : ny, out.sz = nz;
    out.m.assign(size_t(out.sx) * size_t(out.sy) * size_t(out.sz), 0);
    for (int z = 0; z < nz; ++z)
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x) {
                const int sx = lo[0] + x, sy = lo[1] + y, sz = lo[2] + z;
                const uint8_t v = src.at(sx, sy, sz);
                if (!v || !keep(sx, sy, sz)) continue;
                const int ox = swapXY ? y : x, oy = swapXY ? x : y;
                out.m[size_t(ox) + size_t(oy) * size_t(out.sx) + size_t(z) * size_t(out.sx) * size_t(out.sy)] = v;
            }
    return out;
}

}  // namespace

// (the two glow colours, minted early in the load -- app_load.cpp -- while the shared table still has room)
std::vector<std::array<uint8_t, 4>> ForestApp::redstoneGlowRgb() { return {kWireOnRgb, kBulbGlowRgb}; }

bool ForestApp::redstoneOn() {
    static const bool on = [] {
        const char *e = std::getenv("V2_REDSTONE");
        return e && *e && *e != '0';
    }();
    return on;
}

void ForestApp::buildRedstone() {
    RedstoneRig &r = redstone_;
    r.tried = true;
    std::string err;

    // -- THE LEVER: BitClient's, split into its stone base and its handle ------------------------------------------
    // (the base = every layer up to the widest one's top -- in lever.vox the 3 x 5 slab two voxels thick; the handle =
    //  the column of wood and its tip above it). The base turned so its long side runs along the wire (world x).
    VoxModel base, handle;
    {
        std::vector<VoxModel> all;
        const std::string path = asset("bitclient/vox/lever.vox");
        if (voxLoadAll(path, &all, &err) && !all.empty() && all[0].sx > 0) {
            const VoxModel &L = all[0];
            int baseTop = -1;
            for (int z = 0; z < L.sz; ++z) {
                int n = 0;
                for (int y = 0; y < L.sy; ++y)
                    for (int x = 0; x < L.sx; ++x) n += L.at(x, y, z) ? 1 : 0;
                if (n > 1) baseTop = z;
            }
            base = cropOf(L, [&](int, int, int z) { return z <= baseTop; }, /*swapXY=*/true);
            handle = cropOf(L, [&](int, int, int z) { return z > baseTop; }, false);
            std::printf("v2: redstone -- lever %s: base %d x %d x %d, handle %d x %d x %d voxels\n", path.c_str(),
                        base.sx, base.sy, base.sz, handle.sx, handle.sy, handle.sz);
        } else {
            std::fprintf(stderr, "v2: redstone -- no lever at %s (%s): a plain one instead\n", path.c_str(), err.c_str());
        }
        if (base.sx <= 0) {   // (a plain cobblestone slab)
            base.sx = 5, base.sy = 3, base.sz = 2;
            base.m.assign(30, 1);
            base.pal[0] = {125, 125, 125, 255};
        }
        if (handle.sx <= 0) {   // (a plain stick)
            handle.sx = handle.sy = 1, handle.sz = 5;
            handle.m.assign(5, 1);
            handle.pal[0] = {154, 122, 75, 255};
        }
    }
    // -- THE BULB: the user's lightbulb.vox, its first model, as drawn (off); lit, its glass one colour that glows --------
    VoxModel bulb, bulbLit;
    {
        std::vector<VoxModel> all;
        const std::string path = asset("source/wip/technology/lightbulb.vox");
        if (voxLoadAll(path, &all, &err) && !all.empty() && all[0].sx > 0) {
            bulb = cropOf(all[0], [](int, int, int) { return true; }, false);
            std::printf("v2: redstone -- bulb %s: %d x %d x %d voxels\n", path.c_str(), bulb.sx, bulb.sy, bulb.sz);
        } else {
            std::fprintf(stderr, "v2: redstone -- no lightbulb at %s (%s): a plain one instead\n", path.c_str(), err.c_str());
            bulb.sx = bulb.sy = 3, bulb.sz = 5;
            bulb.m.assign(45, 0);
            bulb.pal[0] = {250, 214, 55, 255}, bulb.pal[1] = {110, 110, 110, 255};
            for (int z = 0; z < 5; ++z)
                for (int y = 0; y < 3; ++y)
                    for (int x = 0; x < 3; ++x) {
                        const bool mid = x == 1 && y == 1;
                        if (z == 0 && mid) bulb.m[size_t(x + y * 3 + z * 9)] = 2;
                        else if ((z == 1 || z == 4) && mid) bulb.m[size_t(x + y * 3 + z * 9)] = 1;
                        else if (z == 2 || z == 3) bulb.m[size_t(x + y * 3 + z * 9)] = 1;
                    }
        }
        // ...lit: everything over its bottom layer (the screw base stays as it is) in one new entry, the glow's
        bulbLit = bulb;
        int freeE = 0;
        for (int e = 254; e >= 1 && !freeE; --e) {
            bool used = false;
            for (uint8_t v : bulb.m) used = used || v == e;
            if (!used) freeE = e;
        }
        if (!freeE) freeE = 255;
        bulbLit.pal[size_t(freeE) - 1] = kBulbGlowRgb;
        for (int z = 1; z < bulbLit.sz; ++z)
            for (int i = 0; i < bulbLit.sx * bulbLit.sy; ++i) {
                uint8_t &v = bulbLit.m[size_t(i) + size_t(z) * size_t(bulbLit.sx) * size_t(bulbLit.sy)];
                if (v) v = uint8_t(freeE);
            }
    }

    // -- THE GLOW COLOURS GET IDS OF THEIR OWN, IN THE SHARED TABLE (as the caves' amethyst, app_cave.cpp) ---------------
    // An emitter is keyed by material id. A colour the full shared table refuses lands in the model's PRIVATE table, and a
    // private slot's number is the same number in every other model -- the first try (2026-12-12) made private 251 glow,
    // so the dark wire, the lever's stripes and the bulb lit too, lever off or on. Minted here, sent to those ids by
    // forceModelColour while the models load, kept from every other model (setNoShare).
    const auto glowId = [&](const std::array<uint8_t, 4> &c) -> uint8_t {
        bool refused = false;
        const uint8_t id = world_.palette.forModelColor(c, /*conifer=*/false, /*exact=*/true, 0, false, &refused);
        if (id == mat::AIR || refused) return uint8_t(mat::AIR);
        world_.noteHeldMtl(id);
        world_.palette.setNoShare(id);
        return id;
    };
    r.wireOnMtl = glowId(kWireOnRgb);
    r.bulbOnMtl = glowId(kBulbGlowRgb);
    world_.uploadMaterials();
    const size_t forcedWas = world_.forcedColour_.size();
    if (r.wireOnMtl != mat::AIR) world_.forceModelColour(kWireOnRgb[0], kWireOnRgb[1], kWireOnRgb[2], r.wireOnMtl);
    if (r.bulbOnMtl != mat::AIR) world_.forceModelColour(kBulbGlowRgb[0], kBulbGlowRgb[1], kBulbGlowRgb[2], r.bulbOnMtl);

    // -- THE MODELS, in one batch ------------------------------------------------------------------------------------
    world_.beginFlyerBatch();
    int sx = 0, sy = 0, sz = 0;
    r.leverBase = world_.addFlyerModel(base, "redstone lever base", &sx, &sy, &sz, false, 0);
    r.leverHandle = world_.addFlyerModel(handle, "redstone lever handle", &sx, &sy, &sz, false, 0);
    r.bulbOff = world_.addFlyerModel(bulb, "redstone bulb", &sx, &sy, &sz, false, 0);
    r.bulbOn = world_.addFlyerModel(bulbLit, "redstone bulb lit", &sx, &sy, &sz, false, 0);
    for (int k = 0; k < 3; ++k) r.wireOff[k] = r.wireOn[k] = -1;   // (the old metre pieces: not made any more)
    for (int st = 0; st < 4; ++st) {   // (a 2-voxel cell: entry 1 the dark red, entry 2 the lit; bit k = voxel k lit)
        VoxModel c = strip(kCellVox, kWireOffRgb);
        c.pal[1] = kWireOnRgb;
        for (int k = 0; k < kCellVox; ++k) c.m[size_t(k)] = (st >> k) & 1 ? 2 : 1;
        gRsPair[st] = world_.addFlyerModel(c, "redstone wire cell", &sx, &sy, &sz, false, 0);
    }
    world_.endFlyerBatch();
    world_.forcedColour_.resize(forcedWas);
    // ...AND THEIR OWN COLOUR TABLES (a model made in play has none until this -- its private ids would be read in the
    //    wood's table: the campfire's green and purple logs, 2026-12-03; here a peach wire and orange-striped lever)
    world_.assignModelTables();
    // (world axes: .vox x -> x, .vox z -> up, .vox y -> z)
    r.baseX = base.sx, r.baseY = base.sz, r.baseZ = base.sy;
    r.handleX = handle.sx, r.handleY = handle.sz, r.handleZ = handle.sy;
    r.bulbX = bulb.sx, r.bulbY = bulb.sz, r.bulbZ = bulb.sy;

    bool ok = r.leverBase >= 0 && r.leverHandle >= 0 && r.bulbOff >= 0 && r.bulbOn >= 0;
    for (int st = 0; st < 4; ++st) ok = ok && gRsPair[st] >= 0;
    if (!ok) {
        std::fprintf(stderr, "v2: redstone -- a model failed to build; nothing on the deck\n");
        return;
    }
    // -- THE GLOW: those two ids in the tracer's emitter table --------------------------------------------------------
    {
        const bool ew = r.wireOnMtl != mat::AIR && tracer_.addEmitter(r.wireOnMtl, kWireGlow);
        const bool eb = r.bulbOnMtl != mat::AIR;   // (a LAMP now, not an emitter -- publishRedstone, kBulbLamp)
        std::printf("v2: redstone -- wire lit material %d (%s), bulb glass %d (%s); %d voxels, one every %.4f s\n",
                    int(r.wireOnMtl), ew ? "glows" : "NO GLOW", int(r.bulbOnMtl), eb ? "glows" : "NO GLOW", kWireN,
                    voxelSeconds());
    }
    r.powered.assign(size_t(kWireN), 0);
    r.built = true;
    gRsMadeVer = kRsVer;
    r.builtT = nowS();
    if (const char *e = std::getenv("V2_REDSTONE_FLIP_AT")) r.flipAt = std::atof(e);
    std::fflush(stdout);
}

void ForestApp::publishRedstone() {
    RedstoneRig &r = redstone_;
    if (r.built && gRsMadeVer != kRsVer) {   // (a live reload: the old models given back, made again as this code draws them)
        for (int m : {r.leverBase, r.leverHandle, r.bulbOff, r.bulbOn, r.wireOff[0], r.wireOff[1], r.wireOff[2], r.wireOn[0],
                      r.wireOn[1], r.wireOn[2]})
            world_.releaseFlyerModel(m);
        for (int l = 0; l < 2; ++l)
            for (int k = 0; k < 7; ++k)
                if (gRsMadeVer == 1) world_.releaseFlyerModel(gRsRun[l][k]), gRsRun[l][k] = -1;   // (version 1's runs)
        for (int st = 0; st < 4; ++st)
            if (gRsMadeVer >= 2) world_.releaseFlyerModel(gRsPair[st]);
        const bool lever = r.leverOn;
        r.tried = r.built = false;
        buildRedstone();
        r.leverOn = lever;   // (the lever as it was; the power runs out again from it)
        std::printf("live: redstone -- models made again (version %d: the wire %d voxels, one at a time)\n", kRsVer, kWireN);
        std::fflush(stdout);
    }
    if (!r.tried) buildRedstone();
    if (!r.built) return;

    // -- THE CLOCK, AND THE SIGNAL: each step every voxel takes the state the voxel before it had (the first the lever's)
    //    -- so power goes out one voxel a step, and drains back the same way when the lever goes off. A step is a tenth
    //    of the redstone tick: still a metre a tick, as the pieces went ------------------------------------------------
    const double t = nowS();
    const double dt = r.lastT < 0.0 ? 0.0 : std::clamp(t - r.lastT, 0.0, 0.25);
    r.lastT = t;
    // ...OR BY A FILE (a test in the player's own running game, no input sent to it): engine\build-live\redstone-flip
    //    appearing flips the lever once and is deleted -- looked for four times a second
    {
        static double gRsFlipLook = 0.0;
        static const std::string gRsFlipPath = asset("engine/build-live/redstone-flip");
        if (t - gRsFlipLook > 0.25) {
            gRsFlipLook = t;
            if (std::remove(gRsFlipPath.c_str()) == 0) {
                r.leverOn = !r.leverOn;
                std::printf("v2: redstone -- lever %s (redstone-flip file)\n", r.leverOn ? "ON" : "off");
                std::fflush(stdout);
            }
        }
    }
    if (r.flipAt >= 0.0 && t - r.builtT >= r.flipAt) {   // (a headless look: the lever flipped by the clock)
        r.flipAt = -1.0;
        r.leverOn = !r.leverOn;
        std::printf("v2: redstone -- lever %s (V2_REDSTONE_FLIP_AT)\n", r.leverOn ? "ON" : "off");
        std::fflush(stdout);
    }
    const double vstep = voxelSeconds();
    if (r.powered.size() != size_t(kWireN)) r.powered.assign(size_t(kWireN), 0);
    r.tickAcc += dt;
    while (r.tickAcc >= vstep) {
        r.tickAcc -= vstep;
        for (int i = kWireN - 1; i > 0; --i) r.powered[size_t(i)] = r.powered[size_t(i) - 1];
        r.powered[0] = r.leverOn ? 1 : 0;
    }
    const bool lit = r.powered[size_t(kWireN) - 1] != 0;
    if (lit != r.bulbLit) {
        r.bulbLit = lit;
        std::printf("v2: redstone -- bulb %s\n", lit ? "ON" : "off");
        std::fflush(stdout);
    }
    // ...the handle swings over to its side
    {
        const float want = r.leverOn ? -kTilt : kTilt, step = kFlipRate * float(dt);
        r.handleAngle += std::clamp(want - r.handleAngle, -step, step);
    }

    // -- WHERE EVERYTHING STANDS ---------------------------------------------------------------------------------------
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const float fy = World::stageFloorY(), x0 = World::stageMinX(), z0 = World::stageMinZ();
    const float cz = z0 + float(kRowCell) + kCellMid;
    int slot = kDeckKitSlot0;
    // the lever's base, on its cell's middle
    const float lx = x0 + float(kLeverCell) + kCellMid;
    world_.setFlyerInstance(slot++, r.leverBase, kI, lx - 0.5f * float(r.baseX) * VOXEL_M, fy,
                            cz - 0.5f * float(r.baseZ) * VOXEL_M, nullptr, true);
    // the handle, turned about the middle of its foot, which sits on the base's top
    {
        const float c = std::cos(r.handleAngle), s = std::sin(r.handleAngle);
        const float m[9] = {c, -s, 0.0f, s, c, 0.0f, 0.0f, 0.0f, 1.0f};
        const Vec3 pl(0.5f * float(r.handleX) * VOXEL_M, 0.0f, 0.5f * float(r.handleZ) * VOXEL_M);   // its foot
        const Vec3 pw(lx, fy + float(r.baseY) * VOXEL_M - kHandleSinkM, cz);
        const Vec3 mp(m[0] * pl.x + m[1] * pl.y + m[2] * pl.z, m[3] * pl.x + m[4] * pl.y + m[5] * pl.z,
                      m[6] * pl.x + m[7] * pl.y + m[8] * pl.z);
        world_.setFlyerInstance(slot++, r.leverHandle, m, pw.x - mp.x, pw.y - mp.y, pw.z - mp.z, nullptr, true);
    }
    // the wire: kCellN fixed cells, each in its own slot always (see kCellVox)
    for (int c = 0; c < kCellN; ++c) {
        int st = 0;
        for (int k = 0; k < kCellVox; ++k) st |= r.powered[size_t(c * kCellVox + k)] ? (1 << k) : 0;
        world_.setFlyerInstance(slot++, gRsPair[st], kI, x0 + kWireX0 + float(c * kCellVox) * VOXEL_M, fy,
                                cz - 0.5f * float(kWireW) * VOXEL_M, nullptr, true);
    }
    // the bulb, at the wire's end
    {
        const float bx = x0 + kBulbMidX;
        world_.setFlyerInstance(slot++, r.bulbLit ? r.bulbOn : r.bulbOff, kI, bx - 0.5f * float(r.bulbX) * VOXEL_M, fy,
                                cz - 0.5f * float(r.bulbZ) * VOXEL_M, nullptr, true);
    }
    // ...AND ITS LIGHT (app_frame.cpp's light block leaves the list to this on the redstone deck). The old every-bounce
    //    emitter taken out first: a running game made before this still has it
    tracer_.removeEmitter(r.bulbOnMtl);
    if (r.bulbLit && r.bulbOnMtl != mat::AIR) {
        const Vec3 at(x0 + kBulbMidX, fy + kBulbLampY, cz);
        tracer_.bulbs.assign(1, at);
        tracer_.bulbGain.assign(1, 1.0f);
        tracer_.bulbPos = at;
        tracer_.bulbRadius = kBulbLampR;
        tracer_.bulbRadiance = kBulbLamp;
        tracer_.bulbMtl = r.bulbOnMtl;
    } else {
        tracer_.bulbs.clear();
        tracer_.bulbGain.clear();
        tracer_.bulbMtl = 0xFFFFFFFFu;   // kNoBulb
    }
    // ...AND EVERY KIT SLOT AFTER IT EMPTY (user 2026-12-12, a third shorter: "remove the old bulb and the old wire" -- the
    //    longer rig's last pieces and its bulb stayed on in the slots the shorter one no longer reaches)
    for (int s = slot; s < kDeckKitSlot0 + kDeckKitSlots; ++s)
        world_.setFlyerInstance(s, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
    world_.flushFlyerInstances();
    // THE DECK'S BARREL (user 2026-12-12: "make me an iron and diamond version of the stone pickaxe. put it in a barrel on
    //    redstone.bat. do the axe too, so 4 objects in the barrel"): set down once, a couple of metres to the right of where
    //    you stand, holding the four (and not the flint and the apple a new barrel gets -- the stocking's mark written
    //    first). Saved with the rest (saveBarrels): what you take out stays out; looked for once a run
    static bool gRsBarrelLooked = false;
    world_.stageBarrelSlots = true;   // (the deck draws only its own slots -- World::withStageMask)
    if (!gRsBarrelLooked && barrelModel_[0] >= 0) {
        gRsBarrelLooked = true;
        const float bx = x0 + 5.0f, bz = z0 + 11.2f;
        int at = -1;
        for (size_t q = 0; q < barrels_.size(); ++q)
            if (std::fabs(float(barrels_[q].wx) - bx) < 1.5f && std::fabs(float(barrels_[q].wz) - bz) < 1.5f) at = int(q);
        const bool there = at >= 0;
        // ...TOPPED UP EACH RUN (a launch starts with nothing in hand: a tool taken out last time would be gone for good) --
        //    every one of the eight (2026-12-12: + the shovels and hoes) you are not carrying and it does not hold goes back in
        if (there) {
            int added = 0;
            for (const char *key : {"iron_pick", "iron_axe", "iron_shovel", "iron_hoe", "diamond_pick", "diamond_axe", "diamond_shovel", "diamond_hoe", "diamond_knife"}) {
                const int c = craftableIndexOf(key);
                if (c < 0) continue;
                std::string name(key);
                std::replace(name.begin(), name.end(), '_', ' ');
                bool carried = false, held = false;
                for (int i = 0; i < held_.count(); ++i)
                    carried |= held_.tool(i).name && name == held_.tool(i).name && held_.tool(i).carried;
                for (const auto &it : barrels_[size_t(at)].items) held |= it.first == c && it.second > 0;
                if (!carried && !held) barrels_[size_t(at)].items.push_back({c, 1}), ++added;
            }
            if (added) {
                barrelDirty_ = true;
                saveBarrels();
                std::printf("v2: redstone -- %d tool(s) back in the deck's barrel\n", added);
                std::fflush(stdout);
            }
        }
        if (!there && int(barrels_.size()) < kBarrelSlots - 1) {
            if (const char *base = std::getenv("LOCALAPPDATA"); base && *base) {
                const std::string mark = std::string(base) + (opt_.playerSaves ? "\\voxelbit-barrels-stocked.txt"
                                                                                : "\\voxelbit-barrels-stocked-dev.txt");
                if (FILE *mf = std::fopen(mark.c_str(), "ab")) std::fclose(mf);
            }
            PlacedBarrel b;
            b.kind = 0;
            b.onGround = false;   // (on the deck, not the terrain: it stays put)
            b.yaw = 3.0f * 1.5707963f;   // (its +x side toward you -- barrelSpot's quarter turn for a barrel ahead along +x)
            const float ex = float(barrelSx_[0]) * VOXEL_M, ez = float(barrelSz_[0]) * VOXEL_M;
            b.wx = double(std::floor((bx - 0.5f * ex) / VOXEL_M + 0.5f) * VOXEL_M + 0.5f * ex);
            b.wz = double(std::floor((bz - 0.5f * ez) / VOXEL_M + 0.5f) * VOXEL_M + 0.5f * ez);
            b.y = fy + VOXEL_M;
            for (const char *key : {"iron_pick", "iron_axe", "iron_shovel", "iron_hoe", "diamond_pick", "diamond_axe", "diamond_shovel", "diamond_hoe", "diamond_knife"})
                if (const int c = craftableIndexOf(key); c >= 0) b.items.push_back({c, 1});
            barrels_.push_back(b);
            barrelDirty_ = true;
            saveBarrels();
            std::printf("v2: redstone -- the deck's barrel, %zu tool(s) in it\n", b.items.size());
            std::fflush(stdout);
        }
    }
}

bool ForestApp::redstoneClick(const Vec3 &eye, const Vec3 &dir) {
    if (!redstoneOn() || !world_.staged() || !redstone_.built) return false;
    // the lever's box, its handle's sweep included, a little grown so a click on it is easy
    const float fy = World::stageFloorY(), x0 = World::stageMinX(), z0 = World::stageMinZ();
    const float lx = x0 + float(kLeverCell) + kCellMid, cz = z0 + float(kRowCell) + kCellMid;
    const float lo[3] = {lx - 0.40f, fy, cz - 0.25f}, hi[3] = {lx + 0.40f, fy + 0.75f, cz + 0.25f};
    const float o[3] = {eye.x, eye.y, eye.z}, d[3] = {dir.x, dir.y, dir.z};
    float tn = 0.0f, tf = 6.0f;   // (in reach: 6 m)
    for (int a = 0; a < 3; ++a) {
        if (std::fabs(d[a]) < 1e-6f) {
            if (o[a] < lo[a] || o[a] > hi[a]) return false;
            continue;
        }
        float t1 = (lo[a] - o[a]) / d[a], t2 = (hi[a] - o[a]) / d[a];
        if (t1 > t2) std::swap(t1, t2);
        tn = std::max(tn, t1), tf = std::min(tf, t2);
        if (tn > tf) return false;
    }
    redstone_.leverOn = !redstone_.leverOn;
    std::printf("v2: redstone -- lever %s\n", redstone_.leverOn ? "ON" : "off");
    std::fflush(stdout);
    return true;
}

}  // namespace v2
