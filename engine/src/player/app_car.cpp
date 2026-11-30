// ---------------------------------------------------------------------------
// app_car.cpp -- the BODIES of the ForestApp methods declared in player/app_car.inl: THE CAR.
//
// (user 2026-11-10, fps.bat's race track: "let the player right click on the car to enter it. then using the wasds to
//  navigate. w to go forward... a and d keys to turn and s to reverse" + "instead of the car being lime green make it
//  red" + "make the wheels turn off grid")
//
// Read the .inl first. The model axes (World's flyer models, toWorldWhole): x across, y up, z ALONG -- the car's nose at
// z 0, so the model's +z points backward (`into` = -forward). Every offset below is in the model's voxels, measured off
// the Desktop lambo.vox by tools/car_parts.py.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include "world/world_wind.h"
#include "core/physrules.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <unordered_set>
#include <future>
#include <utility>

namespace v2 {
// (player/app_actions.cpp's: the streamed ground's voxels in a ball, read before a dig takes them)
uint8_t clipSpoil(const ClipGround &clip, const Vec3 &p, int r, std::vector<uint8_t> *vol, int *n, Vec3 *at, uint32_t *matBase);
static bool carLightsOnAt(float sunElevDeg);   // (the car's lights by day and night -- see publishCarLights)
template <class CarT> static bool carBrakeLampOf(const CarT &c);

namespace {
// A VEHICLE'S FRAME (the model's x right, y up, z = into, the nose at -z): heading `yaw` (forward = (sin, 0, cos)),
// `pitch` nose up +, `roll` + = the right side up (a left bank)
void vehicleBasis(float yaw, float pitch, float roll, Vec3 *right, Vec3 *up, Vec3 *into) {
    const Vec3 f(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch));
    const Vec3 in = f * -1.0f;
    const Vec3 r0 = normalize(cross(Vec3(0.0f, 1.0f, 0.0f), in));
    const Vec3 u0 = cross(in, r0);
    const float cr = std::cos(roll), sr = std::sin(roll);
    *right = r0 * cr + u0 * sr;
    *up = u0 * cr - r0 * sr;
    *into = in;
}

// THE CAR'S SHAPE AND DRIVE ARE ForestApp::CarSpec (app_car.inl) -- the lambo's numbers by default (tools/car_parts.py:
// the body's middle 7.5 voxels up, the hubs 3.5 up, 8 / -9 across, 11.5 ahead / 14.5 behind, 0.35 m wheels; 0-100 km/h in
// ~3.5 s, ~150 at the top), a <name>.vehicle's over them (the bus -- tools/voxelize_bus.py). These stay the same for all:
constexpr float kCarCoast = 1.1f;               // m/s^2 with neither key (2.5 until 2026-11-17, "add momentum": it rolls on)
constexpr float kCarAirMs = 7.0f;               // faster than this a crest can throw it (tickCar: gvy, air)
// a rotor's / propeller's drawn turn a rendered frame, at most (rad -- see tickHeli). 0.25 (~14 deg) at first, against the
// ghosting -- "the propellers on the helicopter are ... spinning way too slow" (user, same evening): ~1.2 turns a second at
// frame generation's ~30 rendered frames. 0.8 (~46 deg): ~3.8 turns a second there, the full 6 from ~45 frames up, still
// well short of the half turn where a two-bladed disc reads as standing still or turning back
constexpr float kPropStepMax = 0.8f;
constexpr float kCarGripLo = 9.0f, kCarGripHi = 3.6f, kCarGripFadeMs = 26.0f;   // (Hi 2.4 until 2026-11-20, the arcade car: it held its line like a boat at speed)   // how fast its course follows its nose, 1/s:
                                                // standing ... flat out (the slide in a fast turn)
constexpr float kCarDrag = 0.0025f;             // x v^2
// (2026-11-16, "the car gets stuck very easily": the step, a boulder's face or a rise, the car's wheels go over -- was 0.45)
constexpr float kCarClimbM = 0.7f;
// RAMMING (2026-11-16, "a car can run into the terrain, trees, rocks, etc, and take chunks out"): over kCarSmashMs a hit
// bites a chunk kCarSmashVox round out of what the bumper meets, at most kCarSmashBites a hit, kCarSmashGapS apart; each
// bite costs the car kCarSmashLoss of its speed instead of a bounce
constexpr float kCarSmashMs = 5.0f, kCarSmashGapS = 0.07f, kCarSmashLoss = 0.82f;
constexpr int kCarSmashVox = 6, kCarSmashBites = 3;
constexpr float kCarGrindGapS = 0.18f;
constexpr int kCarStuckBiteVox = 11;   // (stuck against a trunk: a bite this big through it -- see tickCar)
constexpr float kCarStuckS = 0.8f, kCarSlipS = 1.2f, kCarHopM = 1.4f;   // (see tickCar: never stuck for good)   // (pushed slowly against a tree or a boulder: a bite this often)
constexpr float kCarSteerRate = 2.6f, kCarSteerBack = 4.0f;   // rad/s turning in, and straightening
constexpr float kRadToDeg = 57.2957795f;

// HUNG UP (user 2026-11-20, a screenshot: the car propped nose-up against a dead tree's branch stubs, its wheels in the air,
// "the car is still getting stuck in the air"): no wheel on anything and barely moving for kHungS -- caught on a branch, a
// stump, a ledge, or lying on its roof -- carRbStepPx raises this and tickCarDrive puts it upright where it is (carReset,
// as /reset does)
constexpr float kHungS = 2.0f;
bool gCarHung = false;
// ...PUT BACK WHERE IT LAST DROVE WELL (2026-11-20: reset where it hung, it hung again -- on the stump, the boulder): every
// 0.5 s on all four wheels, upright, its ground point and heading kept in a ring; hung, it goes back to the one ~2 s old
struct CarGood { Vec3 pos; float yaw; double ms; };
CarGood gCarGood[8];
int gCarGoodN = 0, gCarGoodAt = 0;
// THE CAR'S OWN GROUND (carRbWindow -- user 2026-11-20 "do A"): kCarGndN x kCarGndN samples kCarGndStepM apart (28 m),
// its middle (local m) and whether one is set
constexpr int kCarGndN = 113;
constexpr float kCarGndStepM = 0.25f;
float gCarGndX = 0.0f, gCarGndZ = 0.0f;
bool gCarGndHave = false;
}   // namespace

// <name>.vehicle: "key values..." lines (# comments) over the defaults -- see tools/voxelize_bus.py, which writes them
bool ForestApp::readVehicle(const std::string &path, CarSpec *sp) {
    FILE *f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    char line[512], key[64], a[400];
    int hubs = 0;
    while (std::fgets(line, sizeof line, f)) {
        if (line[0] == '#' || std::sscanf(line, "%63s", key) != 1) continue;
        const std::string k(key);
        float v[5] = {};
        const int n = std::sscanf(line, "%*s %f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4]);
        if (k == "body" && std::sscanf(line, "%*s %399s", a) == 1) sp->body = a;
        else if (k == "wheel" && std::sscanf(line, "%*s %399s", a) == 1) sp->wheel = a;
        else if (k == "rearwheel" && std::sscanf(line, "%*s %399s", a) == 1) sp->rearWheel = a;
        else if (k == "bodyup" && n >= 1) sp->bodyUpVox = v[0];
        else if (k == "wheelpos" && n >= 4 && hubs < 4) sp->hub[hubs++] = {v[0], v[1], v[2], v[3] != 0.0f};
        else if (k == "wheelr_m" && n >= 1) sp->wheelR = v[0];
        else if (k == "wheelbase_m" && n >= 1) sp->wheelbase = v[0];
        else if (k == "box_m" && n >= 3) sp->halfLong = v[0], sp->halfWide = v[1], sp->halfTall = v[2];
        else if (k == "drive_m" && n >= 5) sp->accel = v[0], sp->top = v[1], sp->brake = v[2], sp->reverseAccel = v[3], sp->reverseTop = v[4];
        else if (k == "steer" && n >= 3) sp->steerMax = v[0], sp->steerFade = v[1], sp->grip = v[2];
        else if (k == "cam_m" && n >= 2) sp->camBack = v[0], sp->camUp = v[1];
        else if (k == "reach_m" && n >= 1) sp->reach = v[0];
        else if (k == "spin_dps" && n >= 1) sp->spinDps = v[0];
        else if (k == "kind" && std::sscanf(line, "%*s %399s", a) == 1) sp->kind = a;
        else if (k == "prop" && std::sscanf(line, "%*s %399s", a) == 1) sp->prop = a;
        else if (k == "proppos" && n >= 3) sp->propAcross = v[0], sp->propAlong = v[1], sp->propUp = v[2];
        else if (k == "draft_m" && n >= 1) sp->draft = v[0];
        else if (k == "sail" && sp->nSails < 2) {   // (file, then its middle, pivot and axis -- nine numbers)
            CarSpec::Sail s;
            float t[9] = {};
            if (std::sscanf(line, "%*s %399s %f %f %f %f %f %f %f %f %f", a, &t[0], &t[1], &t[2], &t[3], &t[4], &t[5], &t[6], &t[7],
                            &t[8]) == 10) {
                s.file = a;
                for (int q = 0; q < 3; ++q) s.mid[q] = t[q], s.piv[q] = t[3 + q], s.axis[q] = t[6 + q];
                sp->sails[sp->nSails++] = s;
            }
        }
        else if (k == "fly_m" && n >= 5) {   // (vr cruise top stall thrust [turn climb] -- seven numbers, sscanf above reads five)
            float t[7] = {};
            const int m = std::sscanf(line, "%*s %f %f %f %f %f %f %f", &t[0], &t[1], &t[2], &t[3], &t[4], &t[5], &t[6]);
            sp->vr = t[0], sp->cruise = t[1], sp->flyTop = t[2], sp->stall = t[3], sp->thrust = t[4];
            if (m >= 6) sp->turn = t[5];
            if (m >= 7) sp->climb = t[6];
        }
    }
    std::fclose(f);
    return true;
}

// THE RED CAR'S LAMPS, FOUND IN ITS FILE (user 2026-11-22: "the cars tail lights and front lights are not emmitting light...
// double check this and fix it"): publishCarLights read the lamps out of the body model's kept voxels, but those do not
// hold the light's material id -- the log said "headlamps NOT found" and no light was ever published; and it counted the
// 85 dark-orange voxels of trim under the nose (143,42,26, rows 6-12) as headlamp too. Now the loader, which still has the
// file's own colours, finds each side's FRONTMOST headlamp voxels (the lamps on the nose) and REARMOST tail-lamp voxels,
// in the body's flyer grid (x across, y up, z along -- the nose z 0), half a voxel off the lamp's face
static float gCarLampF[2][3], gCarLampT[2][3];
static bool gCarLampFOk = false, gCarLampTOk = false;

// ONE MODEL OF A VEHICLE: each colour FORCED onto the nearest the world already holds, as the barrels' are (loadBarrels
// -- the world's table is full, and a colour minted into a private table was drawn as a stranger)
int ForestApp::loadVehicleModel(const std::string &file, const char *what, int *sx, int *sy, int *sz, bool keep) {
    VoxModel mo;
    std::string err;
    if (!voxLoad(asset(file), &mo, &err)) {
        std::printf("v2: car -- %s did not load (%s)\n", file.c_str(), err.c_str());
        return -1;
    }
    const size_t forcedWas = world_.forcedColour_.size();
    bool used[256] = {};
    for (uint8_t v : mo.m) used[v] = true;
    for (int e = 1; e <= 255; ++e) {
        if (!used[e]) continue;
        const auto &c = mo.pal[size_t(e) - 1];
        // A DARK, FAINTLY TINTED COLOUR IS A GREY (user 2026-11-17: "the red biplane colors are off. theres purple on
        // there"): the Stearman's near-black trim (20,20,32) is 12 between channels -- just past kModelGreyDelta, so it
        // counted as BLUE and its nearest blue in the world's table was a lavender (111,94,200); a dark olive (44,44,32)
        // went bright khaki and a dark teal (28,44,44) matched nothing at all. Dark and under 40% chroma: matched as the
        // grey of its own brightness (the forced key stays the authored colour)
        std::array<uint8_t, 4> q = c;
        {
            const int mx = std::max({int(c[0]), int(c[1]), int(c[2])}), mn = std::min({int(c[0]), int(c[1]), int(c[2])});
            if (mx - mn <= 12 || (mx < 96 && (mx - mn) * 100 < 40 * mx)) {
                const uint8_t l = uint8_t(std::clamp((2126 * int(c[0]) + 7152 * int(c[1]) + 722 * int(c[2]) + 5000) / 10000, 0, 255));
                q = {l, l, l, c[3]};
            }
        }
        // EVERY COLOUR FORCED, AND A GREY ONTO A GREY (user 2026-11-14: "there are pallet issues on the jet"): the F-16 is
        // 48 close greys. At 64 with no grey rule they took pink and lilac near-whites (nearestModelColor's hue test runs
        // only for a coloured source); and a colour left unforced is NOT safe -- the model's own table drew a lilac jet
        // with a magenta patch (the "stranger" above). So: the nearest of its kind within 24; else the nearest GREY of any
        // brightness for a grey (never a tint); else the nearest of its hue at any distance
        const uint8_t id = [&]() -> uint8_t {
            if (const uint8_t a = world_.palette.nearestModelColor(q, 24, /*avoidFoliage=*/true, /*greyOnGrey=*/true)) return a;
            if (const uint8_t b = world_.palette.nearestModelColor(q, 450, /*avoidFoliage=*/true, /*greyOnGrey=*/true)) return b;   // (450: past any RGB distance)
            return world_.palette.nearestModelColor(q, 450, /*avoidFoliage=*/false, /*greyOnGrey=*/false);
        }();
        // (the car's windows: their own clear glass entry, not the nearest grey -- see kCarGlassRgb)
        const bool glass = c[0] == kCarGlassRgb[0] && c[1] == kCarGlassRgb[1] && c[2] == kCarGlassRgb[2] && world_.behaviourMtl(6);
        // THE RED CAR'S LIGHTS GLOW (user 2026-11-18: "make the orange voxels in the front of the red car emmsive... like the
        // lightbulb. also make the tail lights emmisive"): car_body.vox's front oranges (143,42,26 / 121,35,22 / 131,73,38 --
        // the headlight clusters, the front fifth) to the reserved amber, its two rear reds (92,24,24 / 109,19,19, the tail
        // lights at the back) to the reserved red -- each an emitter (see the end of this loader)
        const auto is = [&](int r, int g, int b) { return c[0] == r && c[1] == g && c[2] == b; };
        const bool carBody = file.find("car_body.vox") != std::string::npos && file.find("sports") == std::string::npos;
        const uint8_t frontL = world_.behaviourMtl(7), tailL = world_.behaviourMtl(8);
        const bool front = carBody && frontL && (is(143, 42, 26) || is(121, 35, 22) || is(131, 73, 38));
        const bool tail = carBody && tailL && (is(92, 24, 24) || is(109, 19, 19));
        if (front) world_.forceModelColour(c[0], c[1], c[2], frontL);
        else if (tail) world_.forceModelColour(c[0], c[1], c[2], tailL);
        else if (glass) world_.forceModelColour(c[0], c[1], c[2], world_.behaviourMtl(6));
        else if (id) world_.forceModelColour(c[0], c[1], c[2], id);
        // (V2_VEHICLE_COLOURS=1: what each of the model's colours became -- the biplane's "purple", 2026-11-17)
        static const bool sayCol = std::getenv("V2_VEHICLE_COLOURS") != nullptr;
        if (sayCol) {
            const Vec3 a = id ? world_.palette[id].albedo : Vec3(0.0f, 0.0f, 0.0f);
            std::printf("v2: vehicle colour %s %3d,%3d,%3d -> id %3d = %3d,%3d,%3d%c", file.c_str(), c[0], c[1], c[2], int(id),
                        Palette::srgbByte(a.x), Palette::srgbByte(a.y), Palette::srgbByte(a.z), 10);
        }
    }
    // (the F-16's four missiles off it, onto their own rails -- in the body's forced colours, still in force here)
    if (file.find("f16_body") != std::string::npos && jetRackCount_ == 0) splitJetRacks(mo);
    if (file.find("car_body.vox") != std::string::npos && file.find("sports") == std::string::npos) {
        const auto isF = [](const std::array<uint8_t, 4> &c) {
            return (c[0] == 143 && c[1] == 42 && c[2] == 26) || (c[0] == 121 && c[1] == 35 && c[2] == 22) || (c[0] == 131 && c[1] == 73 && c[2] == 38);
        };
        const auto isT = [](const std::array<uint8_t, 4> &c) { return (c[0] == 92 && c[1] == 24 && c[2] == 24) || (c[0] == 109 && c[1] == 19 && c[2] == 19); };
        for (int pass = 0; pass < 2; ++pass) {   // (0 the headlamps -- the least y, the nose; 1 the tail lamps -- the most)
            float (*out)[3] = pass == 0 ? gCarLampF : gCarLampT;
            bool ok = true;
            for (int side = 0; side < 2 && ok; ++side) {
                int edge = pass == 0 ? (1 << 30) : -1;
                for (int z = 0; z < mo.sz; ++z)
                    for (int y = 0; y < mo.sy; ++y)
                        for (int x = 0; x < mo.sx; ++x) {
                            const uint8_t v = mo.m[size_t(x) + size_t(y) * mo.sx + size_t(z) * mo.sx * mo.sy];
                            if (!v || (x < mo.sx / 2) != (side == 0)) continue;
                            const auto &c = mo.pal[size_t(v) - 1];
                            if (pass == 0 ? isF(c) : isT(c)) edge = pass == 0 ? std::min(edge, y) : std::max(edge, y);
                        }
                double ax = 0, az = 0;
                int n = 0;
                for (int z = 0; z < mo.sz; ++z)
                    for (int y = 0; y < mo.sy; ++y)
                        for (int x = 0; x < mo.sx; ++x) {
                            const uint8_t v = mo.m[size_t(x) + size_t(y) * mo.sx + size_t(z) * mo.sx * mo.sy];
                            if (!v || (x < mo.sx / 2) != (side == 0) || std::abs(y - edge) > 1) continue;
                            const auto &c = mo.pal[size_t(v) - 1];
                            if (pass == 0 ? isF(c) : isT(c)) ax += x + 0.5, az += z + 0.5, ++n;
                        }
                if (n == 0) { ok = false; break; }
                out[side][0] = float(ax / n), out[side][1] = float(az / n);   // (across; up = the file's z)
                out[side][2] = pass == 0 ? float(edge) - 0.5f : float(edge) + 1.5f;   // (along = the file's y, off the face)
            }
            (pass == 0 ? gCarLampFOk : gCarLampTOk) = ok;
        }
        std::printf("v2: car -- lamps in %s: head %s (%.1f %.1f %.1f / %.1f %.1f %.1f), tail %s%c", file.c_str(),
                    gCarLampFOk ? "found" : "NOT found", double(gCarLampF[0][0]), double(gCarLampF[0][1]), double(gCarLampF[0][2]),
                    double(gCarLampF[1][0]), double(gCarLampF[1][1]), double(gCarLampF[1][2]), gCarLampTOk ? "found" : "NOT found", 10);
    }
    const int model = world_.addFlyerModel(mo, what, sx, sy, sz, keep, 0);
    world_.forcedColour_.resize(forcedWas);
    // ...AND THE CAR'S LIGHTS ARE EMITTERS (see THE RED CAR'S LIGHTS above): once, the first time the red car loads -- an
    // amber at the front, a red at the back, about the afterburner's brightness
    if (file.find("car_body.vox") != std::string::npos && file.find("sports") == std::string::npos) {
        static bool lit = false;
        if (!lit) {
            lit = true;
            const uint8_t frontL = world_.behaviourMtl(7), tailL = world_.behaviourMtl(8);
            // (BRIGHT -- user 2026-11-19, the headlights pale blocks at night: "the lights on the car are not emmisve: fix it":
            //  a warm white six times the old amber 2.4 / 1.3 / 0.35, as bright as a braking tail light; and the road ahead
            //  lit by them -- publishCarLights)
            const bool okF = frontL && tracer_.addEmitter(frontL, Vec3(6.0f, 4.6f, 2.4f));   // (15/11.5/6 -> 40%: "waaay too bright", 2026-11-22)
            // (...THE TAIL FOUR TIMES THAT -- user 2026-11-20, the car at night: "same thing for the car" -- measured at midnight
            //  from the chase camera the tail lamps were two faint red specks: 2.2 / 0.18 / 0.12 -> 9 / 0.75 / 0.5)
            const bool okT = tailL && tracer_.addEmitter(tailL, Vec3(4.0f, 0.33f, 0.22f));   // (9/0.75/0.5 -> 45%, red not white-hot, 2026-11-22)
            std::printf("v2: car -- its lights: front %u %s, tail %u %s\n", unsigned(frontL), okF ? "glowing" : "NOT glowing",
                        unsigned(tailL), okT ? "glowing" : "NOT glowing");
            std::fflush(stdout);
        }
    }
    return model;
}

// THE F-16'S FOUR MISSILES, CUT OUT (see JetRack): f16_body.vox (105 across, 151 along, 54 up; the wing plate at z 19-20)
// hangs them at x 8-12 / 91-96 under the wing (z 12-16 -- the pylon above stays on the wing) and on the tips, x 0-4 /
// 99-104 (all of them). Fired in this order: left pylon, right pylon, left tip, right tip -- side to side
void ForestApp::splitJetRacks(VoxModel &mo) {
    struct Cut { int x0, x1, z0, z1; bool blue; };
    const Cut cuts[kJetRacks] = {{6, 13, 0, 16, true}, {90, 97, 0, 16, false}, {0, 4, 0, 99, true}, {99, 104, 0, 99, false}};
    auto at = [&](int x, int y, int z) -> uint8_t & { return mo.m[size_t(x) + size_t(y) * mo.sx + size_t(z) * mo.sx * mo.sy]; };
    for (const Cut &q : cuts) {
        int bx0 = 1 << 30, bx1 = -1, by0 = 1 << 30, by1 = -1, bz0 = 1 << 30, bz1 = -1;
        for (int z = q.z0; z <= std::min(q.z1, mo.sz - 1); ++z)
            for (int y = 0; y < mo.sy; ++y)
                for (int x = q.x0; x <= std::min(q.x1, mo.sx - 1); ++x)
                    if (at(x, y, z)) {
                        bx0 = std::min(bx0, x), bx1 = std::max(bx1, x), by0 = std::min(by0, y), by1 = std::max(by1, y);
                        bz0 = std::min(bz0, z), bz1 = std::max(bz1, z);
                    }
        if (bx1 < 0) continue;
        VoxModel part;
        part.sx = bx1 - bx0 + 1, part.sy = by1 - by0 + 1, part.sz = bz1 - bz0 + 1;
        part.pal = mo.pal;
        part.m.assign(size_t(part.sx) * part.sy * part.sz, 0);
        long n = 0;
        for (int z = bz0; z <= bz1; ++z)
            for (int y = by0; y <= by1; ++y)
                for (int x = bx0; x <= bx1; ++x) {
                    uint8_t &v = at(x, y, z);
                    if (!v) continue;
                    part.m[size_t(x - bx0) + size_t(y - by0) * part.sx + size_t(z - bz0) * part.sx * part.sy] = v;
                    v = 0, ++n;
                }
        JetRack &r = jetRacks_[jetRackCount_];
        r.model = world_.addFlyerModel(part, q.blue ? "jet missile (blue)" : "jet missile (red)", &r.dims[0], &r.dims[1], &r.dims[2], false, 0);
        if (r.model < 0) continue;
        // (its middle from the body's: model x -> right, model y (along) -> into, model z (up) -> up -- toWorldWhole's turn)
        r.right = ((bx0 + bx1 + 1) * 0.5f - mo.sx * 0.5f) * VOXEL_M;
        r.into = ((by0 + by1 + 1) * 0.5f - mo.sy * 0.5f) * VOXEL_M;
        r.up = ((bz0 + bz1 + 1) * 0.5f - mo.sz * 0.5f) * VOXEL_M;
        r.blue = q.blue;
        ++jetRackCount_;
        std::printf("v2: jet -- missile %d (%s) on its rail: %ld voxels, %d x %d x %d, at %.1f across %.1f up %.1f along\n",
                    jetRackCount_, q.blue ? "blue" : "red", n, r.dims[0], r.dims[1], r.dims[2], double(r.right), double(r.up),
                    double(r.into));
    }
    std::fflush(stdout);
    prepareJetArms();
}

// THE JET'S ARMS, MADE WITH THE JET (user 2026-11-14: "WHEN i shoot rocket or bullets it hitches the game"): the tracer's
// model and the missiles' two sounds were made on the FIRST shot -- a model into the flyer table and two .wav reads in
// the middle of a fight. Now as the F-16 loads (splitJetRacks), under its loading
void ForestApp::prepareJetArms() {
    if (jetTracerModel_ < 0) {   // (the tracer's model: 2 across, 3 along, 2 up -- a 30 cm bolt; user 2026-11-14: "make the
        // tracers 3 voxels in length" -- it was 6 x 200 x 6, a 20 m streak)
        VoxModel mo;
        mo.sx = 2, mo.sy = 3, mo.sz = 2;
        mo.m.assign(size_t(mo.sx) * mo.sy * mo.sz, 1);
        mo.pal[0] = {255, 214, 96, 255};
        const size_t forcedWas = world_.forcedColour_.size();
        // ...IT GLOWS: the sparks' own EMBER material (Particles::sparkMtl -- an emitter), so a tracer reads against any
        // sky or hill, as a real one's burning tail does (the first, plain yellow 0.3 x 4 m, could not be seen at all)
        if (const uint8_t ember = particles_.sparkMtl()) world_.forceModelColour(255, 214, 96, ember);
        else if (const uint8_t id = world_.palette.nearestModelColor(mo.pal[0], 450, true, false)) world_.forceModelColour(255, 214, 96, id);
        jetTracerModel_ = world_.addFlyerModel(mo, "jet tracer", &jetTracerDims_[0], &jetTracerDims_[1], &jetTracerDims_[2], false, 0);
        world_.forcedColour_.resize(forcedWas);
    }
    // THE AFTERBURNER'S FLAMES (see jetFlameModel_): a cone 5.6 m long out of the 1 m nozzle -- the blue shell ragged (a
    // voxel there by chance, thinner toward the tail) so the yellow core inside shows through it, the core 3 m long
    if (jetFlameN_ == 0) {
        const uint8_t blue = world_.behaviourMtl(5), yellow = particles_.sparkMtl();
        bool emit = false;
        if (blue) emit = tracer_.addEmitter(blue, Vec3(0.18f, 0.45f, 1.9f));   // (a deep blue -- brighter washed it to white)
        constexpr int kR = 6, kW = 2 * kR + 1, kLen = 56, kCore = 30;
        const size_t forcedWas = world_.forcedColour_.size();
        if (blue) world_.forceModelColour(kAfterburnerBlueRgb[0], kAfterburnerBlueRgb[1], kAfterburnerBlueRgb[2], blue);
        if (yellow) world_.forceModelColour(255, 214, 96, yellow);
        for (int k = 0; k < kJetFlames; ++k) {
            VoxModel mo;
            mo.sx = kW, mo.sy = kLen, mo.sz = kW;   // (x across, y ALONG -- 0 at the nozzle, z up)
            mo.m.assign(size_t(mo.sx) * mo.sy * mo.sz, 0);
            mo.pal[0] = {kAfterburnerBlueRgb[0], kAfterburnerBlueRgb[1], kAfterburnerBlueRgb[2], 255};
            mo.pal[1] = {255, 214, 96, 255};
            uint32_t h = 0x9E3779B9u * uint32_t(k + 1);
            auto rnd = [&] { h ^= h << 13, h ^= h >> 17, h ^= h << 5; return float(h & 0xFFFFu) / 65535.0f; };
            for (int y = 0; y < kLen; ++y) {
                const float f = float(y) / float(kLen - 1);
                const float rb = 0.6f + 5.0f * std::pow(1.0f - f, 0.8f) * (0.85f + 0.3f * rnd());   // (the blue's edge, wavering)
                const float ry = y < kCore ? 3.2f * (1.0f - float(y) / float(kCore)) : -1.0f;      // (the yellow core's)
                const float keep = 0.6f - 0.35f * f;                                                  // (the shell's share)
                for (int z = 0; z < kW; ++z)
                    for (int x = 0; x < kW; ++x) {
                        const float d = std::hypot(float(x - kR), float(z - kR));
                        uint8_t v = 0;
                        if (d <= ry) v = 2;
                        else if (d <= rb && d > rb - 1.7f && rnd() < keep) v = 1;
                        if (v) mo.m[size_t(x) + size_t(y) * mo.sx + size_t(z) * mo.sx * mo.sy] = v;
                    }
            }
            jetFlameModel_[k] = world_.addFlyerModel(mo, "afterburner", &jetFlameDims_[k][0], &jetFlameDims_[k][1], &jetFlameDims_[k][2],
                                                     false, 0);
            if (jetFlameModel_[k] < 0) break;
            ++jetFlameN_;
        }
        world_.forcedColour_.resize(forcedWas);
        std::printf("v2: jet -- afterburner: %d flames, blue material %u (%s), yellow %u\n", jetFlameN_, unsigned(blue),
                    emit ? "glowing" : "NOT an emitter -- the table is full", unsigned(yellow));
        std::fflush(stdout);
    }
    makeFireModels();   // (the Flow fire's models, with the jet -- see makeFireModels)
    if (!missileLoaded_) {
        missileLoaded_ = true;
        const std::string d = opt_.soundDir + "/vehicles/";
        // (the cannon: -11.0 LUFS loop, brought to the engine's -16 and a touch over it; the report -22.3, lifted)
        jetGunLoop_.open(audio_, d + "jetgun_loop.wav", 0.75f * opt_.sfx);
        jetGunLoop_.setFade(25.0f, false);
        jetGunTailCue_ = toolSfx_.loadCue(d + "jetgun_tail.wav", 0.55f, 2);
        missileLaunchCue_ = toolSfx_.loadCue(d + "missile_launch.wav", 0.30f, 2);   // (-19.7 LUFS: 10^((-34+19.7)/20) = 0.19, lifted)
        explosionCue_ = toolSfx_.loadCue(d + "explosion.wav", 0.16f, 3);           // (-11.8 LUFS: 0.078, doubled)
    }
}

// NVIDIA FLOW'S FIRE, MESHED (see fireModel_): whenever the fire grids' newest cells land, each explosion's and the
// afterburner's become a model again -- white-hot the sparks' yellow, fire the embers' orange, smoke the poof's grey, the
// afterburner's cooler fire the reserved blue (every one an emitter but the smoke) -- at the cell's own size (0.5 m, 0.15 m);
// the explosions drawn where they burn, every frame
// THE FIRE'S MODELS (a voxel each until the first mesh replaces it): made with the F-16 (prepareJetArms -- its spawn is under
// the loading screen; made at the first blast they were a 165-184 ms frame, each one's structure built and waited for;
// made DURING the load's model batch they never took a new mesh -- a stale black shape)
void ForestApp::makeFireModels() {
    if (fireModel_[0] >= 0 || !world_.flyersLoaded()) return;
    VoxModel mo;
    mo.sx = mo.sy = mo.sz = 1;
    mo.m.assign(1, 1);
    mo.pal[0] = {255, 214, 96, 255};
    const size_t forcedWas = world_.forcedColour_.size();
    if (const uint8_t sp = particles_.sparkMtl()) world_.forceModelColour(255, 214, 96, sp);
    for (int k = 0; k < kFireSlots; ++k) {
        int a = 0, b = 0, c = 0;
        fireModel_[k] = world_.addFlyerModel(mo, "flow fire", &a, &b, &c, false, 0);
    }
    world_.forcedColour_.resize(forcedWas);
}

// THE EXPLOSIONS LIGHT WHAT IS ROUND THEM (user 2026-11-20: "the missile explosion doesnt have emmisiive voxels? it should
// be glowing in the night"): measured at midnight, /boom -- the fireball's own cells glow (the sparks' emitting materials)
// but a glowing voxel lights almost nothing round it in this tracer (see publishCarLights): the pines in front of it and
// the ground stood black. So each burning burst is also POINT LIGHTS (tracer_.bulbs, as a campfire): four inside it --
// the burning cells' middle, and a quarter of their spread out either way -- the whole a gain grown with how much of it
// burns (a campfire is 1.0; a missile's fireball up to 80), only the fire's cells counted, never the smoke. Each burst's
// middle, spread and burning count are measured where it is meshed (tickFlowFire)
static float gFireLight[8][5];   // per burst slot: middle x y z, spread m, burning cells (0: none)

void ForestApp::publishFireLights() {
    if (fireModel_[0] < 0 || world_.levelOn()) return;
    int nb = 0;
    float lit[8][5];
    for (int k = 0; k < std::min(kFireSlots - 1, 8); ++k) {
        if (!fireHas_[k] || gFireLight[k][4] < 4.0f) continue;
        const float dx = gFireLight[k][0] - pos_.x, dy = gFireLight[k][1] - pos_.y, dz = gFireLight[k][2] - pos_.z;
        if (dx * dx + dy * dy + dz * dz > 600.0f * 600.0f) continue;
        for (int q = 0; q < 5; ++q) lit[nb][q] = gFireLight[k][q];
        ++nb;
    }
    if (nb == 0) return;
    const size_t want = size_t(nb) * 4;
    if (tracer_.bulbs.size() + want > size_t(kBulbSlots)) tracer_.bulbs.resize(size_t(kBulbSlots) - want);
    tracer_.bulbGain.resize(tracer_.bulbs.size(), 1.0f);
    for (int i = 0; i < nb; ++i) {
        const Vec3 m(lit[i][0], lit[i][1], lit[i][2]);
        const float s = 0.25f * lit[i][3];
        const float g = std::clamp(lit[i][4] * 0.012f, 2.0f, 80.0f) * 0.25f;
        for (const Vec3 &o : {Vec3(0.0f, 0.0f, 0.0f), Vec3(s, 0.3f * s, 0.0f), Vec3(-s, 0.3f * s, 0.0f), Vec3(0.0f, -0.3f * s, s)}) {
            tracer_.bulbs.push_back(m + o);
            tracer_.bulbGain.push_back(g);
        }
    }
    if (tracer_.bulbMtl == 0xFFFFFFFFu) {   // the wood: the list is fire, so the ember's colour (as publishCampfireLights)
        tracer_.bulbRadiance = Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]);
        tracer_.bulbRadius = 0.05f;
        tracer_.bulbPos = tracer_.bulbs.front();
    }
}

void ForestApp::tickFlowFire() {
    const std::shared_ptr<const WindField::FireCells> fc = windField().fireCells();
    if (fireModel_[0] < 0 && world_.flyersLoaded() && fc && fc->step != fireStep_) makeFireModels();   // (/boom with no jet)
    if (fc && fc->step != fireStep_) {
        fireStep_ = fc->step;
        std::vector<uint8_t> ids(256, mat::AIR);
        ids[1] = particles_.sparkMtl();
        // (ORANGE, NOT RED -- user 2026-11-19: "CAN YOU MAKE THE JETS missile explosion more orange then red?": the flame's
        //  outer cells wore the red ember -- blood's deep red, 4.6 / 0.10 / 0.06 -- now the hot ember's orange as its core does)
        ids[2] = particles_.sparkMtl();
        ids[5] = world_.behaviourMtl(1) ? world_.behaviourMtl(1) : particles_.sparkMtl();   // (the red ember -- the cooling edge's red, world_wind.cpp)
        {   // (the smoke a dark grey of the world's own -- the poof's material drew it white)
            static uint8_t grey = 0;
            if (!grey) grey = world_.palette.nearestModelColor(std::array<uint8_t, 4>{78, 76, 74, 255}, 450, true, true);
            ids[3] = grey ? grey : world_.behaviourMtl(2);
        }
        ids[4] = world_.behaviourMtl(5) ? world_.behaviourMtl(5) : particles_.sparkMtl();
        auto meshBox = [&](int k, const WindField::FireBox &b) {
            fireHas_[k] = false;
            if (k < 8) gFireLight[k][4] = 0.0f;
            if (fireModel_[k] < 0 || b.count <= 0 || b.v.empty()) return;
            if (k < 8 && k < kFireSlots - 1) {   // (its burning cells' middle and spread, for publishFireLights)
                double sx = 0.0, sy = 0.0, sz = 0.0, sxx = 0.0, szz = 0.0;
                int nf = 0;
                for (int y = 0; y < b.ny; ++y)
                    for (int z = 0; z < b.nz; ++z)
                        for (int x = 0; x < b.nx; ++x) {
                            const uint8_t cv = b.v[size_t(x) + size_t(z) * size_t(b.nx) + size_t(y) * size_t(b.nx) * size_t(b.nz)];
                            if (cv != 1 && cv != 2 && cv != 5) continue;
                            sx += x, sy += y, sz += z, sxx += double(x) * x, szz += double(z) * z;
                            ++nf;
                        }
                if (nf > 0) {
                    const double mx = sx / nf, my = sy / nf, mz = sz / nf;
                    const double spread = std::sqrt(std::max(0.0, sxx / nf - mx * mx) + std::max(0.0, szz / nf - mz * mz));
                    gFireLight[k][0] = b.ox + float(mx + 0.5) * b.cell, gFireLight[k][1] = b.oy + float(my + 0.5) * b.cell;
                    gFireLight[k][2] = b.oz + float(mz + 0.5) * b.cell, gFireLight[k][3] = float(spread) * b.cell * 2.0f;
                    gFireLight[k][4] = float(nf);
                }
            }
            VoxAsset a;
            a.sx = b.nx, a.sy = b.ny, a.sz = b.nz;
            a.a = b.v;
            const VoxMesh mesh = meshAsset(a, ids, b.cell);
            static const bool flog = std::getenv("V2_FIRE_LOG") != nullptr;
            if (flog) {
                static int told = 0;
                if (told++ < 40)
                    std::printf("v2: flow fire -- model %d slot %d: %d cells -> %zu tris at (%.1f %.1f %.1f), ids %u %u %u %u\n", fireModel_[k],
                                fireSlot(k), b.count, mesh.triCount(), double(b.ox), double(b.oy), double(b.oz), unsigned(ids[1]),
                                unsigned(ids[2]), unsigned(ids[3]), unsigned(ids[4]));
            }
            if (mesh.triCount() == 0) return;
            world_.replaceFlyerMesh(fireModel_[k], mesh);
            fireCorner_[k][0] = b.ox, fireCorner_[k][1] = b.oy, fireCorner_[k][2] = b.oz;
            fireHas_[k] = true;
        };
        const auto tm0 = std::chrono::steady_clock::now();
        for (int k = 0; k < kFireSlots - 1; ++k) {
            if (k < int(fc->bursts.size())) meshBox(k, fc->bursts[size_t(k)]);
            else fireHas_[k] = false;
        }
        meshBox(kFireSlots - 1, fc->burner);
        const double mms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tm0).count();
        if (mms > 4.0) std::printf("v2: flow fire -- meshing took %.1f ms\n", mms);
    }
    // THE EXPLOSIONS, where they burn (the placeholder's 1-voxel box: publishProp's corner is the middle less 5 cm)
    const Vec3 half(0.05f, 0.05f, 0.05f);
    for (int k = 0; k < kFireSlots - 1; ++k)
        if (fireModel_[k] >= 0)
            world_.publishProp(fireSlot(k), fireHas_[k] && !world_.levelOn(), fireModel_[k], 1, 1, 1,
                               Vec3(fireCorner_[k][0], fireCorner_[k][1], fireCorner_[k][2]) + half, Vec3(1, 0, 0), Vec3(0, 1, 0),
                               Vec3(0, 0, 1), false);
    if (fireModel_[0] >= 0 && !(car_.placed && carSpec_.plane())) world_.flushFlyerInstances();   // (a flying jet flushes with itself)
}

// the nozzle: the model's exhaust ring (f16_body.vox: x 47-57, z 15-24, its back face at y 147) -- from the body's middle,
// 0 across, 0.7 m down, 7.15 m back
void ForestApp::publishJetFlame(bool show, const Vec3 &mid, const Vec3 &right, const Vec3 &up, const Vec3 &into) {
    // NVIDIA FLOW'S PLUME when it has one (tickFlowFire: the burner grid's cells, in the jet's frame -- x right, y up,
    // z back from the nozzle); else the hand-made flicker below
    const Vec3 nozzle = mid - up * 0.7f + into * 7.15f;
    const int fk = kFireSlots - 1;
    const bool flow = show && fireModel_[fk] >= 0 && fireHas_[fk];
    if (fireModel_[fk] >= 0) {
        const Vec3 corner = nozzle + right * fireCorner_[fk][0] + up * fireCorner_[fk][1] + into * fireCorner_[fk][2];
        world_.publishProp(fireSlot(fk), flow, fireModel_[fk], 1, 1, 1, corner + (right + up + into) * 0.05f, right, up, into, false);
    }
    if (jetFlameN_ <= 0) return;
    const int k = jetFlameFrame_ % jetFlameN_;
    const float half = 0.5f * float(jetFlameDims_[k][2]) * VOXEL_M;   // (its length's half: dims are x, UP, along)
    const Vec3 at = nozzle + into * half;
    world_.publishProp(kCarSlot0 + 5 + kJetTracers + kJetMissiles + kJetRacks, show && !flow, jetFlameModel_[k], jetFlameDims_[k][0],
                       jetFlameDims_[k][1], jetFlameDims_[k][2], at, right, up, into, false);
}

void ForestApp::publishJetRacks(bool show, const Vec3 &mid, const Vec3 &right, const Vec3 &up, const Vec3 &into) {
    for (int k = 0; k < jetRackCount_; ++k) {
        const JetRack &r = jetRacks_[k];
        world_.publishProp(kCarSlot0 + 5 + kJetTracers + kJetMissiles + k, show && car_.rackT[k] <= 0.0f, r.model, r.dims[0], r.dims[1],
                           r.dims[2], mid + right * r.right + up * r.up + into * r.into, right, up, into, false);
    }
}

// carSpec_'s models -- loaded once a vehicle, kept (the flyer table has no remove; /car after /plane after /car reuses them)
bool ForestApp::loadVehicleModels() {
    const CarSpec &sp = carSpec_;
    auto it = vehicleModels_.find(sp.name);
    if (it == vehicleModels_.end()) {
        VehicleModels m;
        m.body = loadVehicleModel(sp.body, "car body", &m.bsx, &m.bsy, &m.bsz, /*keep=*/true);   // (its voxels: the hitbox -- app_mapedit.cpp)
        if (m.body < 0) return false;
        if (!sp.prop.empty()) {
            m.prop = loadVehicleModel(sp.prop, "propeller", &m.psx, &m.psy, &m.psz, false);
            if (m.prop < 0) return false;
        }
        for (int s = 0; s < sp.nSails; ++s) {   // (a sailboat's sails, each its own piece)
            m.sail[s] = loadVehicleModel(sp.sails[s].file, "sail", &m.sd[s][0], &m.sd[s][1], &m.sd[s][2], false);
            if (m.sail[s] < 0) return false;
        }
        if (!sp.plane() && !sp.boat()) {   // (a boat has no wheels)
            m.wheel = loadVehicleModel(sp.wheel, "car wheel", &m.wsx, &m.wsy, &m.wsz, false);
            if (m.wheel < 0) return false;
            m.rear = m.wheel, m.rsx = m.wsx, m.rsy = m.wsy, m.rsz = m.wsz;
            if (!sp.rearWheel.empty()) {
                m.rear = loadVehicleModel(sp.rearWheel, "car rear wheel", &m.rsx, &m.rsy, &m.rsz, false);
                if (m.rear < 0) return false;
            }
        }
        it = vehicleModels_.emplace(sp.name, m).first;
    }
    const VehicleModels &m = it->second;
    carBodyModel_ = m.body, carBodySx_ = m.bsx, carBodySy_ = m.bsy, carBodySz_ = m.bsz;
    carWheelModel_ = m.wheel, carWheelSx_ = m.wsx, carWheelSy_ = m.wsy, carWheelSz_ = m.wsz;
    carRearWheelModel_ = m.rear, carRearWheelSx_ = m.rsx, carRearWheelSy_ = m.rsy, carRearWheelSz_ = m.rsz;
    carPropModel_ = m.prop, carPropSx_ = m.psx, carPropSy_ = m.psy, carPropSz_ = m.psz;
    for (int s = 0; s < 2; ++s) {
        carSailModel_[s] = s < sp.nSails ? m.sail[s] : -1;
        for (int q = 0; q < 3; ++q) carSailDims_[s][q] = m.sd[s][q];
        sailAngle_[s] = sailVel_[s] = 0.0f;
    }
    return true;
}

// THE MODELS, AND WHERE THIS LEVEL PARKS IT: <level>.car beside the .vox -- "map x z dirx dirz" (metres from that map's
// corner, the way it faces); no file, no car
void ForestApp::loadCar() {
    car_.tried = true;
    carSpec_ = CarSpec{};   // (an open-world /car or /plane may have left its own)
    const char *env = std::getenv("V2_LEVEL_VOX");
    if (!env || !*env) return;
    std::string path = asset(env);
    const size_t dot = path.find_last_of('.');
    if (dot != std::string::npos) path.resize(dot);
    path += ".car";
    FILE *f = std::fopen(path.c_str(), "r");
    if (!f) return;
    char line[256], name[64], vehicle[64] = "";
    float x = 0.0f, z = 0.0f, dx = 0.0f, dz = 1.0f;
    bool got = false;
    while (std::fgets(line, sizeof line, f))
        if (line[0] != '#' && std::sscanf(line, "%63s %f %f %f %f %63s", name, &x, &z, &dx, &dz, vehicle) >= 5) {
            got = true;
            break;
        }
    std::fclose(f);
    // ...AND WHICH VEHICLE (the 6th word -- "bus": game/assets/vehicles/bus.vehicle); none, the lambo
    if (vehicle[0]) {
        const std::string vp = asset(std::string("game/assets/vehicles/") + vehicle + ".vehicle");
        if (!readVehicle(vp, &carSpec_)) {
            std::printf("v2: car -- no %s\n", vp.c_str()), std::fflush(stdout);
            return;
        }
        carSpec_.name = vehicle;
    }
    const World::LevelMap *m = got ? world_.findLevelMap(name) : nullptr;
    if (!m) {
        std::printf("v2: car -- %s names no map of this level\n", path.c_str()), std::fflush(stdout);
        return;
    }
    // ITS MODELS (tools/car_parts.py, voxelize_bus.py)
    const CarSpec &sp = carSpec_;
    if (!loadVehicleModels()) return;
    car_.pos = Vec3(world_.levelMapMinX(*m) + x, world_.levelSpawn().y, world_.levelMapMinZ(*m) + z);
    const float gy = levelGroundY(car_.pos.x, car_.pos.z, car_.pos.y);
    if (std::isfinite(gy)) car_.pos.y = gy;
    car_.yaw = std::atan2(dx, dz);
    car_.placed = true;
    std::printf("v2: car -- the %s parked at (%.1f, %.1f) of %s, body %d x %d x %d, wheel %d x %d x %d -- right click it to drive\n",
                sp.name.c_str(), double(x), double(z), name, carBodySx_, carBodySy_, carBodySz_, carWheelSx_, carWheelSy_, carWheelSz_);
    std::fflush(stdout);
}

// WOULD ITS BOX THERE RUN INTO THE LEVEL: its outline at the knee and the waist (the barriers are a metre, the tyre
// stacks 0.9 m; the kerbs and lines are painted flat)
bool ForestApp::carHits(const Vec3 &at, float yaw) const {
    const Vec3 f(std::sin(yaw), 0.0f, std::cos(yaw)), s(std::cos(yaw), 0.0f, -std::sin(yaw));
    for (const float h : {0.35f, 0.9f}) {
        for (float l = -carSpec_.halfLong; l <= carSpec_.halfLong + 1e-3f; l += 0.4f)
            for (const float a : {-carSpec_.halfWide, carSpec_.halfWide})
                if (world_.levelSolidAtM(at + f * l + s * a + Vec3(0.0f, h, 0.0f)) ||
                    editSolidAtM(at + f * l + s * a + Vec3(0.0f, h, 0.0f), false))
                    return true;
        for (float a = -carSpec_.halfWide; a <= carSpec_.halfWide + 1e-3f; a += 0.35f)
            for (const float l : {-carSpec_.halfLong, carSpec_.halfLong})
                if (world_.levelSolidAtM(at + f * l + s * a + Vec3(0.0f, h, 0.0f)) ||
                    editSolidAtM(at + f * l + s * a + Vec3(0.0f, h, 0.0f), false))
                    return true;
    }
    return false;
}

// THE TREES AND THE ROCKS (user 2026-11-12: "give the car hitboxes with trees and rocks"). The open-world car only asked
// the ground under its MIDDLE, so its nose went into a boulder until the middle reached it, and a trunk was nothing at
// all. Now its outline, every ~0.4 m round the box, asks two things the walk already knows:
//   - THE WOOD: the trees round it as the walk has them (collidersNear's, and the streamed wood's trunksNear dressed in
//     their own voxels by decorateSwingTree), tested with solidBoxWood -- the bark and the boughs stop it, the leaves
//     are driven through, as they are walked through -- from a stride over the ground (roots, a stump's flare and a
//     pebble go under the wheels) to the roof.
//   - THE BOULDERS: on the streamed map they are bodies in the clip ground, not solids (TreeStream::rocksNear says so),
//     so a column whose top stands over its bare ground is a rock, and one taller than the car can climb is a wall.
//     Measured from the BARE ground at that column, so a hill is never mistaken for a rock.
// THE TRUNK THE CAR LAST MET (carHitsWild -> tickCar's plow): a streamed tree's own Solid, so a hit can FELL it whole --
// it tips over the way the car was going, as the axe's last blow does (user 2026-11-22: "Im running into a tree with the
// car but its not tilting over"). File-local, not a member: nothing else reads it
namespace {
Solid gCarTree;
bool gCarTreeHave = false;
}

bool ForestApp::carHitsWild(const Vec3 &at, float yaw) {
    gCarTreeHave = false;
    if (!car_.world || world_.levelOn()) return false;
    constexpr float kClimbM = kCarClimbM;   // (the step the middle may already climb -- tickCar's wall test; was 0.45)
    const CarSpec &sp = carSpec_;
    const float reach = std::sqrt(sp.halfLong * sp.halfLong + sp.halfWide * sp.halfWide) + 1.0f;
    std::vector<Solid> &sol = carSolids_;
    sol.clear();
    world_.collidersNear(at, reach, &sol);
    if (clip_.ok && trees_.ok) {
        const size_t t0 = sol.size();
        trees_.trunksNear(clip_.originX + at.x, clip_.originZ + at.z, reach, clip_.originX, clip_.originZ, clip_.datumY, &sol);
        for (size_t q = t0; q < sol.size(); ++q) world_.decorateSwingTree(sol[q]);
    }
    houseSolids(&sol, reach, &at);
    bridgeSolids(&sol, reach, at);   // (its barriers stop the car; the deck is under the car's box)
    const Vec3 f(std::sin(yaw), 0.0f, std::cos(yaw)), s(std::cos(yaw), 0.0f, -std::sin(yaw));
    const float top = at.y + 2.0f * sp.halfTall;
    auto blocked = [&](const Vec3 &p) {
        float bare = at.y;
        if (clip_.ok) {
            bare = clip_.datumY + float(clip_.bareTopVox(int(std::floor(p.x / ClipGround::kCell0)),
                                                           int(std::floor(p.z / ClipGround::kCell0))) + 1) * ClipGround::kCell0;
            const float rock = clip_.topAt(p.x, p.z);
            if (rock > bare + 0.1f && rock > std::max(at.y, bare) + kClimbM && bare < top) return true;   // a boulder's face
        }
        const float feet = std::max(at.y, bare) + kClimbM;
        for (const Solid &so : sol) {
            if (so.toolOnly) continue;   // (a bush: driven through, as it is walked through)
            const bool tree = so.ownerChunk == World::kStreamTreeOwner;
            if (hasVol(so)) {
                if (solidBoxWood(so, p.x, feet, p.z, top, 0.15f, VOXEL_M, foliageIds_)) {
                    if (tree) gCarTree = so, gCarTreeHave = true;
                    return true;
                }
                continue;
            }
            if (so.hx <= 0.0f || so.hz <= 0.0f || feet > so.top || top < so.baseY) continue;
            const float dx = (p.x - so.cx) / so.hx, dz = (p.z - so.cz) / so.hz;
            if (dx * dx + dz * dz < 1.0f) {
                if (tree) gCarTree = so, gCarTreeHave = true;
                return true;
            }
        }
        return false;
    };
    // (WHERE it met it, kept for carSmash -- the column, from the wheels' step to the roof: a bumper's fixed points missed
    //  a bough at head height or a trunk at the corner, and the car sat against it)
    auto hit = [&](const Vec3 &p) {
        carHitAt_ = Vec3(p.x, at.y + kClimbM, p.z);
        carHitTop_ = top;
        carHitHave_ = true;
        return true;
    };
    for (float l = -sp.halfLong; l <= sp.halfLong + 1e-3f; l += 0.4f)
        for (const float a : {-sp.halfWide, sp.halfWide})
            if (blocked(at + f * l + s * a)) return hit(at + f * l + s * a);
    for (float a = -sp.halfWide + 0.35f; a < sp.halfWide - 1e-3f; a += 0.35f)
        for (const float l : {-sp.halfLong, sp.halfLong})
            if (blocked(at + f * l + s * a)) return hit(at + f * l + s * a);
    return false;
}

// RUN OVER (user 2026-11-12: "if I run into life with a car or plane, they instantly break apart into chunks like when
// they die"). Every living animal whose OWN VOXELS the moving vehicle's box meets dies on the spot -- arrowKill's kill,
// the same pieces of meat, flung from the vehicle's middle. Over kRunOverMs only (a crawl nudges nothing). The box is
// grown back along the way it came by this frame's travel, so a 70 m/s plane cannot step over a deer between frames.
// Not the horse you ride (you are not on it at the wheel, but its slot is skipped all the same).
int ForestApp::vehicleRunsOverLife(float dt) {
    constexpr float kRunOverMs = 1.5f;
    constexpr int kMostPerFrame = 8;   // (a shatter is on the frame: a flock met at once spreads over a few)
    const Car &c = car_;
    const CarSpec &sp = carSpec_;
    const float v = std::sqrt(c.speed * c.speed + c.vy * c.vy);
    if (!c.placed || !world_.flyersLoaded() || v < kRunOverMs) return 0;
    Vec3 right, up, into;
    vehicleBasis(c.yaw, c.pitch, c.roll, &right, &up, &into);
    const float travel = v * dt;
    // (`into` points to the BACK: driving forward, last frame's place is behind)
    const Vec3 mid = c.pos + up * (sp.bodyUpVox * VOXEL_M) + into * (0.5f * travel * (c.speed >= 0.0f ? 1.0f : -1.0f));
    const float hl = sp.halfLong + 0.5f * travel + 0.1f, hw = sp.halfWide + 0.1f, ht = sp.halfTall + 0.1f;
    const float reach = std::sqrt(hl * hl + hw * hw + ht * ht);
    auto inBox = [&](const Vec3 &p) {
        const Vec3 q = p - mid;
        return std::fabs(dot(q, into)) <= hl && std::fabs(dot(q, right)) <= hw && std::fabs(dot(q, up)) <= ht;
    };
    const int rideSlot = bunnies_.ridden() >= 0 ? kMarchSlot0 + bunnies_.ridden() : -1;
    std::vector<Vec3> pts;
    int killed = 0;
    for (int i = 0; i < kFlyerInstances && killed < kMostPerFrame; ++i) {
        if (i == rideSlot) continue;
        const LifeKind kind = lifeKindAt(i);
        if (!kind.alive()) continue;
        Vec3 m{0.0f, 0.0f, 0.0f}, h{0.0f, 0.0f, 0.0f};
        if (!world_.flyerBox(i, &m, &h)) continue;
        const Vec3 d = m - mid;
        const float rr = reach + length(h);
        if (dot(d, d) > rr * rr) continue;
        pts.clear();
        bool hit = false;
        if (world_.flyerVoxelSamples(i, &pts, 256) > 0) {
            for (const Vec3 &p : pts)
                if (inBox(p)) { hit = true; break; }
        } else {
            hit = inBox(m);
        }
        if (!hit) continue;
        // arrowKill's kill, in its order (the name first, then the shatter -- see strikeLife)
        toolSfx_.lifeKilled();
        v2::crumbAction("killing the %s (%s) at (%.1f, %.1f, %.1f)", kind.name, sp.plane() ? "plane" : "car", m.x, m.y, m.z);
        // (ROADKILL'S MEAT GOES -- user 2026-11-12: "the meat from the roadkill is not dissapearing": 12 s, then it sinks
        //  away -- World::sinkExpiredMeat; a hunt's meat keeps its half hour)
        world_.meatLifeOverride = 12000.0;
        lastPieces_ = world_.shatterFlyer(physics_, i, mid, simMs_);
        world_.meatLifeOverride = 0.0;
        particles_.deathBurst(m, simMs_);
        killLifeAt(i);
        lifeHits_.clear(i);
        std::printf("v2: the %s ran over the %s at %.0f km/h -- %d pieces of meat\n", sp.name.c_str(), kind.name,
                    double(v * 3.6f), lastPieces_);
        std::fflush(stdout);
        ++killed;
    }
    return killed;
}

// THE BOARDING (boardBlend): the moment you got into the canoe, and where you were then -- your eye and its view, your
// feet -- and the view the canoe's camera wants; carEnter sets them, tickBoat and the body's seat (app_frame) blend from
// them. File statics: a blink reload drops a boarding in progress, which only ends it early
namespace {
constexpr double kBoardMs = 700.0;
double gBoardAtMs = -1.0;
Vec3 gBoardEye{0.0f, 0.0f, 0.0f}, gBoardFeet{0.0f, 0.0f, 0.0f};
float gBoardYaw0 = 0.0f, gBoardPitch0 = 0.0f, gBoardYaw1 = 0.0f, gBoardPitch1 = 0.0f;
}   // namespace

float ForestApp::boardBlend() const {
    if (gBoardAtMs < 0.0 || !car_.on || carSpec_.name != "canoe") return 1.0f;
    const float t = float(std::clamp((simMs_ - gBoardAtMs) / kBoardMs, 0.0, 1.0));
    return t * t * (3.0f - 2.0f * t);
}

Vec3 ForestApp::boardFeet() const { return gBoardFeet; }

// E HELD ON THE CANOE: when the hold began (sim ms, -1 none) -- a second of it gets you in (tickCanoeHold)
namespace {
// (INSTANT since the same afternoon -- user 2026-11-28: "actually just make the mechanics instant": the press boards on the
//  next tick; the button still pushes in for it -- app_hud.cpp)
constexpr double kCanoeHoldMs = 0.0;
double gCanoeHoldAt = -1.0;
}   // namespace

void ForestApp::canoeHold(bool down) {
    if (!down) gCanoeHoldAt = -1.0;
    else if (gCanoeHoldAt < 0.0) gCanoeHoldAt = simMs_;   // (the key's repeats do not start it again)
}

float ForestApp::canoeHoldT() const {
    // (a 0 ms hold -- instant -- is full at once: no division by it)
    if (gCanoeHoldAt < 0.0) return -1.0f;
    return kCanoeHoldMs <= 0.0 ? 1.0f : float(std::clamp((simMs_ - gCanoeHoldAt) / std::max(kCanoeHoldMs, 1.0), 0.0, 1.0));
}

void ForestApp::tickCanoeHold() {
    if (gCanoeHoldAt < 0.0) return;
    if (!canoeAimed()) {   // (looked away, or something else took you: the hold is let go)
        gCanoeHoldAt = -1.0;
        return;
    }
    if (simMs_ - gCanoeHoldAt >= kCanoeHoldMs) {
        gCanoeHoldAt = -1.0;
        const int t = boardAimed();
        if (t == 0) carEnter();
        else if (t > 0) {   // (an AI's: /boat /car /plane's takeover, as the right button did)
            const std::string name = aiVeh_[t - 1].spec.name;
            spawnTakesAi_ = true;
            std::printf("v2: car -- E held on the AI's %s: %s\n", name.c_str(), spawnVehicle(name).c_str());
            std::fflush(stdout);
        }
    }
}

// THE RIGHT BUTTON: out of the car when you are in it; into it when the crosshair is on it, within kCarReachM
bool ForestApp::carClick() {
    // (NOT OUT OF THE CANOE -- user 2026-11-28: "I want be able to fish in third person": E leaves it now, and the right
    //  button is the rod's reel there, as on foot)
    // (...THE CANOE LEFT BY IT AGAIN unless the rod is in hand -- user 2026-11-28: "also let me open the inventory while on the
    //  boat by pressing e": E is the inventory there now, so the right button is the way out; with the rod drawn it reels)
    // (...ONLY WHILE ITS LINE IS OUT -- user 2026-11-29: "i CANT EXIT THE CANOE on earth.bat" + "its suppoed to be right click to
    //  get in and leave": with the rod merely in hand the right button reeled nothing and you could not get out. It reels
    //  while the line is cast (rodCast_ 1 drawn back, 2 out); with the line hanging it gets you out, as anywhere)
    if (car_.on && carSpec_.name == "canoe" && rodTool_ >= 0 && held_.ready() && held_.selected() == rodTool_ && rodCast_ != 0) return false;
    if (car_.on) {
        carExit();
        return true;
    }
    // INTO IT AGAIN BY THE RIGHT BUTTON (user 2026-11-28: "remove the e from getting it. put it back to right click" -- for
    // an hour it was E, held then instant): whichever vehicle boardAimed finds under the crosshair -- your own (the canoe's
    // whole hull, 7 m), or an AI's (the takeover) -- at once. The prompt over it is a mouse with its right button lit
    // (ui/app_hud.cpp)
    const int t = boardAimed();
    if (t == 0) {
        carEnter();
        return true;
    }
    if (t > 0) {
        const std::string name = aiVeh_[t - 1].spec.name;
        spawnTakesAi_ = true;
        std::printf("v2: car -- right click on the AI's %s: %s\n", name.c_str(), spawnVehicle(name).c_str());
        std::fflush(stdout);
        return true;
    }
    return false;
}

// WHICH VEHICLE E BOARDS (the right button's old test): your own where it stands -- the canoe from 7 m and 30 cm round its
// hull, the rest 20 cm round theirs at their own reach -- else an AI's (the one you got out of, or any of theirs)
int ForestApp::boardAimed() const {
    if (car_.on || player_.dead || deathAtMs_ >= 0.0) return -1;
    const bool canoe = carSpec_.name == "canoe";
    if (car_.placed && !(car_.world ? world_.levelOn() : !world_.levelOn()) &&
        vehicleAimed(car_, carSpec_, canoe ? 0.3f : 0.2f, canoe ? 7.0f : -1.0f))
        return 0;
    if (!world_.levelOn())
        for (int k = 0; k < kAiVehMax; ++k) {
            const AiVeh &v = aiVeh_[k];
            if (v.on && v.car.placed && vehicleAimed(v.car, v.spec, 0.2f)) return 1 + k;
        }
    return -1;
}

Vec3 ForestApp::boardPromptAt(int target) const {
    const Car &cc = target <= 0 ? car_ : aiVeh_[target - 1].car;
    const CarSpec &sp = target <= 0 ? carSpec_ : aiVeh_[target - 1].spec;
    return cc.pos + Vec3(0.0f, sp.bodyUpVox * VOXEL_M + sp.halfTall + 0.5f, 0.0f);
}

// (the ray from your eye against a vehicle's box, slab by slab, in its own frame -- within its reach)
bool ForestApp::vehicleAimed(const Car &cc, const CarSpec &sp, float pad, float reach) const {
    const Vec3 c = cc.pos + Vec3(0.0f, sp.halfTall, 0.0f);
    const Vec3 ax[3] = {Vec3(std::sin(cc.yaw), 0.0f, std::cos(cc.yaw)), Vec3(std::cos(cc.yaw), 0.0f, -std::sin(cc.yaw)),
                        Vec3(0.0f, 1.0f, 0.0f)};
    const float half[3] = {sp.halfLong + pad, sp.halfWide + pad, sp.halfTall + pad};
    const Vec3 o = pos_, d = forward();
    float t0 = 0.0f, t1 = reach > 0.0f ? reach : sp.reach;
    for (int i = 0; i < 3; ++i) {
        const float e = dot(ax[i], c - o), fd = dot(ax[i], d);
        if (std::fabs(fd) < 1e-6f) {
            if (std::fabs(e) > half[i]) return false;
            continue;
        }
        float ta = (e - half[i]) / fd, tb = (e + half[i]) / fd;
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta), t1 = std::min(t1, tb);
        if (t0 > t1) return false;
    }
    return true;
}

// THE CANOE YOU ARE OUT OF, UNDER YOUR CROSSHAIR (the E prompt over it -- ui/app_hud.cpp -- and E's way back in, app_input.cpp)
bool ForestApp::canoeAimed() const {
    // (THE WHOLE CANOE -- user 2026-11-28: "the e only pops up in a very specific spot on the canoe. have the whole canoe pop
    //  the e up": its 4 m reach from your eye left most of a 3.6 m hull out of it from the bank -- 7 m, and 30 cm round it)
    return boardAimed() >= 0;   // (every vehicle's since E boards them all)
}

void ForestApp::carEnter() {
    Car &c = car_;
    c.on = true;
    // (NO HOLD LEFT WAITING FOR YOU -- user 2026-11-20: "when I exit the jet, it teleports me to the cabin... just have it
    //  exit me the vehicle whereever I am": earth.bat's --spawn-plane puts you in the jet while the launch's hold on the
    //  cabin's floor (houseHoldMs_, app_capture.cpp) still waits for that floor to load -- and it only runs on foot, so it
    //  pinned you back onto the cabin's floor the moment you got out. In a vehicle you have left that spot: both holds
    //  -- the cabin's and a teleport's -- let go)
    houseHoldMs_ = -1.0;
    tpHoldS_ = -1.0;
    c.w = c.s = c.a = c.d = false;
    // (INTO THE CANOE SMOOTHLY -- boardBlend: where you were, kept; the view below is where the camera goes)
    const bool board = carSpec_.name == "canoe";
    if (board) gBoardAtMs = simMs_, gBoardEye = pos_, gBoardFeet = player_.pos, gBoardYaw0 = yaw_, gBoardPitch0 = pitch_;
    // looking the way it faces, a little down onto it
    yaw_ = 180.0f - c.yaw * kRadToDeg;
    pitch_ = -12.0f;
    if (board) gBoardYaw1 = yaw_, gBoardPitch1 = pitch_, yaw_ = gBoardYaw0, pitch_ = gBoardPitch0;
    vehKnock();
    c.q = c.e = false;
    // (out of [F]'s flight at the wheel: a vehicle's crash must reach you -- see planeCrash)
    if (player_.fly) player_.leaveFlight();
    // (and the crafting / inventory showcase shut: none in a vehicle -- openShowcase)
    if (craftOpen_) setCraftOpen(false);
    std::printf("v2: car -- in the %s: W drives, S brakes and reverses, A / D steer, Q / E turn it on the spot; right click to get out\n",
                carSpec_.name.c_str()), std::fflush(stdout);
}

void ForestApp::carExit() {
    Car &c = car_;
    if (!c.on) return;
    c.on = false;
    carScript_.clear();
    c.w = c.s = c.a = c.d = c.q = c.e = false;
    // OUT BY ITS DOOR: beside it on one side or the other (or behind it), where you stand clear of the level
    const Vec3 f = carForward(), s(std::cos(c.yaw), 0.0f, -std::sin(c.yaw));
    Vec3 at = c.pos - f * (carSpec_.halfLong + 1.0f);
    for (const Vec3 &o : {s * (carSpec_.halfWide + 0.9f), s * -(carSpec_.halfWide + 0.9f)}) {
        const Vec3 p = c.pos + o;
        if (!world_.levelSolidAtM(p + Vec3(0.0f, 0.5f, 0.0f)) && !world_.levelSolidAtM(p + Vec3(0.0f, 1.5f, 0.0f)) &&
            !editSolidAtM(p + Vec3(0.0f, 0.5f, 0.0f), true) && !editSolidAtM(p + Vec3(0.0f, 1.5f, 0.0f), true)) {
            at = p;
            break;
        }
    }
    // OUT OF A BOAT, ONTO ITS DECK (user 2026-11-20: "when I right click to get off the boat.... have the player stand on
    // the boat instead of teleporting to the water"): a third of the way back from its middle, on the deck's top -- the
    // deck carries you from there (see tickCar's boat)
    if (c.world && carSpec_.boat()) {
        at = c.pos - f * (carSpec_.halfLong * 0.35f);
        at.y = c.pos.y + boatDeckM(carSpec_);
    } else if (c.world) {   // (the open world: onto the ground there -- or, out of a flying plane, where it is: you fall)
        if (c.air) at = c.pos + Vec3(0.0f, -1.0f, 0.0f);
        else {
            const float gy = carGroundY(at.x, at.z, at.y + 2.0f, true);
            if (std::isfinite(gy)) at.y = gy;
        }
    }
    player_.pos = at + Vec3(0.0f, 0.05f, 0.0f);
    player_.vy = 0.0f;
    pos_ = player_.eyePosition();
    vehKnock();
    std::printf("v2: car -- out at %.0f km/h\n", double(std::fabs(c.speed) * 3.6f)), std::fflush(stdout);
    // ...AND THE AI TAKES IT FROM THERE (North Cascades -- aiAdopt): it drives / sails / flies on as it was going
    aiAdopt();
}

// THE BUMPER'S BITE (see kCarSmashMs): the points across the front (the back, reversing) at two heights, each chipped as a
// round's impact is -- arrowChip's own classifier and carve: a tree's bark (a trunk cut through falls), a boulder, the
// ground, a loose body -- so it is the same chunks as a shot's, thrown the same way. False: too slow, or nothing taken
// (V2_CAR_TRACE=1: what stopped it, the first few times a second)
void ForestApp::carBlockTrace(const char *why, const Vec3 &at) {
    static const bool trace = [] { const char *e = std::getenv("V2_CAR_TRACE"); return e && *e == '1'; }();
    static double atMs = 0.0;
    static int n = 0;
    if (!trace) return;
    if (simMs_ >= atMs) atMs = simMs_ + 1000.0, n = 0;
    if (n++ < 2) std::printf("v2: car  blocked at (%.1f, %.1f) -- %s%c", double(at.x), double(at.z), why, 10);
}

bool ForestApp::carSmash(float yaw, float dt, bool grind, int vox, bool now) {
    static const bool kOff = std::getenv("V2_CAR_SMASH") && std::atoi(std::getenv("V2_CAR_SMASH")) == 0;
    Car &c = car_;
    // ...AND PUSHED SLOWLY, IT GRINDS (measured headless 2026-11-16: four bites at 51 km/h took a big pine's bark and a
    // bough, the car slowed under kCarSmashMs, bounced, and sat against the trunk for the rest of the run with W held --
    // "the car gets stuck very easily"): with the throttle on against a tree or a boulder (`grind` -- not a hillside, that
    // would be a tunnel) it goes on biting, kCarGrindGapS apart, until there is room to drive on
    const bool slow = std::fabs(c.speed) < kCarSmashMs;
    const bool pushing = c.on && (c.w || c.s) && grind;
    if (kOff || !c.world || world_.levelOn() || (slow && !pushing)) return false;
    if (now) carSmashT_ = 0.0f;
    if (slow) {
        carSmashT_ -= dt;
        if (carSmashT_ > 0.0f) return true;   // (held against it, waiting for the next bite)
    }
    carSmashT_ -= dt;
    if (carSmashT_ > 0.0f) {   // (between bites: it presses on, slowing, without bouncing)
        c.speed *= std::pow(kCarSmashLoss, dt / kCarSmashGapS);
        return true;
    }
    const CarSpec &sp = carSpec_;
    const float dirSign = slow ? (c.w ? 1.0f : -1.0f) : (c.speed >= 0.0f ? 1.0f : -1.0f);
    const Vec3 f(std::sin(yaw), 0.0f, std::cos(yaw)), sd(std::cos(yaw), 0.0f, -std::sin(yaw));
    const Vec3 dir = f * dirSign;
    int bites = 0;
    // (first where carHitsWild met it, up its column -- then the bumper's points)
    if (carHitHave_) {
        carHitHave_ = false;
        const float y0 = carHitAt_.y, y1 = std::max(carHitAt_.y, carHitTop_ - 0.2f);
        for (int k = 0; k < 3 && bites < kCarSmashBites; ++k) {
            const Vec3 p(carHitAt_.x, y0 + (y1 - y0) * float(k) / 2.0f, carHitAt_.z);
            const int before = lastChipN_;
            lastChipN_ = 0;
            arrowChip(p - dir * 0.3f, dir, vox);
            if (lastChipN_ > 0) ++bites;
            else lastChipN_ = before;
        }
    }
    for (const float h : {0.45f, 1.0f})
        for (const float a : {0.0f, -0.6f, 0.6f}) {
            if (bites >= kCarSmashBites) break;
            const Vec3 p = c.pos + dir * (sp.halfLong + 0.15f) + sd * (a * sp.halfWide) + Vec3(0.0f, h, 0.0f);
            const int before = lastChipN_;
            lastChipN_ = 0;
            arrowChip(p, dir, vox);
            if (lastChipN_ > 0) ++bites;
            else lastChipN_ = before;
        }
    carSmashT_ = slow ? kCarGrindGapS : kCarSmashGapS;
    if (bites == 0) return false;
    if (slow) c.speed = 0.0f;
    else c.speed *= kCarSmashLoss;
    vehKnock();
    static int told = 0;
    if (told < 8) ++told, std::printf("v2: car -- rammed at %.0f km/h, %d chunk(s) out%c", double(std::fabs(c.speed) * 3.6f / kCarSmashLoss), bites, 10);
    return true;
}

void ForestApp::tickCar(float dt) {
    Car &c = car_;
    tickJetTracers(dt);   // (the jet's tracers fly on, whether or not it does)
    tickJetMissiles(dt);  // (...and its missiles)
    tickFlowFire();       // (...and NVIDIA Flow's fires: the explosions and the afterburner)
    tickCanoeHold();      // (...and E held on the canoe: in at a full second)
    // A SWIMMER IN A RIVER IS CARRIED (user 2026-11-15, "bring rivers"): most of the current's speed, downstream
    if (!c.on && clip_.ok && player_.swimming() && !player_.fly && !player_.dead) {
        float fx = 0.0f, fz = 0.0f;
        if (clip_.riverFlowAt(double(player_.pos.x) + clip_.originX, double(player_.pos.z) + clip_.originZ, &fx, &fz)) {
            const float k = 0.85f * std::min(dt, 0.05f);
            player_.pos.x += fx * k, player_.pos.z += fz * k;
        }
    }
    // --spawn-plane: YOU SPAWN IN THE PLANE (user 2026-11-14: "on spawn, automatically spawn me in a plane... just like what
    // /plane does") -- 1.5 s after the world is up (the boot's loading screen gone, or a respawn's curtain), the console's
    // own /plane; a death arms the next one
    // ...NOT ANY MORE: THE START ONLY (user 2026-11-20: "when I die spawn me in the cabin" -- the respawn put you on the
    // cabin's floor, and this put you straight back in the jet): a death disarms it, and you get up in the cabin
    if (opt_.spawnPlane && !opt_.playerBuild) {
        const bool down = player_.dead || deathAtMs_ >= 0.0;
        if (down) planeSpawnArmed_ = false, planeSpawnAtMs_ = -1.0;
        else if (planeSpawnArmed_ && (bootShown_ || bootReadyT_ >= 0.0) && !world_.levelOn()) {
            // (UNDER THE LOADING SCREEN -- user 2026-11-14: "when you load me in for the first time, you load me in as a
            //  regular player instead of the plane briefly": it waited 1.5 s after the screen went; now the moment the
            //  world is resident, while the screen still settles it -- the plane held still till it goes (tickPlane) --
            //  so the first frame seen is the cockpit's)
            if (planeSpawnAtMs_ < 0.0) planeSpawnAtMs_ = simMs_;
            if (simMs_ >= planeSpawnAtMs_) {
                planeSpawnArmed_ = false, planeSpawnAtMs_ = -1.0;
                // (the JET, as it has spawned since 11-14 -- /plane is the stunt plane since 2026-11-16, /jet the F-16)
                std::printf("v2: --spawn-plane -- %s\n", runCommand("jet").c_str());
                std::fflush(stdout);
            }
        }
    }
    auto hideAll = [&] {
        if (!c.shown) return;
        for (int i = 0; i < 5; ++i) {
            const bool rear = i > 0 && !carSpec_.hub[i - 1].front;
            const int mo = i == 0 ? carBodyModel_ : rear ? carRearWheelModel_ : carWheelModel_;
            const int sx = i == 0 ? carBodySx_ : rear ? carRearWheelSx_ : carWheelSx_;
            const int sy = i == 0 ? carBodySy_ : rear ? carRearWheelSy_ : carWheelSy_;
            const int sz = i == 0 ? carBodySz_ : rear ? carRearWheelSz_ : carWheelSz_;
            if (mo >= 0) world_.publishProp(carSlot0_ + i, false, mo, sx, sy, sz, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        }
        for (int q = 0; q < 2; ++q)   // (a sailboat's sails, slots 1 and 2)
            if (carSailModel_[q] >= 0)
                world_.publishProp(carSlot0_ + (carSpec_.heli() ? 2 : 1) + q, false, carSailModel_[q], carSailDims_[q][0], carSailDims_[q][1],   // (a helicopter's tail rotor: slot 2)
                                   carSailDims_[q][2], pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        if (carSpec_.plane() && carPropModel_ >= 0)
            world_.publishProp(carSlot0_ + 1, false, carPropModel_, carPropSx_, carPropSy_, carPropSz_, pos_, Vec3(1, 0, 0),
                               Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        publishJetRacks(false, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));   // (the jet's missiles on their rails)
        publishJetFlame(false, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));
        world_.flushFlyerInstances();
        carPhysSync(false, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));
        carRbRelease();
        c.shown = false;
    };
    // A LEVEL'S CAR LIVES IN ITS LEVEL; /car's and /plane's in the open world -- a level opening takes those away
    if (c.world ? world_.levelOn() : !world_.levelOn()) {
        if (c.on) carExit();
        hideAll();
        if (c.world) c = Car{};
        publishWake();
        tickVehicleSound(dt);   // (and its engine note fades: this path never ticked it, so a loop playing here held on)
        return;
    }
    publishWake();   // (the boat's wake to the water -- none without one)
    if (!c.world && !c.tried) loadCar();
    if (!c.placed) {
        tickVehicleSound(dt);
        return;
    }
    dt = std::clamp(dt, 0.0f, 0.05f);
    if (c.on && (player_.dead || deathAtMs_ >= 0.0)) carExit();   // (shot dead at the wheel: out, as meat)
    if (c.on) player_.seated();   // (no fall while it carries you -- see Player::seated)
    if (carSpec_.plane()) {
        if (carSpec_.heli()) tickHeli(dt);   // (a helicopter: its own flight -- below)
        else tickPlane(dt);
        if (!c.placed) {   // (it crashed this frame: the wreck is all there is -- planeCrash)
            tickVehicleSound(dt);
            return;
        }
        vehicleRunsOverLife(dt);
        tickVehicleSound(dt);
        return;
    }
    if (carSpec_.boat()) {
        // YOU ON ITS DECK, CARRIED (user 2026-11-20: "improve the players contact with the boat so he can stand on top of it
        // without glitching or sliding off of it"): only the AI's boats carried you (tickAiVehicles) -- your own, put by,
        // still bobbed, drifted on the current and swung on the wind under your feet, and the deck's boxes went out from
        // under you a little every frame: a jitter, then a slide off the side. Now it carries you as theirs do -- its move,
        // its rise and fall, and its turn about its middle
        const bool riding = !c.on && onBoatDeck(c, carSpec_);
        const Vec3 rideFrom = c.pos;
        const float rideYaw = c.yaw;
        tickBoat(dt);
        if (riding && c.placed) {
            const float dy = c.yaw - rideYaw;
            const Vec3 rel = player_.pos - rideFrom;
            const float cs = std::cos(dy), sn = std::sin(dy);
            const Vec3 relT(rel.x * cs + rel.z * sn, rel.y, -rel.x * sn + rel.z * cs);
            const Vec3 shift = (c.pos + relT) - player_.pos;
            const Vec3 move(shift.x, c.pos.y - rideFrom.y, shift.z);
            player_.pos = player_.pos + move;
            pos_ = pos_ + move;
            yaw_ -= dy * kRadToDeg;
        }
        tickVehicleSound(dt);
        return;
    }

    tickCarDrive(dt);
}

// THE CAR'S PEDALS, WHEEL, MOVE AND BODY -- yours (tickCar, above) and an AI driver's (tickAiVehicles: its Car swapped
// into car_, its hands -- Car::ai -- on the controls)
void ForestApp::tickCarDrive(float dt) {
    Car &c = car_;
    const bool drv = c.on || c.ai;   // (hands on it: yours or an AI's)
    // A RIGID BODY (see carRb_ in app_car.inl): yours in the open world -- made the first frame it is wanted, let go when
    // it is not (an AI takes it, a level opens)
    bool rigid = carRbWanted();
    if (!rigid && carRb_ >= 0) carRbRelease();
    if (rigid && carRb_ < 0) carRbStart();
    rigid = rigid && carRb_ >= 0;
    // THE PEDALS
    const CarSpec &sp = carSpec_;
    const bool w = drv && c.w, s = drv && c.s;
    // THE BOOST (user 2026-11-14: "create a boost effect on the car when the player is pressing shift. only let it last
    // briefly. much like the slide in fps.bat"): the slide's shape -- a KICK the moment Shift goes down (x1.5 what you had,
    // at least 6 m/s, at most 1.6 x its top), then kCarBoostS of triple pull with the top raised x1.6, then the drag
    // eases it back; kCarBoostGapS before the next. Forward only (not in reverse, not on the brake)
    constexpr float kCarBoostS = 0.9f, kCarBoostGapS = 1.2f;
    c.boostGap = std::max(0.0f, c.boostGap - dt);
    // ...HELD, IT GOES AGAIN BY ITSELF (user 2026-11-19: "let me hold down shift while boosting the car to continuously
    // boost.. keep the cooldown though"): Shift down is a press each time the gap allows -- the same boost, the same gap
    const bool boostPress = drv && c.boostKey;
    c.boostWas = drv && c.boostKey;
    if (boostPress && c.boostT <= 0.0f && c.boostGap <= 0.0f && c.speed > -0.5f && !s) {
        c.boostT = kCarBoostS;
        c.speed = std::min(sp.top * 1.6f, std::max(6.0f, c.speed * 1.5f));
        carRbKickTo_ = c.speed;   // (the rigid body: thrown to it on the next step)
        toolSfx_.eat();   // (user 2026-11-17: "for the boosting sound... use the eating effect sound" -- was the knock)
        std::printf("v2: car -- BOOST to %.0f km/h\n", double(c.speed * 3.6f));
        std::fflush(stdout);
    }
    const bool boosting = c.boostT > 0.0f;
    if (boosting) {
        c.boostT -= dt;
        if (c.boostT <= 0.0f) c.boostT = 0.0f, c.boostGap = kCarBoostGapS;
    }
    const float topNow = boosting ? sp.top * 1.6f : sp.top, accelNow = boosting ? sp.accel * 3.0f : sp.accel;
    if (boosting && !s) {
        c.speed += accelNow * std::max(0.0f, 1.0f - c.speed / topNow) * dt;
    } else if (w && !s) {
        if (c.speed < -0.1f) c.speed = std::min(0.0f, c.speed + sp.brake * dt);
        else c.speed += sp.accel * std::max(0.0f, 1.0f - c.speed / sp.top) * dt;
    } else if (s && !w) {
        if (c.speed > 0.1f) c.speed = std::max(0.0f, c.speed - sp.brake * dt);
        else c.speed = std::max(-sp.reverseTop, c.speed - sp.reverseAccel * dt);
    } else {
        const float slow = std::min(std::fabs(c.speed), kCarCoast * dt);
        c.speed -= c.speed > 0.0f ? slow : -slow;
    }
    c.speed -= c.speed * std::fabs(c.speed) * kCarDrag * dt;
    // THE WHEEL: A left, D right -- less lock the faster it goes; back to straight when let go
    const float want = (c.ai ? std::clamp(c.aiSteer, -1.0f, 1.0f) : float(drv && c.a) - float(drv && c.d)) * sp.steerMax /
                       (1.0f + std::fabs(c.speed) / sp.steerFade);   // (an AI's wheel is analog: Car::aiSteer)
    const float rate = std::fabs(want) > std::fabs(c.steer) || want * c.steer < 0.0f ? kCarSteerRate : kCarSteerBack;
    c.steer += std::clamp(want - c.steer, -rate * dt, rate * dt);
    // THE MOVE: a bicycle's -- the heading turns by speed / wheelbase * tan(steer); into the level, it stops and bounces
    const float yawWas = c.yaw;
    if (rigid) {
        // THE RIGID BODY'S: the pedals and the wheel handed to its tyres (carRbStep, every solver step), and where the
        // solver has put it read back (carRbSync)
        carRbIn_.drv = drv;
        carRbIn_.drive = (drv && c.w && !c.s) ? 1 : (drv && c.s && !c.w) ? -1 : 0;
        carRbIn_.boost = boosting;
        carRbIn_.accel = accelNow, carRbIn_.top = topNow;
        carRbIn_.spin = drv ? (float(c.q) - float(c.e)) * sp.spinDps / kRadToDeg : 0.0f;
        carRbIn_.flipRoll = drv && c.on ? float(c.d) - float(c.a) : 0.0f;    // (D rolls it right, A left -- the flip)
        carRbIn_.flipPitch = drv && c.on ? float(c.w) - float(c.s) : 0.0f;   // (W the nose down, S up)
        carRbSync(dt);
        if (gCarHung) {   // (hung up on something -- see kHungS: upright where it last drove well, or where it is)
            gCarHung = false;
            const CarGood *back = nullptr;
            for (int k = 0; k < gCarGoodN; ++k) {   // (the newest at least 1.5 s before now, within 40 m)
                const CarGood &g = gCarGood[(gCarGoodAt - 1 - k + 16) % 8];
                const Vec3 d = g.pos - c.pos;
                if (simMs_ - g.ms >= 1500.0 && d.x * d.x + d.z * d.z < 1600.0f) { back = &g; break; }
            }
            if (back) {
                c.pos = back->pos, c.yaw = back->yaw;
                gCarGoodN = 0;   // (a fresh trail from here)
            }
            std::printf("v2: car -- hung up %.0f s with no wheel down: %s\n", double(kHungS), carReset().c_str());
            std::fflush(stdout);
        }
    } else {
    // (...held to the tyres' grip: the turn is never more than kCarGrip of sideways pull -- a 90 km/h flick of the
    //  wheel was a 5 g spin; a crawl still turns as tight as the lock allows)
    float yawRate = c.speed / sp.wheelbase * std::tan(c.steer);
    if (std::fabs(c.speed) > 1.0f) yawRate = std::clamp(yawRate, -sp.grip / std::fabs(c.speed), sp.grip / std::fabs(c.speed));
    // Q / E: TURNED ON THE SPOT (user 2026-11-12: "give me controls to move the bus around the map and rotate it") -- not
    // a thing tyres do, a hand placing it: Q to the left, E to the right, spinDps a second, on top of the drive
    yawRate += (float(drv && c.q) - float(drv && c.e)) * sp.spinDps / kRadToDeg;
    float newYaw = c.yaw + yawRate * dt;   // (+ the drift's swing, below)
    // (...and what is left of a knock's spin -- see carImpact below; the tyres kill it in a moment, faster when slow)
    if (c.hitSpin != 0.0f) {
        newYaw += c.hitSpin * dt;
        c.hitSpin *= std::exp(-(c.air ? 0.5f : 4.0f) * dt);
        if (std::fabs(c.hitSpin) < 0.02f) c.hitSpin = 0.0f;
    }
    // ITS COURSE FOLLOWS ITS NOSE, NOT AT ONCE (see Car::velYaw): slow, it goes where it points; fast, the turn takes hold
    // over a moment -- the tail steps out and it carries on a little the way it was going
    // ...AND A SUBTLE DRIFT (user 2026-11-17: "add subtle drifting to the car"): past ~45 km/h a held turn steps the TAIL
    // OUT -- the nose swings a little further round than its course turns, up to kDriftMaxRad at speed, more on the brake
    // (the weight off the rear wheels) and the boost; let the wheel go and the tyres pull the nose back in line with where
    // it is going. Forwards and on the ground only (in the air nothing grips). It turns the nose (yaw) after the fact, so
    // the course below still follows it at the tyres' grip
    float driftYaw = 0.0f;
    if (c.world && !c.air && c.speed > 0.0f && c.velYawOk) {
        constexpr float kDriftMaxRad = 0.24f, kDriftFromMs = 12.0f, kDriftFullMs = 30.0f, kDriftRate = 2.2f;
        const float fast = std::clamp((c.speed - kDriftFromMs) / (kDriftFullMs - kDriftFromMs), 0.0f, 1.0f);
        float slip = c.yaw - c.velYaw;   // (+ the nose round to the left of its course)
        while (slip > 3.14159265f) slip -= 6.2831853f;
        while (slip < -3.14159265f) slip += 6.2831853f;
        const float turning = std::fabs(c.steer) > 0.02f ? (c.steer > 0.0f ? 1.0f : -1.0f) : 0.0f;
        const float push = (drv && c.s ? 1.6f : 1.0f) * (boosting ? 1.3f : 1.0f);
        const float driftWant = std::clamp(turning * kDriftMaxRad * fast * push * std::min(1.0f, std::fabs(c.steer) / 0.15f), -0.35f, 0.35f);
        driftYaw = (driftWant - slip) * kDriftRate * (turning != 0.0f ? fast : 1.0f) * dt;
    }
    newYaw += driftYaw;
    if (!c.velYawOk || std::fabs(c.speed) < 1.0f) c.velYaw = newYaw, c.velYawOk = true;
    {
        float dy = newYaw - c.velYaw;
        while (dy > 3.14159265f) dy -= 6.2831853f;
        while (dy < -3.14159265f) dy += 6.2831853f;
        const float grip = kCarGripHi + (kCarGripLo - kCarGripHi) * std::clamp(1.0f - std::fabs(c.speed) / kCarGripFadeMs, 0.0f, 1.0f);
        c.velYaw += dy * std::min(1.0f, (c.air ? 0.0f : grip) * dt);   // (in the air nothing turns its course)
        // (a slide scrubs speed: the more across its wheels it is going, the more)
        if (!c.air) c.speed -= c.speed * std::min(1.0f, std::fabs(dy)) * 0.9f * dt;
    }
    Vec3 next = c.pos + Vec3(std::sin(c.velYaw), 0.0f, std::cos(c.velYaw)) * (c.speed * dt);
    if (std::fabs(c.speed) > 1e-3f || newYaw != c.yaw) {
        // (a tree or a boulder too -- unless it is ALREADY in one, spawned or turned into it: then it may drive out)
        // NEVER STUCK FOR GOOD (user 2026-11-16: "the car gets stuck very easily" -- measured headless: after the ram and the
        // grind a trunk's last splinters, or the felled tree lying over the bonnet, could be neither driven past nor chipped,
        // and the car sat against them with W held for good). Pushed against the same thing for kCarStuckS with nothing
        // giving, it is let through the wild's solids for kCarSlipS -- the wood and the boulders, never the level's walls --
        // and over a lip of the ground up to kCarHopM
        const bool pushingNow = drv && (c.w || c.s);
        if (!pushingNow || std::fabs(c.speed) > 2.0f) carStuckS_ = 0.0f;
        carSlipS_ = std::max(0.0f, carSlipS_ - dt);
        bool slipping = carSlipS_ > 0.0f;
        // ...AND NOT THROUGH A TREE (user 2026-11-17: "the car is clipping straight through trees. fix this" + "have the car
        // take out chunks of the tree"): the slip above let it through any trunk it had pushed at for kCarStuckS, and once
        // inside one it drove on through the rest. Now a car stuck against the wild takes a BIG bite (kCarStuckBiteVox --
        // a trunk cut through falls, as a shot's carve does) and slips only when even that took nothing (a bridge's
        // barrier); and a car already inside wood chews its way out, chunks flying, instead of passing through it
        bool wildNext = !carHits(next, newYaw) && carHitsWild(next, newYaw);
        // THROUGH IT, SLOWER (user 2026-11-20: "when crashing into a tree for example... the car instantly stops... have it
        // just slow the car down, but not completely stop"): at speed a trunk or a boulder ahead is hit, not a wall -- a
        // bite out of it (carSmash, the chunks flying), a knock, a dent, kCarPlowLoss of the speed gone, and the car carries
        // on through it for kCarPlowS. Slower than kCarPlowMs it is stopped as before (a crawl does not drive through a wood)
        {
            constexpr float kCarPlowMs = 4.0f, kCarPlowLoss = 0.35f, kCarPlowS = 0.5f;
            if (!slipping && wildNext && std::fabs(c.speed) > kCarPlowMs) {
                const float was = c.speed;
                // ...AND A TREE IT CAN BRING DOWN, IT DOES (user 2026-11-22: "Im running into a tree with the car but its not
                // tilting over"): a trunk no thicker than the hit can take (kCarFellR0 + kCarFellRPerMs of the speed: ~0.3 m
                // across at 30 km/h, ~0.6 m at 100) is FELLED WHOLE -- World::fellTree, the axe's own fall -- tipping over the
                // way the car was going, and the car loses less than biting into it; an old giant still only loses a chunk
                constexpr float kCarFellMs = 5.0f, kCarFellR0 = 0.18f, kCarFellRPerMs = 0.016f, kCarFellLoss = 0.2f;
                bool felled = false;
                if (gCarTreeHave && std::fabs(was) > kCarFellMs &&
                    std::max(gCarTree.hx, gCarTree.hz) <= kCarFellR0 + kCarFellRPerMs * std::fabs(was)) {
                    const Vec3 course = Vec3(std::sin(c.velYaw), 0.0f, std::cos(c.velYaw)) * (was >= 0.0f ? 1.0f : -1.0f);
                    felled = world_.fellTree(physics_, gCarTree, course, simMs_);
                    if (felled) {
                        gCarTreeHave = false;
                        std::printf("v2: car -- knocked a tree over at %.0f km/h (trunk %.2f m across)%c", double(std::fabs(was) * 3.6f),
                                    double(2.0f * std::max(gCarTree.hx, gCarTree.hz)), 10);
                    }
                }
                if (!felled) carSmash(newYaw, dt, /*grind=*/false, kCarSmashVox, /*now=*/true);
                c.speed = was * (1.0f - (felled ? kCarFellLoss : kCarPlowLoss));
                carSlipS_ = kCarPlowS, slipping = true, wildNext = false;
                vehKnock();
                if (!c.ai && std::fabs(was) > 8.0f) carDent(carForward() * (was >= 0.0f ? -1.0f : 1.0f), std::fabs(was) * 0.4f);
                next = c.pos + Vec3(std::sin(c.velYaw), 0.0f, std::cos(c.velYaw)) * (c.speed * dt);
                static const bool trace = [] { const char *e = std::getenv("V2_CAR_TRACE"); return e && *e == '1'; }();
                if (trace) std::printf("v2: car  PLOW through a trunk or a boulder: %.0f -> %.0f km/h\n", double(was * 3.6f), double(c.speed * 3.6f));
            }
        }
        // A KNOCK, NOT A WALL OF GLUE (user 2026-11-18: "add realisitc physics to the car when it bumps into something. the
        // car needs to behave better in regards to the world"): what a blocked step did was reverse the car at a quarter of
        // its speed, straight back the way it came, whatever the angle. Now the obstacle is felt round the course: the
        // nearest open way within 60 degrees either side of where it was going is the surface it glanced off -- it SLIDES
        // that way (its course turned onto it, its speed scrubbed by the angle: a scrape keeps most, a square hit little),
        // the body knocked round toward it and given a spin the tyres then kill; nothing open within 60 degrees is head-on --
        // it rebounds (a third of its speed back, more for a fast hit) with a spin off the side the hit was on. Big hits
        // knock louder. The bumper's bite (carSmash) still comes first at speed: this is what happens when nothing gives
        const float riseNow = (slipping ? kCarHopM : kCarClimbM) + std::fabs(c.speed) * dt * 1.2f;
        const auto carImpact = [&](const char *what) {
            const float v = c.speed, av = std::fabs(v);
            const auto open = [&](float a) {
                const float vy = c.velYaw + a;
                const Vec3 p = c.pos + Vec3(std::sin(vy), 0.0f, std::cos(vy)) * (v * dt + (v >= 0.0f ? 0.05f : -0.05f));
                if (carHits(p, c.yaw) || carHitsWild(p, c.yaw)) return false;
                if (c.world) {
                    const float g = carGroundY(p.x, p.z, c.pos.y, false);
                    if (!std::isfinite(g) || g > c.pos.y + riseNow) return false;
                }
                return true;
            };
            if (av > 0.5f) {
                for (const float a : {0.3f, 0.6f, 1.05f})
                    for (const float sgn : {1.0f, -1.0f})
                        if (open(sgn * a)) {
                            c.velYaw += sgn * a;                                   // (its course along the surface)
                            c.speed = v * std::cos(a) * (0.92f - 0.25f * (a / 1.05f));   // (scrubbed by the angle of the hit)
                            const float kick = sgn * a * std::min(1.0f, av / 12.0f);
                            if (!carHits(c.pos, c.yaw + 0.35f * kick) && !carHitsWild(c.pos, c.yaw + 0.35f * kick)) c.yaw += 0.35f * kick;
                            c.hitSpin += 1.6f * kick;
                            if (av > 3.0f) vehKnock();
                            carBlockTrace(what, next);
                            return;
                        }
            }
            // HEAD ON: a rebound and a spin off the side it was struck on (the side whose corner is the more blocked)
            const Vec3 sd(std::cos(c.yaw), 0.0f, -std::sin(c.yaw)), fw(std::sin(c.yaw), 0.0f, std::cos(c.yaw));
            const Vec3 tip = c.pos + fw * ((v >= 0.0f ? 1.0f : -1.0f) * (sp.halfLong + 0.2f));
            const bool leftHit = carHitsWild(tip + sd * (0.7f * sp.halfWide), c.yaw) || carHits(tip + sd * (0.7f * sp.halfWide), c.yaw);
            const bool rightHit = carHitsWild(tip - sd * (0.7f * sp.halfWide), c.yaw) || carHits(tip - sd * (0.7f * sp.halfWide), c.yaw);
            const float side = leftHit == rightHit ? 0.0f : (leftHit ? -1.0f : 1.0f);
            c.speed = -v * std::min(0.45f, 0.25f + av * 0.008f);
            c.hitSpin += side * std::min(2.5f, av * 0.12f) * (v >= 0.0f ? 1.0f : -1.0f);
            c.velYaw = c.yaw;
            if (av > 3.0f) vehKnock();
            carBlockTrace(what, next);
        };
        if (wildNext && carHitsWild(c.pos, c.yaw) && !slipping) carSmash(newYaw, dt, /*grind=*/true, kCarSmashVox, false);
        if (carHits(next, newYaw) || (!slipping && wildNext && !carHitsWild(c.pos, c.yaw))) {
            if (pushingNow && (carStuckS_ += dt) > kCarStuckS) {
                carStuckS_ = 0.0f;
                if (!(wildNext && carSmash(newYaw, dt, /*grind=*/true, kCarStuckBiteVox, /*now=*/true))) carSlipS_ = kCarSlipS;
            }
            if (std::fabs(c.speed) > 3.0f) vehKnock();
            // ...AND AT SPEED IT TAKES A CHUNK OUT (user 2026-11-16: "make it to where a car can run into the terrain, trees,
            // rocks, etc, and take chunks out"): carSmash bites what is in front of the bumper -- a tree's bark, a boulder,
            // the hill -- as a round does, and the car loses some of its speed instead of bouncing; the next frames bite
            // again until there is room to go on. Slower than kCarSmashMs it stops and bounces as before
            if (!carSmash(newYaw, dt, /*grind=*/true)) carImpact("a tree, a boulder or a wall (nothing taken)");
        } else if (!c.world) {
            const float gy = levelGroundY(next.x, next.z, c.pos.y);
            if (std::isfinite(gy) && std::fabs(gy - c.pos.y) < 0.6f) next.y = c.pos.y + (gy - c.pos.y) * std::min(1.0f, 12.0f * dt);
            else next.y = c.pos.y;
            c.pos = next, c.yaw = newYaw;
        } else {
            // THE OPEN WORLD: the clip ground under it. A rise of over 0.45 m in one step is a wall (a cliff, a boulder's
            // face, deep water) -- it stops and bounces; a drop it falls off under ONE GRAVITY and lands
            bool wet = false;
            // ON ITS WHEELS, NOT ITS MIDDLE (user 2026-11-14: "the car is clipping through the terrain ... it should be able
            // to drive on the terrain" + "it doesnt look like the cars wheels are touching the road"): it rests on the
            // ground under its four wheels -- their mean, so a dip is bridged instead of the nose and tail sinking into
            // its sides -- or on its belly over a crest, whichever is higher
            const float gc = carGroundY(next.x, next.z, c.pos.y, false);
            float gy = gc;
            {
                const Vec3 f(std::sin(newYaw), 0.0f, std::cos(newYaw)), sd(std::cos(newYaw), 0.0f, -std::sin(newYaw));
                const float L = std::max(0.6f, sp.wheelbase * 0.5f), Wd = std::max(0.4f, sp.halfWide * 0.8f);
                const float g4[4] = {carGroundY(next.x + f.x * L, next.z + f.z * L, c.pos.y, false),
                                     carGroundY(next.x - f.x * L, next.z - f.z * L, c.pos.y, false),
                                     carGroundY(next.x + sd.x * Wd, next.z + sd.z * Wd, c.pos.y, false),
                                     carGroundY(next.x - sd.x * Wd, next.z - sd.z * Wd, c.pos.y, false)};
                if (std::isfinite(g4[0]) && std::isfinite(g4[1]) && std::isfinite(g4[2]) && std::isfinite(g4[3]) && std::isfinite(gc))
                    gy = std::max(gc, 0.25f * (g4[0] + g4[1] + g4[2] + g4[3]));
            }
            const float sy = surfaceAt(next.x, next.z, &wet);
            // (A WALL IS A RISE IT CANNOT CLIMB IN THIS STEP -- user 2026-11-16: "the car gets stuck very easily" / "make the
            //  car navigate terrain easier": it was a fixed 0.45 m a frame, so at a low frame rate a steep but drivable hill
            //  was a wall, and every 50 cm lip of the voxel ground stopped it dead. Now kCarClimbM, and more the further it
            //  went this step -- up to a 50 degree slope at any frame rate)
            const float rise = (slipping ? kCarHopM : kCarClimbM) + std::fabs(c.speed) * dt * 1.2f;
            if (!std::isfinite(gy) || gy > c.pos.y + rise || (wet && sy - gy > 0.6f)) {
                if (std::fabs(c.speed) > 3.0f) vehKnock();
                if (pushingNow && (carStuckS_ += dt) > kCarStuckS) carSlipS_ = kCarSlipS, carStuckS_ = 0.0f;
                if (!(std::isfinite(gy) && !(wet && sy - gy > 0.6f) && carSmash(newYaw, dt, /*grind=*/false))) {
                    char why[96];
                    std::snprintf(why, sizeof why, "the ground rises %.2f m (it climbs %.2f)%s", double(gy - c.pos.y), double(rise),
                                  wet && sy - gy > 0.6f ? ", deep water" : "");
                    carImpact(why);
                }
            } else {
                // ...AND ON IT, NOT CHASING IT: it was eased toward the ground at 14x a second -- uphill at speed it trailed
                // under the rising slope (the clipping), and every step downhill began a fall from rest (the wheels a hand
                // over the road). Now: on the ground it is AT the ground, up a rise or down a descent it can follow at its
                // speed (to ~40 degrees); only past that -- a real edge -- does it leave it and fall
                const float follow = 0.06f + std::fabs(c.speed) * dt * 0.85f;
                // (SETTLED, NOT SNAPPED -- "it keeps bobbling": the body took the ground's height exactly every frame, every
                //  few-cm step of it; now it eases toward it at 15 a second, never more than 4 cm into it)
                // ...AND OFF A CREST IT FLIES (user 2026-11-17: "it also sticks to the ground when it should at times get some
                // air off of a hill"): on the ground it keeps count of its own climb (gvy); when the ground ahead falls
                // away under the arc that climb would carry it on -- a crest taken at speed, a ramp's lip, an edge -- it
                // leaves the ground with it and falls under ONE GRAVITY until it lands. Slowly it still follows the hill
                if (!c.air) {
                    const float arcY = c.pos.y + c.gvy * dt - 0.5f * 9.81f * dt * dt;
                    const bool thrown = std::fabs(c.speed) > kCarAirMs && c.gvy > 0.4f && gy < arcY - 0.05f;
                    if (thrown || gy < c.pos.y - follow) c.air = true, c.vy = thrown ? c.gvy : std::min(c.gvy, 0.0f);
                }
                if (!c.air) {
                    next.y = std::max(c.pos.y + (gy - c.pos.y) * std::min(1.0f, 25.0f * dt), gy - 0.04f), c.vy = 0.0f;
                    const float v = dt > 1e-5f ? (next.y - c.pos.y) / dt : 0.0f;
                    c.gvy += (std::clamp(v, -10.0f, 14.0f) - c.gvy) * std::min(1.0f, 9.0f * dt);
                } else {
                    c.vy -= 9.81f * dt;
                    next.y = std::max(gy, c.pos.y + c.vy * dt);
                    if (next.y <= gy + 1e-3f && c.vy < -5.0f) {
                        // (A HARD LANDING BOUNCES -- the rigid body, 2026-11-17: a fifth of the fall back up off its springs,
                        //  the springs taking the tilt back onto its wheels as it settles)
                        vehKnock();
                        c.vy = -0.2f * c.vy, next.y = gy + 0.01f;
                    } else if (next.y <= gy + 1e-3f) {
                        if (c.vy < -6.0f) vehKnock();
                        c.vy = 0.0f, c.gvy = 0.0f, c.air = false;
                    } else if (c.vy == 0.0f) {
                        c.vy = -1e-4f;   // (never exactly 0 in the air: 0 is "on its wheels" to the lean and the trace)
                    }
                }
                c.pos = next, c.yaw = newYaw;
            }
        }
    }
    }   // (the old drive -- not rigid)
    vehicleRunsOverLife(dt);
    {   // (V2_CAR_TRACE=1: where it is, how fast, every second -- the headless check that it drives)
        static const bool trace = [] { const char *e = std::getenv("V2_CAR_TRACE"); return e && *e == '1'; }();
        static double atMs = 0.0;
        if (trace && simMs_ >= atMs) {
            atMs = simMs_ + 1000.0;
            // (...and each wheel's foot against the ground under it, m: + over it, - into it)
            // (drawn: the DRAWN wheel -- with its suspension travel -- against the DRAWN top, clip_.topAt: what the eye sees)
            float gap[4] = {0, 0, 0, 0}, drawn[4] = {0, 0, 0, 0};
            if (c.world) {
                Vec3 rr, uu, ii;
                vehicleBasis(c.yaw, c.pitch, c.roll, &rr, &uu, &ii);
                for (int k = 0; k < 4; ++k) {
                    const CarSpec::Hub &wh = sp.hub[k];
                    const Vec3 foot = c.pos + rr * (wh.across * VOXEL_M) + ii * (wh.along * VOXEL_M) + uu * (wh.up * VOXEL_M - sp.wheelR);
                    gap[k] = foot.y - carGroundY(foot.x, foot.z, foot.y + 1.0f, false);
                    const Vec3 shown = foot + uu * c.susp[k];
                    drawn[k] = world_.levelOn() ? gap[k] : shown.y - clip_.topAt(shown.x, shown.z);
                }
            }
            const bool road = clip_.ok && clip_.onRoad(double(c.pos.x) + clip_.originX, double(c.pos.z) + clip_.originZ, 0.5);
            std::printf("v2: car  trace t=%.0f s %s at (%.1f, %.1f) heading %.0f deg, %.0f km/h, steer %.2f, keys %d%d%d%d, wheels "
                        "%+.2f %+.2f %+.2f %+.2f m (drawn %+.2f %+.2f %+.2f %+.2f)%s%s\n",
                        simMs_ * 0.001, c.on ? "DRIVEN" : "parked", double(c.pos.x), double(c.pos.z), double(c.yaw * kRadToDeg),
                        double(c.speed * 3.6f), double(c.steer), int(c.w), int(c.a), int(c.s), int(c.d), double(gap[0]), double(gap[1]),
                        double(gap[2]), double(gap[3]), double(drawn[0]), double(drawn[1]), double(drawn[2]), double(drawn[3]),
                        c.vy != 0.0f ? " (airborne)" : "", road ? " ROAD" : ""), std::fflush(stdout);
        }
    }
    c.spin += c.speed / sp.wheelR * dt;
    if (c.spin > 6.2831853f || c.spin < -6.2831853f) c.spin = std::fmod(c.spin, 6.2831853f);

    // YOU, IN IT: the body in its seat (the bot's aim and the meat find you there), the camera behind it -- turning as it
    // turns, the mouse looking round it
    if (c.on) {
        player_.pos = c.pos + Vec3(0.0f, 0.05f, 0.0f);
        player_.vy = 0.0f;
        // (NOT IN THE AIR -- user 2026-11-19: "when flying in the air in the car... the camera keeps changing angles": a
        //  car off the ground tumbles, and its heading read off the tumbling body swung the view with every spin and
        //  flipped it half round as the nose passed straight up; aloft the view stays where you put it, and turns with
        //  the car again once the wheels are down)
        if (!c.air) yaw_ -= (c.yaw - yawWas) * kRadToDeg;
        const Vec3 mid = c.pos + Vec3(0.0f, sp.bodyUpVox * VOXEL_M, 0.0f);
        Vec3 cam = mid + Vec3(0.0f, sp.camUp * carZoom_, 0.0f) - forward() * (sp.camBack * carZoom_);   // (carZoom_: the wheel)
        cam.y = std::max(cam.y, c.pos.y + 0.5f);
        pos_ = cam;
    }

    // ON A SLOPE IT LIES ON THE SLOPE (the open world: the ground under its four corners sets its pitch and roll; the hill
    // slows it going up and pulls it going down)
    if (c.world && !rigid) {   // (the rigid body turns as the solver turns it)
        const Vec3 f = carForward(), sd(std::cos(c.yaw), 0.0f, -std::sin(c.yaw));
        const float L = std::max(0.6f, sp.wheelbase * 0.5f), Wd = std::max(0.4f, sp.halfWide * 0.8f);
        const float gf = carGroundY(c.pos.x + f.x * L, c.pos.z + f.z * L, c.pos.y, false);
        const float gb = carGroundY(c.pos.x - f.x * L, c.pos.z - f.z * L, c.pos.y, false);
        const float gl = carGroundY(c.pos.x + sd.x * Wd, c.pos.z + sd.z * Wd, c.pos.y, false);
        const float gr = carGroundY(c.pos.x - sd.x * Wd, c.pos.z - sd.z * Wd, c.pos.y, false);
        // A RIGID BODY'S TURNING (user 2026-11-17: "when the car is in the air, it doesnt tilt. make it tilt corresponding to
        // gravity... cant you make the car a rigid body?"): pitch and roll were eased straight to the ground's slope, and
        // froze the moment it left the ground. Now they turn with a RATE, as a body does:
        //   * ON ITS WHEELS -- the suspension: a spring (kSpringK) and damper (kSpringD) toward the slope under the four
        //     wheels, so a change of grade settles with a little give; and its WEIGHT SHIFTS -- the nose lifts accelerating
        //     and dips braking (kSquat a m/s2), the body leans out of a turn (kLean a m/s2 sideways);
        //   * IN THE AIR -- nothing holds it: what it was turning with as it left it keeps (off a crest the nose is already
        //     going over), and its weight, the rear wheels the last to leave, tips the nose along its fall (kAirTip toward
        //     the flight path) -- a jump arcs nose-down as gravity bends its path;
        //   * LANDING -- the springs take it back onto its wheels, hard ones with a bounce (below, in the fall).
        // Substeps of at most 8 ms keep the springs steady at any frame rate. (The loose bodies' physics -- physics_ -- holds
        // the car as a kinematic solid only; this is its own body's turning)
        if (std::isfinite(gf) && std::isfinite(gb) && std::isfinite(gl) && std::isfinite(gr)) {
            constexpr float kSpringK = 160.0f, kSpringD = 18.0f, kSquat = 0.006f, kLean = 0.005f, kAirTip = 2.6f, kMaxTilt = 1.3f;
            // (THE ROLL'S SIGN, fixed 2026-11-14 -- "the car is clipping through the terrain" / "the wheels arent touching the
            //  road": `sd` is the car's LEFT -- vehicleBasis's right is -x at heading 0 -- and roll + raises the RIGHT, so a
            //  higher left side wants roll -; it was atan2(gl - gr): on every side slope the car leaned the wrong way, one
            //  side's wheels 0.3 m into the hill and the other's 0.3 m over it, measured headless on Highway 20)
            const float tp = std::clamp(std::atan2(gf - gb, 2.0f * L), -0.7f, 0.7f);
            const float tr = std::clamp(std::atan2(gr - gl, 2.0f * Wd), -0.7f, 0.7f);
            const bool onWheels = c.vy == 0.0f;
            const float acc = dt > 1e-5f ? std::clamp((c.speed - c.spdWas) / dt, -12.0f, 12.0f) : 0.0f;
            float dyaw = c.yaw - yawWas;
            while (dyaw > 3.14159265f) dyaw -= 6.2831853f;
            while (dyaw < -3.14159265f) dyaw += 6.2831853f;
            const float side = dt > 1e-5f ? std::clamp(c.speed * dyaw / dt, -10.0f, 10.0f) : 0.0f;   // (+ a left turn)
            const float dir = c.speed < 0.0f ? -1.0f : 1.0f;
            const float flight = std::clamp(std::atan2(c.vy * dir, std::max(1.0f, std::fabs(c.speed))), -0.9f, 0.9f);
            const int n = std::max(1, int(std::ceil(dt / 0.008f)));
            const float h = dt / float(n);
            for (int q = 0; q < n; ++q) {
                float pAcc, rAcc;
                if (onWheels) {
                    pAcc = kSpringK * (tp + kSquat * acc - c.pitch) - kSpringD * c.pitchRate;
                    rAcc = kSpringK * (tr - kLean * side - c.roll) - kSpringD * c.rollRate;
                } else {
                    // IN THE AIR, ARCADE (user 2026-11-20: "can you do the arcade version"): the nose follows its flight path
                    // and the roll comes back level -- it lands on its wheels, never tumbles
                    pAcc = 2.0f * kAirTip * (flight - c.pitch) - 2.0f * c.pitchRate;
                    rAcc = 8.0f * (0.0f - c.roll) - 3.0f * c.rollRate;
                }
                c.pitchRate += pAcc * h, c.rollRate += rAcc * h;
                c.pitch += c.pitchRate * h, c.roll += c.rollRate * h;
                const float tiltMax = onWheels ? kMaxTilt : 0.55f;   // (aloft never past ~30 degrees)
                if (std::fabs(c.pitch) > tiltMax) c.pitch = std::copysign(tiltMax, c.pitch), c.pitchRate = 0.0f;
                if (std::fabs(c.roll) > tiltMax) c.roll = std::copysign(tiltMax, c.roll), c.rollRate = 0.0f;
            }
        }
        c.spdWas = c.speed;
        // (UPHILL ON THE THROTTLE IT HOLDS MORE -- user 2026-11-16, "it gets stuck easily": the slope's whole pull against the
        //  engine stalled it on any long grade over ~20 degrees; driven up, a little over half of it, as a car in a low gear)
        const float slopePull = (drv && c.w && c.speed > 0.0f && c.pitch > 0.0f) ? 0.55f : 1.0f;
        c.speed -= 9.81f * std::sin(c.pitch) * slopePull * dt * (std::fabs(c.speed) > 0.3f || drv ? 1.0f : 0.0f);
    }

    // THE FIVE PIECES -- the body, then the wheels: each rolled by `spin` about its axle, the front two turned by `steer`
    Vec3 right, up, into;
    vehicleBasis(c.yaw, c.pitch, c.roll, &right, &up, &into);
    world_.publishProp(carSlot0_, true, carBodyDrawModel(), carBodySx_, carBodySy_, carBodySz_,
                       c.pos + up * (sp.bodyUpVox * VOXEL_M), right, up, into, false);
    if (!rigid) carPhysSync(true, c.pos + up * (sp.bodyUpVox * VOXEL_M), right, up, into);   // (the solid the chunks bounce off)
    const float cs = std::cos(c.spin), sn = std::sin(c.spin);
    for (int i = 0; i < 4; ++i) {
        const CarSpec::Hub &wh = sp.hub[i];
        Vec3 at = c.pos + right * (wh.across * VOXEL_M) + into * (wh.along * VOXEL_M) + up * (wh.up * VOXEL_M);
        // EACH WHEEL ON ITS OWN GROUND (user 2026-11-14: "improve the wheel contact with the terrain"): the body lies on
        // the mean of the four, so a wheel over a dip hung in the air and one on a hump sat in it -- now each has its
        // travel (kTravelM up or down along the body's up, eased) to put its tyre's foot on the ground under it
        if (c.world && c.vy == 0.0f) {
            constexpr float kTravelM = 0.18f;
            const Vec3 foot = at - up * sp.wheelR;
            const float g = carGroundY(foot.x, foot.z, foot.y + 0.5f, false);
            const float wheelTo = std::isfinite(g) ? std::clamp((g - foot.y) / std::max(0.3f, up.y), -kTravelM, kTravelM) : 0.0f;
            c.susp[i] += (wheelTo - c.susp[i]) * std::min(1.0f, 15.0f * dt);
        } else {
            c.susp[i] += (0.0f - c.susp[i]) * std::min(1.0f, 10.0f * dt);
        }
        at = at + up * c.susp[i];
        const float st = wh.front ? c.steer : 0.0f;
        const Vec3 iw = into * std::cos(st) + right * std::sin(st), rw = cross(up, iw);
        Vec3 u = up * cs - iw * sn, in = iw * cs + up * sn, r = rw;
        if (wh.across < 0.0f) r = r * -1.0f, in = in * -1.0f;   // (the far side's: turned about, its hub outward)
        if (wh.front) world_.publishProp(carSlot0_ + 1 + i, true, carWheelModel_, carWheelSx_, carWheelSy_, carWheelSz_, at, r, u, in, false);
        else world_.publishProp(carSlot0_ + 1 + i, true, carRearWheelModel_, carRearWheelSx_, carRearWheelSy_, carRearWheelSz_, at, r, u, in, false);
    }
    // THE TAIL PIPE'S SMOKE (user 2026-11-12: "can you create smoke out of the cars tail pipe at the bottom right of the
    // car"): the plane's smoke voxels (Particles::trail, the death poof's white), a thin plume from the back of the car,
    // low on its right -- a gentle puff idling, more on the throttle; none with the engine off
    {
        const Vec3 pipe = c.pos + right * (sp.halfWide * 0.55f) + into * (sp.halfLong * 0.98f) + up * 0.3f;
        if (c.on) {
            const float push = (c.w || c.s) ? 1.0f : 0.0f;
            c.trailAcc += dt * (18.0f + 55.0f * push + 2.0f * std::min(std::fabs(c.speed), 20.0f) + (c.boostT > 0.0f ? 160.0f : 0.0f));   // (a boost: a plume)
            const int n = std::min(int(c.trailAcc), c.boostT > 0.0f ? 24 : 12);
            c.trailAcc -= float(int(c.trailAcc));
            // (the BOOST's plume light blue -- user 2026-11-18: "when the car does boost... spit out light blue voxels out the
            //  exaust pipe... just like the smoke voxels")
            particles_.trail(c.trailHave ? c.trailAt : pipe, pipe, n, simMs_, 0.3f, c.boostT > 0.0f);
        } else {
            c.trailAcc = 0.0f;
        }
        c.trailAt = pipe;
        c.trailHave = c.on;
    }
    // THE TAIL LIGHTS GLOW, AND BRIGHT ON THE BRAKE AND IN REVERSE (user 2026-11-19: "make the tail lights on the car
    // emmissive." + "when backing up as well"): they were lit (2026-11-18) at a dim fixed red that daylight swallowed. Now
    // the red car's tail-light material shines a steady running glow (~3x the old), and a bright one (~7x) while you brake
    // -- S going forward, W rolling back -- or back up. Yours only (an AI's car does not change it)
    // ...OFF BY DAY (user 2026-11-22: "during the day turn it off... except when the player breaks or backs up... then make it
    // emmisve during the day" -- and the night's "waaay too bright... dim it alot"): with the sun up (carLightsOn) the
    // headlamps are dark and the tail lamps too, but on the brake or in reverse the tail lamps glow, day or night; at night
    // the headlamps glow and the tail lamps run dim, brighter braking. All of it far under the 11-19 levels
    if (!c.ai && c.world && !carSpec_.plane() && !carSpec_.boat()) {
        const uint8_t tailL = world_.behaviourMtl(8), frontL = world_.behaviourMtl(7);
        const bool night = carLightsOnAt(world_.sky.elevationDeg());
        const bool stopLamp = carBrakeLampOf(car_);
        if (tailL) {
            const float k = stopLamp ? 0.6f : night ? 0.22f : 0.0f;
            tracer_.addEmitter(tailL, Vec3(15.0f, 1.3f, 0.85f) * k);   // (updates its slot in place)
        }
        if (frontL) tracer_.addEmitter(frontL, night ? Vec3(6.0f, 4.6f, 2.4f) : Vec3(0.0f, 0.0f, 0.0f));
    }
    world_.flushFlyerInstances();
    c.shown = true;
    tickVehicleSound(dt);
}


// ---------------------------------------------------------------------------
// /car AND /plane IN THE OPEN WORLD (user 2026-11-12: "find me a high quality sports car model and voxelize it. then
// texture it red" + "find me a high quality plane model. find me a general aviation plane model as well" + "let me spawn
// in a car with /car or a plane with /plane" + "add high quality sounds to the car and plane" + "color the plane red").
// The models are tools/voxelize_vehicle.py's: sports_car (a 1975 930 Turbo), cessna172, a320 --
// game/assets/vehicles/<name>.vehicle.
// ---------------------------------------------------------------------------

// the ground's top under (x, z): a level's floor, or the clip ground's (`water`: a lake's surface when that is higher)
float ForestApp::carGroundY(float x, float z, float nearY, bool water) const {
    if (world_.levelOn()) return levelGroundY(x, z, nearY);
    if (!clip_.ok) return std::numeric_limits<float>::quiet_NaN();
    // IN A ROAD TUNNEL (world/app_tunnel.cpp): its floor, not the hill's top over it
    if (float ty; tunnelFloorAt(x, z, nearY, &ty)) return ty;
    // ON A BRIDGE (world/app_bridge.cpp, user 2026-11-13): its deck's own smooth line, as a road's -- over the water too
    if (float by; bridgeDeckY(x, z, nearY, water ? 6.0f : 2.5f, &by)) return by;
    if (water) return surfaceAt(x, z, nullptr);
    // ON A ROAD, SMOOTH (user 2026-11-12: "the car is very bumpy on the road because of the shift in voxels. make the road
    // smooth for the car"): the paved road is the DEM rounded to 10 cm columns -- on any grade a stair of 10 cm steps
    // under the wheels. There the car rides the DEM itself (bilinear, the steps' own middle line: within 5 cm of the
    // drawn top); off the road the columns as before
    const double wx = double(x) + clip_.originX, wz = double(z) + clip_.originZ;
    // (NO EXTRA VOXEL -- user 2026-11-22: "the cars wheels are still not touching the ground": this added kCell0 for
    //  topAt's "+1 voxel", but measured on Highway 20 (V2_CAR_TRACE's drawn gaps) the car's ground came out 9-12 cm OVER
    //  the drawn top on the road and ~10 cm over it off it -- every wheel a hand above the asphalt. The DEM alone is the
    //  drawn top's own line)
    const float dem = clip_.datumY + clip_.demHeightM(wx, wz);
    // ...AND ON IT, IRONED (user 2026-11-14: "the car is still not driving smooth on the roads. it keeps bobbling"): the
    // DEM is 1 m cells read bilinearly -- its slope jumps at every cell line, and at speed the nose ticked up and down
    // each metre. On a road the height is the mean of four reads a metre apart round the point: the kinks smoothed out
    if (clip_.onRoad(wx, wz, 0.5)) {
        const double h = 0.5;
        return clip_.datumY +
               0.25f * (clip_.demHeightM(wx - h, wz - h) + clip_.demHeightM(wx + h, wz - h) + clip_.demHeightM(wx - h, wz + h) +
                        clip_.demHeightM(wx + h, wz + h));
    }
    // ...AND OFF IT TOO (user 2026-11-14: "smooth out the cars bumps"): the hillside is the same DEM in 10 cm steps -- the
    // car rides its smooth line wherever the drawn top is within a step or two of it; a column well over it (a rock, a
    // boulder, something built) or well under it (dug, a hole) is met as it is
    const float top = clip_.topAt(x, z);
    return std::fabs(top - dem) <= 0.25f ? dem : top;
}

void ForestApp::carHide() {
    Car &c = car_;
    if (!c.shown) return;
    for (int i = 0; i < 5; ++i) {
        const bool rear = i > 0 && !carSpec_.hub[i - 1].front;
        const int mo = i == 0 ? carBodyModel_ : rear ? carRearWheelModel_ : carWheelModel_;
        const int sx = i == 0 ? carBodySx_ : rear ? carRearWheelSx_ : carWheelSx_;
        const int sy = i == 0 ? carBodySy_ : rear ? carRearWheelSy_ : carWheelSy_;
        const int sz = i == 0 ? carBodySz_ : rear ? carRearWheelSz_ : carWheelSz_;
        if (mo >= 0) world_.publishProp(carSlot0_ + i, false, mo, sx, sy, sz, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
    }
    for (int q = 0; q < 2; ++q)   // (a sailboat's sails, slots 1 and 2)
        if (carSailModel_[q] >= 0)
            world_.publishProp(carSlot0_ + (carSpec_.heli() ? 2 : 1) + q, false, carSailModel_[q], carSailDims_[q][0], carSailDims_[q][1],   // (a helicopter's tail rotor: slot 2)
                               carSailDims_[q][2], pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
    if (carSpec_.plane() && carPropModel_ >= 0)   // (a plane's slot 1 is its propeller)
        world_.publishProp(carSlot0_ + 1, false, carPropModel_, carPropSx_, carPropSy_, carPropSz_, pos_, Vec3(1, 0, 0),
                           Vec3(0, 1, 0), Vec3(0, 0, 1), false);
    if (!car_.ai) {   // (the jet's parts are yours alone -- an AI's vehicle never has them)
        publishJetRacks(false, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));   // (the jet's missiles on their rails)
        publishJetFlame(false, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));
    }
    world_.flushFlyerInstances();
    carPhysSync(false, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));   // (its solid too)
    carRbRelease();   // (...and its rigid body)
    c.shown = false;
}

// ---------------------------------------------------------------------------
// THE BOAT (user 2026-11-15: "a boat with a wake" -> "let me type /boat to spawn the player in a boat... similar to how
// /car and /plane works"). W the throttle, S astern, A / D the rudder -- which turns it only as the water runs past it --
// Q / E round on the spot. It floats at the water's line (bobbing, its bow up as it climbs onto the plane, leaning into
// a turn), the river under it carries it (ClipGround::riverFlowAt), and a beach or a bank too shallow for its hull stops
// it. Its bow's path, a point every few metres, is the wake the water draws (publishWake -> TraceGround's wakeEta).
// ---------------------------------------------------------------------------
void ForestApp::tickBoat(float dt) {
    Car &c = car_;
    const CarSpec &sp = carSpec_;
    const bool drv = c.on || c.ai;   // (hands on it: yours or an AI's -- tickAiVehicles)
    const bool w = drv && c.w, s = drv && c.s;
    if (w && !s) {
        if (c.speed < -0.1f) c.speed = std::min(0.0f, c.speed + sp.brake * dt);
        else c.speed += sp.accel * std::max(0.0f, 1.0f - c.speed / sp.top) * dt;
    } else if (s && !w) {
        if (c.speed > 0.1f) c.speed = std::max(0.0f, c.speed - sp.brake * dt);
        else c.speed = std::max(-sp.reverseTop, c.speed - sp.reverseAccel * dt);
    }
    // the water holds it back: off the throttle it coasts to a stop in a few lengths
    c.speed -= c.speed * (0.22f + 0.015f * std::fabs(c.speed)) * dt;
    // THE RUDDER: A left, D right -- it turns the boat only as water runs past it, less sharply the faster it goes
    const float want = (c.ai ? std::clamp(c.aiSteer, -1.0f, 1.0f) : float(c.on && c.a) - float(c.on && c.d)) * sp.steerMax;
    c.steer += std::clamp(want - c.steer, -2.5f * dt, 2.5f * dt);
    const float yawWas = c.yaw;
    float yawRate = c.steer * std::clamp(c.speed / 3.0f, -1.0f, 1.0f) * 1.3f / (1.0f + std::fabs(c.speed) / sp.steerFade);
    yawRate += (float(c.on && c.q) - float(c.on && c.e)) * sp.spinDps / kRadToDeg;
    const float newYaw = c.yaw + yawRate * dt;
    const Vec3 fwd(std::sin(newYaw), 0.0f, std::cos(newYaw));
    // THE CURRENT under it
    float fx = 0.0f, fz = 0.0f;
    clip_.riverFlowAt(double(c.pos.x) + clip_.originX, double(c.pos.z) + clip_.originZ, &fx, &fz);
    const Vec3 next = c.pos + fwd * (c.speed * dt) + Vec3(fx, 0.0f, fz) * dt;
    // ON THE WATER ONLY: its middle in 0.3 m of it and the end it moves toward in 0.15 m
    auto depthAt = [&](float x, float z, float *surf) {
        bool wet = false;
        *surf = surfaceAt(x, z, &wet);
        return wet ? *surf - clip_.topAt(x, z) : 0.0f;
    };
    float sMid = 0.0f, sEnd = 0.0f;
    const float dMid = depthAt(next.x, next.z, &sMid);
    const Vec3 end = next + fwd * (sp.halfLong * 0.9f * (c.speed >= 0.0f ? 1.0f : -1.0f));
    const float dEnd = depthAt(end.x, end.z, &sEnd);
    // (a keelboat needs most of its draft under it -- the sailboat's 1.5 m keel grounds in 1.2 m)
    const float need = std::max(0.3f, sp.draft * 0.8f);
    if (dMid < need || dEnd < 0.5f * need) {
        if (std::fabs(c.speed) > 2.5f) vehKnock();   // (aground: a beach, a bank, a rock)
        c.speed *= -0.2f;
    } else {
        c.pos.x = next.x, c.pos.z = next.z, c.yaw = newYaw;
    }
    float sNow = 0.0f;
    depthAt(c.pos.x, c.pos.z, &sNow);
    // AFLOAT: at the line, bobbing; lifting a little as it planes
    boatBobT_ += dt;
    const float v = std::fabs(c.speed);
    const float bob = 0.035f * std::sin(boatBobT_ * 2.3f) + 0.02f * std::sin(boatBobT_ * 3.7f + 1.0f);
    const float lift = 0.07f * std::min(v / 9.0f, 1.0f);
    if (sNow > -1.0e29f) c.pos.y += (sNow + bob + lift - c.pos.y) * std::min(1.0f, 8.0f * dt);
    c.vy = 0.0f;
    // ITS BOW UP onto the plane (the hump round 6 m/s), and it leans into a turn
    const float hump = 0.11f * std::exp(-((v - 6.0f) / 3.0f) * ((v - 6.0f) / 3.0f)) + (v > 6.0f ? 0.04f * std::min((v - 6.0f) / 6.0f, 1.0f) : 0.0f);
    const float wantPitch = (c.speed >= 0.0f ? hump : 0.0f) + 0.02f * std::sin(boatBobT_ * 1.9f);
    const float wantRoll = std::clamp(yawRate * v * 0.035f, -0.22f, 0.22f) + 0.015f * std::sin(boatBobT_ * 1.3f + 0.4f);
    c.pitch += (wantPitch - c.pitch) * std::min(1.0f, 3.0f * dt);
    c.roll += (wantRoll - c.roll) * std::min(1.0f, 3.0f * dt);
    // YOU, AT THE HELM: the camera behind and over it, turning as it turns
    if (c.on) {
        player_.pos = c.pos + Vec3(0.0f, 0.3f, 0.0f);
        player_.vy = 0.0f;
        yaw_ -= (c.yaw - yawWas) * kRadToDeg;
        // (GETTING INTO THE CANOE -- boardBlend: the view turned from yours to the canoe's, the eye carried from where you
        //  stood to the chase camera, over kBoardMs)
        const float bu = boardBlend();
        if (bu < 1.0f) {
            gBoardYaw1 -= (c.yaw - yawWas) * kRadToDeg;   // (the canoe turning under you: its view with it)
            const float dyaw = std::fmod(gBoardYaw1 - gBoardYaw0 + 540.0f, 360.0f) - 180.0f;
            yaw_ = gBoardYaw0 + dyaw * bu, pitch_ = gBoardPitch0 + (gBoardPitch1 - gBoardPitch0) * bu;
        }
        const Vec3 mid = c.pos + Vec3(0.0f, sp.bodyUpVox * VOXEL_M, 0.0f);
        Vec3 cam = mid + Vec3(0.0f, sp.camUp * carZoom_, 0.0f) - forward() * (sp.camBack * carZoom_);   // (carZoom_: the wheel)
        cam.y = std::max(cam.y, c.pos.y + 0.8f);
        // IN THE CANOE, FIRST PERSON IS JACK'S OWN EYE (user 2026-11-28: "when I go in first person on the boat. let he
        // keep holding whatevers in my hand in first person"): F5's first view sits the camera in his head on the seat --
        // the seat 25 cm over the water (app_frame's kCanoeSeatM), his eye ~72 cm over it -- the hand and what it holds
        // drawn there as on foot; the outside views keep the chase camera
        if (sp.name == "canoe" && view_ == 0) cam = c.pos + Vec3(0.0f, 0.25f + 0.72f, 0.0f);
        pos_ = bu < 1.0f ? gBoardEye + (cam - gBoardEye) * bu : cam;
    }
    Vec3 right, up, into;
    vehicleBasis(c.yaw, c.pitch, c.roll, &right, &up, &into);
    if (!c.ai) tickCarHurt();   // (the dents' heal and their meshes -- carDent)
    world_.publishProp(carSlot0_, true, carBodyDrawModel(), carBodySx_, carBodySy_, carBodySz_, c.pos + up * (sp.bodyUpVox * VOXEL_M),
                       right, up, into, false);
    carPhysSync(true, c.pos + up * (sp.bodyUpVox * VOXEL_M), right, up, into);
    // THE SAILS IN THE WIND (user 2026-11-15: "have the sail sway in the wind like the trees and other foilage"): the wind
    // the trees sway in (NVIDIA Flow's field, windField().sample) as the boat feels it -- less its own speed -- sets each
    // sail out to LEEWARD, the boom about half the angle the wind comes from (close-hauled near the middle, running far
    // out); the gusts in the field and a flutter of the cloth on top, through a spring, smooth and off the grid as the
    // foliage's sway is. The main swings about the mast, the jib about its forestay
    if (sp.nSails > 0) {
        const Vec3 bodyMid = c.pos + up * (sp.bodyUpVox * VOXEL_M);
        const Vec3 sailMid = bodyMid + up * 6.0f;
        const Vec3 wv = windField().sample(sailMid.x, sailMid.y, sailMid.z);
        const Vec3 aw = Vec3(wv.x, 0.0f, wv.z) - carForward() * c.speed;   // the apparent wind
        const float awS = std::sqrt(aw.x * aw.x + aw.z * aw.z);
        const Vec3 prev = windField().prevailing();
        const float gust = (std::sqrt(wv.x * wv.x + wv.z * wv.z) - std::sqrt(prev.x * prev.x + prev.z * prev.z)) /
                           std::max(1.0f, std::sqrt(prev.x * prev.x + prev.z * prev.z));
        // the way the wind blows across the boat (+: toward its right), and how far off the bow it comes (0 head to wind)
        const float across = awS > 0.05f ? (aw.x * right.x + aw.z * right.z) / awS : 0.0f;
        const float fromBow = awS > 0.05f ? std::acos(std::clamp(-(aw.x * carForward().x + aw.z * carForward().z) / awS, -1.0f, 1.0f)) : 0.0f;
        const float side = across >= 0.0f ? 1.0f : -1.0f;
        // (a rotation's sign about `up`: whether turning by + carries an aft point to the right)
        const Vec3 uxi = cross(up, into);
        const float turnSign = (uxi.x * right.x + uxi.y * right.y + uxi.z * right.z) >= 0.0f ? 1.0f : -1.0f;
        for (int si = 0; si < sp.nSails && si < 2; ++si) {
            const CarSpec::Sail &sl = sp.sails[si];
            const float out = std::clamp(0.5f * fromBow, 0.12f, 1.25f) * (si == 1 ? 0.7f : 1.0f) * std::min(1.0f, 0.3f + awS / 4.0f);
            const float flutter = (0.035f + 0.012f * std::min(awS, 10.0f)) *
                                  (std::sin(boatBobT_ * (2.1f + 0.6f * si) + 1.3f * si) + 0.6f * std::sin(boatBobT_ * 5.3f + 0.7f * si));
            const float wantA = side * (out * (1.0f + 0.35f * std::clamp(gust, -1.0f, 1.0f))) + flutter;
            // (a spring: the boom swings over and settles, the cloth's flutter rides on it)
            sailVel_[si] += ((wantA - sailAngle_[si]) * 9.0f - sailVel_[si] * 3.5f) * dt;
            sailAngle_[si] += sailVel_[si] * dt;
            const float th = sailAngle_[si] * turnSign;
            // its axis and its pivot in the world (from the body's middle, voxels: across, along, up)
            const auto toWorld = [&](const float v[3]) { return right * (v[0] * VOXEL_M) + into * (v[1] * VOXEL_M) + up * (v[2] * VOXEL_M); };
            Vec3 ax = right * sl.axis[0] + into * sl.axis[1] + up * sl.axis[2];
            ax = ax * (1.0f / std::max(1e-5f, std::sqrt(ax.x * ax.x + ax.y * ax.y + ax.z * ax.z)));
            const float cs = std::cos(th), sn = std::sin(th);
            const auto rot = [&](const Vec3 &v) {   // (Rodrigues, about ax)
                const float d = ax.x * v.x + ax.y * v.y + ax.z * v.z;
                return v * cs + cross(ax, v) * sn + ax * (d * (1.0f - cs));
            };
            const Vec3 piv = bodyMid + toWorld(sl.piv);
            const Vec3 mid = piv + rot(bodyMid + toWorld(sl.mid) - piv);
            world_.publishProp(carSlot0_ + 1 + si, true, carSailModel_[si], carSailDims_[si][0], carSailDims_[si][1], carSailDims_[si][2],
                               mid, rot(right), rot(up), rot(into), false);
        }
    }
    // ITS PATH for the wake: the bow's, a point every 4 m (24 of them: ~100 m of wake behind it)
    {
        const Vec3 f = carForward();
        const double bx = double(c.pos.x + f.x * sp.halfLong) + clip_.originX, bz = double(c.pos.z + f.z * sp.halfLong) + clip_.originZ;
        if (boatTrail_.empty() || std::hypot(bx - boatTrail_.back().x, bz - boatTrail_.back().z) > 4.0) {
            boatTrail_.push_back({bx, bz, v, simMs_});
            if (boatTrail_.size() > size_t(Tracer::kWakeN - 1)) boatTrail_.erase(boatTrail_.begin());
        }
    }
    // (V2_CAR_TRACE=1: where it is every second -- the headless check that it sails)
    {
        static const bool trace = [] { const char *e = std::getenv("V2_CAR_TRACE"); return e && *e == '1'; }();
        static double atMs = 0.0;
        if (trace && simMs_ >= atMs) {
            atMs = simMs_ + 1000.0;
            std::printf("v2: boat trace t=%.0f s %s at (%.1f, %.2f, %.1f) heading %.0f deg, %.1f m/s, current (%.2f, %.2f), depth "
                        "%.2f m, keys %d%d%d%d\n",
                        simMs_ * 0.001, c.on ? "DRIVEN" : "adrift", double(c.pos.x), double(c.pos.y), double(c.pos.z),
                        double(c.yaw * kRadToDeg), double(c.speed), double(fx), double(fz), double(dMid), int(c.w), int(c.a),
                        int(c.s), int(c.d)), std::fflush(stdout);
        }
    }
    world_.flushFlyerInstances();
    c.shown = true;
}

// THE WAKE TO THE WATER (TraceGround's wakeEta, gWake): the bow now, then its path back, each point with how far behind
// the bow it lies along the path and how fast the boat went there; a point older than a minute is let go
void ForestApp::publishWake() {
    tracer_.wakeN = 0;
    tracer_.wakeBoat = Falcor::float4(0.0f);
    tracer_.wakeMode = 0.0f;
    const Car &c = car_;
    // A PLANE'S WASH ON THE WATER (user 2026-11-20: "when a plane flys right above water.... it creates foam and ripples in
    // the water"): under kWashM over a lake the jet's blast (or the helicopter's downwash) lays a trail -- the boat's own
    // slots, a point every few metres along its ground track, each holding how hard the water was hit there (lower and
    // faster: harder; a helicopter at a hover too), fading over ~10 s. TraceGround's washEta draws it: a fraying white band
    // the wingspan wide, a dip under the plane and ripples running out from the track
    if (c.placed && c.world && carSpec_.plane() && clip_.ok) {
        constexpr float kWashM = 40.0f;
        const bool heli = carSpec_.heli();
        float inten = 0.0f;
        const int top = clip_.lakeTopVox(int(std::floor(c.pos.x / VOXEL_M)), int(std::floor(c.pos.z / VOXEL_M)));
        if (top != ClipGround::kNoLake) {
            const float over = c.pos.y - (clip_.datumY + float(top + 1) * VOXEL_M);
            if (over < kWashM) {
                const float k = std::clamp(1.0f - std::max(over, 0.0f) / kWashM, 0.0f, 1.0f);
                inten = k * k * (heli ? 1.0f : std::clamp(std::fabs(c.speed) / 40.0f, 0.0f, 1.0f));
            }
        }
        const double wx = double(c.pos.x) + clip_.originX, wz = double(c.pos.z) + clip_.originZ;
        const double step = std::max(3.0, double(std::fabs(c.speed)) * 0.12);   // (a fast jet's points farther apart)
        if (inten > 0.02f && (boatTrail_.empty() || std::hypot(wx - boatTrail_.back().x, wz - boatTrail_.back().z) > step)) {
            boatTrail_.push_back({wx, wz, inten, simMs_});
            if (boatTrail_.size() > size_t(Tracer::kWakeN - 2)) boatTrail_.erase(boatTrail_.begin());
        }
        while (!boatTrail_.empty() && simMs_ - boatTrail_.front().ms > 20000.0) boatTrail_.erase(boatTrail_.begin());
        const auto fadeOf = [&](const WakePt &w) { return w.speed * std::exp(-float(simMs_ - w.ms) * 0.0001f); };   // (~10 s)
        bool any = inten > 0.02f;
        for (const WakePt &w : boatTrail_) any = any || fadeOf(w) > 0.02f;
        if (!any) {
            boatTrail_.clear();
            return;
        }
        float px = c.pos.x, pz = c.pos.z;
        tracer_.wakeMode = 1.0f;
        tracer_.wakeBoat = Falcor::float4(px, pz, c.yaw, std::max(2.0f * carSpec_.halfWide, 6.0f));
        int n = 0;
        float dist = 0.0f;
        tracer_.wake[n++] = Falcor::float4(px, pz, 0.0f, inten);
        for (auto it = boatTrail_.rbegin(); it != boatTrail_.rend() && n < Tracer::kWakeN; ++it) {
            const float lx = float(it->x - clip_.originX), lz = float(it->z - clip_.originZ);
            dist += std::hypot(lx - px, lz - pz);
            px = lx, pz = lz;
            tracer_.wake[n++] = Falcor::float4(lx, lz, dist, fadeOf(*it));
        }
        if (n == 1)   // (a helicopter hovering: one point is no segment -- a second half a metre off)
            tracer_.wake[n++] = Falcor::float4(c.pos.x + 0.5f, c.pos.z, 0.5f, inten);
        tracer_.wakeN = n;
        return;
    }
    if (!c.placed || !c.world || !carSpec_.boat() || !clip_.ok) {
        boatTrail_.clear();
        return;
    }
    while (!boatTrail_.empty() && simMs_ - boatTrail_.front().ms > 60000.0) boatTrail_.erase(boatTrail_.begin());
    const Vec3 f = carForward();
    float px = c.pos.x + f.x * carSpec_.halfLong, pz = c.pos.z + f.z * carSpec_.halfLong;
    tracer_.wakeBoat = Falcor::float4(px, pz, c.yaw, 2.0f * carSpec_.halfLong);
    int n = 0;
    float dist = 0.0f;
    tracer_.wake[n++] = Falcor::float4(px, pz, 0.0f, std::fabs(c.speed));
    for (auto it = boatTrail_.rbegin(); it != boatTrail_.rend() && n < Tracer::kWakeN; ++it) {
        const float lx = float(it->x - clip_.originX), lz = float(it->z - clip_.originZ);
        dist += std::hypot(lx - px, lz - pz);
        px = lx, pz = lz;
        tracer_.wake[n++] = Falcor::float4(lx, lz, dist, it->speed);
    }
    tracer_.wakeN = n;
}

// IN FRONT OF YOU, FACING THE WAY YOU FACE, AND YOU IN IT. One at a time: a new one takes the last one's place.
// A VEHICLE'S MODELS MADE BEFORE IT IS ASKED FOR (user 2026-11-24, live-watched: 1.3-2.1 s frozen getting into the jet --
// "alot of hitching when in the jet" -- the F-16's body, its four missiles and its afterburner all made on the frame of
// /jet): loaded into vehicleModels_ as loadVehicleModels does, under the loading screen, and whatever vehicle was current
// put back -- the spawn then finds them made. V2_NO_VEHICLE_PRELOAD=1: made when first asked, as before
void ForestApp::preloadVehicle(const std::string &name) {
    if (std::getenv("V2_NO_VEHICLE_PRELOAD") || world_.levelOn() || vehicleModels_.count(name)) return;
    CarSpec sp;
    if (!readVehicle(asset("game/assets/vehicles/" + name + ".vehicle"), &sp)) return;
    sp.name = name;
    const auto t0 = std::chrono::steady_clock::now();
    const CarSpec wasSpec = carSpec_;
    const int body = carBodyModel_, bsx = carBodySx_, bsy = carBodySy_, bsz = carBodySz_;
    const int wheel = carWheelModel_, wsx = carWheelSx_, wsy = carWheelSy_, wsz = carWheelSz_;
    const int rear = carRearWheelModel_, rsx = carRearWheelSx_, rsy = carRearWheelSy_, rsz = carRearWheelSz_;
    const int prop = carPropModel_, psx = carPropSx_, psy = carPropSy_, psz = carPropSz_;
    int sail[2], sd[2][3];
    float sa[2], sv[2];
    for (int s = 0; s < 2; ++s) {
        sail[s] = carSailModel_[s], sa[s] = sailAngle_[s], sv[s] = sailVel_[s];
        for (int q = 0; q < 3; ++q) sd[s][q] = carSailDims_[s][q];
    }
    carSpec_ = sp;
    const bool ok = loadVehicleModels();
    carSpec_ = wasSpec;
    carBodyModel_ = body, carBodySx_ = bsx, carBodySy_ = bsy, carBodySz_ = bsz;
    carWheelModel_ = wheel, carWheelSx_ = wsx, carWheelSy_ = wsy, carWheelSz_ = wsz;
    carRearWheelModel_ = rear, carRearWheelSx_ = rsx, carRearWheelSy_ = rsy, carRearWheelSz_ = rsz;
    carPropModel_ = prop, carPropSx_ = psx, carPropSy_ = psy, carPropSz_ = psz;
    for (int s = 0; s < 2; ++s) {
        carSailModel_[s] = sail[s], sailAngle_[s] = sa[s], sailVel_[s] = sv[s];
        for (int q = 0; q < 3; ++q) carSailDims_[s][q] = sd[s][q];
    }
    std::printf("v2: %s's models made ahead (%s, %.0f ms) -- /jet will not wait for them\n", name.c_str(), ok ? "ok" : "FAILED",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    std::fflush(stdout);
}

std::string ForestApp::spawnVehicle(const std::string &name) {
    if (world_.levelOn()) return "this level has its own car -- right click it";
    if (!clip_.ok) return "no ground here to put it on";
    CarSpec sp;
    const std::string vp = asset("game/assets/vehicles/" + name + ".vehicle");
    if (!readVehicle(vp, &sp)) return "no " + vp + " (tools/voxelize_vehicle.py makes them)";
    sp.name = name;
    if (car_.on) carExit();
    carHide();
    carSpec_ = sp;
    if (!loadVehicleModels()) {
        car_ = Car{};
        return "its models did not load -- see the log";
    }
    // A PLANE OPENS TWO NOTCHES OUT (user 2026-11-24: "when typing in /plane, have the plane model be zoomed out slightly...
    // for me its just one scroll wheel zoomed out to be fine" -> "make it 2 scroll wheels"): the wheel's own step twice
    // (x1.15 a notch -- app_input.cpp)
    if (sp.plane()) carZoom_ = std::clamp(1.15f * 1.15f, kCarZoomMin, kCarZoomMax);
    // THE AI'S ONE TAKEN OVER (user 2026-11-18: "when I type /boat for example... spawn me in the boat... it will despawn
    // the current boat and spawn my boat. do the same for all the vehicles"): where the AI's sailboat / car / plane is, going
    // as it went -- it is gone and yours is there, you in it. (/jet takes nothing: the jet is only ever yours)
    {
        Vec3 aiAt;
        float aiYaw = 0.0f, aiSpeed = 0.0f;
        bool aiAir = false;
        const bool takeAi = spawnTakesAi_;
        spawnTakesAi_ = false;
        if (takeAi && aiTakeOver(sp, &aiAt, &aiYaw, &aiSpeed, &aiAir)) {
            Car c;
            c.world = c.placed = c.tried = true;
            c.pos = aiAt;
            c.yaw = c.velYaw = aiYaw;
            c.velYawOk = true;
            c.speed = aiSpeed;
            if (sp.plane()) c.air = aiAir, c.throttle = 1.0f, c.speed = std::max(aiSpeed, aiAir ? sp.cruise : 0.0f);
            car_ = c;
            boatTrail_.clear();
            carEnter();
            if (sp.plane()) pitch_ = 0.0f;
            std::printf("v2: car -- %s: took over the AI's at (%.1f, %.1f, %.1f), %.1f m/s\n", name.c_str(), double(aiAt.x),
                        double(aiAt.y), double(aiAt.z), double(aiSpeed));
            std::fflush(stdout);
            return std::string(sp.boat() ? "boat" : sp.plane() ? "plane" : "car") + ": " + name + " -- you took the AI's over";
        }
    }
    const float heading = (180.0f - yaw_) / kRadToDeg;   // (carEnter's own turn, backwards: it faces the way you face)
    const Vec3 f(std::sin(heading), 0.0f, std::cos(heading));
    float spawnHeading = heading;   // (a car put on a road: along it)
    // WHERE YOU STAND (user 2026-11-18: "let me spawn the vehicle where Im standing"): a car under you, you in it at once; a
    // plane over the spot (it starts flying -- see below); a boat on the nearest water deep enough from where you are
    const float d = 0.0f;
    Vec3 at = player_.pos + f * d;
    // A BOAT GOES ON THE WATER: the first stretch ahead (out to 120 m) deep enough for its hull, end to end -- or, standing
    // in the water already, right where you are
    if (sp.boat()) {
        auto deep = [&](const Vec3 &p) {
            bool wet = false;
            const float sy = surfaceAt(p.x, p.z, &wet);
            if (!wet || sy - clip_.topAt(p.x, p.z) < std::max(0.6f, sp.draft)) return false;   // (a keel's depth)
            for (float e : {-1.0f, 1.0f}) {
                const Vec3 q = p + f * (e * sp.halfLong);
                bool w2 = false;
                const float s2 = surfaceAt(q.x, q.z, &w2);
                if (!w2 || s2 - clip_.topAt(q.x, q.z) < std::max(0.35f, 0.6f * sp.draft)) return false;
            }
            return true;
        };
        bool found = false;
        for (float s = 0.0f; s <= 120.0f && !found; s += 1.0f) {
            const Vec3 p = player_.pos + f * s;
            if (deep(p)) {   // (a hull's half length further out when it can: its stern clear of the bank)
                const Vec3 q = p + f * (s < 1.0f ? 0.0f : sp.halfLong);
                at = deep(q) ? q : p;
                found = true;
            }
        }
        if (!found) return "boat: no water deep enough in front of you (look at a lake or a river within 120 m)";
        bool wet = false;
        at.y = surfaceAt(at.x, at.z, &wet);
    } else {
        // A CAR GOES ON THE ROAD (user 2026-11-20: "when I type /car. make sure to auto put me on a road"): the nearest road
        // within kCarRoadM, in its right-hand lane (half the way from the centreline to its edge), pointing along it the way
        // nearer to where you face. None that near (or a map with no roads): where you stand, as before
        static constexpr double kCarRoadM = 1500.0;
        double rx = 0.0, rz = 0.0;
        float dx = 0.0f, dz = 0.0f, half = 0.0f;
        if (!sp.plane() &&
            clip_.nearestRoad(double(at.x) + clip_.originX, double(at.z) + clip_.originZ, kCarRoadM, &rx, &rz, &dx, &dz, &half)) {
            if (dx * f.x + dz * f.z < 0.0f) dx = -dx, dz = -dz;   // (the way you face)
            const float lane = 0.5f * std::max(half, 1.5f);
            const Vec3 onRoad(float(rx - clip_.originX) - dz * lane, at.y, float(rz - clip_.originZ) + dx * lane);   // (right of the way it points)
            const float ry = carGroundY(onRoad.x, onRoad.z, std::max(at.y, clip_.topAt(onRoad.x, onRoad.z)) + 3.0f, false);
            if (std::isfinite(ry)) {
                std::printf("v2: car -- on the nearest road, %.0f m from you\n",
                            double(std::hypot(onRoad.x - at.x, onRoad.z - at.z)));
                at = onRoad;
                spawnHeading = std::atan2(dx, dz);
            }
        }
        const float gy = carGroundY(at.x, at.z, std::max(at.y, clip_.topAt(at.x, at.z)) + 3.0f, sp.plane());
        if (!std::isfinite(gy)) return "no ground there";
        at.y = gy;
    }
    const float gy = at.y;
    Car c;
    c.world = c.placed = c.tried = true;
    // A PLANE STARTS FLYING (user 2026-11-13: "when I type /plane let me just be going full speed in the air"): at its top
    // speed, full throttle, level -- 120 m over the highest ground of the next 1.5 km ahead (no ridge in the first seconds)
    if (sp.plane()) {
        float high = gy;
        for (float s = 0.0f; s <= 1500.0f; s += 50.0f) {
            const Vec3 q = at + f * s;
            const float g = carGroundY(q.x, q.z, 1.0e5f, true);
            if (std::isfinite(g)) high = std::max(high, g);
        }
        at.y = high + 120.0f;
        c.air = true;
        c.speed = sp.flyTop;
        c.throttle = 1.0f;
        c.pitch = 0.0f, c.vy = 0.0f;
    }
    c.pos = at;
    c.yaw = spawnHeading;
    car_ = c;
    boatTrail_.clear();
    carEnter();
    if (sp.plane()) pitch_ = 0.0f;   // (it flies where you look: a look at the ground would dive it straight in)
    std::printf("v2: car -- %s %s spawned at (%.1f, %.1f, %.1f), body %d x %d x %d\n",
                sp.plane() ? "plane" : sp.boat() ? "boat" : "car", name.c_str(), double(at.x), double(at.y), double(at.z),
                carBodySx_, carBodySy_, carBodySz_);
    std::fflush(stdout);
    if (sp.boat()) return "boat: W throttle, S astern, A / D the rudder, Q / E turn on the spot; right click to get out";
    return std::string(sp.plane() ? "plane: " : "car: ") + name + " -- " +
           (sp.plane() ? "W / S throttle, the mouse aims, A / D rudder; right click to get out"
                       : "W drives, S brakes and reverses, A / D steer; right click to get out");
}

// THE FLIGHT: arcade, but its numbers are the aircraft's (fly_m in its .vehicle -- rotate, cruise, top and stall speeds).
// W / S set the throttle; THE MOUSE AIMS -- the nose turns toward where you look, as fast as its airspeed lets it, and it
// banks into the turn; A / D are the rudder. Under its rotate speed the wheels keep it on the ground; under its stall
// speed in the air the wings give up and it sinks, nose down. It sets down on whatever is under it (water too): gently is
// a landing, hard (over 7 m/s down, or nose first) stops it dead.
// THE HELICOPTER (user 2026-11-20: "can you repaint the helicopter and let me right click it to use it... make sure the
// properller works"): /helicopter parks the EC135 (heliToggle), a right click gets in or out (carClick, as any vehicle).
// ARCADE HOVER: the rotor spools up once you are in (~2.5 s; it flies past ~55%) and winds down when you leave. It turns
// to where you LOOK; W / S fly forward and back (to its cruise, ~230 km/h, with momentum), A / D slide sideways, SPACE (or
// E) climbs, SHIFT (or Q) comes down. It tips its nose into the way it goes and banks into turns and slides. On the
// ground it sits on its skids (a lake's surface counts); with no ground at all (ui.bat's empty world) it hovers where it
// is left. The main rotor -- its own piece (tools/voxelize_vehicle.py rotor_mat) -- turns about the mast, off the grid.
// Its sound is the propeller's loop, following the spool (c.throttle). Its velocity is c.speed along c.velYaw
void ForestApp::tickHeli(float dt) {
    Car &c = car_;
    const CarSpec &sp = carSpec_;
    if (!bootShown_) dt = 0.0f;
    constexpr float kG = 9.81f;
    const bool drv = c.on;
    // THE SPOOL (the sound's throttle too)
    c.throttle += ((drv ? 1.0f : 0.0f) - c.throttle) * std::min(1.0f, dt / (drv ? 2.5f : 4.0f));
    const float lift = std::clamp((c.throttle - 0.55f) / 0.35f, 0.0f, 1.0f);
    // THE HEADING: toward where you look
    float yawRate = 0.0f;
    if (drv) {
        const Vec3 look = forward();
        float dyaw = std::atan2(look.x, look.z) - c.yaw;
        while (dyaw > 3.14159265f) dyaw -= 6.2831853f;
        while (dyaw < -3.14159265f) dyaw += 6.2831853f;
        yawRate = std::clamp(dyaw * 2.2f, -1.6f, 1.6f) * (c.air ? 1.0f : 0.6f) * std::max(lift, 0.3f);
        c.yaw += yawRate * dt;
    }
    Vec3 right, up, into;
    vehicleBasis(c.yaw, 0.0f, 0.0f, &right, &up, &into);
    const Vec3 fh = into * -1.0f;   // (level: forward, and right, flat)
    float vx = c.speed * std::sin(c.velYaw), vz = c.speed * std::cos(c.velYaw);
    const float fwdIn = drv ? float(c.w) - float(c.s) : 0.0f, sideIn = drv ? float(c.d) - float(c.a) : 0.0f;
    const float upIn = drv ? float(c.e) - float(c.q || c.boostKey) : 0.0f;
    // HORIZONTAL: to the keys' velocity, with momentum -- none to steer with on the ground or with the rotor slow
    {
        const float tf = fwdIn > 0.0f ? sp.cruise * fwdIn : 12.0f * fwdIn, ts = 14.0f * sideIn;
        const float tvx = c.air ? fh.x * tf + right.x * ts : 0.0f, tvz = c.air ? fh.z * tf + right.z * ts : 0.0f;
        const float tau = !c.air ? 0.25f : (fwdIn != 0.0f || sideIn != 0.0f) ? 1.6f : 2.2f;
        const float k = (1.0f - std::exp(-dt / tau)) * (c.air ? std::max(lift, 0.05f) : 1.0f);
        vx += (tvx - vx) * k, vz += (tvz - vz) * k;
    }
    // VERTICAL: the rotor holds it and the keys climb or sink it; slow, it falls (one gravity); nobody in it, it settles
    // gently -- or, with no ground anywhere, hangs where it is
    const float gyHere = carGroundY(c.pos.x, c.pos.z, c.pos.y + 5.0f, true);
    const bool ground = std::isfinite(gyHere);
    {
        const float tvy = drv ? (upIn > 0.0f ? 9.0f : 7.0f) * upIn : ground ? -3.0f : 0.0f;
        const float hold = drv ? lift : 1.0f;
        c.vy += (tvy - c.vy) * (1.0f - std::exp(-dt / 0.6f)) * hold;
        c.vy -= kG * (1.0f - hold) * dt;
    }
    Vec3 next = c.pos + Vec3(vx * dt, c.vy * dt, vz * dt);
    const float gy = carGroundY(next.x, next.z, next.y + 5.0f, true);
    if (std::isfinite(gy) && next.y <= gy) {
        if (c.air) {
            std::printf("v2: helicopter -- down at %.1f m/s\n", double(-c.vy));
            std::fflush(stdout);
        }
        next.y = gy;
        c.vy = std::max(c.vy, 0.0f);
        c.air = false;
    } else if (!std::isfinite(gy) || next.y > gy + 0.05f) {
        if (!c.air && drv) std::printf("v2: helicopter -- lifted off\n"), std::fflush(stdout);
        c.air = true;
    }
    c.pos = next;
    c.speed = std::sqrt(vx * vx + vz * vz);
    c.velYaw = c.speed > 1e-3f ? std::atan2(vx, vz) : c.yaw;
    // THE TILT: nose down into the way it goes, banked into turns and slides; level on its skids
    {
        const float vf = vx * fh.x + vz * fh.z, vs = vx * right.x + vz * right.z;
        const float wantPitch = c.air ? -0.32f * std::clamp(vf / std::max(1.0f, sp.cruise), -0.5f, 1.0f) - 0.07f * fwdIn : 0.0f;
        const float wantRoll = c.air ? -0.30f * std::clamp(vs / 14.0f, -1.0f, 1.0f) + 0.35f * std::clamp(yawRate / 1.6f, -1.0f, 1.0f) : 0.0f;
        const float e = std::min(1.0f, 3.0f * dt);
        c.pitch += (wantPitch - c.pitch) * e, c.roll += (wantRoll - c.roll) * e;
    }
    vehicleBasis(c.yaw, c.pitch, c.roll, &right, &up, &into);
    const Vec3 mid = c.pos + up * (sp.bodyUpVox * VOXEL_M);
    if (drv) {   // (you in it: the chase camera behind and over where you look, never under the ground)
        player_.pos = c.pos + Vec3(0.0f, 0.05f, 0.0f);
        player_.vy = 0.0f;
        Vec3 cam = mid + Vec3(0.0f, sp.camUp * carZoom_, 0.0f) - forward() * (sp.camBack * carZoom_);
        const float cg = carGroundY(cam.x, cam.z, cam.y + 5.0f, true);
        if (std::isfinite(cg)) cam.y = std::max(cam.y, cg + 1.0f);
        pos_ = cam;
    }
    world_.publishProp(carSlot0_, true, carBodyDrawModel(), carBodySx_, carBodySy_, carBodySz_, mid, right, up, into, false);
    // THE MAIN ROTOR: about the mast (the body's up), ~6 turns a second spooled (a real one's ~6.5)
    if (carPropModel_ >= 0) {
        c.propRps = 6.0f * c.throttle;
        // DRAWN AT MOST ~14 DEGREES A FRAME (user 2026-11-20, v2_edit_005: "theres a ghosting of the helicopter when its
        // moving... this has been stubborn... same issue on the jet"): six turns a second is ~70 degrees a RENDERED frame
        // (frame generation multiplies the frames after), the tail's twice that, ~140 -- near the half turn where a
        // two-bladed disc looks the same either way round. The blades' turn reached the denoiser, but each frame swept
        // them across sky and water it had no history for, and Ray Reconstruction blended the old blades over the new:
        // translucent rotor copies and a dark smear round the mast. Capped per frame, the denoiser follows the blades.
        // The spool still shows: the cap only bites near full power
        c.propAngle = std::fmod(c.propAngle + std::min(c.propRps * 6.2831853f * dt, kPropStepMax), 6.2831853f);
        const float ca = std::cos(c.propAngle), sa = std::sin(c.propAngle);
        const Vec3 pr = right * ca + into * sa, pin = into * ca - right * sa;
        const Vec3 hub = c.pos + right * (sp.propAcross * VOXEL_M) + into * (sp.propAlong * VOXEL_M) + up * (sp.propUp * VOXEL_M);
        world_.publishProp(carSlot0_ + 1, true, carPropModel_, carPropSx_, carPropSy_, carPropSz_, hub, pr, up, pin, false);
    }
    // THE TAIL ROTOR (user 2026-11-20: "make the propellor in the back spin as well"): the vehicle's first "sail" piece --
    // a helicopter has no sails -- turned about the body's across axis through its hub, TWICE the main rotor's turns
    // (a JetRanger's is ~6.5x, but a two-bladed disc near 180 degrees a frame looks stopped at 60 fps; a whole multiple,
    // so it does not jump when the main rotor's angle wraps), with the same spool; drawn in slot 2
    if (carSailModel_[0] >= 0 && sp.nSails > 0) {
        const CarSpec::Sail &tl = sp.sails[0];
        // (1.5x the main rotor since 2026-11-20 evening, was 2x: with the main's step up to 0.8 rad a frame (kPropStepMax), 2x
        //  is ~92 degrees -- past the quarter turn where a two-bladed disc seems to turn back. 1.5x tops out at ~69; and as
        //  the main angle wraps, 1.5 x 2 pi jumps the tail exactly a half turn, which a two-bladed (or fenestron) tail hides)
        const float ta = std::fmod(c.propAngle * 1.5f, 6.2831853f), ca = std::cos(ta), sa = std::sin(ta);
        const Vec3 tu = up * ca + into * sa, ti = into * ca - up * sa;
        const Vec3 hub = mid + right * (tl.mid[0] * VOXEL_M) + into * (tl.mid[1] * VOXEL_M) + up * (tl.mid[2] * VOXEL_M);
        world_.publishProp(carSlot0_ + 2, true, carSailModel_[0], carSailDims_[0][0], carSailDims_[0][1], carSailDims_[0][2],
                           hub, right, tu, ti, false);
    }
    world_.flushFlyerInstances();
    c.shown = true;
}

void ForestApp::tickPlane(float dt) {
    Car &c = car_;
    // (HELD under the loading screen -- --spawn-plane puts you in it before the screen goes: no time passes for it till
    //  then, so it neither flies off nor flies into a hill while the world settles; it is drawn where it was put)
    if (!bootShown_) dt = 0.0f;
    const CarSpec &sp = carSpec_;
    constexpr float kG = 9.81f;
    const bool drv = c.on || c.ai;   // (hands on it: yours or an AI pilot's -- tickAiVehicles)
    // THROTTLE (an AI's: eased to its aiGas)
    if (c.on && c.w) c.throttle = std::min(1.0f, c.throttle + 0.45f * dt);
    if (c.on && c.s) c.throttle = std::max(0.0f, c.throttle - 0.45f * dt);
    if (c.ai) c.throttle += (std::clamp(c.aiGas, 0.0f, 1.0f) - c.throttle) * std::min(1.0f, 1.5f * dt);
    if (!drv) c.throttle = std::max(0.0f, c.throttle - 0.3f * dt);
    // WHERE YOU AIM (the camera's look) -- or where the AI pilot looks; nobody's, straight ahead
    const Vec3 look = c.on ? forward() : c.ai ? c.aiLook : Vec3(std::sin(c.yaw), 0.0f, std::cos(c.yaw));
    const float wantYaw = std::atan2(look.x, look.z);
    float wantPitch = std::asin(std::clamp(look.y, -1.0f, 1.0f));
    float dyaw = wantYaw - c.yaw;
    while (dyaw > 3.14159265f) dyaw -= 6.2831853f;
    while (dyaw < -3.14159265f) dyaw += 6.2831853f;
    const float rudder = float(c.on && c.a) - float(c.on && c.d);
    // AUTHORITY: how much the control surfaces bite -- none standing, all of it from cruise
    const float auth = std::clamp((c.speed - 0.3f * sp.stall) / std::max(1.0f, sp.cruise - 0.3f * sp.stall), 0.0f, 1.0f);
    float yawRate, pitchRate;
    if (!c.air) {
        // TAXI AND ROLL: the nosewheel steers toward the aim (and the rudder), less the faster it goes; the nose lifts only
        // past the rotate speed
        const float taxi = std::clamp(c.speed / 4.0f, 0.0f, 1.0f) * 0.7f / (1.0f + c.speed / 25.0f);
        yawRate = std::clamp(dyaw * 2.0f, -1.0f, 1.0f) * taxi + rudder * taxi * 0.6f;
        if (c.speed < sp.vr) wantPitch = 0.0f;
        wantPitch = std::clamp(wantPitch, 0.0f, 0.25f);
        pitchRate = std::clamp((wantPitch - c.pitch) * 2.5f, -0.5f, 0.5f);
    } else {
        yawRate = std::clamp(dyaw * 1.4f, -sp.turn, sp.turn) * auth + rudder * 0.25f * sp.turn * auth;
        // UNDER THE STALL the nose drops, whatever you aim at
        if (c.speed < sp.stall) wantPitch = std::min(wantPitch, -0.35f * (1.0f - c.speed / sp.stall));
        // STRAIGHT UP AND STRAIGHT DOWN (user 2026-11-14: "let the plane be able to go vertical"): the nose follows your
        // look to 89 degrees either way (the look's own limit; at 90 the heading is undefined) -- no `climb` cap any more.
        // Whether it can HOLD a climb is its thrust against gravity (acc below): the F-16's 12 m/s2 beats g and goes up
        // like a rocket; the Cessna's 4 bleeds its speed, stalls, and the nose falls through
        wantPitch = std::clamp(wantPitch, -1.553f, 1.553f);
        pitchRate = std::clamp((wantPitch - c.pitch) * 1.6f, -sp.turn, sp.turn) * std::max(auth, c.speed < sp.stall ? 0.6f : 0.0f);
    }
    // THE WINGS ROCK (user 2026-11-14: "make the plane tilt left and right as its flying through the air to add more
    // movement"): two slow swells out of step (5.3 s and 2.1 s), ~10 degrees at most (7 was too little -- headless
    // 11-14), as air under the wings -- all of it from cruise, none on the ground; the bank nudges the heading a little, as
    // a bank does (the aim pulls it back)
    // ...NEVER SETTLING (user 2026-11-14: "dont let the jet settle, it should constantly rock from one side to the other
    // without settling"): the two swells beat -- every few seconds they cancelled to nearly level and it sat there; and
    // the heading nudge, pulled back by the aim, banked against it. Now ONE steady swing, a side every 1.6 s, ~10 degrees
    // each way, and no nudge
    const double ts = simMs_ * 0.001;
    constexpr double kRockPeriodS = 3.2;
    const float rock = c.air ? auth * 0.18f * float(std::sin(ts * (6.283185307 / kRockPeriodS))) : 0.0f;
    c.yaw += yawRate * dt;
    c.pitch += pitchRate * dt;
    // BANK INTO THE TURN (roll + = the right wing up = a left turn): by how hard it turns against how hard it can -- up to
    // 60 degrees at its full turn, the airliner as the Cessna; level on the ground
    const float turnFrac = yawRate / std::max(0.05f, sp.turn);
    const float wantRoll = c.air ? std::clamp(turnFrac * 1.05f, -1.05f, 1.05f) + rock : 0.0f;
    c.roll += (wantRoll - c.roll) * std::min(1.0f, 4.0f * dt);
    // SPEED: thrust (falling off toward the top), drag, gravity along the climb; rolling resistance and brakes on the ground
    float acc = sp.thrust * c.throttle - sp.thrust * (c.speed / sp.flyTop) * (c.speed / sp.flyTop) - kG * std::sin(c.pitch);
    if (!c.air) {
        // ON ITS WHEELS THE HILL PULLS IT (headless 11-12: spawned on a 40% Tahoe slope, it rolled up it at 128 km/h as if
        // flat) -- the ground's own slope along its heading, under the nose and the tail
        const Vec3 fh(std::sin(c.yaw), 0.0f, std::cos(c.yaw));
        const float L = std::max(1.0f, sp.halfLong * 0.6f);
        const float gf = carGroundY(c.pos.x + fh.x * L, c.pos.z + fh.z * L, c.pos.y + 3.0f, true);
        const float gb = carGroundY(c.pos.x - fh.x * L, c.pos.z - fh.z * L, c.pos.y + 3.0f, true);
        if (std::isfinite(gf) && std::isfinite(gb)) acc -= kG * std::sin(std::atan2(gf - gb, 2.0f * L));
        acc -= 0.4f + (c.on && c.s && c.throttle <= 0.0f ? 3.0f : 0.0f);
        if (c.throttle <= 0.0f && c.speed < 0.5f) acc = std::min(acc, 0.0f);
    }
    c.speed = std::max(0.0f, c.speed + acc * dt);
    // LIFT: at the stall speed and over, the wings hold it on its path; under it, it sinks
    if (c.air) {
        const float lift = std::clamp(c.speed / sp.stall, 0.0f, 1.0f);
        c.vy -= kG * (1.0f - lift * lift) * dt;
        c.vy *= 1.0f - std::min(1.0f, (lift > 0.99f ? 2.0f : 0.2f) * dt);
    }
    const Vec3 fwd(std::sin(c.yaw) * std::cos(c.pitch), std::sin(c.pitch), std::cos(c.yaw) * std::cos(c.pitch));
    Vec3 next = c.pos + fwd * (c.speed * dt) + Vec3(0.0f, c.vy * dt, 0.0f);
    // THE TREES BRING IT DOWN (user 2026-11-18: "HAVE THE PLANES AND JETS hit the trees and crash"): a plane flew through
    // every crown and trunk -- only the ground stopped it. Now, moving faster than a taxi (8 m/s), the trees round where it
    // will be this step (the streamed wood's own, dressed in their voxels -- carHitsWild's) are asked at its nose, its tail,
    // its middle and along each wing, at the body's height, 30 cm up and down: wood or LEAF, either -- a crown at 70 m/s is
    // not flown through. A hit is the ground's crash: it breaks into chunks and you die (planeCrash)
    // (...ONLY WHERE A TREE COULD BE: within 90 m of the ground under it -- the tallest crowns are ~70 m. High over the
    //  valley the trunks round it were gathered and dressed every frame for nothing: ~8-14 ms a frame, the AI's biplane and
    //  yours alike, 2026-11-18)
    const float treeGy = carGroundY(next.x, next.z, next.y + 5.0f, true);
    if (c.world && !world_.levelOn() && clip_.ok && trees_.ok && c.speed > 8.0f && !(std::isfinite(treeGy) && next.y - treeGy > 90.0f)) {
        const float reach = std::max(sp.halfLong, sp.halfWide) + 2.0f;
        std::vector<Solid> &sol = carSolids_;
        sol.clear();
        trees_.trunksNear(clip_.originX + next.x, clip_.originZ + next.z, reach, clip_.originX, clip_.originZ, clip_.datumY, &sol);
        if (!sol.empty()) {
            for (Solid &so : sol) world_.decorateSwingTree(so);
            const Vec3 mid = next + Vec3(0.0f, sp.bodyUpVox * VOXEL_M, 0.0f);
            const Vec3 fh(std::sin(c.yaw), 0.0f, std::cos(c.yaw)), sd(std::cos(c.yaw), 0.0f, -std::sin(c.yaw));
            const Vec3 pts[7] = {mid, mid + fh * sp.halfLong, mid - fh * (0.85f * sp.halfLong), mid + sd * (0.95f * sp.halfWide),
                                 mid - sd * (0.95f * sp.halfWide), mid + sd * (0.5f * sp.halfWide), mid - sd * (0.5f * sp.halfWide)};
            for (const Vec3 &q : pts)
                for (const Solid &so : sol) {
                    if (so.toolOnly && !hasVol(so)) continue;
                    if (!solidBoxWood(so, q.x, q.y - 0.3f, q.z, q.y + 0.3f, 0.15f, VOXEL_M, nullptr)) continue;
                    std::printf("v2: plane -- CRASHED into a tree at %.0f km/h (%.0f m up)\n", double(c.speed * 3.6f),
                                double(q.y - carGroundY(q.x, q.z, q.y + 5.0f, true)));
                    std::fflush(stdout);
                    planeCrash(fwd * c.speed + Vec3(0.0f, c.vy, 0.0f), next);   // (where it was going -- the body is raised in there)
                    return;
                }
        }
    }
    // THE GROUND (a lake's surface counts)
    const float gy = carGroundY(next.x, next.z, next.y + 5.0f, true);
    if (std::isfinite(gy) && next.y <= gy) {
        const float down = -(fwd.y * c.speed + c.vy);
        if (c.air) {
            // A CRASH (user 2026-11-14: "if the plane crashes into the ground in breaks into chunks. much like the trees when
            // the get felled. then the player dies"): down too hard (over 7 m/s), nose first, a wing in the ground (banked
            // past ~35 degrees), or flown into a hillside (the ground 2 m ahead rising over 0.45 at speed) -- not a landing
            const Vec3 fh(std::sin(c.yaw), 0.0f, std::cos(c.yaw));
            const float ga = carGroundY(next.x + fh.x * 2.0f, next.z + fh.z * 2.0f, next.y + 6.0f, true);
            const bool hill = std::isfinite(ga) && (ga - gy) / 2.0f > 0.45f && c.speed > sp.stall * 0.8f;
            const bool wing = std::fabs(c.roll) > 0.6f && c.speed > sp.stall * 0.8f;
            if (down > 7.0f || c.pitch < -0.3f || hill || wing) {
                std::printf("v2: plane -- CRASHED at %.0f km/h (%.1f m/s down, nose %.0f deg, bank %.0f deg%s)\n",
                            double(c.speed * 3.6f), double(down), double(c.pitch * kRadToDeg), double(c.roll * kRadToDeg),
                            hill ? ", into a hillside" : "");
                std::fflush(stdout);
                planeCrash(fwd * c.speed + Vec3(0.0f, c.vy, 0.0f), Vec3(next.x, gy, next.z));
                return;
            }
            // (a hard landing used to stop it dead here -- c.speed x 0.15 -- and is a crash now, above)
            std::printf("v2: plane -- landed at %.0f km/h, %.1f m/s down\n", double(c.speed * 3.6f), double(down));
            std::fflush(stdout);
        }
        next.y = gy;
        c.air = false;
        c.vy = 0.0f;
        c.pitch = std::max(c.pitch, 0.0f);
    } else if (std::isfinite(gy) && !c.air && next.y > gy + 0.25f) {
        if (c.speed >= sp.vr * 0.95f && c.pitch > 0.02f) {
            c.air = true;
            std::printf("v2: plane -- airborne at %.0f km/h\n", double(c.speed * 3.6f));
            std::fflush(stdout);
        } else {
            next.y = gy;   // (rolling over a crest: it stays on its wheels)
        }
    } else if (std::isfinite(gy) && !c.air && next.y > gy) {
        next.y = gy;
    }
    c.pos = next;
    {   // (V2_CAR_TRACE=1: where it is, every second -- the headless check that it flies)
        static const bool trace = [] { const char *e = std::getenv("V2_CAR_TRACE"); return e && *e == '1'; }();
        static double atMs = 0.0;
        if (trace && simMs_ >= atMs) {
            atMs = simMs_ + 1000.0;
            std::printf("v2: plane trace t=%.0f s %s %s at (%.1f, %.1f, %.1f) %.0f m over the ground, heading %.0f, pitch %.0f, "
                        "roll %.0f deg, %.0f km/h, throttle %.2f\n",
                        simMs_ * 0.001, c.on ? "FLOWN" : "parked", c.air ? "AIR" : "ground", double(c.pos.x), double(c.pos.y),
                        double(c.pos.z), std::isfinite(gy) ? double(c.pos.y - gy) : -1.0, double(c.yaw * kRadToDeg),
                        double(c.pitch * kRadToDeg), double(c.roll * kRadToDeg), double(c.speed * 3.6f), double(c.throttle));
            std::fflush(stdout);
        }
    }

    // YOU IN IT: the chase camera behind and above along where you look (the mouse aims -- the view does not turn with
    // it), never under the ground
    Vec3 right, up, into;
    vehicleBasis(c.yaw, c.pitch, c.roll, &right, &up, &into);
    const Vec3 mid = c.pos + up * (sp.bodyUpVox * VOXEL_M);
    if (c.on) {
        player_.pos = c.pos + Vec3(0.0f, 0.05f, 0.0f);
        player_.vy = 0.0f;
        Vec3 cam = mid + Vec3(0.0f, sp.camUp * carZoom_, 0.0f) - forward() * (sp.camBack * carZoom_);   // (carZoom_: the wheel)
        const float cg = carGroundY(cam.x, cam.z, cam.y + 5.0f, true);
        if (std::isfinite(cg)) cam.y = std::max(cam.y, cg + 1.0f);
        pos_ = cam;
    }
    world_.publishProp(carSlot0_, true, carBodyDrawModel(), carBodySx_, carBodySy_, carBodySz_, mid, right, up, into, false);
    // THE JET'S GUNS (user 2026-11-14: "when pressing left click on the jet. have it shoot bullet. two at a time. like a real
    // jet"): the left button held, a PAIR of rounds kJetGunHz times a second -- one each side of the nose, a little under
    // it, straight along where the jet points, at the rifle's muzzle speed on top of the jet's own; your rounds (shooter 0:
    // life, the bot and the fighters take them as yours). Each chips one voxel where it lands (a long burst into the hill
    // should not dig it away). The fighter only -- the Cessna and the airliner carry none
    if (c.on && c.fire && sp.name == "f16" && bootShown_ && !cinemaHoldsPlayer()) {
        constexpr float kJetGunHz = 12.0f;
        c.gunAcc += dt * kJetGunHz;
        const Vec3 nose = into * -1.0f;
        const float ahead = sp.halfLong * 0.55f;
        int pairs = 0;
        while (c.gunAcc >= 1.0f && pairs < 3) {
            c.gunAcc -= 1.0f, ++pairs;
            for (int side = -1; side <= 1; side += 2) {
                const Vec3 muzzle = mid + nose * ahead + right * (0.85f * float(side)) - up * 0.35f;
                jetShoot(muzzle, nose, kMuzzleRifle + std::max(0.0f, c.speed));   // (a hit-scan and its tracer -- see jetShoot)
                static const bool noFlash = [] { const char *e = std::getenv("V2_JET_NOSPARK"); return e && *e == '1'; }();   // (a hitch test's)
                if (!noFlash) particles_.muzzleFlash(muzzle, nose, simMs_, false);   // (...and the flash AT the gun)
            }
        }
    } else {
        c.gunAcc = 0.999f;   // (the first pair goes the moment the button does)
    }
    // ...AND ITS MISSILES (user 2026-11-14: "let me shoot the red and blue missles. with caps"): Caps Lock, one a press
    // (held: one every kMissileGapS), off the wings in turn, red then blue -- see jetMissile / tickJetMissiles
    c.missileCool = std::max(0.0f, c.missileCool - dt);
    // ...FROM ITS OWN RAILS (user 2026-11-14: "HAVE THE MISSLE COME DIRECTLY FROM THE JET, then the missle auto
    // replensishes"): the next rail that holds one, side to side; that missile leaves the rail where it hung, at the jet's
    // speed and dropping clear, and the rail is bare until kRackReloadS later -- then it hangs there again
    constexpr float kRackReloadS = 5.0f;
    for (int k = 0; k < kJetRacks; ++k) c.rackT[k] = std::max(0.0f, c.rackT[k] - dt);
    if (c.on && c.missileKey && c.missileCool <= 0.0f && sp.name == "f16" && bootShown_ && !cinemaHoldsPlayer() && jetRackCount_ > 0) {
        int k = -1;
        for (int n = 0; n < jetRackCount_ && k < 0; ++n) {
            const int t = (c.rackNext + n) % jetRackCount_;
            if (c.rackT[t] <= 0.0f) k = t;
        }
        if (k >= 0) {
            constexpr float kMissileGapS = 0.6f;
            c.missileCool = kMissileGapS;
            c.rackT[k] = kRackReloadS;
            c.rackNext = (k + 1) % jetRackCount_;
            const JetRack &r = jetRacks_[k];
            const Vec3 nose = into * -1.0f;
            jetMissile(mid + right * r.right + up * r.up + into * r.into, nose * std::max(0.0f, c.speed) - up * 4.0f, k);
        }
    }
    c.missileWas = c.missileKey;
    if (!c.ai) publishJetRacks(sp.name == "f16", mid, right, up, into);   // (the ones still on their rails, with the jet)
    // ...AND THE AFTERBURNER, lit with the engine: a new flame every other frame (it flickers)
    if (sp.name == "f16") {
        if ((++c.flameTick & 1) == 0) ++jetFlameFrame_;
        publishJetFlame(c.on && c.throttle > 0.2f, mid, right, up, into);
    }
    // THE PROPELLER (user 2026-11-12: "make the planes propeler spin off the grid"): its own model on the hub, turned
    // about the long axis every frame by a smooth angle -- idle ~4 turns a second, ~11 at full throttle (a real one's 40
    // would strobe at 60 fps); it winds down with the engine off
    if (carPropModel_ >= 0) {
        const float rps = drv ? 4.0f + 7.0f * c.throttle : 0.0f;
        c.propRps += (rps - c.propRps) * std::min(1.0f, 1.5f * dt);
        c.propAngle = std::fmod(c.propAngle + std::min(c.propRps * 6.2831853f * dt, kPropStepMax), 6.2831853f);   // (see the rotor's)
        const float ca = std::cos(c.propAngle), sa = std::sin(c.propAngle);
        const Vec3 pr = right * ca + up * sa, pu = up * ca - right * sa;
        const Vec3 hub = c.pos + right * (sp.propAcross * VOXEL_M) + into * (sp.propAlong * VOXEL_M) + up * (sp.propUp * VOXEL_M);
        world_.publishProp(carSlot0_ + 1, true, carPropModel_, carPropSx_, carPropSy_, carPropSz_, hub, pr, pu, into, false);
    }
    // THE SMOKE TRAIL (user 2026-11-12: "create smoke behind the plane. the same smoke when life dies. but more voxels"):
    // the death poof's white smoke voxels, ~200 a second from the tail while the engine runs (more at full throttle), laid
    // along the path the tail took this frame (Particles::trail); none parked with the engine off
    {
        const Vec3 tail = mid - into * (sp.halfLong * 0.95f);
        const bool smoking = c.on && (c.throttle > 0.02f || c.air);
        if (smoking) {
            // (~260 a second at full throttle -- HALF what it was: user 2026-11-13, "make the smoke 50% more sparse")
            // (...and a quarter fewer again -- ~195 a second: user 2026-11-14, "subtract 25% of the smoke voxels from the
            //  main propelor")
            c.trailAcc += dt * 0.75f * (150.0f + 110.0f * c.throttle);
            const int n = std::min(int(c.trailAcc), 24);
            c.trailAcc -= float(int(c.trailAcc));
            const Vec3 from = c.trailHave ? c.trailAt : tail;
            particles_.trail(from, tail, n, simMs_);
        } else {
            c.trailAcc = 0.0f;
        }
        c.trailAt = tail;
        c.trailHave = smoking;
        // ...AND ONE VOXEL OFF EACH WING TIP (user 2026-11-14: "can you have one smoke voxel come off the tips of the right
        // and left wings. one voxel each"): a frame, at each tip (the body model's span -- its x -- either side of the
        // middle, a touch behind the leading edge), a thin line where the main trail is a plume. In the air only.
        const float half = 0.5f * float(carBodySx_) * VOXEL_M * 0.96f;
        const Vec3 tip[2] = {mid - right * half - into * 0.3f, mid + right * half - into * 0.3f};
        const bool tips = smoking && c.air && carBodySx_ > 0;
        if (tips)
            for (int k = 0; k < 2; ++k)
                particles_.trail(c.tipHave ? c.tipAt[k] : tip[k], tip[k], 1, simMs_, 0.08f);
        c.tipAt[0] = tip[0], c.tipAt[1] = tip[1];
        c.tipHave = tips;
    }
    world_.flushFlyerInstances();
    c.shown = true;
}

void ForestApp::carPhysSync(bool on, const Vec3 &mid, const Vec3 &right, const Vec3 &up, const Vec3 &into) {
    if (!on || !physics_.available() || carSpec_.plane()) {
        if (carPhys_ >= 0) physics_.releaseBody(carPhys_), carPhys_ = -1;
        return;
    }
    // its rotation, from the basis (columns x = right, y = up, z = into) -> a quaternion (x, y, z, w)
    const float m00 = right.x, m10 = right.y, m20 = right.z, m01 = up.x, m11 = up.y, m21 = up.z, m02 = into.x, m12 = into.y,
                m22 = into.z;
    float q[4];
    const float tr = m00 + m11 + m22;
    if (tr > 0.0f) {
        const float s = std::sqrt(tr + 1.0f) * 2.0f;
        q[3] = 0.25f * s, q[0] = (m21 - m12) / s, q[1] = (m02 - m20) / s, q[2] = (m10 - m01) / s;
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        q[3] = (m21 - m12) / s, q[0] = 0.25f * s, q[1] = (m01 + m10) / s, q[2] = (m02 + m20) / s;
    } else if (m11 > m22) {
        const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        q[3] = (m02 - m20) / s, q[0] = (m01 + m10) / s, q[1] = 0.25f * s, q[2] = (m12 + m21) / s;
    } else {
        const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
        q[3] = (m10 - m01) / s, q[0] = (m02 + m20) / s, q[1] = (m12 + m21) / s, q[2] = 0.25f * s;
    }
    if (carPhys_ < 0) {
        // (its half sizes: across, up, along -- the box the run-over test uses, a touch smaller so a piece lying beside
        //  the car is not shoved by air)
        const Vec3 half(carSpec_.halfWide * 0.95f, carSpec_.halfTall * 0.95f, carSpec_.halfLong * 0.95f);
        carPhys_ = physics_.addBox(mid, half, Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f), 900.0f, /*kinematic=*/true);
        if (carPhys_ >= 0) std::printf("v2: car -- a solid to the loose bodies (%.1f x %.1f x %.1f m)\n", double(half.x * 2.0f),
                                       double(half.y * 2.0f), double(half.z * 2.0f));
    }
    if (carPhys_ >= 0) physics_.setPose(carPhys_, mid, q);
}

// ONE ROUND OF THE JET'S GUNS: where it strikes, found NOW along its line -- the ground (a lake's surface counts) marched
// in 6 m steps to 1.6 km and the crossing narrowed to 10 cm; the life on the line killed now (arrowKill, the arrow's own
// kill) -- and its tracer launched down the line to that point (tickJetTracers)
void ForestApp::jetShoot(const Vec3 &from, const Vec3 &dir, float speed) {
    // (12 m steps, the crossing narrowed in 7 halvings to ~10 cm: half the ground reads a round of the old 6 m march)
    constexpr float kRangeM = 1600.0f, kStepM = 12.0f;
    float len = kRangeM;
    bool hit = false;
    float prevT = 0.0f;
    for (float t = kStepM; t <= kRangeM; t += kStepM) {
        const Vec3 p = from + dir * t;
        const float gy = carGroundY(p.x, p.z, p.y + 2.0f, true);
        if (std::isfinite(gy) && p.y <= gy) {
            float lo = prevT, hi = t;
            for (int k = 0; k < 7; ++k) {
                const float mid = 0.5f * (lo + hi);
                const Vec3 q = from + dir * mid;
                const float g2 = carGroundY(q.x, q.z, q.y + 2.0f, true);
                if (std::isfinite(g2) && q.y <= g2) hi = mid;
                else lo = mid;
            }
            len = hi, hit = true;
            break;
        }
        prevT = t;
    }
    arrowKill(from, from + dir * len, /*certain=*/true);   // (an animal on the line: down, as an arrow's)
    if (jetTracerModel_ < 0) prepareJetArms();   // (made with the jet -- see prepareJetArms)
    JetTracer &tr = jetTracers_[jetTracerNext_];
    jetTracerNext_ = (jetTracerNext_ + 1) % kJetTracers;
    // (FROM THE GUN -- user 2026-11-14: "the bullet dont seem to come from the plane but in front of it": it began 8 m out,
    //  was first drawn a frame later, ~10 m on, and `t` was the streak's MIDDLE -- 20 m of gap before its tail. Now `t` is
    //  its tail, 0 at the muzzle, and it is drawn this frame)
    tr.on = true, tr.from = from, tr.dir = dir, tr.t = 0.0f, tr.len = len, tr.hit = hit;
    // (...SEEN, NOT JUST FIRED -- user 2026-11-14: "I cant see the bullet": at the real ~1100 m/s a round is on the screen a
    //  frame or two, 18 m a frame. The kill is already done above; the streak flies at a little over half that, so each
    //  hangs ~10 m a frame -- a line of them, not a flicker)
    // (...AND ONE LINE OUT OF THE GUN -- user 2026-11-14, again: "the bullet dont seem to come from the plane but in front
    //  of it": at 0.55x a streak pulled ~30 m clear of the nose before the next pair, so the nearest was always out in
    //  front. Now each flies only kTracerAheadMs past the jet -- ~21 m apart at 12 pairs a second, inside a 40 m streak --
    //  so they overlap into a line from the muzzle; drawn out to kTracerSeenM)
    constexpr float kTracerAheadMs = 250.0f;
    tr.speed = std::max(0.0f, speed - kMuzzleRifle) + kTracerAheadMs;
    publishJetTracer(int(&tr - jetTracers_));   // (flushed with the jet at the end of tickPlane -- once a frame, not a round)
}

// one tracer's streak: its tail `t` along its line from the muzzle, the 20 m model ahead of that (publishProp places a middle)
void ForestApp::publishJetTracer(int i) {
    const JetTracer &tr = jetTracers_[i];
    static const bool off = [] { const char *e = std::getenv("V2_JET_NOTRACER"); return e && *e == '1'; }();   // (a hitch test's)
    if (jetTracerModel_ < 0 || off) return;
    const float half = 0.5f * float(jetTracerDims_[2]) * VOXEL_M;
    const Vec3 into = tr.dir * -1.0f;   // (the model's z, as a vehicle's)
    const Vec3 ref = std::fabs(into.y) < 0.95f ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(1.0f, 0.0f, 0.0f);
    const Vec3 r = normalize(cross(ref, into)), u = cross(into, r);
    world_.publishProp(kCarSlot0 + 5 + i, true, jetTracerModel_, jetTracerDims_[0], jetTracerDims_[1], jetTracerDims_[2],
                       tr.from + tr.dir * (tr.t + half), r, u, into, false);
}

void ForestApp::tickJetTracers(float dt) {
    bool any = false;
    for (int i = 0; i < kJetTracers; ++i) {
        JetTracer &tr = jetTracers_[i];
        const int slot = kCarSlot0 + 5 + i;
        if (!tr.on) continue;
        any = true;
        tr.t += tr.speed * dt;
        // (its HEAD there -- the tail plus the streak: sparks where it struck the ground, and gone, not 20 m into the hill)
        constexpr float kTracerSeenM = 800.0f;
        if (tr.t + float(jetTracerDims_[2]) * VOXEL_M >= tr.len || tr.t >= kTracerSeenM) {
            static const bool noSpark = [] { const char *e = std::getenv("V2_JET_NOSPARK"); return e && *e == '1'; }();
            if (tr.hit && tr.t < kTracerSeenM && !noSpark) particles_.hitSparks(tr.from + tr.dir * tr.len, simMs_, false);
            tr.on = false;
            if (jetTracerModel_ >= 0)
                world_.publishProp(slot, false, jetTracerModel_, jetTracerDims_[0], jetTracerDims_[1], jetTracerDims_[2], tr.from,
                                   Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
            continue;
        }
        publishJetTracer(i);
    }
    if (any && !(car_.placed && carSpec_.plane())) world_.flushFlyerInstances();   // (a flying jet flushes them with itself)
}

// ONE MISSILE OFF ITS RAIL (see JetMissile, JetRack): rail `kind`'s own missile -- the F-16 model's -- leaving from where
// it hung (sound/vehicles: Sonniss GDC -- a whoosh off the rail; the explosion's, missileBurst). Drawn this frame, so
// it never leaves a gap between the rail it was on and the missile in flight
void ForestApp::jetMissile(const Vec3 &from, const Vec3 &vel, int kind) {
    if (kind < 0 || kind >= jetRackCount_) return;
    int slot = 0;   // (a free one, else the oldest)
    for (int i = 0; i < kJetMissiles; ++i) {
        if (!jetMissiles_[i].on) { slot = i; break; }
        if (jetMissiles_[i].age > jetMissiles_[slot].age) slot = i;
    }
    JetMissile &m = jetMissiles_[slot];
    m.on = true, m.pos = from, m.vel = vel, m.age = 0.0f, m.kind = kind;
    publishJetMissile(slot);
    toolSfx_.playCue(missileLaunchCue_);
    std::printf("v2: jet -- %s missile away off rail %d at %.0f km/h\n", jetRacks_[kind].blue ? "blue" : "red", kind,
                double(length(vel) * 3.6f));
    std::fflush(stdout);
}

// one missile in flight: its rail's model, nose along its velocity (or hidden, when it is gone)
void ForestApp::publishJetMissile(int i) {
    const JetMissile &m = jetMissiles_[i];
    if (m.kind < 0 || m.kind >= jetRackCount_) return;
    const JetRack &rk = jetRacks_[m.kind];
    const float v = length(m.vel);
    const Vec3 dir = v > 1e-3f ? m.vel * (1.0f / v) : Vec3(0.0f, 0.0f, 1.0f);
    const Vec3 into = dir * -1.0f;   // (the model's z, as the jet's)
    const Vec3 ref = std::fabs(into.y) < 0.95f ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(1.0f, 0.0f, 0.0f);
    const Vec3 r = normalize(cross(ref, into)), u = cross(into, r);
    world_.publishProp(kCarSlot0 + 5 + kJetTracers + i, m.on, rk.model, rk.dims[0], rk.dims[1], rk.dims[2], m.pos, r, u, into, false);
}

void ForestApp::tickJetMissiles(float dt) {
    constexpr float kMissileTopMs = 650.0f, kMissileBurnMs2 = 260.0f, kMissileLifeS = 6.0f, kDropS = 0.25f;
    bool any = false;
    for (int i = 0; i < kJetMissiles; ++i) {
        JetMissile &m = jetMissiles_[i];
        if (!m.on) continue;
        any = true;
        const Vec3 was = m.pos;
        m.age += dt;
        // OFF THE RAIL: it drops clear for a quarter second, then the motor lights and it burns straight down its line
        if (m.age < kDropS) {
            m.vel.y -= 9.8f * dt;
        } else {
            const float v = length(m.vel);
            const Vec3 dir = v > 1e-3f ? m.vel * (1.0f / v) : Vec3(0.0f, 0.0f, 1.0f);
            m.vel = dir * std::min(kMissileTopMs, v + kMissileBurnMs2 * dt);
        }
        m.pos = m.pos + m.vel * dt;
        // WHAT IT MEETS this frame: an animal on the way (an arrow's test), else the ground or a lake (marched in 3 m)
        bool burst = false;
        Vec3 at = m.pos;
        if (arrowKill(was, m.pos, /*certain=*/true) >= 0) burst = true;
        if (!burst) {
            const float span = length(m.pos - was);
            const int steps = std::max(1, int(std::ceil(span / 3.0f)));
            for (int s = 1; s <= steps && !burst; ++s) {
                const Vec3 p = was + (m.pos - was) * (float(s) / float(steps));
                const float gy = carGroundY(p.x, p.z, p.y + 2.0f, true);
                if (std::isfinite(gy) && p.y <= gy) burst = true, at = Vec3(p.x, gy + 0.3f, p.z);
            }
        }
        if (burst || m.age >= kMissileLifeS) {
            if (burst) missileBurst(at);
            m.on = false;
            publishJetMissile(i);   // (hidden)
            continue;
        }
        // ITS SMOKE: the plane's trail, thinner, from its tail (none in the drop -- the motor is not lit)
        const float v = length(m.vel);
        const Vec3 dir = v > 1e-3f ? m.vel * (1.0f / v) : Vec3(0.0f, 0.0f, 1.0f);
        const float tail = m.kind >= 0 && m.kind < jetRackCount_ ? 0.5f * float(jetRacks_[m.kind].dims[2]) * VOXEL_M : 1.6f;
        if (m.age >= kDropS) particles_.trail(was - dir * tail, m.pos - dir * tail, 6, simMs_, 0.35f);
        publishJetMissile(i);
    }
    if (any && !(car_.placed && carSpec_.plane())) world_.flushFlyerInstances();   // (a flying jet flushes them with itself)
}

// THE BLAST: a flash, the poof and a column of smoke, a ring of dust, sparks -- and every living thing within kBlastM
// in pieces (the run-over's shatter, the same short-lived meat). Its sound quieter the farther it is from you.
void ForestApp::missileBurst(const Vec3 &at) {
    constexpr float kBlastM = 15.0f;
    windField().addExplosion(at);   // (NVIDIA Flow's fireball and smoke -- tickFlowFire)
    // THE CRATER (user 2026-11-14: "have the missle damage the environment have chunks exploding and popping off from the
    // environment when a missle hits. make the missles visually destructive"): the ground in a ball kCraterVox round the
    // hit dug out -- a real hole, as a shovel's or a bullet's but 3.6 m across -- and what came out THROWN, up and out
    // of it, in pieces (the wreck's partition: they lie their minute, then go); the ground round the hole let fall where
    // it is undermined, and the grass over it gone. Not under water (a lake's bed: no hole in the water)
    static const bool noCrater = std::getenv("V2_NO_CRATER") != nullptr;   // (a test's A/B)
    if (!noCrater && clip_.ok && !world_.levelOn() && physics_.available() && !(wetColumnAt(at.x, at.z) && at.y < waterTopAt(at.x, at.z) + 0.5f)) {
        constexpr int kCraterVox = 18;
        const Vec3 p = at - Vec3(0.0f, 0.4f, 0.0f);
        std::vector<uint8_t> vol;
        int n = 0;
        Vec3 spoilAt{0.0f, 0.0f, 0.0f};
        const auto tq0 = std::chrono::steady_clock::now();
        auto msSince = [](std::chrono::steady_clock::time_point t) {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        };
        clipSpoil(clip_, p, kCraterVox, &vol, &n, &spoilAt, nullptr);
        const double tSpoil = msSince(tq0);
        static const bool noDig = std::getenv("V2_CRATER_NODIG") != nullptr, noPieces = std::getenv("V2_CRATER_NOPIECES") != nullptr;
        // (the pieces are clipSpoil's read of the ground, not the dig's own spoil -- thrown from the dig's, the fireball
        //  over the hole was not drawn, A/B'd 2026-11-14; the dig's goes nowhere)
        std::vector<uint8_t> digVol;
        int digN = 0;
        Vec3 digAt{0.0f, 0.0f, 0.0f};
        const size_t dug = noDig ? size_t(1) : world_.dig(p, kCraterVox, &digVol, &digN, &digAt);
        const double tDig = msSince(tq0);
        if (dug) {
            if (!noDig) {
                trees_.grassDug(world_, clip_, clip_.originX + double(p.x), clip_.originZ + double(p.z), float(kCraterVox) * VOXEL_M + 0.3f);
                // (no dropUndermined: the rim's falling ground is a loose build a column, and with the thrown pieces and the
                //  fire's own they lapped the loose ring -- the fireball's structure overwritten, not drawn. A/B'd 11-14)
            }
            // (THE THROWN PIECES ARE OFF -- user 2026-11-14 chose it: thrown, they kept the Flow fireball from being drawn,
            //  cause not found; V2_CRATER_PIECES=1 brings them back)
            static const bool throwPieces = std::getenv("V2_CRATER_PIECES") != nullptr;
            if (n > 0 && throwPieces && !noPieces) {
                world_.wreckVel_ = Vec3(0.0f, -70.0f, 0.0f);   // (up: 4..9 + 10 m/s)
                world_.wreckBurst_ = 3.0f;                      // (out: 9..21 m/s)
                // (~100 pieces: the partition's target is a piece's VOXEL COUNT -- 6 made 988 specks, the count that once
                //  froze the physics; sized as shatterWreck sizes a plane's)
                long solid = 0;
                for (uint8_t v : vol) solid += v != mat::AIR;
                const int chunk = std::max(kFellChunkVox, int((solid * 13) / (10 * 100)));
                const int pieces = world_.shatterVolume(physics_, vol, n, n, n, 0u, spoilAt, 0.0f, spoilAt - Vec3(0.0f, 3.0f, 0.0f),
                                                        simMs_, kDebrisSoil, chunk, false, /*wreck=*/true);
                world_.wreckVel_ = Vec3(0.0f, 0.0f, 0.0f);
                world_.wreckBurst_ = 1.0f;
                std::printf("v2: jet -- missile crater: %zu dug, %d piece(s) thrown (spoil %.1f ms, dig %.1f, all %.1f)\n", dug, pieces,
                            tSpoil, tDig, msSince(tq0));
            }
        }
    }
    particles_.muzzleFlash(at, Vec3(0.0f, 1.0f, 0.0f), simMs_, true);
    for (int k = 0; k < 5; ++k)
        particles_.deathBurst(at + Vec3(std::cos(1.26f * float(k)) * 2.0f, 0.6f * float(k), std::sin(1.26f * float(k)) * 2.0f), simMs_);
    particles_.trail(at, at + Vec3(0.0f, 9.0f, 0.0f), 90, simMs_, 2.2f);
    particles_.groundDust(at, simMs_, 40, 6.0f);
    for (int k = 0; k < 4; ++k) particles_.hitSparks(at + Vec3(0.0f, 0.5f * float(k), 0.0f), simMs_, false);
    const float d = length(at - pos_);
    toolSfx_.playCueAt(explosionCue_, std::clamp(1.0f - d / 2500.0f, 0.12f, 1.0f));
    vb::duckAmbience(std::clamp(1.0f - d / 1500.0f, 0.0f, 1.0f));
    int killed = 0;
    if (world_.flyersLoaded()) {
        const int rideSlot = bunnies_.ridden() >= 0 ? kMarchSlot0 + bunnies_.ridden() : -1;
        for (int i = 0; i < kFlyerInstances && killed < 12; ++i) {
            if (i == rideSlot) continue;
            const LifeKind kind = lifeKindAt(i);
            if (!kind.alive()) continue;
            Vec3 m{0.0f, 0.0f, 0.0f}, h{0.0f, 0.0f, 0.0f};
            if (!world_.flyerBox(i, &m, &h)) continue;
            const Vec3 q = m - at;
            const float rr = kBlastM + length(h);
            if (dot(q, q) > rr * rr) continue;
            toolSfx_.lifeKilled();
            world_.meatLifeOverride = 12000.0;
            lastPieces_ = world_.shatterFlyer(physics_, i, at, simMs_);
            world_.meatLifeOverride = 0.0;
            particles_.deathBurst(m, simMs_);
            killLifeAt(i);
            lifeHits_.clear(i);
            ++killed;
        }
    }
    std::printf("v2: jet -- missile hit at (%.1f, %.1f, %.1f), %.0f m from you -- %d killed\n", double(at.x), double(at.y),
                double(at.z), double(d), killed);
    std::fflush(stdout);
}

// THE WRECK (user 2026-11-14: "implement a mechanic where if the plane crashes into the ground in breaks into chunks. much
// like the trees when the get felled. then the player dies"): the plane's own voxels (its kept body model) come apart
// through the felled tree's partition (World::shatterWreck -- tree-sized pieces, its own red paint, a share of its speed
// and a burst), the propeller and the body stop being drawn, smoke and the death poof over it, and the plane is gone.
// You were in it: dead (the vitals' death -- the game-over screen, your body breaking as it does), where it came down.
void ForestApp::planeCrash(const Vec3 &vel, const Vec3 &at) {
    Car &c = car_;
    const CarSpec &sp = carSpec_;
    Vec3 right, up, into;
    vehicleBasis(c.yaw, c.pitch, c.roll, &right, &up, &into);
    const Vec3 mid = Vec3(c.pos.x, std::max(c.pos.y, at.y), c.pos.z) + up * (sp.bodyUpVox * VOXEL_M);
    const int pieces = physics_.available() ? world_.shatterWreck(physics_, carBodyModel_, mid, c.yaw, vel, simMs_) : 0;
    windField().addExplosion(mid);   // (NVIDIA Flow's fireball over the wreck -- tickFlowFire)
    // (the propeller: its few voxels go with the rest's smoke -- not drawn)
    if (carBodyModel_ >= 0)
        world_.publishProp(carSlot0_, false, carBodyModel_, carBodySx_, carBodySy_, carBodySz_, mid, right, up, into, false);
    if (carPropModel_ >= 0)
        world_.publishProp(carSlot0_ + 1, false, carPropModel_, carPropSx_, carPropSy_, carPropSz_, mid, right, up, into, false);
    if (!c.ai) {   // (its missiles go with it -- yours; an AI's plane has none)
        publishJetRacks(false, mid, right, up, into);
        publishJetFlame(false, mid, right, up, into);
    }
    world_.flushFlyerInstances();
    // THE FIREBALL'S SMOKE: the poof, and a thick column of the trail's smoke off the wreck
    for (int k = 0; k < 4; ++k)
        particles_.deathBurst(mid + Vec3((k & 1 ? 1.5f : -1.5f), 0.5f * float(k), (k & 2 ? 1.5f : -1.5f)), simMs_);
    particles_.trail(mid, mid + Vec3(0.0f, 6.0f, 0.0f), 140, simMs_, 2.5f);
    vehKnock();
    // THE ENGINE DIES WITH IT (user 2026-11-18: "even after the jet has been destroyed on earth.bat.... it keeps playing the
    // jet sound"): the loops were only ever faded by tickVehicleSound, a frame at a time -- and after the crash you are
    // dead, and the frames that tick it stop, so the roar held at full throttle. Cut here, at the wreck: the engine's two
    // takes stopped (vehSndKind_ cleared, so the next vehicle opens its own) and the cannon's loop let go
    if (!c.ai) {   // (YOUR engine: an AI's plane coming down leaves it alone)
        vehLow_.stop();
        vehHigh_.stop();
        vehSndKind_.clear();
        if (jetGunLoop_.active()) jetGunLoop_.update(10.0f, 0.0f);
        jetGunWas_ = false;
    }
    std::printf("v2: plane -- WRECKED: the %s broke into %d piece(s)\n", sp.name.c_str(), pieces);
    std::fflush(stdout);
    const bool aboard = c.on;
    // THE PLANE IS GONE (an open-world /plane: as a level opening takes it -- tickCar's own reset)
    c.on = false;
    c.w = c.s = c.a = c.d = c.q = c.e = false;
    carPhysSync(false, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));   // (no solid left)
    c.shown = false;
    if (!c.ai) carScript_.clear();
    c = Car{};
    if (aboard) {
        // YOU, WHERE IT CAME DOWN -- and dead
        player_.pos = Vec3(at.x, at.y + 0.05f, at.z);
        player_.vy = 0.0f;
        pos_ = player_.eyePosition();
        // ...AND NOTHING SPARES YOU (user 2026-11-14: "the player doesnt die when the airplane crashes. let the player
        // die"): flying ([F]) takes no damage from anything (Vitals::hurt's first gate) -- and the plane was flown with it
        // on, so the crash wrecked the plane and left you standing. Out of the flight first, then the hit
        if (player_.fly) player_.leaveFlight();
        vitals_.flying = false;
        vitals_.hurt(100000, "your plane crashed", /*bypass=*/true);
    }
}

// THE ENGINE NOTE (user 2026-11-12: "add high quality sounds to the car and plane"): loops cut from real recordings
// (game/sound/vehicles -- Sonniss GDC: Pole Position's Porsche 911 SC onboard, the 930's flat six; Sound Spark's Cessna
// 172 in flight; ShapingWaves' Boeing 757 in cruise), two takes crossfaded by the engine speed and each resampled to it,
// so a rev is the real engine at a nearby rpm rather than one take stretched. Silent out of the vehicle.
void ForestApp::tickVehicleSound(float dt) {
    if (car_.ai) return;   // (an AI's vehicle in car_ for its tick: its engine is aiVehSound's)
    Car &c = car_;
    const CarSpec &sp = carSpec_;
    // THE AFTERBURNER'S FLOW GRID: lit with the F-16's engine (every frame here, so a crash or a step out puts it out)
    // (OFF -- user 2026-11-14: "RESTORE THE burner to what it was before": the hand-made blue flame with its yellow core,
    //  prepareJetArms; Flow keeps the explosions. The grid stays in world_wind.cpp, unasked)
    windField().setBurner(false, 0.0f);
    {   // THE CANNON'S SOUND: the loop up while it fires, its report as it stops (see jetGunLoop_) -- here, every frame, so
        // a crash or a step out mid-burst lets it go too
        const bool firing = c.placed && c.on && c.fire && sp.name == "f16" && bootShown_ && !cinemaHoldsPlayer();
        if (jetGunLoop_.active()) jetGunLoop_.update(dt, firing ? 1.0f : 0.0f);
        if (jetGunWas_ && !firing) toolSfx_.playCue(jetGunTailCue_);
        jetGunWas_ = firing;
    }
    const bool here = c.placed && c.on;
    // (a sailboat under sail makes no engine's note: "sail" opens no loop)
    // (THE CANOE IS PADDLED, NOT DRIVEN -- user 2026-11-28: "can you remove the canoe sounds and find an actual canoe sound"
    //  / "your using the car engine": it fell through to "car". Its own kind, "canoe": paddle strokes, below)
    const std::string kind = !here ? vehSndKind_ : sp.name == "canoe" ? "canoe" : sp.name == "sailboat" ? "sail" : sp.heli() ? "heli" : !sp.plane() ? "car" : sp.name == "f16" ? "fighter" : sp.name == "a320" ? "jet" : "prop";
    if (here && kind != vehSndKind_) {
        vehSndKind_ = kind;
        const std::string d = opt_.soundDir + "/vehicles/";
        const float g = 0.9f * opt_.sfx;
        vehLow_.stop();
        vehHigh_.stop();
        if (kind == "car") {
            vehLow_.open(audio_, d + "car_low.wav", g);
            vehHigh_.open(audio_, d + "car_high.wav", g);
        } else if (kind == "heli") {
            // THE HELICOPTER (user 2026-11-20: "it seems like your just reusing the plane sounds... find a high quality
            // helicopter sound"): Pole Position's Black Hawk UH-60M, recorded outside (Sonniss GDC 2019, t3) -- the low
            // take its ground idle (66-86 s), the high its full power lifting off (42-56 s), both the blades' ~8.8 Hz beat
            vehLow_.open(audio_, d + "heli_low.wav", g);
            vehHigh_.open(audio_, d + "heli_high.wav", g);
        } else if (kind == "prop") {
            vehLow_.open(audio_, d + "prop_low.wav", g);
            vehHigh_.open(audio_, d + "prop_high.wav", g);
        } else if (kind == "canoe") {
            // THE CANOE: a paddle's strokes on a lake -- Freesound 870597 "Kayak or Canoe, Paddling on Lake" by CHallSmith
            // (CC0), its steadiest 34.5 s (76.7-111.2 s, a stroke every ~2.1 s) looped with a half-second crossfade, -22 LUFS
            // (source/audio/canoe; game/sound/life/CREDITS.txt). No high take: a paddle has no gears
            vehLow_.open(audio_, d + "canoe_paddle.wav", g);
        } else if (kind == "fighter") {
            // THE F-16 (user 2026-11-14: "get me high quality jet sounds for the jet"): a Gripen's single afterburning
            // turbofan, recorded in flight (Sonniss GDC) -- the low take the engine throttled back, the high its full
            // roar; -11.7 / -10.2 LUFS, so brought down to the airliner's -16
            vehLow_.open(audio_, d + "fighter_low.wav", g * 0.61f);
            vehHigh_.open(audio_, d + "fighter_high.wav", g * 0.52f);
        } else {
            vehLow_.open(audio_, d + "jet.wav", g);
        }
        vehLow_.setFade(4.0f, false);
        vehHigh_.setFade(4.0f, false);
        std::printf("v2: car -- engine sound \"%s\" %s\n", kind.c_str(), vehLow_.active() ? "playing" : "did not open");
        std::fflush(stdout);
    }
    float low = 0.0f, high = 0.0f, rLow = 1.0f, rHigh = 1.0f;
    if (here && kind == "car") {
        // A FIVE-SPEED BOX: the note climbs through each gear and drops at the change; the throttle opens it up
        const float v = std::fabs(c.speed), top = std::max(10.0f, sp.top);
        const float edge[6] = {0.0f, 0.16f, 0.32f, 0.5f, 0.72f, 1.0f};
        const float f = v / top;
        float inGear = 1.0f;
        for (int g = 0; g < 5; ++g)
            if (f <= edge[g + 1] || g == 4) {
                inGear = std::clamp((f - edge[g]) / (edge[g + 1] - edge[g]), 0.0f, 1.0f);
                if (g == 0) inGear = 0.25f + 0.75f * inGear;   // (first gear starts above idle)
                break;
            }
        const bool gas = c.w || c.s;
        const float want = v < 0.3f && !gas ? 62.0f : 72.0f + 110.0f * inGear + (gas ? 12.0f : 0.0f);   // Hz: ~1250-3900 rpm
        if (c.rpmHz < 40.0f) c.rpmHz = 62.0f;
        c.rpmHz += (want - c.rpmHz) * std::min(1.0f, 6.0f * dt);
        const float hz = c.rpmHz;
        const float h = std::clamp((hz - 95.0f) / 45.0f, 0.0f, 1.0f);   // 95 Hz and under the low take, 140 and over the high
        rLow = hz / 82.0f, rHigh = hz / 126.0f;
        const float level = v < 0.3f && !gas ? 0.55f : gas ? 1.0f : 0.8f;
        low = level * std::sqrt(1.0f - h), high = level * std::sqrt(h);
    } else if (here && kind == "heli") {
        // THE ROTOR: the idle take rises in pitch as it spools up; the power take comes in with the work -- flying fast,
        // climbing, or just off the ground (a hover is work too), a little higher with speed
        const float spool = std::clamp(c.throttle, 0.0f, 1.0f);
        const float work = c.air ? std::clamp(0.45f + 0.4f * std::fabs(c.speed) / std::max(10.0f, sp.cruise) + 0.08f * std::max(0.0f, c.vy), 0.0f, 1.0f) : 0.0f;
        if (c.rpmHz < 0.0f || c.rpmHz > 1.0f) c.rpmHz = 0.0f;
        c.rpmHz += (work * spool - c.rpmHz) * std::min(1.0f, 1.2f * dt);
        const float h = c.rpmHz;
        rLow = 0.72f + 0.28f * spool, rHigh = 0.96f + 0.08f * std::clamp(std::fabs(c.speed) / std::max(10.0f, sp.cruise), 0.0f, 1.0f);
        low = (0.25f + 0.75f * spool) * std::sqrt(1.0f - h), high = std::sqrt(h);
    } else if (here && kind == "prop") {
        // THE PROPELLER: the governor holds the rpm, the throttle sets it -- idle on the low take, cruise on the high
        const float want = 58.0f + 56.0f * c.throttle;
        if (c.rpmHz < 50.0f) c.rpmHz = 58.0f;
        c.rpmHz += (want - c.rpmHz) * std::min(1.0f, 2.0f * dt);
        const float hz = c.rpmHz;
        const float h = std::clamp((hz - 66.0f) / 36.0f, 0.0f, 1.0f);
        rLow = hz / 58.0f, rHigh = hz / 109.0f;
        low = 0.85f * std::sqrt(1.0f - h), high = (0.7f + 0.3f * c.throttle) * std::sqrt(h);
    } else if (here && kind == "fighter") {
        // THE FIGHTER: the throttle spools the core (a second or so -- a fighter's engine answers faster than an airliner's),
        // the low take giving way to the roar as it does, each pitched up a little with it
        const float want = c.throttle;
        if (c.rpmHz < 0.0f || c.rpmHz > 1.0f) c.rpmHz = 0.5f;
        c.rpmHz += (want - c.rpmHz) * std::min(1.0f, 1.4f * dt);
        const float h = std::clamp(c.rpmHz, 0.0f, 1.0f);
        rLow = 0.88f + 0.22f * h, rHigh = 0.9f + 0.15f * h;
        low = 0.9f * std::sqrt(1.0f - h) + 0.25f, high = std::sqrt(h);
    } else if (here && kind == "canoe") {
        // THE PADDLE: its strokes while you paddle (W or S); let go, the wash fades with the glide -- silent at rest
        const float v = std::clamp(std::fabs(c.speed) / std::max(0.5f, sp.top), 0.0f, 1.0f);
        low = (c.w || c.s) ? 0.9f + 0.1f * v : 0.55f * v;
        low *= 0.5f * 0.75f;   // (half as loud -- user 2026-11-28: "lower the sound of the canoe by 50%"; then 25% under
                               //  that -- the same evening: "turn the canoe sounds down by 25%")
        rLow = 0.97f + 0.06f * v;   // (a touch quicker, the faster it goes -- no engine's note)
    } else if (here) {
        // THE AIRLINER: one cruise drone, spooling with the throttle (a turbofan's whine rises with N1) -- slowly
        const float want = 0.78f + 0.3f * c.throttle;
        if (c.rpmHz < 0.7f || c.rpmHz > 2.0f) c.rpmHz = 0.78f;
        c.rpmHz += (want - c.rpmHz) * std::min(1.0f, 0.8f * dt);
        rLow = c.rpmHz;
        low = 0.55f + 0.45f * c.throttle;
    }
    if (vehLow_.active()) {
        vehLow_.setRate(std::clamp(rLow, 0.5f, 2.0f));
        vehLow_.update(dt, low);
    }
    if (vehHigh_.active()) {
        vehHigh_.setRate(std::clamp(rHigh, 0.5f, 2.0f));
        vehHigh_.update(dt, high);
    }
}

// ===========================================================================
// THE AI'S VEHICLES (user 2026-11-18: "I want you to add a sailboat to north cascades... without the player having to be
// in it... let a npc drive it.... same thing for the car.... same thing for the plane... let ai control these vehicles
// accurately and smoothly and smartely. when I type /boat for example... spawn me in the boat. do the same for all the
// vehicles... it will despawn the current boat and spawn my boat. let the jet be the only vehcile thats not automatically
// in the sky until I press /jet" + "dont worry about the other landscapes for now").
//
// North Cascades only (place "diablo"; V2_AI_VEHICLES=0 none, =1 on any map). Three: the sailboat on Diablo Lake, the
// red car on the highway, the biplane round the valley. Each is a whole vehicle of its own (AiVeh: its Car, its CarSpec,
// its models, its five slots from kAiVehSlot0, its physics box, its wake) SWAPPED INTO car_ for its tick -- so it is
// driven by the very code yours is (tickBoat, tickCarDrive, tickPlane), with an AI's hands on the controls (Car::ai: an
// analog wheel, a throttle, a pilot's look) in place of the keys:
//   THE SAILBOAT looks along a fan of headings for open water (depth under its keel, and either side of it), keeps to
//     the way nearest an aim it re-rolls every half minute toward the lake's longest open reach, eases its rudder, slows
//     where the water closes in and backs out if it ever grounds.
//   THE CAR follows the roads as a graph (clip_.roads, end to end): pure pursuit of a point down its own lane (the right),
//     a lookahead that grows with speed, its speed set by the bends ahead (the grip it has across), the straightest way on
//     at a junction, a U-turn at a dead end; it brakes for you in its lane, backs out when stuck.
//   THE PLANE flies a circuit round the valley (the map's home in the middle), each heading weighed against the ground
//     ahead of it -- it goes round a ridge rather than at it -- and holds ~220 m over the highest ground it will meet.
// /boat, /car and /plane put you in the AI's one, where it is (aiTakeOver); it comes back 20 s after yours is put away or
// left behind. /jet takes nothing. A crash (the plane): back in 30 s.
// ===========================================================================
namespace {
float aiWrap(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}
uint32_t aiHash(uint32_t a, uint32_t b) {
    uint32_t h = a * 374761393u + b * 668265263u + 0x9E3779B9u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
float aiUnit(uint32_t h) { return float(h & 0xFFFFFFu) / float(0x1000000); }
constexpr float kAiRoadHalfMin = 2.0f;   // a road the car takes: at least 4 m across (not a track or a path)
}   // namespace

void ForestApp::swapAiVeh(AiVeh &v) {
    std::swap(car_, v.car);
    std::swap(carSpec_, v.spec);
    std::swap(carBodyModel_, v.body), std::swap(carBodySx_, v.bsx), std::swap(carBodySy_, v.bsy), std::swap(carBodySz_, v.bsz);
    std::swap(carWheelModel_, v.wheel), std::swap(carWheelSx_, v.wsx), std::swap(carWheelSy_, v.wsy), std::swap(carWheelSz_, v.wsz);
    std::swap(carRearWheelModel_, v.rear), std::swap(carRearWheelSx_, v.rsx), std::swap(carRearWheelSy_, v.rsy);
    std::swap(carRearWheelSz_, v.rsz);
    std::swap(carPropModel_, v.prop), std::swap(carPropSx_, v.psx), std::swap(carPropSy_, v.psy), std::swap(carPropSz_, v.psz);
    std::swap(carSailModel_, v.sail);
    std::swap(carSailDims_, v.sd);
    std::swap(sailAngle_, v.sailA);
    std::swap(sailVel_, v.sailV);
    std::swap(boatBobT_, v.bob);
    boatTrail_.swap(v.trail);
    std::swap(carPhys_, v.phys);
    std::swap(carRb_, v.rb), std::swap(carRbWin_, v.rbWin);
    std::swap(carStuckS_, v.stuckS), std::swap(carSlipS_, v.slipS), std::swap(carSmashT_, v.smashT);
    std::swap(carHitAt_, v.hitAt), std::swap(carHitTop_, v.hitTop), std::swap(carHitHave_, v.hitHave);
    std::swap(carSlot0_, v.slot0);
}

bool ForestApp::aiVehiclesHere() const {
    static const int kMode = [] { const char *e = std::getenv("V2_AI_VEHICLES"); return e ? std::atoi(e) : -1; }();
    if (kMode == 0 || world_.levelOn() || !clip_.ok) return false;
    // (OFF -- user 2026-11-19: "remove the ai planes, cars. and boats": none on any map now; V2_AI_VEHICLES=1 brings them back)
    // (...or the ONE held sailboat of V2_AI_SAIL_AT, a trailer's -- tickAiVehicles brings out slot 0 alone then)
    return kMode == 1 || std::getenv("V2_AI_SAIL_AT") != nullptr;
}

int ForestApp::aiKindOf(const CarSpec &sp) {
    if (sp.boat()) return kAiBoat;
    if (sp.plane()) return sp.name == "f16" ? -1 : kAiPlane;   // (the jet is only ever yours)
    return kAiCar;
}

float ForestApp::aiDepth(float x, float z) const {
    const int64_t ix = int64_t(std::floor((double(x) + clip_.originX) * 0.5)), iz = int64_t(std::floor((double(z) + clip_.originZ) * 0.5));
    const int64_t key = (ix << 32) ^ (iz & 0xFFFFFFFFll);
    if (auto it = aiDepthMemo_.find(key); it != aiDepthMemo_.end()) return it->second;
    if (aiDepthMemo_.size() > 400000) aiDepthMemo_.clear();
    // (the cell's middle: one answer for all of it)
    const float cx = float((double(ix) + 0.5) * 2.0 - clip_.originX), cz = float((double(iz) + 0.5) * 2.0 - clip_.originZ);
    bool wet = false;
    const float s = surfaceAt(cx, cz, &wet);
    const float d = wet ? s - clip_.topAt(cx, cz) : -1.0f;
    aiDepthMemo_.emplace(key, d);
    return d;
}

float ForestApp::aiGroundAt(float x, float z) const {
    const int64_t ix = int64_t(std::floor((double(x) + clip_.originX) / 40.0)), iz = int64_t(std::floor((double(z) + clip_.originZ) / 40.0));
    const int64_t key = (ix << 32) ^ (iz & 0xFFFFFFFFll);
    if (auto it = aiGroundMemo_.find(key); it != aiGroundMemo_.end()) return it->second;
    if (aiGroundMemo_.size() > 200000) aiGroundMemo_.clear();
    // (the highest of its middle and four corners' insides -- a plane's ground, not a car's)
    float hi = -1.0e9f;
    for (int q = 0; q < 5; ++q) {
        const double ox = q == 0 ? 20.0 : (q & 1) ? 6.0 : 34.0, oz = q == 0 ? 20.0 : (q & 2) ? 6.0 : 34.0;
        const float gx = float(double(ix) * 40.0 + ox - clip_.originX), gz = float(double(iz) * 40.0 + oz - clip_.originZ);
        const float g = carGroundY(gx, gz, 1.0e5f, true);
        if (std::isfinite(g)) hi = std::max(hi, g);
    }
    aiGroundMemo_.emplace(key, hi);
    return hi;
}

// how far along heading h from p the water stays at least `need` deep -- under the keel, and 4 m either side of it
float ForestApp::aiBoatFree(const Vec3 &p, float h, float maxD, float step, float need) const {
    const Vec3 f(std::sin(h), 0.0f, std::cos(h)), r(-f.z, 0.0f, f.x);
    for (float d = step; d <= maxD; d += step) {
        const Vec3 q = p + f * d;
        if (aiDepth(q.x, q.z) < need || aiDepth(q.x + r.x * 4.0f, q.z + r.z * 4.0f) < 0.6f * need ||
            aiDepth(q.x - r.x * 4.0f, q.z - r.z * 4.0f) < 0.6f * need)
            return d - step;
    }
    return maxD;
}

// the highest ground (or water) along heading h from p, out to maxD
float ForestApp::aiGroundAhead(const Vec3 &p, float h, float maxD, float step) const {
    const Vec3 f(std::sin(h), 0.0f, std::cos(h));
    float hi = -1.0e9f;
    for (float d = 0.0f; d <= maxD; d += step) {
        const Vec3 q = p + f * d;
        hi = std::max(hi, aiGroundAt(q.x, q.z));
    }
    return hi;
}

// -- THE ROADS AS A GRAPH ------------------------------------------------------
void ForestApp::buildAiRoads() {
    aiRoadsBuilt_ = true;
    aiRoadNode_.clear();
    aiRoadEnds_.assign(clip_.roads.size(), std::array<int, 2>{-1, -1});
    std::map<std::pair<int, int>, std::vector<int>> grid;   // the nodes by their 1 m cell
    auto nodeAt = [&](float x, float z) {
        const int gx = int(std::floor(x)), gz = int(std::floor(z));
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                auto it = grid.find({gx + dx, gz + dz});
                if (it == grid.end()) continue;
                for (int n : it->second)
                    if (std::fabs(aiRoadNode_[size_t(n)].x - x) < 1.2f && std::fabs(aiRoadNode_[size_t(n)].z - z) < 1.2f) return n;
            }
        AiRoadNode nd;
        nd.x = x, nd.z = z;
        aiRoadNode_.push_back(nd);
        const int n = int(aiRoadNode_.size()) - 1;
        grid[{gx, gz}].push_back(n);
        return n;
    };
    std::map<int, double> len;
    int used = 0;
    for (size_t i = 0; i < clip_.roads.size(); ++i) {
        const ClipGround::RoadSeg &s = clip_.roads[i];
        if (s.half < kAiRoadHalfMin) continue;
        const int a = nodeAt(s.x0, s.z0), b = nodeAt(s.x1, s.z1);
        if (a == b) continue;
        aiRoadEnds_[i] = {a, b};
        aiRoadNode_[size_t(a)].segs.push_back(int(i));
        aiRoadNode_[size_t(b)].segs.push_back(int(i));
        len[int(s.road)] += std::hypot(double(s.x1 - s.x0), double(s.z1 - s.z0));
        ++used;
    }
    double best = 0.0;
    for (const auto &kv : len)
        if (kv.second > best) best = kv.second, aiMainRoad_ = kv.first;
    std::printf("v2: ai -- the roads as a graph: %d of %zu segments, %zu nodes; the main road %d (%.1f km)\n", used,
                clip_.roads.size(), aiRoadNode_.size(), aiMainRoad_, best * 0.001);
    std::fflush(stdout);
}

// the segment after e (travelled fwd: x0 -> x1) at its far node: the straightest way on (the same road a little
// preferred, the main road a little more), never back the way it came unless there is nothing else -- a dead end, the
// U-turn (e itself, the other way)
void ForestApp::aiRoadNext(int e, bool fwd, int *e2, bool *fwd2) const {
    *e2 = e, *fwd2 = !fwd;
    if (e < 0 || size_t(e) >= aiRoadEnds_.size()) return;
    const ClipGround::RoadSeg &s = clip_.roads[size_t(e)];
    const int node = aiRoadEnds_[size_t(e)][fwd ? 1 : 0];
    if (node < 0) return;
    float dx = fwd ? s.x1 - s.x0 : s.x0 - s.x1, dz = fwd ? s.z1 - s.z0 : s.z0 - s.z1;
    const float dl = std::max(1e-3f, std::sqrt(dx * dx + dz * dz));
    dx /= dl, dz /= dl;
    float best = -1.0e9f;
    for (int o : aiRoadNode_[size_t(node)].segs) {
        if (o == e) continue;
        const ClipGround::RoadSeg &t = clip_.roads[size_t(o)];
        const bool f2 = aiRoadEnds_[size_t(o)][0] == node;
        float ox = f2 ? t.x1 - t.x0 : t.x0 - t.x1, oz = f2 ? t.z1 - t.z0 : t.z0 - t.z1;
        const float ol = std::max(1e-3f, std::sqrt(ox * ox + oz * oz));
        const float straight = (dx * ox + dz * oz) / ol;
        if (straight < -0.3f) continue;   // (no hairpin back down a fork)
        const float sc = straight + (t.road == s.road ? 0.25f : 0.0f) + (int(t.road) == aiMainRoad_ ? 0.15f : 0.0f);
        if (sc > best) best = sc, *e2 = o, *fwd2 = f2;
    }
}

// -- SPAWNING, AND GOING ---------------------------------------------------------
bool ForestApp::aiVehSpawn(int k) {
    AiVeh &v = aiVeh_[k];
    const int kind = aiSlotKind(k);
    const char *name = kind == kAiBoat ? "sailboat" : kind == kAiCar ? "car" : "stearman";
    CarSpec sp;
    if (!readVehicle(asset(std::string("game/assets/vehicles/") + name + ".vehicle"), &sp)) return false;
    sp.name = name;
    const Vec3 me = player_.pos;
    Vec3 at(0.0f, 0.0f, 0.0f);
    float yaw = 0.0f;
    Car c;
    c.world = c.placed = c.tried = true;
    c.ai = true;
    if (kind == kAiBoat) {
        // SPREAD EVENLY OVER THE LAKE (user 2026-11-18: "the 3 boats you have in the lake... spread them out evenly in the
        // lake"): the lake's open water, once -- an 80 m lattice within 3.5 km of the map's home, deep (6 m) with room (3.5 m
        // 10 m every way), kept to the one body of water joined to the point nearest home (Diablo Lake, not Gorge or Ross)
        // -- and of it the spot FARTHEST from the boats already out (the first, the one nearest the lake's middle): three
        // boats, the middle and the two ends. The old search (nearest to you) is the fallback
        bool found = false;
        if (aiLakeSpots_.empty() && !aiLakeTried_) {
            aiLakeTried_ = true;
            const Vec3 home(float(place().homeX - clip_.originX), 0.0f, float(place().homeZ - clip_.originZ));
            constexpr float kStep = 80.0f, kReach = 3500.0f;
            const int nG = int(2.0f * kReach / kStep) + 1;
            std::vector<int> id(size_t(nG) * size_t(nG), -1);
            std::vector<Vec3> pts;
            for (int gz = 0; gz < nG; ++gz)
                for (int gx = 0; gx < nG; ++gx) {
                    const Vec3 p = home + Vec3(-kReach + kStep * float(gx), 0.0f, -kReach + kStep * float(gz));
                    // (WET, not "6 m deep": past the near window -- ClipGround::kNearHalfM, 384 m -- every lake reads a
                    //  nominal kFarLakeVox, 2.0 m, so the deep test kept only the 8 spots round you)
                    if (aiDepth(p.x, p.z) < 1.9f) continue;
                    bool room = true;
                    for (int q = 0; q < 4 && room; ++q)
                        if (aiDepth(p.x + (q == 0 ? 10.0f : q == 1 ? -10.0f : 0.0f), p.z + (q == 2 ? 10.0f : q == 3 ? -10.0f : 0.0f)) < 1.9f)
                            room = false;
                    if (!room) continue;
                    id[size_t(gz) * size_t(nG) + size_t(gx)] = int(pts.size());
                    pts.push_back(p);
                }
            if (!pts.empty()) {
                // (the body of water joined to the point nearest home: neighbours on the lattice with water between)
                int seed = 0;
                float bd = 1e30f;
                for (size_t q = 0; q < pts.size(); ++q) {
                    const Vec3 d = pts[q] - home;
                    if (d.x * d.x + d.z * d.z < bd) bd = d.x * d.x + d.z * d.z, seed = int(q);
                }
                std::vector<uint8_t> in(pts.size(), 0);
                std::vector<int> stack{seed};
                in[size_t(seed)] = 1;
                while (!stack.empty()) {
                    const int q = stack.back();
                    stack.pop_back();
                    const int gx = int(std::lround((pts[size_t(q)].x - home.x + kReach) / kStep));
                    const int gz = int(std::lround((pts[size_t(q)].z - home.z + kReach) / kStep));
                    for (int dz = -1; dz <= 1; ++dz)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = gx + dx, nz = gz + dz;
                            if ((!dx && !dz) || nx < 0 || nz < 0 || nx >= nG || nz >= nG) continue;
                            const int o = id[size_t(nz) * size_t(nG) + size_t(nx)];
                            if (o < 0 || in[size_t(o)]) continue;
                            const Vec3 m = (pts[size_t(q)] + pts[size_t(o)]) * 0.5f;
                            if (aiDepth(m.x, m.z) < 1.9f) continue;
                            in[size_t(o)] = 1;
                            stack.push_back(o);
                        }
                }
                for (size_t q = 0; q < pts.size(); ++q)
                    if (in[q]) aiLakeSpots_.push_back(Vec3(float(double(pts[q].x) + clip_.originX), 0.0f, float(double(pts[q].z) + clip_.originZ)));
            }
            std::printf("v2: ai -- the lake for the sailboats: %zu open spots (80 m apart)\n", aiLakeSpots_.size());
            std::fflush(stdout);
        }
        if (!aiLakeSpots_.empty()) {
            std::vector<Vec3> others;
            for (int j = 0; j < kAiVehMax; ++j)
                if (j != k && aiVeh_[j].on && aiSlotKind(j) == kAiBoat) others.push_back(aiVeh_[j].car.pos);
            if (car_.placed && car_.world && carSpec_.boat()) others.push_back(car_.pos);
            Vec3 mid(0.0f, 0.0f, 0.0f);
            for (const Vec3 &w : aiLakeSpots_) mid = mid + w;
            mid = mid * (1.0f / float(aiLakeSpots_.size()));
            float best = -1e30f;
            for (const Vec3 &w : aiLakeSpots_) {
                const Vec3 p(float(double(w.x) - clip_.originX), 0.0f, float(double(w.z) - clip_.originZ));
                float sc;
                if (others.empty()) {
                    const Vec3 d = w - mid;
                    sc = -(d.x * d.x + d.z * d.z);
                } else {
                    sc = 1e30f;
                    for (const Vec3 &o : others) {
                        const Vec3 d = o - p;
                        sc = std::min(sc, d.x * d.x + d.z * d.z);
                    }
                }
                if (sc > best) best = sc, at = p;
            }
            float bestFree = -1.0f;
            for (int q = 0; q < 8; ++q) {
                const float h = 0.785398f * float(q);
                const float fr = aiBoatFree(at, h, 200.0f, 10.0f, 3.0f);
                if (fr > bestFree) bestFree = fr, yaw = h;
            }
            found = true;
        }
        for (float r = 60.0f; r <= 2000.0f && !found; r += 50.0f) {
            float bestFree = -1.0f;
            int good = 0;
            for (int i = 0; i < 24 && good < 4; ++i) {
                const float a = 6.2831853f * (float(i) + 0.5f) / 24.0f;
                const Vec3 p = me + Vec3(std::sin(a) * r, 0.0f, std::cos(a) * r);
                if (aiDepth(p.x, p.z) < 6.0f) continue;
                // (150 m from the other sailboats, and from yours)
                bool apart = true;
                for (int j = 0; j < kAiVehMax && apart; ++j) {
                    if (j == k || !aiVeh_[j].on || aiSlotKind(j) != kAiBoat) continue;
                    const Vec3 dq = aiVeh_[j].car.pos - p;
                    if (dq.x * dq.x + dq.z * dq.z < 150.0f * 150.0f) apart = false;
                }
                if (car_.placed && car_.world && carSpec_.boat()) {
                    const Vec3 dq = car_.pos - p;
                    if (dq.x * dq.x + dq.z * dq.z < 150.0f * 150.0f) apart = false;
                }
                if (!apart) continue;
                bool room = true;
                for (int q = 0; q < 8 && room; ++q) {
                    const float b = 0.785398f * float(q);
                    if (aiDepth(p.x + std::sin(b) * 10.0f, p.z + std::cos(b) * 10.0f) < 3.5f) room = false;
                }
                if (!room) continue;
                ++good;
                for (int q = 0; q < 8; ++q) {
                    const float h = 0.785398f * float(q);
                    const float fr = aiBoatFree(p, h, 200.0f, 10.0f, 3.0f);
                    if (fr > bestFree) bestFree = fr, at = p, yaw = h;
                }
            }
            found = bestFree >= 60.0f;
        }
        if (!found) return false;
        bool wet = false;
        at.y = surfaceAt(at.x, at.z, &wet);
        v.goalYaw = v.pickYaw = yaw;
        v.goalMs = simMs_ + 20000.0;
    } else if (kind == kAiCar) {
        // ON THE ROAD NEAREST YOU, 70 m off at least (not on top of you) -- the main road preferred -- in its right lane
        if (!aiRoadsBuilt_) buildAiRoads();
        float best = 1.0e9f;
        int be = -1;
        Vec3 bp;
        const double wx = double(me.x) + clip_.originX, wz = double(me.z) + clip_.originZ;
        for (size_t i = 0; i < clip_.roads.size(); ++i) {
            if (aiRoadEnds_[i][0] < 0) continue;
            const ClipGround::RoadSeg &s = clip_.roads[i];
            for (float t : {0.25f, 0.5f, 0.75f}) {
                const double px = s.x0 + (s.x1 - s.x0) * t, pz = s.z0 + (s.z1 - s.z0) * t;
                const float d = float(std::hypot(px - wx, pz - wz));
                if (d < 70.0f || d > 2500.0f) continue;
                const float sc = d + (int(s.road) == aiMainRoad_ ? 0.0f : 400.0f);
                if (sc >= best) continue;
                // (on the ground's own top there: not inside a tunnel, not on a bridge's deck)
                const float lx = float(px - clip_.originX), lz = float(pz - clip_.originZ);
                const float gy = carGroundY(lx, lz, clip_.topAt(lx, lz) + 3.0f, false);
                if (!std::isfinite(gy) || std::fabs(gy - clip_.topAt(lx, lz)) > 1.0f) continue;
                best = sc, be = int(i), bp = Vec3(lx, gy, lz);
            }
        }
        if (be < 0) return false;
        const ClipGround::RoadSeg &s = clip_.roads[size_t(be)];
        v.edge = be;
        v.fwd = (aiHash(uint32_t(simMs_), 0xCA7u) & 1u) != 0u;
        aiRoadNext(v.edge, v.fwd, &v.nextEdge, &v.nextFwd);
        const float dx = v.fwd ? s.x1 - s.x0 : s.x0 - s.x1, dz = v.fwd ? s.z1 - s.z0 : s.z0 - s.z1;
        yaw = std::atan2(dx, dz);
        const float lane = std::min(0.5f * s.half, 1.9f);
        at = bp + Vec3(-std::cos(yaw), 0.0f, std::sin(yaw)) * lane;   // (its right: -cos, sin -- vehicleBasis's right)
        at.y = carGroundY(at.x, at.z, at.y + 3.0f, false);
        if (!std::isfinite(at.y)) return false;
        c.velYaw = yaw, c.velYawOk = true;
    } else {
        // ON ITS CIRCUIT, a kilometre or so round from you, over the ground there by 220 m, at its cruise
        const Vec3 home(float(place().homeX - clip_.originX), 0.0f, float(place().homeZ - clip_.originZ));
        const Vec3 rel = me - home;
        const float th = std::atan2(rel.x, rel.z) + 1.0f;
        constexpr float kR = 1500.0f;
        at = home + Vec3(std::sin(th) * kR, 0.0f, std::cos(th) * kR);
        v.orbitDir = 1.0f;
        yaw = th + 1.5707963f * v.orbitDir;
        float hi = -1.0e9f;
        for (int q = 0; q < 12; ++q) {
            const float b = 0.5236f * float(q);
            for (float d : {0.0f, 200.0f, 400.0f}) hi = std::max(hi, aiGroundAt(at.x + std::sin(b) * d, at.z + std::cos(b) * d));
        }
        if (hi < -1.0e8f) return false;
        at.y = hi + 180.0f;
        v.tgtAlt = at.y;
        c.air = true;
        c.speed = sp.cruise;
        c.throttle = 0.8f;
        c.aiGas = 0.8f;
        c.aiLook = Vec3(std::sin(yaw), 0.0f, std::cos(yaw));
        v.pickYaw = v.goalYaw = yaw;
    }
    c.pos = at;
    c.yaw = yaw;
    // ITS MODELS (the cache: the same as yours, if yours is the same vehicle) -- loaded in its own place
    v.on = false;
    v.spec = sp;
    v.slot0 = kAiVehSlot0 + 5 * k;
    swapAiVeh(v);
    const bool ok = loadVehicleModels();
    car_ = c;
    boatTrail_.clear();
    swapAiVeh(v);
    if (!ok) {
        v.car = Car{};
        return false;
    }
    v.on = true;
    v.thinkT = 0.0f, v.steerF = 0.0f, v.stuckT = v.backT = 0.0f, v.stucks = 0;
    std::printf("v2: ai -- the %s is out at (%.0f, %.0f, %.0f), heading %.0f deg\n", name, double(at.x + clip_.originX),
                double(at.y), double(at.z + clip_.originZ), double(yaw * kRadToDeg));
    std::fflush(stdout);
    return true;
}

void ForestApp::aiVehGone(int k, double backS) {
    AiVeh &v = aiVeh_[k];
    if (v.on) {
        v.slot0 = kAiVehSlot0 + 5 * k;
        swapAiVeh(v);
        carHide();   // (its slots off, its physics box out)
        car_ = Car{};
        boatTrail_.clear();
        swapAiVeh(v);
    }
    v.on = false;
    v.backMs = simMs_ + backS * 1000.0;
    if (aiSnd_[k].active()) aiSnd_[k].stop();
    aiSndOpen_[k] = false;
}

bool ForestApp::aiTakeOver(const CarSpec &sp, Vec3 *at, float *yaw, float *speed, bool *air) {
    int kind = aiKindOf(sp);
    if (kind < 0 && sp.plane() && aiVeh_[kAiPlane].on && aiVeh_[kAiPlane].spec.name == sp.name) kind = kAiPlane;   // (the jet you left)
    if (kind < 0) return false;
    // (of its kind, the nearest to you -- one of the three sailboats)
    int k = -1;
    float best = 1.0e30f;
    for (int j = 0; j < kAiVehMax; ++j) {
        if (aiSlotKind(j) != kind || !aiVeh_[j].on || !aiVeh_[j].car.placed) continue;
        const Vec3 d = aiVeh_[j].car.pos - player_.pos;
        const float dd = d.x * d.x + d.y * d.y + d.z * d.z;
        if (dd < best) best = dd, k = j;
    }
    if (k < 0) return false;
    const Car &a = aiVeh_[k].car;
    *at = a.pos, *yaw = a.yaw, *speed = a.speed, *air = a.air;
    aiVehGone(k, 20.0);
    aiVeh_[k].waits = true;
    return true;
}

// THE ONE YOU GOT OUT OF, THE AI'S NOW (user 2026-11-18: "when I get out of the car.... let the ai take over... let this
// apply to all vehicles"): your vehicle -- car, boat, plane, the jet too -- handed whole to the AI slot of its kind as it
// is, going as it went (a plane you jump out of flies on); whatever the AI had there is gone. Right click it, or /boat
// /car /plane (/jet for the jet), and it is yours again
void ForestApp::aiAdopt() {
    if (!car_.placed || !car_.world || !aiVehiclesHere()) return;
    const int kind = carSpec_.boat() ? kAiBoat : carSpec_.plane() ? kAiPlane : kAiCar;
    int k = -1;
    for (int j = 0; j < kAiVehMax && k < 0; ++j)
        if (aiSlotKind(j) == kind && aiVeh_[j].waits) k = j;
    for (int j = 0; j < kAiVehMax && k < 0; ++j)
        if (aiSlotKind(j) == kind && !aiVeh_[j].on) k = j;
    if (k < 0) {
        float best = 1.0e30f;
        for (int j = 0; j < kAiVehMax; ++j) {
            if (aiSlotKind(j) != kind) continue;
            const Vec3 d = aiVeh_[j].car.pos - player_.pos;
            const float dd = d.x * d.x + d.y * d.y + d.z * d.z;
            if (dd < best) best = dd, k = j;
        }
    }
    if (aiVeh_[k].on) aiVehGone(k, 0.0);
    carHide();   // (off your slots, its solid out -- the AI's own slots from the next frame)
    AiVeh &v = aiVeh_[k];
    v = AiVeh{};
    v.car = car_;
    v.car.ai = true, v.car.on = false, v.car.shown = false;
    v.car.w = v.car.s = v.car.a = v.car.d = v.car.q = v.car.e = false;
    v.car.fire = v.car.missileKey = v.car.boostKey = false;
    v.car.aiSteer = v.car.steer, v.car.aiGas = std::max(v.car.throttle, 0.8f);
    v.car.aiLook = Vec3(std::sin(v.car.yaw), 0.0f, std::cos(v.car.yaw));
    v.spec = carSpec_;
    v.body = carBodyModel_, v.bsx = carBodySx_, v.bsy = carBodySy_, v.bsz = carBodySz_;
    v.wheel = carWheelModel_, v.wsx = carWheelSx_, v.wsy = carWheelSy_, v.wsz = carWheelSz_;
    v.rear = carRearWheelModel_, v.rsx = carRearWheelSx_, v.rsy = carRearWheelSy_, v.rsz = carRearWheelSz_;
    v.prop = carPropModel_, v.psx = carPropSx_, v.psy = carPropSy_, v.psz = carPropSz_;
    for (int q = 0; q < 2; ++q) {
        v.sail[q] = carSailModel_[q], v.sailA[q] = sailAngle_[q], v.sailV[q] = sailVel_[q];
        for (int r = 0; r < 3; ++r) v.sd[q][r] = carSailDims_[q][r];
    }
    v.bob = boatBobT_;
    v.trail.swap(boatTrail_);
    v.phys = -1;
    v.slot0 = kAiVehSlot0 + 5 * k;
    v.goalYaw = v.pickYaw = v.car.yaw;
    v.goalMs = simMs_ + 15000.0;
    v.tgtAlt = v.car.pos.y;
    v.steerF = v.spec.plane() ? 0.0f : std::clamp(v.car.steer / std::max(0.05f, v.spec.steerMax), -1.0f, 1.0f);
    v.edge = -1;
    v.on = true;
    if (aiSnd_[k].active()) aiSnd_[k].stop();
    aiSndOpen_[k] = false;
    std::printf("v2: ai -- the %s you left is the AI's now, at %.0f km/h\n", v.spec.name.c_str(), double(std::fabs(v.car.speed) * 3.6f));
    std::fflush(stdout);
    car_ = Car{};
    boatTrail_.clear();
}

// -- THE SAILBOAT'S MIND -----------------------------------------------------------
void ForestApp::aiBoatBrain(AiVeh &v, float dt) {
    Car &c = car_;
    const Vec3 p = c.pos;
    // THE OTHER BOATS (three sail the lake now, and yours): where each is -- each a hull to keep 10 m off, in the way of
    // any heading that runs at it within 45 m. (v is this one's slot, holding YOUR vehicle while this one is swapped in)
    Vec3 others[kAiVehMax + 1];
    int nOthers = 0;
    for (int j = 0; j < kAiVehMax; ++j)
        if (&aiVeh_[j] != &v && aiVeh_[j].on && aiSlotKind(j) == kAiBoat) others[nOthers++] = aiVeh_[j].car.pos;
    if (v.car.placed && v.car.world && v.spec.boat()) others[nOthers++] = v.car.pos;
    const auto boatsIn = [&](float h, float fr) {
        const Vec3 f(std::sin(h), 0.0f, std::cos(h));
        for (int j = 0; j < nOthers; ++j) {
            const Vec3 d = others[j] - p;
            const float along = d.x * f.x + d.z * f.z, across = std::fabs(d.x * f.z - d.z * f.x);
            if (along > 0.0f && along < 45.0f && across < 10.0f) fr = std::min(fr, std::max(0.0f, along - 12.0f));
        }
        return fr;
    };
    if ((v.thinkT -= dt) <= 0.0f) {
        v.thinkT = 0.25f;
        // AN AIM, now and then: of twelve ways, the longest open reach (out to 300 m) with a hash's say in it -- the length of
        // the lake, not the next cove; re-rolled every 25-45 s, or at once when the way it holds closes in
        // (1.8 m, not 3: past the near window every lake is a nominal 2.0 m -- see the lake lattice in aiVehSpawn)
        if (simMs_ >= v.goalMs || aiBoatFree(p, v.goalYaw, 120.0f, 10.0f, 1.8f) < 50.0f) {
            const uint32_t h0 = aiHash(uint32_t(simMs_), 0xB0A7u);
            float best = -1.0e9f;
            for (int q = 0; q < 12; ++q) {
                const float h = 0.5235988f * float(q);
                // (...and away from the other boats, so they keep spread over the lake -- user 2026-11-18: "spread them out
                //  evenly in the lake": how far the nearest of them is from where this aim leads, 200 m on)
                float apart = 800.0f;
                const Vec3 tgt = p + Vec3(std::sin(h), 0.0f, std::cos(h)) * 200.0f;
                for (int j = 0; j < nOthers; ++j) {
                    const Vec3 d = others[j] - tgt;
                    apart = std::min(apart, std::sqrt(d.x * d.x + d.z * d.z));
                }
                const float sc = aiBoatFree(p, h, 300.0f, 15.0f, 1.8f) + 120.0f * aiUnit(aiHash(h0, uint32_t(q))) -
                                 60.0f * std::fabs(aiWrap(h - c.yaw)) / 3.14159f + 0.3f * apart;
                if (sc > best) best = sc, v.goalYaw = h;
            }
            v.goalMs = simMs_ + 25000.0 + 20000.0 * double(aiUnit(h0));
        }
        // THE WAY TO STEER: of the ways within 90 degrees of the bow, open water ahead (to 90 m) nearest the aim -- and not
        // a wild swing for a little more room
        float best = -1.0e9f;
        for (int q = -6; q <= 6; ++q) {
            const float h = c.yaw + 0.2617994f * float(q);
            const float fr = boatsIn(h, aiBoatFree(p, h, 90.0f, 5.0f, 1.8f));
            float sc = fr / 90.0f - 0.6f * std::fabs(aiWrap(h - v.goalYaw)) / 3.14159f - 0.12f * float(std::abs(q)) / 6.0f;
            if (fr < 25.0f) sc -= 2.0f;
            if (sc > best) best = sc, v.pickYaw = h;
            if (q == 0) v.ahead = fr;
        }
    }
    // the rudder eased toward the way picked
    const float err = aiWrap(v.pickYaw - c.yaw);
    const float want = std::clamp(err * 2.2f, -1.0f, 1.0f);
    v.steerF += (want - v.steerF) * std::min(1.0f, 2.5f * dt);
    c.aiSteer = v.steerF;
    // ITS PACE: a sail's easy 5 m/s in open water, slower where it closes in or in a hard turn; and slow for YOU ahead of it
    float tgt = v.ahead > 50.0f ? 5.0f : v.ahead > 25.0f ? 3.2f : 1.8f;
    if (std::fabs(err) > 0.8f) tgt = std::min(tgt, 2.5f);
    {
        const Vec3 f(std::sin(c.yaw), 0.0f, std::cos(c.yaw));
        const Vec3 d = player_.pos - p;
        const float along = d.x * f.x + d.z * f.z, across = std::fabs(d.x * f.z - d.z * f.x);
        if (along > 0.0f && along < 30.0f && across < 8.0f && std::fabs(d.y) < 6.0f) tgt = std::min(tgt, 0.8f);
    }
    // AGROUND (it stopped with no water ahead): astern a few seconds, the rudder the other way
    if (v.backT > 0.0f) {
        v.backT -= dt;
        c.w = false, c.s = true;
        c.aiSteer = -v.steerF;
        return;
    }
    if (std::fabs(c.speed) < 0.4f && v.ahead < 10.0f) {
        if ((v.stuckT += dt) > 2.0f) v.stuckT = 0.0f, v.backT = 3.0f, ++v.stucks;
    } else {
        v.stuckT = 0.0f;
    }
    c.w = c.speed < tgt - 0.2f;
    c.s = c.speed > tgt + 1.5f;
}

// -- THE CAR'S MIND ----------------------------------------------------------------
void ForestApp::aiCarBrain(AiVeh &v, float dt) {
    Car &c = car_;
    const CarSpec &sp = carSpec_;
    if (!aiRoadsBuilt_) buildAiRoads();
    const double ox = clip_.originX, oz = clip_.originZ;
    const float wx = float(double(c.pos.x) + ox), wz = float(double(c.pos.z) + oz);
    auto segA = [&](int e, bool f) {
        const ClipGround::RoadSeg &s = clip_.roads[size_t(e)];
        return f ? Vec3(s.x0, 0.0f, s.z0) : Vec3(s.x1, 0.0f, s.z1);
    };
    auto segB = [&](int e, bool f) { return segA(e, !f); };
    // OFF ITS ROAD (knocked, or the road it had is gone): the nearest one again, the way it faces
    auto reacquire = [&]() {
        float best = 1.0e9f;
        for (size_t i = 0; i < clip_.roads.size(); ++i) {
            if (aiRoadEnds_[i][0] < 0) continue;
            const ClipGround::RoadSeg &s = clip_.roads[i];
            const float ex = s.x1 - s.x0, ez = s.z1 - s.z0, el2 = std::max(1e-3f, ex * ex + ez * ez);
            const float t = std::clamp(((wx - s.x0) * ex + (wz - s.z0) * ez) / el2, 0.0f, 1.0f);
            const float d = std::hypot(s.x0 + ex * t - wx, s.z0 + ez * t - wz);
            if (d < best) {
                best = d, v.edge = int(i);
                v.fwd = (ex * std::sin(c.yaw) + ez * std::cos(c.yaw)) >= 0.0f;
            }
        }
        if (v.edge >= 0) aiRoadNext(v.edge, v.fwd, &v.nextEdge, &v.nextFwd);
    };
    if (v.edge < 0 || size_t(v.edge) >= clip_.roads.size() || aiRoadEnds_[size_t(v.edge)][0] < 0) reacquire();
    if (v.edge < 0) {
        c.w = c.s = false;
        return;
    }
    // WHERE IT IS ON ITS SEGMENT -- past the end, on to the next
    float t = 0.0f;
    for (int guard = 0; guard < 4; ++guard) {
        const Vec3 A = segA(v.edge, v.fwd), B = segB(v.edge, v.fwd);
        const float ex = B.x - A.x, ez = B.z - A.z, el2 = std::max(1e-3f, ex * ex + ez * ez);
        t = ((wx - A.x) * ex + (wz - A.z) * ez) / el2;
        if (t < 1.0f) break;
        v.edge = v.nextEdge, v.fwd = v.nextFwd;
        aiRoadNext(v.edge, v.fwd, &v.nextEdge, &v.nextFwd);
    }
    {
        const Vec3 A = segA(v.edge, v.fwd), B = segB(v.edge, v.fwd);
        const float tc = std::clamp(t, 0.0f, 1.0f);
        if (std::hypot(A.x + (B.x - A.x) * tc - wx, A.z + (B.z - A.z) * tc - wz) > 25.0f) reacquire();
    }
    // A WALK DOWN THE ROAD from where it is: `along` metres on, in its own lane (the right of the way it goes); the
    // heading there; whether the walk turned round (a dead end's U-turn) on the way
    auto walk = [&](float along, Vec3 *pt, float *hd, bool *uturn) {
        int e = v.edge, ne = v.nextEdge;
        bool f = v.fwd, nf = v.nextFwd;
        Vec3 A = segA(e, f), B = segB(e, f);
        float ex = B.x - A.x, ez = B.z - A.z, el = std::max(1e-3f, std::sqrt(ex * ex + ez * ez));
        float s0 = std::clamp(t, 0.0f, 1.0f) * el;   // (metres along this segment)
        *uturn = false;
        for (int guard = 0; guard < 24; ++guard) {
            if (s0 + along <= el) break;
            along -= el - s0;
            s0 = 0.0f;
            const int pe = e;
            e = ne, f = nf;
            if (e == pe) *uturn = true;
            aiRoadNext(e, f, &ne, &nf);
            A = segA(e, f), B = segB(e, f);
            ex = B.x - A.x, ez = B.z - A.z, el = std::max(1e-3f, std::sqrt(ex * ex + ez * ez));
        }
        const float u = std::min(el, s0 + along) / el;
        const float h = std::atan2(ex, ez);
        const float lane = std::min(0.5f * clip_.roads[size_t(e)].half, 1.9f);
        *pt = Vec3(A.x + ex * u - std::cos(h) * lane - float(ox), 0.0f, A.z + ez * u + std::sin(h) * lane - float(oz));
        *hd = h;
    };
    const float v0 = std::fabs(c.speed);
    const float look = std::clamp(5.0f + 0.6f * v0, 7.0f, 24.0f);
    Vec3 tp;
    float th = 0.0f;
    bool ut = false;
    walk(look, &tp, &th, &ut);
    // ITS SPEED BY THE BENDS AHEAD: the sharpest turn of the road over the next ~70 m (each 10 m), at ~2.2 m/s2 across --
    // the grip a driver keeps in hand -- and a crawl for a U-turn coming
    float kmax = 0.0f, hPrev = 0.0f;
    bool uAhead = false;
    for (int q = 0; q <= 7; ++q) {
        Vec3 pq;
        float hq = 0.0f;
        bool uq = false;
        walk(10.0f * float(q), &pq, &hq, &uq);
        uAhead = uAhead || uq;
        if (q > 0) kmax = std::max(kmax, std::fabs(aiWrap(hq - hPrev)) / 10.0f);
        hPrev = hq;
    }
    constexpr float kTopMs = 17.0f, kAcrossMs2 = 2.2f;
    float tgt = std::min(kTopMs, std::sqrt(kAcrossMs2 / std::max(kmax, 1e-4f)));
    if (uAhead) tgt = std::min(tgt, 4.0f);
    // ...AND IT STOPS FOR YOU in its lane ahead (and for your vehicle there)
    {
        const Vec3 f(std::sin(c.yaw), 0.0f, std::cos(c.yaw));
        auto blocks = [&](const Vec3 &q, float r) {
            const Vec3 d = q - c.pos;
            const float along = d.x * f.x + d.z * f.z, across = std::fabs(d.x * f.z - d.z * f.x);
            return along > 0.0f && along < 8.0f + 1.6f * v0 + r && across < sp.halfWide + r + 0.6f && std::fabs(d.y) < 4.0f;
        };
        if (blocks(player_.pos, 0.4f)) tgt = 0.0f;
        if (v.car.placed && v.car.world && blocks(v.car.pos, 2.0f)) tgt = 0.0f;   // (v.car: yours, swapped out)
    }
    // THE WHEEL: pure pursuit of the point down the lane -- the arc through it, as the angle of a bicycle's front wheel,
    // undone for the lock the car takes off at speed (tickCarDrive's want), eased a little
    const Vec3 d = tp - c.pos;
    const float alpha = aiWrap(std::atan2(d.x, d.z) - c.yaw);
    const float ld = std::max(3.0f, std::sqrt(d.x * d.x + d.z * d.z));
    const float delta = std::atan(2.0f * sp.wheelbase * std::sin(alpha) / ld);
    const float want = std::clamp(delta * (1.0f + v0 / sp.steerFade) / std::max(0.05f, sp.steerMax), -1.0f, 1.0f);
    v.steerF += (want - v.steerF) * std::min(1.0f, 10.0f * dt);
    c.aiSteer = v.steerF;
    // STUCK (pushing and going nowhere): back out a couple of seconds, the wheel the other way; again and again, it is put
    // back on the road further on
    if (v.backT > 0.0f) {
        v.backT -= dt;
        c.w = false, c.s = true;
        c.aiSteer = -v.steerF;
        return;
    }
    if (c.w && v0 < 0.4f) {
        if ((v.stuckT += dt) > 2.5f) {
            v.stuckT = 0.0f, v.backT = 1.8f;
            if (++v.stucks >= 5) v.stucks = 0, v.edge = -1;   // (reacquire next time; tickAiVehicles respawns a hopeless one)
        }
    } else if (v0 > 2.0f) {
        v.stuckT = 0.0f;
    }
    // THE PEDALS to that speed: on under it, the brake well over it, coasting between
    c.w = c.speed < tgt - 0.6f;
    c.s = c.speed > 0.3f && c.speed > tgt + 1.5f;
    c.boostKey = false, c.q = c.e = false;
}

// -- THE PLANE'S MIND --------------------------------------------------------------
void ForestApp::aiPlaneBrain(AiVeh &v, float dt) {
    Car &c = car_;
    const CarSpec &sp = carSpec_;
    if ((v.thinkT -= dt) <= 0.0f) {
        v.thinkT = 0.4f;
        // THE CIRCUIT: round the map's home (the overlook over the lake), ~1.5 km out, drawn back toward it when wide --
        // then of seven ways about that, the one with the lowest ground over the next 1.6 km (a way round a ridge, not over
        // it), a degree's turn costing 2.5 m of height
        const Vec3 home(float(place().homeX - clip_.originX), 0.0f, float(place().homeZ - clip_.originZ));
        const Vec3 rel = c.pos - home;
        const float r = std::sqrt(rel.x * rel.x + rel.z * rel.z);
        const float th = std::atan2(rel.x, rel.z);
        constexpr float kR = 1500.0f;
        const float want = th + 1.5707963f * v.orbitDir + v.orbitDir * std::clamp(1.4f * (r - kR) / kR, -1.0f, 1.0f);
        float best = 1.0e9f, bestG = 0.0f;
        for (int q = -3; q <= 3; ++q) {
            const float h = want + 0.3490659f * float(q);   // (20 degrees apart)
            const float g = aiGroundAhead(c.pos, h, 1200.0f, 120.0f);
            const float sc = g + 2.5f * 20.0f * float(std::abs(q));
            if (sc < best) best = sc, v.pickYaw = h, bestG = g;
        }
        // ITS HEIGHT: 180 m over the highest ground it will meet that way (and never under 140 m over what is below it)
        const float below = aiGroundAt(c.pos.x, c.pos.z);
        v.tgtAlt = std::max(bestG + 180.0f, below + 140.0f);
        // (a wall close ahead on the way it points now: up, hard)
        v.ahead = aiGroundAhead(c.pos, c.yaw, 500.0f, 100.0f);
    }
    const float altErr = v.tgtAlt - c.pos.y;
    float wantP = std::clamp(std::atan2(altErr, 500.0f), -0.15f, 0.26f);
    float gas = altErr > 40.0f ? 1.0f : 0.8f;
    if (v.ahead > c.pos.y - 80.0f) wantP = 0.35f, gas = 1.0f;
    if (c.speed < sp.stall * 1.35f) wantP = std::min(wantP, 0.02f), gas = 1.0f;   // (never the stall: the nose down for speed)
    // the heading eased round to the way picked (tickPlane turns it no faster than its wings let it)
    const float err = aiWrap(v.pickYaw - c.yaw);
    v.steerF += (std::clamp(err, -0.9f, 0.9f) - v.steerF) * std::min(1.0f, 1.5f * dt);
    const float h = c.yaw + v.steerF;
    c.aiLook = Vec3(std::sin(h) * std::cos(wantP), std::sin(wantP), std::cos(h) * std::cos(wantP));
    c.aiGas = gas;
    c.w = c.s = c.a = c.d = false;
    c.fire = c.missileKey = false;
}

// -- ITS ENGINE, HEARD FROM WHERE YOU ARE --------------------------------------------
void ForestApp::aiVehSound(int k, float dt) {
    vb::Ambience &a = aiSnd_[k];
    const AiVeh &v = aiVeh_[k];
    if (!v.on) {
        if (a.active()) a.update(dt, 0.0f);
        return;
    }
    if (v.spec.name == "sailboat") return;   // (a sail makes no engine's note)
    if (!aiSndOpen_[k]) {
        aiSndOpen_[k] = true;
        const std::string d = opt_.soundDir + "/vehicles/";
        const std::string &nm = v.spec.name;
        const char *f = !v.spec.plane() ? "car_high.wav" : nm == "f16" ? "fighter_high.wav" : nm == "a320" ? "jet.wav" : "prop_high.wav";
        a.open(audio_, d + f, 0.9f * opt_.sfx * (nm == "f16" ? 0.55f : 1.0f));
    }
    if (!a.active()) return;
    const Vec3 dd = v.car.pos - player_.pos;
    const float dist = std::sqrt(dd.x * dd.x + dd.y * dd.y + dd.z * dd.z);
    const float reach = !v.spec.plane() ? 220.0f : v.spec.name == "f16" ? 2500.0f : 1400.0f;
    const float closeF = std::clamp(1.0f - dist / reach, 0.0f, 1.0f);
    const float level = closeF * closeF * (!v.spec.plane() ? 0.8f : 0.7f);
    const float rate = !v.spec.plane() ? 0.62f + 0.55f * std::min(std::fabs(v.car.speed) / 20.0f, 1.0f) : 0.85f + 0.25f * v.car.throttle;
    a.setRate(std::clamp(rate, 0.5f, 2.0f));
    a.update(dt, level);
}

// -- EVERY FRAME (after yours: app_capture) -------------------------------------------
void ForestApp::tickAiVehicles(float dt) {
    // (OUT UNDER THE LOADING SCREEN: the world resident is enough to put them there -- their models' load and the search for
    //  a spot, ~0.1-0.3 s each, hidden by the screen rather than a hitch the moment you can play -- and held still till it
    //  goes, as --spawn-plane's plane is)
    const bool here = aiVehiclesHere() && (bootShown_ || bootReadyT_ >= 0.0);
    dt = bootShown_ ? std::clamp(dt, 0.0f, 0.05f) : 0.0f;
    bool spawned = false;   // (one comes out a frame, at most -- each one's search is its own frame's)
    // (the water draws one wake: yours when you have a boat, else the AI sailboat's nearest you)
    int wakeK = -1;
    {
        float best = 1.0e30f;
        for (int j = 0; j < kAiVehMax; ++j) {
            if (aiSlotKind(j) != kAiBoat || !aiVeh_[j].on) continue;
            const Vec3 d = aiVeh_[j].car.pos - player_.pos;
            const float dd = d.x * d.x + d.z * d.z;
            if (dd < best) best = dd, wakeK = j;
        }
    }
    // (V2_AI_SAIL_AT without V2_AI_VEHICLES=1: the held sailboat, slot 0, and nothing else -- see aiVehiclesHere)
    static const bool kSailOnly = std::getenv("V2_AI_SAIL_AT") && !(std::getenv("V2_AI_VEHICLES") && std::atoi(std::getenv("V2_AI_VEHICLES")) == 1);
    for (int k = 0; k < kAiVehMax; ++k) {
        if (kSailOnly && k != 0) continue;
        const int kind = aiSlotKind(k);
        AiVeh &v = aiVeh_[k];
        if (!here) {
            if (v.on) aiVehGone(k, 5.0);
            aiVehSound(k, dt);
            continue;
        }
        // YOURS OF THE SAME KIND OUT (in it, or left within 300 m): the AI's waits
        const Vec3 yd = car_.pos - player_.pos;
        // (only the one you TOOK waits while yours is out -- a /car of your own leaves theirs driving)
        const bool mine = car_.placed && car_.world && aiKindOf(carSpec_) == kind &&
                          (car_.on || yd.x * yd.x + yd.z * yd.z < 300.0f * 300.0f) && v.waits;
        if (!mine && !v.on) v.waits = false;
        if (!v.on) {
            if (!mine && !spawned && simMs_ >= v.backMs) {
                spawned = true;
                if (!aiVehSpawn(k)) v.backMs = simMs_ + 15000.0;
            }
            aiVehSound(k, dt);
            if (!v.on) continue;
        } else if (mine) {
            aiVehGone(k, 20.0);
            continue;
        }
        const bool yourBoat = car_.placed && car_.world && carSpec_.boat();
        // (you on its deck: carried by its move and turn this frame -- vehicleDeckSolids)
        const bool riding = kind == kAiBoat && onBoatDeck(v.car, v.spec);
        const Vec3 rideFrom = v.car.pos;
        const float rideYaw = v.car.yaw;
        v.slot0 = kAiVehSlot0 + 5 * k;
        swapAiVeh(v);
        car_.ai = true, car_.on = false;
        const auto tA = std::chrono::steady_clock::now();
        double tB = 0.0;
        if (kind == kAiBoat) {
            aiBoatBrain(v, dt);
            tB = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tA).count();
            // V2_AI_SAIL_AT="wx wz yawDeg" (a TRAILER knob, 2026-11-28 -- user: "put a sail boat in the water about midway ...
            // facing horizontal to the player so the player can see the good side of it"): the first AI sailboat held at
            // that WORLD spot and heading (forward = (sin yaw, 0, cos yaw)), stopped -- its bob and sails as ever
            static float sailAt[3] = {0.0f, 0.0f, 0.0f};
            static const bool kSailAt = [] {
                const char *e = std::getenv("V2_AI_SAIL_AT");
                return e && std::sscanf(e, "%f %f %f", &sailAt[0], &sailAt[1], &sailAt[2]) == 3;
            }();
            const bool held = kSailAt && k == 0;
            auto pin = [&] {
                car_.pos.x = float(double(sailAt[0]) - clip_.originX), car_.pos.z = float(double(sailAt[1]) - clip_.originZ);
                car_.yaw = sailAt[2] * 0.017453293f, car_.speed = 0.0f;
            };
            if (held) pin();
            tickBoat(dt);
            if (held) pin(), v.stuckT = 0.0f, v.stucks = 0, v.backT = 0.0f;   // (held is not stuck -- never sent away)
            if (!yourBoat && k == wakeK) publishWake();   // (the water's one wake: yours when you have a boat, else the AI's)
        } else if (kind == kAiCar) {
            aiCarBrain(v, dt);
            tB = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tA).count();
            tickCarDrive(dt);
        } else {
            aiPlaneBrain(v, dt);
            tB = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tA).count();
            tickPlane(dt);
            if (car_.placed) vehicleRunsOverLife(dt);
        }
        const bool alive = car_.placed;
        if (riding && alive) {
            const float dy = car_.yaw - rideYaw;
            const Vec3 rel = player_.pos - rideFrom;
            const float cs = std::cos(dy), sn = std::sin(dy);
            // (turned about the boat's middle as it turned -- yaw + turns +z toward +x -- then moved with it)
            const Vec3 relT(rel.x * cs + rel.z * sn, rel.y, -rel.x * sn + rel.z * cs);
            const Vec3 shift = (car_.pos + relT) - player_.pos;
            player_.pos = player_.pos + Vec3(shift.x, car_.pos.y - rideFrom.y, shift.z);
            pos_ = pos_ + Vec3(shift.x, car_.pos.y - rideFrom.y, shift.z);
            yaw_ -= dy * kRadToDeg;
        }
        {   // (V2_AI_TRACE: a slow one says which and where -- its mind or its tick)
            static const bool kT = std::getenv("V2_AI_TRACE") != nullptr;
            const double tAll = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tA).count();
            if (kT && tAll > 8.0) std::printf("v2: ai slow %d: mind %.1f ms, tick %.1f ms\n", k, tB, tAll - tB);
        }
        // (far off and hopeless -- stuck five times over, or wandered 6 km away: put back near you)
        const Vec3 fd = car_.pos - player_.pos;
        const bool lost = alive && (fd.x * fd.x + fd.z * fd.z > 6000.0f * 6000.0f || (kind != kAiPlane && v.stucks >= 5));
        swapAiVeh(v);
        if (!alive) {   // (the plane crashed -- planeCrash took its body down already)
            v.on = false;
            v.car = Car{};
            v.backMs = simMs_ + 30000.0;
            std::printf("v2: ai -- the %s is down; another in 30 s\n", v.spec.name.c_str());
            std::fflush(stdout);
        } else if (lost) {
            aiVehGone(k, 2.0);
        }
        aiVehSound(k, dt);
    }
    // (V2_AI_TRACE=1: each one, every 2 s -- the headless check that they go where they should)
    static const bool trace = std::getenv("V2_AI_TRACE") != nullptr;
    static double atMs = 0.0;
    if (trace && simMs_ >= atMs) {
        atMs = simMs_ + 2000.0;
        for (int k = 0; k < kAiVehMax; ++k) {
            const AiVeh &v = aiVeh_[k];
            if (!v.on) {
                std::printf("v2: ai trace %d off (back in %.0f s)\n", k, std::max(0.0, (v.backMs - simMs_) * 0.001));
                continue;
            }
            const Car &c = v.car;
            const float g = carGroundY(c.pos.x, c.pos.z, c.pos.y + 3.0f, true);
            std::printf("v2: ai trace %d %s at (%.1f, %.1f, %.1f) %.1f over, heading %.0f, %.1f m/s, steer %.2f, keys %d%d, "
                        "ahead %.0f, edge %d\n",
                        k, v.spec.name.c_str(), double(c.pos.x + clip_.originX), double(c.pos.y), double(c.pos.z + clip_.originZ),
                        std::isfinite(g) ? double(c.pos.y - g) : -1.0, double(c.yaw * kRadToDeg), double(c.speed),
                        double(c.aiSteer), int(c.w), int(c.s), double(v.ahead), v.edge);
        }
        std::fflush(stdout);
    }
}


// (see vehicleDeckSolids in app_car.inl -- user 2026-11-18: "the player should be able to stand on the boat")
void ForestApp::vehicleDeckSolids(std::vector<Solid> *out, float reachM) const {
    const auto addBoat = [&](const Car &c, const CarSpec &sp) {
        if (!c.placed || !c.world || !sp.boat()) return;
        const Vec3 d = c.pos - player_.pos;
        const float r = reachM + sp.halfLong;
        if (d.x * d.x + d.z * d.z > r * r) return;
        const Vec3 f(std::sin(c.yaw), 0.0f, std::cos(c.yaw));
        const float deck = c.pos.y + boatDeckM(sp);
        const int n = std::max(3, int(std::ceil(2.0f * sp.halfLong / 1.4f)));
        for (int q = 0; q < n; ++q) {
            const float u = -1.0f + 2.0f * (float(q) + 0.5f) / float(n);   // (-1 the stern .. +1 the bow)
            const float along = u * sp.halfLong * 0.92f;
            const float w = std::max(0.35f, sp.halfWide * (u > 0.0f ? std::sqrt(std::max(0.0f, 1.0f - 0.85f * u * u)) : 1.0f - 0.25f * u * u));
            Solid fl;
            fl.standable = true;
            fl.cx = c.pos.x + f.x * along, fl.cz = c.pos.z + f.z * along;
            fl.hx = fl.hz = w;
            fl.top = deck;
            fl.baseY = c.pos.y - sp.draft;
            out->push_back(fl);
            Solid wall = fl;   // (the hull's side: a wall up to just under the deck)
            wall.standable = false;
            wall.top = deck - 0.05f;
            out->push_back(wall);
        }
    };
    if (!car_.on) addBoat(car_, carSpec_);
    for (int k = 0; k < kAiVehMax; ++k)
        if (aiVeh_[k].on) addBoat(aiVeh_[k].car, aiVeh_[k].spec);
}

bool ForestApp::onAiBoatDeck() const {
    for (int k = 0; k < kAiVehMax; ++k)
        if (aiVeh_[k].on && onBoatDeck(aiVeh_[k].car, aiVeh_[k].spec)) return true;
    return false;
}

bool ForestApp::onBoatDeck(const Car &c, const CarSpec &sp) const {
    if (!c.placed || !sp.boat() || player_.fly || player_.dead) return false;
    const float deck = c.pos.y + boatDeckM(sp);
    if (std::fabs(player_.pos.y - deck) > 0.35f) return false;
    const Vec3 f(std::sin(c.yaw), 0.0f, std::cos(c.yaw));
    const Vec3 d = player_.pos - c.pos;
    const float along = d.x * f.x + d.z * f.z, across = d.x * f.z - d.z * f.x;
    return std::fabs(along) <= sp.halfLong * 0.95f && std::fabs(across) <= sp.halfWide + 0.2f;
}


// =====================================================================================================================
// THE CAR AS A RIGID BODY (user 2026-11-19: "improve the physics of the car.... it moves in the air terribly and interacts
// with other objects like trees poor. can you make it a rigid body like the meat chunks for example... subject to the
// same gravity") -- see carRb_ in app_car.inl
// =====================================================================================================================
namespace {
constexpr float kRbClearM = 0.42f;     // the body's box from this over the ground point up (the wheels hold it there) -- 0.30 until 2026-11-20 ("it hits walls when it shouldnt": its corners met the slopes)
constexpr float kRbComM = 0.28f;   // (0.36 until 2026-11-20 "do A")   // (0.45 until 2026-11-19 -- "not sticking to the pavement": lower, it tips less)       // its weight this far over the ground point (a car's is low: it corners, it rolls only when thrown)
constexpr float kRbDensity = 1100.0f;  // kg/m^3 of its box -- a car sinks, slowly, in a lake (Physics::airAndWater)
constexpr float kRbSusTop = 0.12f;     // a wheel's spring, from this over the hub down...
constexpr float kRbDroop = 0.10f;      // ...hanging this far under its rest when nothing is under it
constexpr float kRbRestComp = 0.10f;   // standing, each spring is this far in (its stiffness follows)
constexpr float kRbDampRatio = 0.85f;   // (0.55 until 2026-11-19: the springs bounced it off the asphalt over every bump)
constexpr float kRbLatGain = 0.80f;   // (0.55 until 2026-11-19: more of a slide taken out each step -- it grips)
// ...DOWNFORCE AND AN ANTI-ROLL BAR (2026-11-19, the same ask): the faster, the harder it is held down (kRbDownforce x v^2,
// ~0.6 g more at 30 m/s), and a bar across each axle that pushes the side lifting back down by how much more the other
// side's spring is in (kRbAntiRoll of a spring's own stiffness)
constexpr float kRbDownforce = 0.0065f, kRbAntiRoll = 0.6f;    // how much of a tyre's slip across it its grip takes out a step (to its friction)
Vec3 rbRot(const float *q, const Vec3 &v) {
    const Vec3 u(q[0], q[1], q[2]);
    const Vec3 t = cross(u, v) * 2.0f;
    return v + t * q[3] + cross(u, t);
}
void rbQuat(const Vec3 &right, const Vec3 &up, const Vec3 &into, float *q) {
    const float m00 = right.x, m10 = right.y, m20 = right.z, m01 = up.x, m11 = up.y, m21 = up.z, m02 = into.x, m12 = into.y,
                m22 = into.z;
    const float tr = m00 + m11 + m22;
    if (tr > 0.0f) {
        const float s = std::sqrt(tr + 1.0f) * 2.0f;
        q[3] = 0.25f * s, q[0] = (m21 - m12) / s, q[1] = (m02 - m20) / s, q[2] = (m10 - m01) / s;
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        q[3] = (m21 - m12) / s, q[0] = 0.25f * s, q[1] = (m01 + m10) / s, q[2] = (m02 + m20) / s;
    } else if (m11 > m22) {
        const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        q[3] = (m02 - m20) / s, q[0] = (m01 + m10) / s, q[1] = 0.25f * s, q[2] = (m12 + m21) / s;
    } else {
        const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
        q[3] = (m10 - m01) / s, q[0] = (m02 + m20) / s, q[1] = (m12 + m21) / s, q[2] = 0.25f * s;
    }
}
}   // namespace

bool ForestApp::carRbWanted() const {
    // THE ARCADE CAR IS THE CAR (user 2026-11-20: "the car phyics still stuck... can you do the arcade version"): the
    // rigid body -- and NVIDIA's Vehicle SDK on it -- only with V2_CAR_RIGID=1; otherwise the drive below (tickCarDrive's
    // own: the ground under its four wheels, its course after its nose, a glance off a trunk, air off a crest)
    static const bool kOff = [] { const char *e = std::getenv("V2_CAR_RIGID"); return !(e && *e == '1'); }();
    const Car &c = car_;
    return !kOff && c.placed && c.world && !c.ai && !world_.levelOn() && physics_.available() && physics_.active() &&
           !carSpec_.plane() && !carSpec_.boat();
}

void ForestApp::carRbStart() {
    Car &c = car_;
    const CarSpec &sp = carSpec_;
    carPhysSync(false, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));   // (the kinematic stand-in out)
    Vec3 r, u, in;
    vehicleBasis(c.yaw, c.pitch, c.roll, &r, &u, &in);
    const float top = sp.bodyUpVox * VOXEL_M + sp.halfTall;
    const float mid = 0.5f * (kRbClearM + top);
    const Vec3 half(sp.halfWide * 0.82f, std::max(0.2f, 0.5f * (top - kRbClearM)), sp.halfLong * 0.88f);   // (0.95 wide until 2026-11-20 "do A": leaning into a turn its edge dug in and tripped it over)   // (0.95 long until 2026-11-20: its nose and tail dug into every rise)
    const Vec3 centre = c.pos + u * mid;
    const Vec3 fwd = in * -1.0f;
    carRb_ = physics_.addBox(centre, half, fwd * c.speed, Vec3(0.0f, 0.0f, 0.0f), kRbDensity, /*kinematic=*/false);
    if (carRb_ < 0) return;
    float q[4];
    rbQuat(r, u, in, q);
    physics_.placeAt(carRb_, centre, q);
    physics_.setVelocity(carRb_, fwd * c.speed + Vec3(0.0f, c.air ? c.vy : 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f));
    // A CAR'S WEIGHT, NOT A SOLID BLOCK'S (user 2026-11-20, "do A"): the box at kRbDensity was ~10 t -- seven sports cars --
    // so it shoved trees like a truck and landed like a brick. ~180 kg a cubic metre of its box (the lambo ~1.5 t, a bus
    // more), and its shapes marked the car's (word2 5) so the player's coarse patch never holds it -- its own fine ground
    // does (carGroundField, below). The density tag stays: in a lake it still sinks
    {
        const float vol = 8.0f * half.x * half.y * half.z;
        physics_.setMass(carRb_, std::clamp(vol * 180.0f, 900.0f, 12000.0f));
        physics_.setBodyWord2(carRb_, 5u);
    }
    physics_.tuneVehicle(carRb_, Vec3(0.0f, kRbComM - mid, 0.0f), 4.0f);
    // NVIDIA'S VEHICLE SDK ON IT (carPx_, app_car.inl): the wheels where the hubs are, from its centre of mass; the engine,
    // the box and the brakes from the car's own numbers. Refused (or V2_CAR_PX=0): the hand-made wheels, as before
    {
        static const bool kPxOff = [] { const char *e = std::getenv("V2_CAR_PX"); return e && *e == '0'; }();
#if V2_HAS_PHYSX
        physx::PxRigidDynamic *body = physics_.rawBody(carRb_);
        if (!kPxOff && body && physics_.sdk()) {
            PxCarSpec ps;
            for (int i = 0; i < 4; ++i) {
                ps.hub[i][0] = sp.hub[i].across * VOXEL_M;
                ps.hub[i][1] = sp.hub[i].up * VOXEL_M - kRbComM;
                ps.hub[i][2] = sp.hub[i].along * VOXEL_M;
                ps.front[i] = sp.hub[i].front;
            }
            ps.wheelR = sp.wheelR;
            ps.accel = sp.accel, ps.top = sp.top, ps.reverseTop = sp.reverseTop, ps.reverseAccel = sp.reverseAccel;
            ps.brake = sp.brake;
            ps.mu = std::clamp(sp.grip / kGravity, 0.8f, 1.15f);   // (a sports tyre's; 1.5 tripped it over its own wheels -- 2026-11-20)
            ps.steerMax = sp.steerMax;
            ps.gravity = kGravity;
            const bool ok = carPx_.start(*physics_.sdk(), *body, ps);
            carPx_.wheelsTo(c.speed);
            std::printf("v2: car -- %s\n", ok ? "NVIDIA PhysX Vehicle SDK: engine, 5-speed automatic, 4WD, Ackermann, tyre model"
                                              : "the Vehicle SDK REFUSED its numbers -- the hand-made wheels instead");
        }
#else
        (void)kPxOff;
#endif
    }
    physics_.preStep = [this](float h) { carRbStep(h); };
    carRbHave_ = true;
    carRbPos_ = c.pos;
    carRbVWas_ = fwd * c.speed;
    carRbWinMs_ = -1.0e9;
    carRbWindow(true);
    std::printf("v2: car -- a rigid body (%.0f kg, %.1f x %.1f x %.1f m, its weight %.2f m up): one gravity, its wheels on springs\n",
                double(physics_.massOf(carRb_)), double(half.x * 2.0f), double(half.y * 2.0f), double(half.z * 2.0f), double(kRbComM));
    std::fflush(stdout);
}

void ForestApp::carRbRelease() {
    // ONLY A CAR THAT HAS ONE (user 2026-11-19: "I was driving and got randomly teleported to the sky ... no map beneath
    // me"): an AI's vehicle, swapped into car_ (swapAiVeh), is hidden through here too -- the sailboat every frame -- and
    // its rb is always -1, but this went on to clear YOUR carRbHave_ and your bridge barriers (neither is swapped). With
    // carRbHave_ off, carRbSync never moved your body back by a re-base: the car snapped 4 km out again, the re-base
    // fired again, every frame -- the origin ran off 600 km and the ground with it
    if (carRb_ < 0 && carRbWin_ < 0) return;
    carPx_.stop();   // (its constraints off the body first -- the Vehicle SDK's)
    physics_.clearCarGround();   // (and its own ground)
    gCarGndHave = false;
    if (carRb_ >= 0) physics_.releaseBody(carRb_), carRb_ = -1;
    if (carRbWin_ >= 0) physics_.removeStatic(carRbWin_, true), carRbWin_ = -1;
    if (carRbBridgeWin_ >= 0) physics_.removeStatic(carRbBridgeWin_, true), carRbBridgeWin_ = -1;
    carRbHave_ = false;
    carRbGround_ = false;
    carRbKickTo_ = 0.0f;
}

// WHAT IT CAN MEET (World::buildSolidWindow, as a felled tree's): the trunks, the boulders, the houses and the ground in a
// box round it -- ahead of it by its speed -- rebuilt when it nears the box's edge, the ground under it changes (a bite),
// or every few seconds
void ForestApp::carRbWindow(bool force) {
    if (carRb_ < 0) return;
    const CarSpec &sp = carSpec_;
    Vec3 com, v;
    if (!physics_.centreOfMass(carRb_, &com) || !physics_.velocityOf(carRb_, &v, nullptr)) return;
    // THE CAR'S OWN GROUND (user 2026-11-20, "do A" -- the car on the real ground): the TRUE surface (carGroundY: the voxels'
    // tops, the road, a bridge's deck) every kCarGndStepM over kCarGndN x kCarGndN round it -- set a little ahead of where it
    // is going -- as a height field its body lands, rolls and rests on (Physics::setCarGround). Before this it met only the
    // player's coarse patch, 10-20 cm under the voxels, and the "never under the ground" backstop: wrecks floated, hung and
    // spun. Rebuilt when it nears the field's edge, on a teleport or a bite (force), and every few seconds
    {
        static double lastMs = -1.0e9;
        const float half = 0.5f * float(kCarGndN - 1) * kCarGndStepM;
        const bool nearEdge = !gCarGndHave || std::fabs(com.x - gCarGndX) > half - 7.0f || std::fabs(com.z - gCarGndZ) > half - 7.0f;
        if (force || nearEdge || simMs_ - lastMs > 5000.0) {
            const auto t0 = std::chrono::steady_clock::now();
            const float lead = std::min(6.0f, 0.25f * std::sqrt(v.x * v.x + v.z * v.z));
            const float vh = std::sqrt(v.x * v.x + v.z * v.z);
            const float cx = com.x + (vh > 0.5f ? v.x / vh * lead : 0.0f), cz = com.z + (vh > 0.5f ? v.z / vh * lead : 0.0f);
            const float x0 = std::floor((cx - half) / kCarGndStepM) * kCarGndStepM, z0 = std::floor((cz - half) / kCarGndStepM) * kCarGndStepM;
            static std::vector<float> hy;
            hy.assign(size_t(kCarGndN) * size_t(kCarGndN), NAN);
            const float from = com.y + 25.0f;
            // (ROWS ON EVERY CORE, as World::groundPatch's: each sample its own column's answer, read-only -- 35 ms alone)
            auto rows = [&](int ja, int jb) {
                for (int j = ja; j < jb; ++j)
                    for (int i = 0; i < kCarGndN; ++i)
                        hy[size_t(i) + size_t(j) * size_t(kCarGndN)] =
                            carGroundY(x0 + float(i) * kCarGndStepM, z0 + float(j) * kCarGndStepM, from, false);
            };
            {
                constexpr int kTasks = 8;
                const int per = (kCarGndN + kTasks - 1) / kTasks;
                std::vector<std::future<void>> fs;
                for (int t = 1; t < kTasks; ++t)
                    fs.push_back(std::async(std::launch::async, rows, t * per, std::min(kCarGndN, (t + 1) * per)));
                rows(0, std::min(kCarGndN, per));
                for (auto &f : fs) f.get();
            }
            // (a hole in the answer -- off the map, a tunnel's mouth -- takes its neighbour's, or far below)
            for (float &y : hy)
                if (!std::isfinite(y)) y = com.y - 60.0f;
            gCarGndHave = physics_.setCarGround(hy.data(), kCarGndN, x0, z0, kCarGndStepM);
            gCarGndX = x0 + half, gCarGndZ = z0 + half;
            lastMs = simMs_;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            static const bool trace = [] { const char *e = std::getenv("V2_CAR_TRACE"); return e && *e == '1'; }();
            if (trace || ms > 8.0)
                std::printf("v2: car  ground %d x %d at %.1f m round it: %s, %.1f ms\n", kCarGndN, kCarGndN, double(kCarGndStepM),
                            gCarGndHave ? "set" : "FAILED", ms), std::fflush(stdout);
        }
    }
    const float reach = sp.halfLong + 1.5f;
    const bool inside = com.x - reach > carRbWinLo_.x && com.x + reach < carRbWinHi_.x && com.z - reach > carRbWinLo_.z &&
                        com.z + reach < carRbWinHi_.z && com.y - 4.0f > carRbWinLo_.y && com.y + 4.0f < carRbWinHi_.y;
    if (!force && inside && simMs_ - carRbWinMs_ < 4000.0) return;   // (an empty one counts: nothing there to meet)
    const Vec3 vh(v.x, 0.0f, v.z);
    const float sp2 = std::sqrt(vh.x * vh.x + vh.z * vh.z);
    const Vec3 aim = com + vh * std::min(0.5f, 10.0f / std::max(sp2, 1e-3f) * 0.5f);   // (up to 10 m ahead)
    const float hx = std::min(18.0f, sp.halfLong + 6.0f + 0.45f * sp2);
    const Vec3 lo(aim.x - hx, com.y - 8.0f, aim.z - hx), hi(aim.x + hx, com.y + 8.0f, aim.z + hx);   // (a hill falls 8 m across it)
    const auto t0 = std::chrono::steady_clock::now();
    Vec3 loOut = lo;
    // (NEVER THE GROUND -- its 0.4 m floor boxes stood up to a curb's height over the true ground on uneven slopes, and the
    //  body's 0.3 m clearance met them as a wall: the car stopped dead in an open field, measured headless 2026-11-19. Its
    //  wheels read the true ground (carGroundY), the solver's patch round you holds the body, the backstop the rest)
    const bool patch = true;
    const int id = world_.buildSolidWindow(physics_, lo, hi, /*skipTrees=*/false, /*reachGround=*/false, &loOut, false, 0, -1,
                                           /*skipGround=*/true);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (carRbWin_ >= 0) physics_.removeStatic(carRbWin_, true), carRbWin_ = -1;
    carRbWin_ = id;
    // THE BRIDGES' BARRIERS (user 2026-11-19: "the car went straight through the bridges wall. fix it"): a bridge is drawn
    // apart from the world's models, and the window above gathers trunks, stones and houses -- never a bridge -- so the
    // car's body met nothing at its walls. Along every bridge in the window, both barriers as a row of small boxes every
    // half metre (each 0.6 m: they overlap into a wall), standing 0.8 m over the deck's top where the barrier is: the
    // road's half width, the 0.5 m curb, then the 0.3 m barrier (app_bridge.cpp's kBridgeCurbM / kBridgeWallM)
    if (carRbBridgeWin_ >= 0) physics_.removeStatic(carRbBridgeWin_, true), carRbBridgeWin_ = -1;
    if (clip_.ok && !bridges_.empty()) {
        std::vector<VoxBox> wall;
        const double wx0 = double(lo.x) + clip_.originX, wx1 = double(hi.x) + clip_.originX;
        const double wz0 = double(lo.z) + clip_.originZ, wz1 = double(hi.z) + clip_.originZ;
        for (const Bridge &br : bridges_) {
            if (br.hKind != -1 || br.nx <= 0 || br.pts.size() < 2) continue;   // (a bridge, built -- not a house)
            if (double(br.i0 + br.nx) * VOXEL_M < wx0 || double(br.i0) * VOXEL_M > wx1 || double(br.j0 + br.nz) * VOXEL_M < wz0 ||
                double(br.j0) * VOXEL_M > wz1)
                continue;
            const double off = double(br.half) + 0.5 + 0.15;   // (the barrier's middle, out from the centreline)
            for (size_t k = 0; k + 1 < br.pts.size(); ++k) {
                const double ax = br.pts[k][0], az = br.pts[k][1], bx = br.pts[k + 1][0], bz = br.pts[k + 1][1];
                const double L = std::hypot(bx - ax, bz - az);
                if (L < 1e-3) continue;
                const double nx = -(bz - az) / L, nz = (bx - ax) / L;
                const int steps = std::max(1, int(std::ceil(L / 0.5)));
                for (int q = 0; q <= steps; ++q) {
                    const double t = double(q) / double(steps);
                    const double cx = ax + (bx - ax) * t, cz = az + (bz - az) * t;
                    const float deckTop = clip_.datumY + float(double(br.pts[k][2]) + (double(br.pts[k + 1][2]) - double(br.pts[k][2])) * t) + VOXEL_M;
                    for (const double side : {1.0, -1.0}) {
                        const double px = cx + nx * off * side, pz = cz + nz * off * side;
                        if (px < wx0 || px > wx1 || pz < wz0 || pz > wz1) continue;
                        VoxBox b;
                        b.cx = float(px - clip_.originX), b.cz = float(pz - clip_.originZ);
                        b.hx = b.hz = 0.3f;
                        b.cy = deckTop + 0.4f, b.hy = 0.45f;   // (0.85 m up from just under the deck's top)
                        wall.push_back(b);
                    }
                }
            }
        }
        if (!wall.empty()) carRbBridgeWin_ = physics_.addStaticBoxes(wall.data(), int(wall.size()), /*holdsTrees=*/false);
    }
    carRbWinLo_ = loOut, carRbWinHi_ = hi;
    carRbWinMs_ = simMs_;
    static const bool trace = [] { const char *e = std::getenv("V2_CAR_TRACE"); return e && *e == '1'; }();
    if (trace || ms > 8.0)
        std::printf("v2: car  window %.0f x %.0f m round it%s: %s, %.1f ms\n", double(2.0f * hx), double(2.0f * hx),
                    patch ? " (the patch its ground)" : " (its own ground)", id >= 0 ? "built" : "NONE", ms), std::fflush(stdout);
}

// THE WHEELS ON NVIDIA'S VEHICLE SDK, ONCE A SOLVER STEP (carPx_ -- user 2026-11-20 "switch the car to physX vehcile SDK"):
// the pedals as the old wheels read them -- W drives (and brakes while it rolls back), S brakes then reverses, nothing in
// it the hand brake holds it -- the boost as x3 the engine's pull and x1.6 its redline; then the SDK's whole step (engine,
// box, differential, springs, tyres) on the body. The flip, the downforce and the air as before
void ForestApp::carRbStepPx(float h) {
    const Car &c = car_;
    Vec3 p, v, w, com;
    float q[4];
    if (!physics_.poseOf(carRb_, &p, q) || !physics_.velocityOf(carRb_, &v, &w)) return;
    if (!physics_.centreOfMass(carRb_, &com)) com = p;
    const float m = physics_.massOf(carRb_);
    const Vec3 R = rbRot(q, Vec3(1.0f, 0.0f, 0.0f)), U = rbRot(q, Vec3(0.0f, 1.0f, 0.0f)), F = rbRot(q, Vec3(0.0f, 0.0f, -1.0f));
    const float vf = dot(v, F);
    PxCarIn in;
    in.steer = c.steer;
    in.torqueMul = carRbIn_.boost ? 3.0f : 1.0f;
    in.topMul = carRbIn_.boost ? 1.6f : 1.0f;
    in.dir = carPxOut_.gear == 0 ? -1 : 1;   // (let go, it stays in the gear it was in)
    const int dr = carRbIn_.drive;
    if (!carRbIn_.drv) {
        in.brake = 1.0f, in.handbrake = 1.0f;   // (parked: every brake on -- 0.3 let it creep down a 7% road for ever)
    } else if (dr > 0) {
        if (vf < -0.6f) in.brake = 1.0f;
        else in.throttle = 1.0f, in.dir = 1;
    } else if (dr < 0) {
        if (vf > 0.6f) in.brake = 1.0f;
        else in.throttle = -vf < carSpec_.reverseTop ? 1.0f : 0.0f, in.dir = -1;   // (reverse held to its top)
    }
    carPx_.step(h, in, [this](float x, float z, float y) { return carGroundY(x, z, y, false); }, &carPxOut_);
    carRbGround_ = carPxOut_.nOn > 0;
    for (int i = 0; i < 4; ++i) carRbComp_[i] = carPxOut_.jounce[i];
    // A DRIVER'S AID: ON ITS WHEELS IT DOES NOT ROCK OR ROLL (user 2026-11-20, "do A"): with two wheels or more down, its
    // spin about its long and cross axes is eased out (a quarter-second time constant) -- the turn, its yaw, untouched
    if (carPxOut_.nOn >= 1) {   // (one wheel will do: a car starting to roll is down to one)
        Vec3 av, aw;
        if (physics_.velocityOf(carRb_, &av, &aw)) {
            const float k = std::min(1.0f, 4.0f * h);
            aw = aw - F * (dot(aw, F) * k) - R * (dot(aw, R) * k);
            // ...AND IT DOES NOT LEAN PAST ~15 DEGREES: on its wheels and moving, a lean past kRollLim is turned back (about
            // its long axis, toward level) -- a hard turn slides it, it does not roll it
            constexpr float kRollLim = 0.26f;   // (sin 15 deg, of its right side's rise)
            if (std::fabs(R.y) > kRollLim && dot(av, av) > 4.0f) {
                const float want = 6.0f * (R.y - (R.y > 0.0f ? kRollLim : -kRollLim));   // (+: lowers its right side)
                aw = aw + F * ((want - dot(aw, F)) * std::min(1.0f, 8.0f * h));
            }
            physics_.setVelocity(carRb_, av, aw);
        }
    }
    // DOWNFORCE (as the old wheels': held harder the faster, on its wheels only)
    if (carRbGround_ && m > 0.0f) physics_.impulseAt(carRb_, U * (-kRbDownforce * dot(v, v) * m * h), com);
    // THE LAST GOOD PLACES (gCarGood): every 0.5 s on all four wheels, upright
    {
        static double lastMs = -1.0e9;
        if (carPxOut_.nOn == 4 && U.y > 0.9f && simMs_ - lastMs > 500.0) {
            gCarGood[gCarGoodAt] = {car_.pos, car_.yaw, simMs_};
            gCarGoodAt = (gCarGoodAt + 1) % 8, gCarGoodN = std::min(8, gCarGoodN + 1);
            lastMs = simMs_;
        }
    }
    // HUNG UP? (kHungS, above): no wheel on the ground, under 0.8 m/s, not in the water -- the clock runs; anything else
    // resets it
    {
        static float hungS = 0.0f;
        bool wet = false;
        const float sy = surfaceAt(p.x, p.z, &wet);
        const bool afloat = wet && sy > p.y - 1.0f;   // (a car in a lake sinks and lies there: not this)
        hungS = (!carRbGround_ && dot(v, v) < 4.0f && !afloat) ? hungS + h : 0.0f;   // (under 2 m/s: a wreck rocks)
        if (hungS > kHungS) gCarHung = true, hungS = 0.0f;
    }
    // ON ITS SIDE OR ROOF, IT RIGHTS ITSELF (user 2026-11-20, v2_edit_004.mp4: the car upside down on a rock, hovering a
    // metre up and cartwheeling for as long as W was held -- "fix it"): the old flip set its rise to 2.2 m/s EVERY STEP
    // while it lay within 1.6 m of the ground, so it floated there, and pushed its spin up to 4 rad/s about its own axes,
    // so it turned for ever. Now any of W / A / S / D turns it toward upright -- about the one axis that takes its roof to
    // the sky, at a steady kRightRate -- with ONE small hop off the ground (only while it is not already rising), and the
    // moment it is upright (up > 0.5) this lets go and it drops on its wheels
    static float airS = 0.0f;
    airS = carRbGround_ ? 0.0f : airS + h;
    const bool keys = carRbIn_.flipRoll != 0.0f || carRbIn_.flipPitch != 0.0f;
    if (U.y < 0.5f && keys) {
        constexpr float kRightRate = 2.2f;   // rad/s
        Vec3 nv, nw;
        if (!physics_.velocityOf(carRb_, &nv, &nw)) nv = v, nw = w;
        Vec3 axis = cross(U, Vec3(0.0f, 1.0f, 0.0f));
        float al = std::sqrt(dot(axis, axis));
        if (al < 1e-3f) axis = F, al = 1.0f;   // (exactly on its roof: over its long axis)
        nw = axis * (kRightRate / al);
        const float g = carGroundY(p.x, p.z, p.y + 1.0f, false);
        if (std::isfinite(g) && p.y - g < 1.0f && nv.y < 0.5f) nv.y = 1.6f;   // (one hop: not again while it rises)
        physics_.setVelocity(carRb_, nv, nw);
    } else if (airS > 0.6f && keys) {
        // IN THE AIR A WHILE (a jump): A / D roll it and W / S pitch it, gently, nothing lifting it
        constexpr float kFlipAccel = 5.0f, kFlipMax = 2.5f;
        Vec3 nv, nw;
        if (!physics_.velocityOf(carRb_, &nv, &nw)) nv = v, nw = w;
        const float rollNow = dot(nw, F), pitchNow = dot(nw, R);
        if (carRbIn_.flipRoll != 0.0f && rollNow * carRbIn_.flipRoll < kFlipMax) nw = nw + F * (carRbIn_.flipRoll * kFlipAccel * h);
        if (carRbIn_.flipPitch != 0.0f && pitchNow * carRbIn_.flipPitch < kFlipMax) nw = nw + R * (carRbIn_.flipPitch * kFlipAccel * h);
        physics_.setVelocity(carRb_, nv, nw);
    }
    // ...AND NEVER A SPIN PAST kMaxSpin (any cause: a knock, the solver): a car does not cartwheel at 2 turns a second
    {
        constexpr float kMaxSpin = 8.0f;   // rad/s
        Vec3 nv, nw;
        if (physics_.velocityOf(carRb_, &nv, &nw)) {
            const float sw = std::sqrt(dot(nw, nw));
            if (sw > kMaxSpin) physics_.setVelocity(carRb_, nv, nw * (kMaxSpin / sw));
        }
    }
    // THE AIR AGAINST IT
    const float sv = std::sqrt(dot(v, v));
    if (sv > 0.5f && m > 0.0f) physics_.impulseAt(carRb_, v * (-kCarDrag * sv * m * h), com);
    static const bool trace = [] { const char *e = std::getenv("V2_CAR_TRACE"); return e && *e == '1'; }();
    static int n = 0;
    if (trace && (++n % 60) == 0)
        std::printf("v2: car  px  %.1f km/h  spin %.2f %.2f %.2f rad/s  up %.2f  drv %d  gear %d  engine %.0f rpm  wheels on %d  jounce %.2f %.2f %.2f %.2f  slip %.2f %.2f\n",
                    double(vf * 3.6f), double(w.x), double(w.y), double(w.z), double(U.y), int(carRbIn_.drv), carPxOut_.gear - 1,
                    double(carPxOut_.engineOmega * 9.549f), carPxOut_.nOn,
                    double(carPxOut_.jounce[0]), double(carPxOut_.jounce[1]), double(carPxOut_.jounce[2]), double(carPxOut_.jounce[3]),
                    double(carPxOut_.slipLat[2]), double(carPxOut_.slipLong[2])), std::fflush(stdout);
}

// THE WHEELS, ONCE A SOLVER STEP (Physics::preStep): each a spring and a damper along the body's up, down from over its
// hub to the ground under it (carGroundY: the road's own surface, the voxels, a bridge's deck), pushing at its foot; and
// its tyre -- the front ones turned by the wheel -- driving or braking along it and gripping across it, both together
// never more than its friction (sp.grip, as a share of g) times the weight on it. Nothing at all in the air
void ForestApp::carRbStep(float h) {
    if (carRb_ < 0 || car_.ai || !car_.world || world_.levelOn()) {
        carPx_.idle();   // (not driven this step: its body's own gravity back)
        return;
    }
    Car &c = car_;
    const CarSpec &sp = carSpec_;
    Vec3 p, v, w, com;
    float q[4];
    if (!physics_.poseOf(carRb_, &p, q) || !physics_.velocityOf(carRb_, &v, &w)) return;
    if (!physics_.centreOfMass(carRb_, &com)) com = p;
    const float m = physics_.massOf(carRb_);
    if (m <= 0.0f) return;
    const Vec3 R = rbRot(q, Vec3(1.0f, 0.0f, 0.0f)), U = rbRot(q, Vec3(0.0f, 1.0f, 0.0f)), I = rbRot(q, Vec3(0.0f, 0.0f, 1.0f));
    const Vec3 F = I * -1.0f;
    const float top = sp.bodyUpVox * VOXEL_M + sp.halfTall;
    const float mid = 0.5f * (kRbClearM + top);
    const Vec3 base = p - U * mid;
    const float vf = dot(v, F);   // (its speed along its nose)
    // Q / E: TURNED ON THE SPOT (a hand placing it, as before) -- its turn about its own up set to that rate
    if (carRbIn_.spin != 0.0f) physics_.setVelocity(carRb_, v, w + U * (carRbIn_.spin - dot(w, U)));
    // THE BOOST'S KICK: thrown along its nose to the boost's speed
    if (carRbKickTo_ > 0.0f) {
        physics_.setVelocity(carRb_, v + F * (carRbKickTo_ - vf), w);
        // (NOT A KNOCK -- user 2026-11-19: "your playing 2 sounds when boosting the car... remove the sound that sounds like
        //  damage": carRbSync read the kick's own jump in speed as a hit and played vehKnock over the boost's sound. The
        //  kick is counted into the speed it had, so only what the solver takes off it is a knock)
        carRbVWas_ = carRbVWas_ + F * (carRbKickTo_ - vf);
        carPx_.wheelsTo(carRbKickTo_);   // (the tyres turning at the new speed -- or they brake it straight back)
        carRbKickTo_ = 0.0f;
    }
    if (carPx_.on()) {
        carRbStepPx(h);
        return;
    }
    const float Lmax = kRbSusTop + sp.wheelR + kRbDroop;
    const float kSpring = 0.25f * m * kGravity / kRbRestComp;
    const float cDamp = 2.0f * kRbDampRatio * std::sqrt(kSpring * 0.25f * m);
    const float mu = std::max(0.8f, sp.grip / kGravity);
    struct Touch { Vec3 cp, n, fw, sw; float x, fn; bool on; };
    Touch t[4];
    int nC = 0;
    for (int i = 0; i < 4; ++i) {
        const CarSpec::Hub &wh = sp.hub[i];
        t[i].on = false;
        carRbComp_[i] = 0.0f;
        if (U.y < 0.3f) continue;   // (on its side or its roof: its wheels touch nothing)
        const Vec3 hub = base + R * (wh.across * VOXEL_M) + I * (wh.along * VOXEL_M) + U * (wh.up * VOXEL_M);
        const Vec3 at = hub + U * kRbSusTop;
        const float g = carGroundY(at.x, at.z, at.y + 0.3f, false);
        if (!std::isfinite(g)) continue;
        const float dist = (at.y - g) / U.y;
        float x = Lmax - dist;
        if (x <= 0.0f) continue;
        x = std::min(x, Lmax);
        Touch &k = t[i];
        k.cp = at - U * dist;
        const float gx0 = carGroundY(k.cp.x - 0.35f, k.cp.z, g + 0.6f, false), gx1 = carGroundY(k.cp.x + 0.35f, k.cp.z, g + 0.6f, false);
        const float gz0 = carGroundY(k.cp.x, k.cp.z - 0.35f, g + 0.6f, false), gz1 = carGroundY(k.cp.x, k.cp.z + 0.35f, g + 0.6f, false);
        k.n = (std::isfinite(gx0) && std::isfinite(gx1) && std::isfinite(gz0) && std::isfinite(gz1))
                  ? normalize(Vec3(-(gx1 - gx0) / 0.7f, 1.0f, -(gz1 - gz0) / 0.7f))
                  : Vec3(0.0f, 1.0f, 0.0f);
        const float st = wh.front ? c.steer : 0.0f;
        const Vec3 dir = F * std::cos(st) - R * std::sin(st);
        k.fw = normalize(dir - k.n * dot(dir, k.n));
        k.sw = cross(k.n, k.fw);
        k.x = x;
        const Vec3 vp = v + cross(w, k.cp - com);
        float fn = kSpring * x + cDamp * -dot(vp, U);
        if (x > Lmax * 0.85f) fn += 4.0f * kSpring * (x - Lmax * 0.85f);   // (the bump stop)
        k.fn = std::max(0.0f, fn);
        k.on = true;
        carRbComp_[i] = x;
        ++nC;
    }
    carRbGround_ = nC > 0;
    // THE ANTI-ROLL BAR: each axle's two springs (front 0/1, rear 2/3 by the hubs' across sign) -- the more compressed side
    // pushes, through the bar, the other side down (and itself up): the body leans less and its wheels stay on
    {
        int fl = -1, fr = -1, rl = -1, rr2 = -1;
        for (int i = 0; i < 4; ++i) {
            const bool right = sp.hub[i].across > 0.0f;
            if (sp.hub[i].front) (right ? fr : fl) = i;
            else (right ? rr2 : rl) = i;
        }
        const int pairs[2][2] = {{fl, fr}, {rl, rr2}};
        for (const auto &pr : pairs) {
            const int a = pr[0], b = pr[1];
            if (a < 0 || b < 0 || !t[a].on || !t[b].on) continue;
            const float diff = (t[a].x - t[b].x) * kSpring * kRbAntiRoll;   // (+: the a side more compressed)
            t[a].fn = std::max(0.0f, t[a].fn + diff);
            t[b].fn = std::max(0.0f, t[b].fn - diff);
        }
    }
    // DOWNFORCE: held to the road harder the faster it goes (on its wheels only -- in the air, nothing)
    if (nC > 0) {
        const float vv = dot(v, v);
        physics_.impulseAt(carRb_, U * (-kRbDownforce * vv * m * h), com);
    }
    // THE FLIP (user 2026-11-19: "let me be able to flip over the car using the wads keys"): off its wheels -- in the air,
    // on its side or its roof -- A / D roll it and W / S pitch it, a turn's push about its own long and cross axes; lying on
    // the ground, a little lift with it so it can turn over
    if ((nC == 0 || U.y < 0.5f) && (carRbIn_.flipRoll != 0.0f || carRbIn_.flipPitch != 0.0f)) {
        constexpr float kFlipAccel = 7.0f, kFlipMax = 4.0f;   // rad/s^2, and the most rad/s it is pushed to
        Vec3 nw = w;
        const float rollNow = dot(w, F), pitchNow = dot(w, R);
        if (carRbIn_.flipRoll != 0.0f && rollNow * carRbIn_.flipRoll < kFlipMax) nw = nw + F * (carRbIn_.flipRoll * kFlipAccel * h);
        if (carRbIn_.flipPitch != 0.0f && pitchNow * carRbIn_.flipPitch < kFlipMax) nw = nw + R * (carRbIn_.flipPitch * kFlipAccel * h);
        Vec3 nv = v;
        const float g = carGroundY(p.x, p.z, p.y + 1.0f, false);
        if (std::isfinite(g) && p.y - g < 1.6f && U.y < 0.5f) nv.y = std::max(nv.y, 2.2f);   // (off the ground to turn)
        physics_.setVelocity(carRb_, nv, nw);
    }
    for (int i = 0; i < 4; ++i) {
        const Touch &k = t[i];
        if (!k.on) continue;
        const Vec3 vp = v + cross(w, k.cp - com);
        const float vl = dot(vp, k.fw), vs = dot(vp, k.sw);
        const float share = 0.25f * m;   // (a wheel's share of the body, for the grip's push)
        // ALONG IT: the engine, the brake, or rolling on
        float fl = 0.0f;
        const int dr = carRbIn_.drive;
        const bool braking = (dr < 0 && vf > 0.6f) || (dr > 0 && vf < -0.6f);
        if (braking) {
            fl = -(vl > 0.0f ? 1.0f : -1.0f) * std::min(m * sp.brake / float(nC), std::fabs(vl) * share / h);
        } else if (dr > 0) {
            fl = m * carRbIn_.accel * std::max(0.0f, 1.0f - vf / std::max(1.0f, carRbIn_.top)) / float(nC);
        } else if (dr < 0) {
            fl = -m * sp.reverseAccel * std::max(0.0f, 1.0f - (-vf) / std::max(1.0f, sp.reverseTop)) / float(nC);
        } else if (!carRbIn_.drv && std::fabs(vl) < 1.5f) {
            fl = -vl * share / h;   // (parked: the hand brake holds it)
        } else {
            fl = -(vl > 0.0f ? 1.0f : -1.0f) * std::min(m * kCarCoast / float(nC), std::fabs(vl) * share / h);   // (rolling)
        }
        float jl = fl * h;
        float js = -vs * share * kRbLatGain;
        const float most = mu * k.fn * h;
        const float mag = std::sqrt(jl * jl + js * js);
        if (mag > most && mag > 1e-6f) jl *= most / mag, js *= most / mag;
        physics_.impulseAt(carRb_, U * (k.fn * h) + k.fw * jl + k.sw * js, k.cp);
    }
    // THE AIR AGAINST IT (kCarDrag x v^2, as before)
    const float sv = std::sqrt(dot(v, v));
    if (sv > 0.5f) physics_.impulseAt(carRb_, v * (-kCarDrag * sv * m * h), com);
}

// THE FRAME: where the solver has it, to car_ (its pose as yaw / pitch / roll, exactly vehicleBasis's inverse; its
// speed along its nose; on its wheels or in the air) -- and moved under it from outside (a re-base, a spawn), it is put
// there. A hard knock knocks; one at speed into the wild bites it (carSmash, as before)
// /reset (user 2026-11-20: "let me type /reset to reset the vehicle properly if its stuck"): the vehicle you are in (or the
// one parked) stood upright where it is -- its heading kept, level, still -- with its wheels just over the ground there (a
// bridge's deck, a tunnel's floor, the road), its rigid body put there with it and its window rebuilt; a boat on the
// water's surface, a plane on the ground, stopped
std::string ForestApp::carReset() {
    Car &c = car_;
    if (!c.placed) return "reset: no vehicle out -- /car, /boat or /plane first";
    const CarSpec &sp = carSpec_;
    const float nearY = std::max(c.pos.y, clip_.ok ? clip_.topAt(c.pos.x, c.pos.z) : c.pos.y) + 3.0f;
    const float g = carGroundY(c.pos.x, c.pos.z, nearY, sp.boat());
    if (!std::isfinite(g)) return "reset: no ground under it";
    c.pitch = 0.0f, c.roll = 0.0f, c.speed = 0.0f, c.vy = 0.0f, c.gvy = 0.0f, c.air = false;
    c.pitchRate = c.rollRate = 0.0f, c.hitSpin = 0.0f, c.throttle = 0.0f;
    c.pos.y = g + (sp.boat() ? 0.0f : 0.25f);
    if (carRb_ >= 0) {
        Vec3 r, u, in;
        vehicleBasis(c.yaw, 0.0f, 0.0f, &r, &u, &in);
        const float top = sp.bodyUpVox * VOXEL_M + sp.halfTall;
        const float mid = 0.5f * (kRbClearM + top);
        float q[4];
        rbQuat(r, u, in, q);
        physics_.placeAt(carRb_, c.pos + u * mid, q);
        physics_.setVelocity(carRb_, Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f));
        carPx_.wheelsTo(0.0f);   // (its wheels and engine still with it -- the Vehicle SDK's)
        carRbPos_ = c.pos;
        carRbVWas_ = Vec3(0.0f, 0.0f, 0.0f);
        carRbWinMs_ = -1.0e9;
        carRbWinLo_ = carRbWinHi_ = Vec3(0.0f, 0.0f, 0.0f);
    }
    std::printf("v2: car -- reset upright at %.1f %.1f %.1f%c", double(c.pos.x), double(c.pos.y), double(c.pos.z), 10);
    std::fflush(stdout);
    return "reset: upright and still";
}

void ForestApp::carRbSync(float dt) {
    Car &c = car_;
    const CarSpec &sp = carSpec_;
    Vec3 p, v, w;
    float q[4];
    if (!physics_.poseOf(carRb_, &p, q) || !physics_.velocityOf(carRb_, &v, &w)) return;
    const float top = sp.bodyUpVox * VOXEL_M + sp.halfTall;
    const float mid = 0.5f * (kRbClearM + top);
    Vec3 U = rbRot(q, Vec3(0.0f, 1.0f, 0.0f));
    // MOVED FROM OUTSIDE (a re-base shifts c.pos; a respawn, /car): the body put where car_ says, as it says
    if (carRbHave_) {
        const Vec3 d = c.pos - carRbPos_;
        if (d.x * d.x + d.y * d.y + d.z * d.z > 0.25f) {
            const Vec3 np = p + d;
            physics_.placeAt(carRb_, np, q);
            p = np;
            carRbWinMs_ = -1.0e9;   // (its window too)
            carRbWinLo_ = carRbWinHi_ = Vec3(0.0f, 0.0f, 0.0f);
        }
    }
    const Vec3 R = rbRot(q, Vec3(1.0f, 0.0f, 0.0f)), I = rbRot(q, Vec3(0.0f, 0.0f, 1.0f));
    U = rbRot(q, Vec3(0.0f, 1.0f, 0.0f));
    const Vec3 F = I * -1.0f;
    c.pos = p - U * mid;
    c.yaw = std::atan2(F.x, F.z);
    c.pitch = std::asin(std::clamp(F.y, -1.0f, 1.0f));
    {
        const Vec3 r0 = cross(Vec3(0.0f, 1.0f, 0.0f), I);
        const float l = std::sqrt(dot(r0, r0));
        if (l > 1e-4f) {
            const Vec3 r0n = r0 * (1.0f / l), u0 = cross(I, r0n);
            c.roll = std::atan2(dot(R, u0), dot(R, r0n));
        }
    }
    c.speed = dot(v, F);
    c.air = !carRbGround_;
    c.vy = carRbGround_ ? 0.0f : (v.y != 0.0f ? v.y : -1e-4f);
    c.velYaw = c.yaw, c.velYawOk = true;
    c.pitchRate = c.rollRate = 0.0f, c.gvy = 0.0f, c.hitSpin = 0.0f;
    for (int i = 0; i < 4; ++i) c.susp[i] = 0.0f;   // (the drawn wheel finds its own ground -- tickCarDrive)
    // A KNOCK: what the solver took off its course this frame
    const Vec3 dv = v - carRbVWas_;
    const float hard = std::sqrt(dot(dv, dv));
    const Vec3 vWasH(carRbVWas_.x, 0.0f, carRbVWas_.z);
    const float wasH = std::sqrt(dot(vWasH, vWasH));
    if (hard > 3.5f) {
        vehKnock();
        // ...AND IT DENTS (carDent): on the side the blow came from -- the solver pushed the car AWAY from what it met, so
        // that is opposite to the change in its speed; the harder, the deeper
        if (!c.ai && hard > 5.0f) carDent(dv * (-1.0f / hard), hard);
        // ...AND AT SPEED INTO THE WILD IT BITES (carSmash: a trunk's bark, a boulder -- the chunks a round takes)
        const Vec3 dvH(dv.x, 0.0f, dv.z);
        if (wasH > kCarSmashMs && std::sqrt(dot(dvH, dvH)) > 3.0f) {
            const float yawWas = std::atan2(carRbVWas_.x, carRbVWas_.z);
            const float keep = c.speed;
            c.speed = wasH;
            if (carHitsWild(c.pos + Vec3(std::sin(yawWas), 0.0f, std::cos(yawWas)) * 0.4f, yawWas) &&
                carSmash(yawWas, dt, /*grind=*/false, kCarSmashVox, /*now=*/true))
                carRbWinMs_ = -1.0e9;   // (what it bit is gone from its window too)
            c.speed = keep;
        }
        static const bool trace = [] { const char *e = std::getenv("V2_CAR_TRACE"); return e && *e == '1'; }();
        if (trace && groundHave_ && !groundPatch_.empty()) {   // (what the solver's ground patch says round it, against the true ground)
            const int n = kGroundPatchCols, st = kGroundPatchStep;
            for (int dz = -2; dz <= 2; ++dz) {
                std::printf("v2: car  patch-ground dz %+d:", dz);
                for (int dx = -2; dx <= 2; ++dx) {
                    const float x = c.pos.x + float(dx), z = c.pos.z + float(dz);
                    const int ci = int(std::floor((x / VOXEL_M - float(groundI0_)) / float(st))), cj = int(std::floor((z / VOXEL_M - float(groundJ0_)) / float(st)));
                    const float pg = (ci >= 0 && cj >= 0 && ci < n && cj < n) ? (float(groundPatch_[size_t(ci) + size_t(cj) * size_t(n)]) + 1.0f) * VOXEL_M : NAN;
                    const float tg = carGroundY(x, z, c.pos.y + 2.0f, false);
                    std::printf(" %+.2f", double(pg - tg));
                }
                std::printf("\n");
            }
        }
        if (trace)
            std::printf("v2: car  KNOCK %.1f m/s off its course at %.0f km/h (%s)\n", double(hard), double(wasH * 3.6f),
                        carRbGround_ ? "on its wheels" : "in the air"), std::fflush(stdout);
    }
    carRbVWas_ = v;
    // NEVER STUCK FOR GOOD (as the old car: user 2026-11-16, "the car gets stuck very easily"): pushed on the throttle
    // against a trunk or a boulder and not moving, it grinds -- carSmash bites what is in front of the bumper every
    // kCarGrindGapS, its window rebuilt after each bite, until there is room to go on
    if (c.on && (c.w || c.s) && std::fabs(c.speed) < 1.0f && carRbGround_) {
        const float dir = c.w ? 1.0f : -1.0f;
        const Vec3 fh(std::sin(c.yaw), 0.0f, std::cos(c.yaw));
        if (carHitsWild(c.pos + fh * (0.8f * dir), c.yaw) && carSmash(c.yaw, dt, /*grind=*/true) &&   // (0.8 m: the solver stops it short of the bark)
            carSmashT_ > kCarGrindGapS - 1e-3f)   // (a bite just taken -- not the wait between)
            carRbWinMs_ = -1.0e9;
    }
    // NEVER UNDER THE GROUND (a backstop, as the loose bodies have: past what its window and the patch hold)
    // ...BY ANY CORNER, NOT ITS MIDDLE (user 2026-11-20: "the car clipps through the ground when it wrecks.. prevent the car
    // from clipping through the terrain"): this asked only whether the box's CENTRE was within 15 cm of the ground, so a
    // car rolled onto its side or its roof, or nose-first into a bank, could have half its body in the hill before it
    // fired -- and the solver's patch (a 0.4 m height field, its samples under the drawn steps between them) let it. Now the
    // eight corners of the whole drawn car (its wheels' bottoms to its roof, nose to tail) are asked of the drawn ground,
    // and the body is raised by the deepest of them, its turn kept, its fall stopped. The wheels' corners sit 12 cm up so
    // the springs' own travel on the road never trips it
    {
        const float hw = sp.halfWide, hl = sp.halfLong;
        float deepest = 0.0f;
        for (int k = 0; k < 8; ++k) {
            const float ry = (k & 4) ? top : 0.12f;
            const Vec3 corner = c.pos + R * ((k & 1) ? hw : -hw) + U * ry + I * ((k & 2) ? hl : -hl);
            const float g = carGroundY(corner.x, corner.z, corner.y + 1.5f, false);
            if (std::isfinite(g)) deepest = std::max(deepest, g - corner.y);
        }
        if (deepest > 0.06f) {
            physics_.clampAbove(carRb_, p.y + deepest + 0.02f);
            c.pos.y += deepest + 0.02f;
            // ...AND IT RUBS, AS GROUND DOES (user 2026-11-20, v2_edit_004.mp4: a wreck on a rock knob cartwheeling for ever
            // at one 4 rad/s): the ground is not in the solver's scene, so this lift was the only thing it met -- and it kept
            // the turn and the slide, so a tumble never ended. Each time it digs in: 45% of its spin off, nothing on into the
            // ground, 15% of its slide -- a few bounces and it lies still
            Vec3 bv, bw;
            if (physics_.velocityOf(carRb_, &bv, &bw)) {
                bw = bw * 0.55f;
                bv.x *= 0.85f, bv.z *= 0.85f;
                bv.y = std::max(bv.y, 0.0f);
                physics_.setVelocity(carRb_, bv, bw);
                carRbVWas_ = bv;   // (not a knock: the ground's own rub)
            }
        }
    }
    carRbPos_ = c.pos;
    carRbWindow(carRbWinMs_ < -1.0e8);
}

// -- THE DENTS (user 2026-11-19: "when the car crashes... have it have chunks taken out of it... have the chunks heal over
// time") ---------------------------------------------------------------------------------------------------------------
// carDent: where the blow landed -- from the body's middle out toward the side it came from, the last solid voxel on the way
// (the body's own shape: a bumper, a door, a wing) -- and a ball of the body round it taken out, 2 voxels across for a knock
// up to 6 for a hard crash. The voxels go flying as one chunk of the car's own colours (World::spawnDebris), and each comes
// back on its own time: kHealDelayMs after the blow, then spread over kHealSpreadMs -- the dent fills in from its edge
// voxel by voxel. A dent while one is healing adds to it.
namespace {
constexpr double kHealDelayMs = 4000.0, kHealSpreadMs = 12000.0;
uint32_t dentHash(int x, int y, int z) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 1103515245u + uint32_t(z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
VoxMesh meshCarBody(const VoxAsset &a) {
    std::vector<uint8_t> identity(256);
    for (int i = 0; i < 256; ++i) identity[size_t(i)] = uint8_t(i);
    identity[0] = mat::AIR;
    return meshAsset(a, identity, VOXEL_M);
}
}   // namespace

void ForestApp::carDent(const Vec3 &dirWorld, float hard) {
    if (carBodyModel_ < 0) return;
    const int sx = carBodySx_, sy = carBodySy_, sz = carBodySz_;
    const std::vector<uint8_t> &base = world_.flyerVoxels(carBodyModel_);
    if (sx <= 0 || sy <= 0 || sz <= 0 || base.size() != size_t(sx) * size_t(sy) * size_t(sz)) return;
    CarHurt &H = carHurt_;
    if (H.base != carBodyModel_) {   // (another car: its own dents)
        if (H.model >= 0) world_.releaseFlyerModel(H.model);
        H = CarHurt{};
        H.base = carBodyModel_;
    }
    if (H.vol.size() != base.size()) H.vol = base;
    const Car &c = car_;
    Vec3 right, up, into;
    vehicleBasis(c.yaw, c.pitch, c.roll, &right, &up, &into);
    // (the blow's way in the body's own axes: x right, y up, z into -- publishProp's)
    Vec3 d(dot(dirWorld, right), dot(dirWorld, up) * 0.35f, dot(dirWorld, into));   // (mostly level: a car is hit from the side)
    const float dl = std::sqrt(dot(d, d));
    if (dl < 1e-4f) return;
    d = d * (1.0f / dl);
    const auto at = [&](int x, int y, int z) -> size_t { return size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz); };
    // the last solid voxel from the middle out that way
    float px = 0.5f * float(sx), py = 0.5f * float(sy), pz = 0.5f * float(sz);
    int hx = -1, hy = -1, hz = -1;
    for (int step = 0; step < 4 * (sx + sy + sz); ++step) {
        const int ix = int(std::floor(px)), iy = int(std::floor(py)), iz = int(std::floor(pz));
        if (ix < 0 || iy < 0 || iz < 0 || ix >= sx || iy >= sy || iz >= sz) break;
        if (H.vol[at(ix, iy, iz)] != 0) hx = ix, hy = iy, hz = iz;
        px += d.x * 0.5f, py += d.y * 0.5f, pz += d.z * 0.5f;
    }
    if (hx < 0) return;
    const int r = std::clamp(int(std::lround(1.0f + hard * 0.25f)), 2, 6);
    // the chunk that flies: the voxels taken, in a cube round the hit (spawnDebris' n x n x n)
    const int n = std::min(2 * r + 1, 12);
    std::vector<uint8_t> chunk(size_t(n) * size_t(n) * size_t(n), 0);
    int taken = 0;
    const double now = simMs_;
    for (int y = hy - r; y <= hy + r; ++y)
        for (int z = hz - r; z <= hz + r; ++z)
            for (int x = hx - r; x <= hx + r; ++x) {
                if (x < 0 || y < 0 || z < 0 || x >= sx || y >= sy || z >= sz) continue;
                const int ex = x - hx, ey = y - hy, ez = z - hz;
                const float rr = float(r) + 0.35f * float(dentHash(x, y * 131 + z, 4051) & 3u) - 0.5f;   // (a ragged edge)
                if (float(ex * ex + ey * ey + ez * ez) > rr * rr) continue;
                const size_t i = at(x, y, z);
                const uint8_t id = H.vol[i];
                if (id == 0) continue;
                H.vol[i] = 0;
                // (back from the dent's edge in: the farther from its middle, the sooner)
                const float edge = std::sqrt(float(ex * ex + ey * ey + ez * ez)) / float(r);
                H.gone.push_back({uint32_t(i), id, now + kHealDelayMs + kHealSpreadMs * double(1.0f - edge) * 0.85 +
                                                           double(dentHash(x, y, z) & 1023u) * (kHealSpreadMs * 0.15 / 1023.0)});
                const int cx = ex + n / 2, cy = ey + n / 2, cz = ez + n / 2;
                if (cx >= 0 && cy >= 0 && cz >= 0 && cx < n && cy < n && cz < n)
                    chunk[size_t(cx) + size_t(cz) * size_t(n) + size_t(cy) * size_t(n) * size_t(n)] = id, ++taken;
            }
    if (taken == 0) return;
    // the dented mesh, made off the main thread (another asked while one is made: again after it)
    if (H.meshF.valid()) H.again = true;
    else {
        VoxAsset a;
        a.sx = sx, a.sy = sy, a.sz = sz, a.a = H.vol;
        H.meshF = std::async(std::launch::async, [a = std::move(a)]() { return meshCarBody(a); });
    }
    // ...and the chunk flies off the way the blow pushed it in, with the car's own speed
    if (physics_.available() && taken >= 3) {
        const Car &cc = car_;
        const CarSpec &sp = carSpec_;
        const Vec3 mid = cc.pos + up * (sp.bodyUpVox * VOXEL_M);
        const Vec3 hit = mid + (right * (float(hx) + 0.5f - 0.5f * float(sx)) + up * (float(hy) + 0.5f - 0.5f * float(sy)) +   // (publishProp places a model by its MIDDLE)
                               
                                into * (float(hz) + 0.5f - 0.5f * float(sz))) * VOXEL_M;
        Vec3 vel(0.0f, 0.0f, 0.0f), spin(0.0f, 0.0f, 0.0f);
        if (carRb_ >= 0) physics_.velocityOf(carRb_, &vel, &spin);
        // ...CLEAR OF THE CAR AND THROWN (user 2026-11-20: "chunks dont break off the car when it wrecks... fix this"): it
        // was born 5-9 cm out from the dented face -- most of it still inside the car's own collision box, squeezed out
        // of sight or held against it -- and thrown at 3 m/s, ahead of a car the chase camera looks at from behind. Now
        // its middle stands its own half-size + 25 cm out from the face, thrown outward and up harder the harder the
        // blow (4..13 m/s out, 3..7 up), tumbling
        const float out = (float(n) * 0.5f + 0.5f) * VOXEL_M + 0.25f;
        const float hk = std::clamp(hard, 5.0f, 30.0f);
        const Vec3 kick = dirWorld * (2.5f + 0.35f * hk) + Vec3(0.0f, 2.0f + 0.17f * hk, 0.0f);
        const int chunkSlot = world_.spawnDebris(physics_, chunk, n, hit + dirWorld * out, vel + kick,
                           // (NEVER COLLECTED -- user 2026-11-19: "when the car wrecks... chunks dont break off?": they did, as a
                           //  tool's chip -- "from anywhere" -- and curved straight into your hands the moment they left the
                           //  car; wreckage lies where it fell)
                           Vec3(2.0f + 0.2f * hk, 1.0f + 0.15f * hk, -1.5f - 0.2f * hk), simMs_, cc.yaw, nullptr, kDebrisStone,
                           kAbsorbNever, world_.flyerMatBase(carBodyModel_), /*severed=*/false);
        std::printf("v2: car -- a chunk of %d voxels off it (debris slot %d)%c", taken, chunkSlot, 10);
    }
    std::printf("v2: car -- dented: %d voxels out (r %d, a %.1f m/s knock), back in %.0f..%.0f s\n", taken, r, double(hard),
                kHealDelayMs * 0.001, (kHealDelayMs + kHealSpreadMs) * 0.001);
    std::fflush(stdout);
}

void ForestApp::tickCarHurt() {
    CarHurt &H = carHurt_;
    if (H.base < 0) return;
    if (H.base != carBodyModel_) {   // (the car changed: its dents are gone with it)
        if (H.meshF.valid()) return;   // (let the mesh in flight finish first)
        if (H.model >= 0) world_.releaseFlyerModel(H.model);
        H = CarHurt{};
        return;
    }
    // THE HEAL: each voxel whose time has come put back
    bool healed = false;
    const double now = simMs_;
    for (size_t k = 0; k < H.gone.size();) {
        if (H.gone[k].backMs <= now) {
            if (H.gone[k].idx < H.vol.size()) H.vol[H.gone[k].idx] = H.gone[k].id;
            H.gone[k] = H.gone.back();
            H.gone.pop_back();
            healed = true;
        } else {
            ++k;
        }
    }
    // a finished mesh onto the clone (made the first time)
    if (H.meshF.valid() && H.meshF.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const VoxMesh mesh = H.meshF.get();
        if (mesh.triCount() > 0) {
            if (H.model < 0) H.model = world_.cloneFlyerMesh(carBodyModel_, mesh, carBodySx_, carBodySy_, carBodySz_);
            else world_.replaceFlyerMesh(H.model, mesh);
            world_.requestTlasRebuild();
            H.drawn = H.model >= 0;
        }
        if (H.again) healed = true, H.again = false;
    }
    // a new mesh when it changed -- at most one in flight (a change while one is made: again after it); whole again, the
    // body's own model is drawn once more
    if (healed && H.meshF.valid()) H.again = true;
    else if (healed) {
        if (H.gone.empty()) {
            H.drawn = false;   // (healed: the body model itself; the clone kept for the next dent)
        } else {
            VoxAsset a;
            a.sx = carBodySx_, a.sy = carBodySy_, a.sz = carBodySz_, a.a = H.vol;
            H.meshF = std::async(std::launch::async, [a = std::move(a)]() { return meshCarBody(a); });
        }
    }
}

// THE HEADLIGHTS LIGHT THE ROAD (user 2026-11-19, the car at night with its lamps pale blocks: "the lights on the car are not
// emmisve: fix it"): a lit voxel glows but lights almost nothing round it in this tracer -- a lamp is a POINT LIGHT
// (tracer_.bulbs, as a placed torch's and a campfire's): two, a metre and a half ahead of the car's nose at its lamps'
// height, either side of its middle, so the road ahead and what stands on it are lit. Your car only, while you drive it
// (the headlamps' middles in the body model, voxels: each side's lamp voxels averaged across and up, at the front-most one --
//  found once per body model; ok false when it has no lamp colour)
// THE CAR'S LIGHTS ARE ON once the sun is under the horizon (the sky's own elevation; the world's isNight is -3.4 deg --
// these come on a little sooner, at dusk)
static bool carLightsOnAt(float sunElevDeg) { return sunElevDeg < 0.0f; }
// ...AND THE STOP LAMPS: on the brake (S going forward, W rolling back) or backing up -- you at the wheel only
template <class CarT> static bool carBrakeLampOf(const CarT &c) {
    if (!c.on || c.ai) return false;
    const bool braking = (c.s && c.speed > 0.5f) || (c.w && c.speed < -0.5f);
    const bool backing = c.speed < -0.3f || (c.s && c.speed <= 0.5f);
    return braking || backing;
}
static int gLampModel = -2;
static float gLamp[2][3];
static bool gLampOk = false;
void ForestApp::publishCarLights() {
    // (OFF for a moment, then BACK IN THE LAMPS -- user 2026-11-19, two bright specks over the road ahead: "theres floating
    //  lights in front of the car: remove them" -> "maybe adjust their positioning?": the tracer DRAWS a point light as a
    //  small glowing ball, and these hung 1.5 m ahead of the nose. Now each sits half a voxel in front of its own headlamp's
    //  face, where the lamp itself glows -- the ball is the lamp, and its light still falls on the road ahead)
    const Car &c = car_;
    if (!c.on || c.ai || !c.world || !c.placed || carSpec_.plane() || carSpec_.boat() || carBodyModel_ < 0) return;
    // (the lamps the loader found in the file -- gCarLampF/T, see loadVehicleModel; the kept-voxel search that never found
    //  them is gone, and gLamp* with it)
    (void)gLampModel, (void)gLamp, (void)gLampOk;
    if (!gCarLampFOk && !gCarLampTOk) return;
    // (a torch is 0.5) ...8 since 2026-11-20 (the car at night, "same thing for the car": at 1.6 the road ahead stood dark a
    // couple of metres past the bumper -- a headlamp's pool reaches tens of metres)
    constexpr float kCarLightGain = 2.5f;   // (8 -> 2.5, user 2026-11-22: "the cars lights are waaay too bright... dim it alot" -- once
                                            //  the bulbs stood OUT of the body, off the lamps' faces, 8 flooded the road white)
    const CarSpec &sp = carSpec_;
    Vec3 right, up, into;
    vehicleBasis(c.yaw, c.pitch, c.roll, &right, &up, &into);
    const Vec3 mid = c.pos + up * (sp.bodyUpVox * VOXEL_M);   // (the body model's middle -- publishProp's centre)
    // ...AND THE TAIL LIGHTS LIGHT TOO (user 2026-11-22: "the cars tail lights and front lights are not emmitting light"): a
    // RED bulb behind each tail lamp -- the slot's w 400 + its gain is the shader's own red light at its own brightness
    // (TraceLights bulbTintOf, the vr showcase's ear ring), so the list's one warm colour stays the headlights'
    constexpr float kCarTailGain = 0.8f;   // (6 washed the road behind solid red; 3 still did -- user 2026-11-22: "dim it alot")
    const bool night = carLightsOnAt(world_.sky.elevationDeg()), stopLamp = carBrakeLampOf(car_);   // (by day: none -- the tail's only on the brake or backing)
    if (!night && !stopLamp) return;
    // (LESS HAZE -- user 2026-11-22: "can you also make the headlights at night less hazy?": a headlamp's slot is w 700 + its
    //  gain -- the list's own colour, lighting as before, but the air's glow (TraceFog pointLightGlow) skips every w >= 300,
    //  so the beam no longer fogs the night; a faint plain twin at each lamp (kCarHazeGain, a seventh of the beam) keeps a
    //  hint of halo round it)
    constexpr float kCarHazeGain = 0.35f;
    const size_t want = (gCarLampFOk && night ? 4 : 0) + (gCarLampTOk ? 2 : 0);
    const bool alone = tracer_.bulbs.empty();   // (no fire, no lamp: the list's colour may be the headlights')
    if (tracer_.bulbs.size() + want > size_t(kBulbSlots)) tracer_.bulbs.resize(size_t(kBulbSlots) - want);
    tracer_.bulbGain.resize(tracer_.bulbs.size(), 1.0f);
    const auto lampAt = [&](const float *g) {
        return mid + (right * (g[0] - 0.5f * float(carBodySx_)) + up * (g[1] - 0.5f * float(carBodySy_)) +
                      into * (g[2] - 0.5f * float(carBodySz_))) * VOXEL_M;
    };
    for (int k = 0; k < 2 && gCarLampFOk && night; ++k) {
        tracer_.bulbs.push_back(lampAt(gCarLampF[k]));
        tracer_.bulbGain.push_back(700.0f + kCarLightGain);   // (lights, no haze)
        tracer_.bulbs.push_back(lampAt(gCarLampF[k]));
        tracer_.bulbGain.push_back(kCarHazeGain);             // (the faint halo)
    }
    for (int k = 0; k < 2 && gCarLampTOk && (night || stopLamp); ++k) {
        tracer_.bulbs.push_back(lampAt(gCarLampT[k]));
        tracer_.bulbGain.push_back(400.0f + kCarTailGain);
    }
    if (tracer_.bulbs.empty()) return;
    if (tracer_.bulbMtl == 0xFFFFFFFFu) {   // (the list has ONE colour: a warm white alone, the fires' ember beside them)
        tracer_.bulbRadiance = alone ? Vec3(5.0f, 4.3f, 3.2f) : Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]);
        tracer_.bulbRadius = 0.05f;
        tracer_.bulbPos = tracer_.bulbs.front();
    }
}


// THE DRIFT MARKS (see SkidMarks): while your car slides on the asphalt -- across its own nose faster than kSkidSlip, on its
// wheels -- each tyre's cell of the world's 10 cm grid goes dark (the rear pair always, the front too in a hard slide), a
// voxel square just over the road. All of them are ONE mesh round an anchor that moves with the car (a new anchor, and the
// marks past kSkidReach dropped, once the car is kSkidMove from it), rebuilt off the main thread a few times a second while
// they change, in the darkest colour of the car body's own table, its model the body's clone (cloneFlyerMesh)
void ForestApp::tickSkidMarks() {
    SkidMarks &K = skid_;
    constexpr float kSkidSlip = 3.5f;      // m/s across the nose
    constexpr size_t kSkidMax = 9000;
    constexpr double kSkidReach = 60.0, kSkidMove = 40.0;
    constexpr int kSlot = kCarSlot0 + kCarSlots - 1;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const Car &c = car_;
    // 1. new marks
    if (c.on && !c.ai && c.world && carRb_ >= 0 && carRbGround_ && clip_.ok && carBodyModel_ >= 0 && !carSpec_.plane() &&
        !carSpec_.boat()) {
        Vec3 v, w;
        if (physics_.velocityOf(carRb_, &v, &w)) {
            Vec3 right, up, into;
            vehicleBasis(c.yaw, c.pitch, c.roll, &right, &up, &into);
            const Vec3 F = into * -1.0f;
            const Vec3 vh(v.x, 0.0f, v.z);
            const float along = dot(vh, Vec3(F.x, 0.0f, F.z));
            const Vec3 side = vh - Vec3(F.x, 0.0f, F.z) * along;
            const float slip = std::sqrt(dot(side, side));
            if (slip > kSkidSlip) {
                if (K.mtl == 0) {   // (the body's darkest colour -- its tyres' rubber)
                    const std::vector<uint8_t> &vol = world_.flyerVoxels(carBodyModel_);
                    bool seen[256] = {};
                    float best = 1e9f;
                    for (uint8_t id : vol)
                        if (id && !seen[id]) {
                            seen[id] = true;
                            const Vec3 a = world_.palette[id].albedo;
                            const float l = 0.2126f * a.x + 0.7152f * a.y + 0.0722f * a.z;
                            if (l < best) best = l, K.mtl = id;
                        }
                }
                const CarSpec &sp = carSpec_;
                const Vec3 mid = c.pos + up * (sp.bodyUpVox * VOXEL_M);
                DemTiles *dt = clip_.demTilesForMesh();
                for (int i = 0; i < 4 && K.mtl; ++i) {
                    if (sp.hub[i].front && slip < kSkidSlip * 2.0f) continue;   // (the front tyres only in a hard slide)
                    const Vec3 hp = mid + right * (sp.hub[i].across * VOXEL_M) + into * (sp.hub[i].along * VOXEL_M);
                    const double wx = double(hp.x) + ox, wz = double(hp.z) + oz;
                    if (dt && (dt->coverAt(wx, wz) >> 4) != 12) continue;   // (the road's asphalt only)
                    const float g = carGroundY(hp.x, hp.z, hp.y + 1.0f, false);
                    if (!std::isfinite(g) || hp.y - g > 1.2f) continue;     // (a tyre in the air leaves nothing)
                    const int64_t gx = int64_t(std::floor(wx / VOXEL_M)), gz = int64_t(std::floor(wz / VOXEL_M));
                    for (int dx = -1; dx <= 0; ++dx) {   // (a tyre is two cells wide)
                        const int64_t cx = gx + dx;
                        const int64_t key = (cx << 32) ^ (gz & 0xFFFFFFFFll);
                        if (!K.have.insert(key).second) continue;
                        K.cx.push_back(cx), K.cz.push_back(gz), K.y.push_back(g);
                        K.dirty = true;
                    }
                }
            }
        }
    }
    if (K.cx.size() > kSkidMax) {   // (the oldest go)
        const size_t drop = K.cx.size() - kSkidMax;
        for (size_t i = 0; i < drop; ++i) K.have.erase((K.cx[i] << 32) ^ (K.cz[i] & 0xFFFFFFFFll));
        K.cx.erase(K.cx.begin(), K.cx.begin() + ptrdiff_t(drop));
        K.cz.erase(K.cz.begin(), K.cz.begin() + ptrdiff_t(drop));
        K.y.erase(K.y.begin(), K.y.begin() + ptrdiff_t(drop));
        K.dirty = true;
    }
    if (K.cx.empty()) {
        if (K.drawn) world_.publishProp(kSlot, false, K.model, 2, 2, 2, Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));
        K.drawn = false;
        return;
    }
    // 2. the anchor follows the car (the marks too far from it dropped)
    const double carWx = double(c.pos.x) + ox, carWz = double(c.pos.z) + oz;
    if (!K.anchored || (c.on && std::hypot(carWx - K.ax, carWz - K.az) > kSkidMove)) {
        if (c.on || !K.anchored) K.ax = c.on ? carWx : double(K.cx.back()) * VOXEL_M, K.az = c.on ? carWz : double(K.cz.back()) * VOXEL_M;
        K.ay = K.y.back();
        K.anchored = true;
        size_t keep = 0;
        K.have.clear();
        for (size_t i = 0; i < K.cx.size(); ++i) {
            const double mx = double(K.cx[i]) * VOXEL_M, mz = double(K.cz[i]) * VOXEL_M;
            if (std::fabs(mx - K.ax) > kSkidReach || std::fabs(mz - K.az) > kSkidReach || std::fabs(K.y[i] - K.ay) > 30.0f) continue;
            K.cx[keep] = K.cx[i], K.cz[keep] = K.cz[i], K.y[keep] = K.y[i];
            K.have.insert((K.cx[i] << 32) ^ (K.cz[i] & 0xFFFFFFFFll));
            ++keep;
        }
        K.cx.resize(keep), K.cz.resize(keep), K.y.resize(keep);
        K.dirty = true;
    }
    // 3. the mesh: the box kSkidReach either side of the anchor and 32 m up and down, its corner the mesh's origin
    constexpr float kHalfXZ = float(kSkidReach) + 2.0f, kHalfY = 32.0f;
    const int bx = int(2.0f * kHalfXZ / VOXEL_M), by = int(2.0f * kHalfY / VOXEL_M);
    if (K.meshF.valid() && K.meshF.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const VoxMesh mesh = K.meshF.get();
        if (mesh.triCount() > 0) {
            if (K.model < 0) K.model = world_.cloneFlyerMesh(carBodyModel_, mesh, bx, by, bx);
            else world_.replaceFlyerMesh(K.model, mesh);
            world_.requestTlasRebuild();
        }
    }
    if (K.dirty && !K.meshF.valid() && simMs_ - K.meshAtMs > 150.0) {
        K.dirty = false;
        K.meshAtMs = simMs_;
        std::vector<float> qx(K.cx.size()), qz(K.cx.size()), qy(K.cx.size());
        for (size_t i = 0; i < K.cx.size(); ++i) {
            qx[i] = float(double(K.cx[i]) * VOXEL_M - (K.ax - kHalfXZ));
            qz[i] = float(double(K.cz[i]) * VOXEL_M - (K.az - kHalfXZ));
            qy[i] = K.y[i] - (K.ay - kHalfY) + 0.012f;   // (just over the asphalt's top)
        }
        const uint8_t m = K.mtl;
        K.meshF = std::async(std::launch::async, [qx = std::move(qx), qy = std::move(qy), qz = std::move(qz), m]() {
            VoxMesh mm;
            const float s = VOXEL_M;
            for (size_t i = 0; i < qx.size(); ++i) {
                const float x0 = qx[i], z0 = qz[i], x1 = x0 + s, z1 = z0 + s, y = qy[i];
                mm.addQuad({x0, y, z0}, {x0, y, z1}, {x1, y, z1}, {x1, y, z0}, m, face::POS_Y);
            }
            return mm;
        });
    }
    // 4. drawn every frame at the anchor (local: the re-base moves it with the world)
    if (K.model >= 0) {
        const Vec3 centre(float(K.ax - ox), K.ay, float(K.az - oz));
        world_.publishProp(kSlot, true, K.model, bx, by, bx, centre, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));
        K.drawn = true;
    }
}
}   // namespace v2
