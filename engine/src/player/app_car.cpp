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
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <utility>

namespace v2 {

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
constexpr float kCarCoast = 2.5f;               // m/s^2 with neither key
constexpr float kCarDrag = 0.0025f;             // x v^2
constexpr float kCarSteerRate = 2.6f, kCarSteerBack = 4.0f;   // rad/s turning in, and straightening
constexpr float kRadToDeg = 57.2957795f;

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
        if (const uint8_t id = world_.palette.nearestModelColor(c, 64, /*avoidFoliage=*/true))
            world_.forceModelColour(c[0], c[1], c[2], id);
    }
    const int model = world_.addFlyerModel(mo, what, sx, sy, sz, keep, 0);
    world_.forcedColour_.resize(forcedWas);
    return model;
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
        if (!sp.plane()) {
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
bool ForestApp::carHitsWild(const Vec3 &at, float yaw) {
    if (!car_.world || world_.levelOn()) return false;
    constexpr float kClimbM = 0.45f;   // (the step the middle may already climb -- tickCar's wall test)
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
            if (hasVol(so)) {
                if (solidBoxWood(so, p.x, feet, p.z, top, 0.15f, VOXEL_M, foliageIds_)) return true;
                continue;
            }
            if (so.hx <= 0.0f || so.hz <= 0.0f || feet > so.top || top < so.baseY) continue;
            const float dx = (p.x - so.cx) / so.hx, dz = (p.z - so.cz) / so.hz;
            if (dx * dx + dz * dz < 1.0f) return true;
        }
        return false;
    };
    for (float l = -sp.halfLong; l <= sp.halfLong + 1e-3f; l += 0.4f)
        for (const float a : {-sp.halfWide, sp.halfWide})
            if (blocked(at + f * l + s * a)) return true;
    for (float a = -sp.halfWide + 0.35f; a < sp.halfWide - 1e-3f; a += 0.35f)
        for (const float l : {-sp.halfLong, sp.halfLong})
            if (blocked(at + f * l + s * a)) return true;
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

// THE RIGHT BUTTON: out of the car when you are in it; into it when the crosshair is on it, within kCarReachM
bool ForestApp::carClick() {
    if (car_.on) {
        carExit();
        return true;
    }
    if (!car_.placed || (car_.world ? world_.levelOn() : !world_.levelOn()) || player_.dead || deathAtMs_ >= 0.0) return false;
    const Vec3 c = car_.pos + Vec3(0.0f, carSpec_.halfTall, 0.0f);
    const Vec3 ax[3] = {carForward(), Vec3(std::cos(car_.yaw), 0.0f, -std::sin(car_.yaw)), Vec3(0.0f, 1.0f, 0.0f)};
    const float half[3] = {carSpec_.halfLong, carSpec_.halfWide, carSpec_.halfTall};
    const Vec3 o = pos_, d = forward();
    float t0 = 0.0f, t1 = carSpec_.reach;
    for (int i = 0; i < 3; ++i) {   // (the ray against the box, slab by slab, in the car's own frame)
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
    carEnter();
    return true;
}

void ForestApp::carEnter() {
    Car &c = car_;
    c.on = true;
    c.w = c.s = c.a = c.d = false;
    // looking the way it faces, a little down onto it
    yaw_ = 180.0f - c.yaw * kRadToDeg;
    pitch_ = -12.0f;
    toolSfx_.knock();
    c.q = c.e = false;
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
    if (c.world) {   // (the open world: onto the ground there -- or, out of a flying plane, where it is: you fall)
        if (c.air) at = c.pos + Vec3(0.0f, -1.0f, 0.0f);
        else {
            const float gy = carGroundY(at.x, at.z, at.y + 2.0f, true);
            if (std::isfinite(gy)) at.y = gy;
        }
    }
    player_.pos = at + Vec3(0.0f, 0.05f, 0.0f);
    player_.vy = 0.0f;
    pos_ = player_.eyePosition();
    toolSfx_.knock();
    std::printf("v2: car -- out at %.0f km/h\n", double(std::fabs(c.speed) * 3.6f)), std::fflush(stdout);
}

void ForestApp::tickCar(float dt) {
    Car &c = car_;
    auto hideAll = [&] {
        if (!c.shown) return;
        for (int i = 0; i < 5; ++i) {
            const bool rear = i > 0 && !carSpec_.hub[i - 1].front;
            const int mo = i == 0 ? carBodyModel_ : rear ? carRearWheelModel_ : carWheelModel_;
            const int sx = i == 0 ? carBodySx_ : rear ? carRearWheelSx_ : carWheelSx_;
            const int sy = i == 0 ? carBodySy_ : rear ? carRearWheelSy_ : carWheelSy_;
            const int sz = i == 0 ? carBodySz_ : rear ? carRearWheelSz_ : carWheelSz_;
            if (mo >= 0) world_.publishProp(kCarSlot0 + i, false, mo, sx, sy, sz, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        }
        if (carSpec_.plane() && carPropModel_ >= 0)
            world_.publishProp(kCarSlot0 + 1, false, carPropModel_, carPropSx_, carPropSy_, carPropSz_, pos_, Vec3(1, 0, 0),
                               Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        world_.flushFlyerInstances();
        c.shown = false;
    };
    // A LEVEL'S CAR LIVES IN ITS LEVEL; /car's and /plane's in the open world -- a level opening takes those away
    if (c.world ? world_.levelOn() : !world_.levelOn()) {
        if (c.on) carExit();
        hideAll();
        if (c.world) c = Car{};
        return;
    }
    if (!c.world && !c.tried) loadCar();
    if (!c.placed) {
        tickVehicleSound(dt);
        return;
    }
    dt = std::clamp(dt, 0.0f, 0.05f);
    if (c.on && (player_.dead || deathAtMs_ >= 0.0)) carExit();   // (shot dead at the wheel: out, as meat)
    if (carSpec_.plane()) {
        tickPlane(dt);
        if (!c.placed) {   // (it crashed this frame: the wreck is all there is -- planeCrash)
            tickVehicleSound(dt);
            return;
        }
        vehicleRunsOverLife(dt);
        tickVehicleSound(dt);
        return;
    }

    // THE PEDALS
    const CarSpec &sp = carSpec_;
    const bool w = c.on && c.w, s = c.on && c.s;
    if (w && !s) {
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
    const float want = (float(c.on && c.a) - float(c.on && c.d)) * sp.steerMax / (1.0f + std::fabs(c.speed) / sp.steerFade);
    const float rate = std::fabs(want) > std::fabs(c.steer) || want * c.steer < 0.0f ? kCarSteerRate : kCarSteerBack;
    c.steer += std::clamp(want - c.steer, -rate * dt, rate * dt);
    // THE MOVE: a bicycle's -- the heading turns by speed / wheelbase * tan(steer); into the level, it stops and bounces
    const float yawWas = c.yaw;
    // (...held to the tyres' grip: the turn is never more than kCarGrip of sideways pull -- a 90 km/h flick of the
    //  wheel was a 5 g spin; a crawl still turns as tight as the lock allows)
    float yawRate = c.speed / sp.wheelbase * std::tan(c.steer);
    if (std::fabs(c.speed) > 1.0f) yawRate = std::clamp(yawRate, -sp.grip / std::fabs(c.speed), sp.grip / std::fabs(c.speed));
    // Q / E: TURNED ON THE SPOT (user 2026-11-12: "give me controls to move the bus around the map and rotate it") -- not
    // a thing tyres do, a hand placing it: Q to the left, E to the right, spinDps a second, on top of the drive
    yawRate += (float(c.on && c.q) - float(c.on && c.e)) * sp.spinDps / kRadToDeg;
    const float newYaw = c.yaw + yawRate * dt;
    Vec3 next = c.pos + Vec3(std::sin(newYaw), 0.0f, std::cos(newYaw)) * (c.speed * dt);
    if (std::fabs(c.speed) > 1e-3f || newYaw != c.yaw) {
        // (a tree or a boulder too -- unless it is ALREADY in one, spawned or turned into it: then it may drive out)
        if (carHits(next, newYaw) || (carHitsWild(next, newYaw) && !carHitsWild(c.pos, c.yaw))) {
            if (std::fabs(c.speed) > 3.0f) toolSfx_.knock();
            c.speed *= -0.25f;
        } else if (!c.world) {
            const float gy = levelGroundY(next.x, next.z, c.pos.y);
            if (std::isfinite(gy) && std::fabs(gy - c.pos.y) < 0.6f) next.y = c.pos.y + (gy - c.pos.y) * std::min(1.0f, 12.0f * dt);
            else next.y = c.pos.y;
            c.pos = next, c.yaw = newYaw;
        } else {
            // THE OPEN WORLD: the clip ground under it. A rise of over 0.45 m in one step is a wall (a cliff, a boulder's
            // face, deep water) -- it stops and bounces; a drop it falls off under ONE GRAVITY and lands
            bool wet = false;
            const float gy = carGroundY(next.x, next.z, c.pos.y, false);
            const float sy = surfaceAt(next.x, next.z, &wet);
            if (!std::isfinite(gy) || gy > c.pos.y + 0.45f || (wet && sy - gy > 0.6f)) {
                if (std::fabs(c.speed) > 3.0f) toolSfx_.knock();
                c.speed *= -0.25f;
            } else {
                if (gy >= c.pos.y - 0.05f && c.vy >= 0.0f) next.y = c.pos.y + (gy - c.pos.y) * std::min(1.0f, 14.0f * dt), c.vy = 0.0f;
                else {
                    c.vy -= 9.81f * dt;
                    next.y = std::max(gy, c.pos.y + c.vy * dt);
                    if (next.y <= gy + 1e-3f) {
                        if (c.vy < -6.0f) toolSfx_.knock();
                        c.vy = 0.0f;
                    }
                }
                c.pos = next, c.yaw = newYaw;
            }
        }
    }
    vehicleRunsOverLife(dt);
    {   // (V2_CAR_TRACE=1: where it is, how fast, every second -- the headless check that it drives)
        static const bool trace = [] { const char *e = std::getenv("V2_CAR_TRACE"); return e && *e == '1'; }();
        static double atMs = 0.0;
        if (trace && simMs_ >= atMs) {
            atMs = simMs_ + 1000.0;
            std::printf("v2: car  trace t=%.0f s %s at (%.1f, %.1f) heading %.0f deg, %.0f km/h, steer %.2f, keys %d%d%d%d\n",
                        simMs_ * 0.001, c.on ? "DRIVEN" : "parked", double(c.pos.x), double(c.pos.z), double(c.yaw * kRadToDeg),
                        double(c.speed * 3.6f), double(c.steer), int(c.w), int(c.a), int(c.s), int(c.d)), std::fflush(stdout);
        }
    }
    c.spin += c.speed / sp.wheelR * dt;
    if (c.spin > 6.2831853f || c.spin < -6.2831853f) c.spin = std::fmod(c.spin, 6.2831853f);

    // YOU, IN IT: the body in its seat (the bot's aim and the meat find you there), the camera behind it -- turning as it
    // turns, the mouse looking round it
    if (c.on) {
        player_.pos = c.pos + Vec3(0.0f, 0.05f, 0.0f);
        player_.vy = 0.0f;
        yaw_ -= (c.yaw - yawWas) * kRadToDeg;
        const Vec3 mid = c.pos + Vec3(0.0f, sp.bodyUpVox * VOXEL_M, 0.0f);
        Vec3 cam = mid + Vec3(0.0f, sp.camUp, 0.0f) - forward() * sp.camBack;
        cam.y = std::max(cam.y, c.pos.y + 0.5f);
        pos_ = cam;
    }

    // ON A SLOPE IT LIES ON THE SLOPE (the open world: the ground under its four corners sets its pitch and roll; the hill
    // slows it going up and pulls it going down)
    if (c.world) {
        const Vec3 f = carForward(), sd(std::cos(c.yaw), 0.0f, -std::sin(c.yaw));
        const float L = std::max(0.6f, sp.wheelbase * 0.5f), Wd = std::max(0.4f, sp.halfWide * 0.8f);
        const float gf = carGroundY(c.pos.x + f.x * L, c.pos.z + f.z * L, c.pos.y, false);
        const float gb = carGroundY(c.pos.x - f.x * L, c.pos.z - f.z * L, c.pos.y, false);
        const float gl = carGroundY(c.pos.x + sd.x * Wd, c.pos.z + sd.z * Wd, c.pos.y, false);
        const float gr = carGroundY(c.pos.x - sd.x * Wd, c.pos.z - sd.z * Wd, c.pos.y, false);
        if (std::isfinite(gf) && std::isfinite(gb) && std::isfinite(gl) && std::isfinite(gr) && c.vy == 0.0f) {
            const float tp = std::atan2(gf - gb, 2.0f * L), tr = std::atan2(gl - gr, 2.0f * Wd);
            const float k = std::min(1.0f, 10.0f * dt);
            c.pitch += (std::clamp(tp, -0.7f, 0.7f) - c.pitch) * k;
            c.roll += (std::clamp(tr, -0.7f, 0.7f) - c.roll) * k;
        }
        c.speed -= 9.81f * std::sin(c.pitch) * dt * (std::fabs(c.speed) > 0.3f || c.on ? 1.0f : 0.0f);
    }

    // THE FIVE PIECES -- the body, then the wheels: each rolled by `spin` about its axle, the front two turned by `steer`
    Vec3 right, up, into;
    vehicleBasis(c.yaw, c.pitch, c.roll, &right, &up, &into);
    world_.publishProp(kCarSlot0, true, carBodyModel_, carBodySx_, carBodySy_, carBodySz_,
                       c.pos + up * (sp.bodyUpVox * VOXEL_M), right, up, into, false);
    const float cs = std::cos(c.spin), sn = std::sin(c.spin);
    for (int i = 0; i < 4; ++i) {
        const CarSpec::Hub &wh = sp.hub[i];
        const Vec3 at = c.pos + right * (wh.across * VOXEL_M) + into * (wh.along * VOXEL_M) + up * (wh.up * VOXEL_M);
        const float st = wh.front ? c.steer : 0.0f;
        const Vec3 iw = into * std::cos(st) + right * std::sin(st), rw = cross(up, iw);
        Vec3 u = up * cs - iw * sn, in = iw * cs + up * sn, r = rw;
        if (wh.across < 0.0f) r = r * -1.0f, in = in * -1.0f;   // (the far side's: turned about, its hub outward)
        if (wh.front) world_.publishProp(kCarSlot0 + 1 + i, true, carWheelModel_, carWheelSx_, carWheelSy_, carWheelSz_, at, r, u, in, false);
        else world_.publishProp(kCarSlot0 + 1 + i, true, carRearWheelModel_, carRearWheelSx_, carRearWheelSy_, carRearWheelSz_, at, r, u, in, false);
    }
    // THE TAIL PIPE'S SMOKE (user 2026-11-12: "can you create smoke out of the cars tail pipe at the bottom right of the
    // car"): the plane's smoke voxels (Particles::trail, the death poof's white), a thin plume from the back of the car,
    // low on its right -- a gentle puff idling, more on the throttle; none with the engine off
    {
        const Vec3 pipe = c.pos + right * (sp.halfWide * 0.55f) + into * (sp.halfLong * 0.98f) + up * 0.3f;
        if (c.on) {
            const float push = (c.w || c.s) ? 1.0f : 0.0f;
            c.trailAcc += dt * (18.0f + 55.0f * push + 2.0f * std::min(std::fabs(c.speed), 20.0f));
            const int n = std::min(int(c.trailAcc), 12);
            c.trailAcc -= float(int(c.trailAcc));
            particles_.trail(c.trailHave ? c.trailAt : pipe, pipe, n, simMs_, 0.3f);
        } else {
            c.trailAcc = 0.0f;
        }
        c.trailAt = pipe;
        c.trailHave = c.on;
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
    // ON A BRIDGE (world/app_bridge.cpp, user 2026-11-13): its deck's own smooth line, as a road's -- over the water too
    if (float by; bridgeDeckY(x, z, nearY, water ? 6.0f : 2.5f, &by)) return by;
    if (water) return surfaceAt(x, z, nullptr);
    // ON A ROAD, SMOOTH (user 2026-11-12: "the car is very bumpy on the road because of the shift in voxels. make the road
    // smooth for the car"): the paved road is the DEM rounded to 10 cm columns -- on any grade a stair of 10 cm steps
    // under the wheels. There the car rides the DEM itself (bilinear, the steps' own middle line: within 5 cm of the
    // drawn top); off the road the columns as before
    const double wx = double(x) + clip_.originX, wz = double(z) + clip_.originZ;
    // (+ one voxel: topAt's top is the column's top voxel's TOP -- (lround(h / 10 cm) + 1) x 10 cm)
    if (clip_.onRoad(wx, wz, 0.5)) return clip_.datumY + clip_.demHeightM(wx, wz) + ClipGround::kCell0;
    return clip_.topAt(x, z);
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
        if (mo >= 0) world_.publishProp(kCarSlot0 + i, false, mo, sx, sy, sz, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
    }
    if (carSpec_.plane() && carPropModel_ >= 0)   // (a plane's slot 1 is its propeller)
        world_.publishProp(kCarSlot0 + 1, false, carPropModel_, carPropSx_, carPropSy_, carPropSz_, pos_, Vec3(1, 0, 0),
                           Vec3(0, 1, 0), Vec3(0, 0, 1), false);
    world_.flushFlyerInstances();
    c.shown = false;
}

// IN FRONT OF YOU, FACING THE WAY YOU FACE, AND YOU IN IT. One at a time: a new one takes the last one's place.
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
    const float heading = (180.0f - yaw_) / kRadToDeg;   // (carEnter's own turn, backwards: it faces the way you face)
    const Vec3 f(std::sin(heading), 0.0f, std::cos(heading));
    const float d = std::max(sp.halfLong, sp.halfWide) + 2.5f;   // (far enough ahead that its nose, tail and wings clear you)
    Vec3 at = player_.pos + f * d;
    const float gy = carGroundY(at.x, at.z, at.y + 3.0f, sp.plane());
    if (!std::isfinite(gy)) return "no ground there";
    at.y = gy;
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
    c.yaw = heading;
    car_ = c;
    carEnter();
    if (sp.plane()) pitch_ = 0.0f;   // (it flies where you look: a look at the ground would dive it straight in)
    std::printf("v2: car -- %s %s spawned at (%.1f, %.1f, %.1f), body %d x %d x %d\n", sp.plane() ? "plane" : "car",
                name.c_str(), double(at.x), double(at.y), double(at.z), carBodySx_, carBodySy_, carBodySz_);
    std::fflush(stdout);
    return std::string(sp.plane() ? "plane: " : "car: ") + name + " -- " +
           (sp.plane() ? "W / S throttle, the mouse aims, A / D rudder; right click to get out"
                       : "W drives, S brakes and reverses, A / D steer; right click to get out");
}

// THE FLIGHT: arcade, but its numbers are the aircraft's (fly_m in its .vehicle -- rotate, cruise, top and stall speeds).
// W / S set the throttle; THE MOUSE AIMS -- the nose turns toward where you look, as fast as its airspeed lets it, and it
// banks into the turn; A / D are the rudder. Under its rotate speed the wheels keep it on the ground; under its stall
// speed in the air the wings give up and it sinks, nose down. It sets down on whatever is under it (water too): gently is
// a landing, hard (over 7 m/s down, or nose first) stops it dead.
void ForestApp::tickPlane(float dt) {
    Car &c = car_;
    const CarSpec &sp = carSpec_;
    constexpr float kG = 9.81f;
    // THROTTLE
    if (c.on && c.w) c.throttle = std::min(1.0f, c.throttle + 0.45f * dt);
    if (c.on && c.s) c.throttle = std::max(0.0f, c.throttle - 0.45f * dt);
    if (!c.on) c.throttle = std::max(0.0f, c.throttle - 0.3f * dt);
    // WHERE YOU AIM (the camera's look); out of it, straight ahead
    const Vec3 look = c.on ? forward() : Vec3(std::sin(c.yaw), 0.0f, std::cos(c.yaw));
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
        wantPitch = std::clamp(wantPitch, -0.9f, sp.climb);
        pitchRate = std::clamp((wantPitch - c.pitch) * 1.6f, -sp.turn, sp.turn) * std::max(auth, c.speed < sp.stall ? 0.6f : 0.0f);
    }
    // THE WINGS ROCK (user 2026-11-14: "make the plane tilt left and right as its flying through the air to add more
    // movement"): two slow swells out of step (5.3 s and 2.1 s), ~10 degrees at most (7 was too little -- headless
    // 11-14), as air under the wings -- all of it from cruise, none on the ground; the bank nudges the heading a little, as
    // a bank does (the aim pulls it back)
    const double ts = simMs_ * 0.001;
    const float rock = c.air ? auth * (0.12f * float(std::sin(ts * 1.1855)) + 0.06f * float(std::sin(ts * 2.992 + 1.3))) : 0.0f;
    if (c.air) yawRate += rock * 0.12f * sp.turn;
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
        Vec3 cam = mid + Vec3(0.0f, sp.camUp, 0.0f) - forward() * sp.camBack;
        const float cg = carGroundY(cam.x, cam.z, cam.y + 5.0f, true);
        if (std::isfinite(cg)) cam.y = std::max(cam.y, cg + 1.0f);
        pos_ = cam;
    }
    world_.publishProp(kCarSlot0, true, carBodyModel_, carBodySx_, carBodySy_, carBodySz_, mid, right, up, into, false);
    // THE PROPELLER (user 2026-11-12: "make the planes propeler spin off the grid"): its own model on the hub, turned
    // about the long axis every frame by a smooth angle -- idle ~4 turns a second, ~11 at full throttle (a real one's 40
    // would strobe at 60 fps); it winds down with the engine off
    if (carPropModel_ >= 0) {
        const float rps = c.on ? 4.0f + 7.0f * c.throttle : 0.0f;
        c.propRps += (rps - c.propRps) * std::min(1.0f, 1.5f * dt);
        c.propAngle = std::fmod(c.propAngle + c.propRps * 6.2831853f * dt, 6.2831853f);
        const float ca = std::cos(c.propAngle), sa = std::sin(c.propAngle);
        const Vec3 pr = right * ca + up * sa, pu = up * ca - right * sa;
        const Vec3 hub = c.pos + right * (sp.propAcross * VOXEL_M) + into * (sp.propAlong * VOXEL_M) + up * (sp.propUp * VOXEL_M);
        world_.publishProp(kCarSlot0 + 1, true, carPropModel_, carPropSx_, carPropSy_, carPropSz_, hub, pr, pu, into, false);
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
    // (the propeller: its few voxels go with the rest's smoke -- not drawn)
    if (carBodyModel_ >= 0)
        world_.publishProp(kCarSlot0, false, carBodyModel_, carBodySx_, carBodySy_, carBodySz_, mid, right, up, into, false);
    if (carPropModel_ >= 0)
        world_.publishProp(kCarSlot0 + 1, false, carPropModel_, carPropSx_, carPropSy_, carPropSz_, mid, right, up, into, false);
    world_.flushFlyerInstances();
    // THE FIREBALL'S SMOKE: the poof, and a thick column of the trail's smoke off the wreck
    for (int k = 0; k < 4; ++k)
        particles_.deathBurst(mid + Vec3((k & 1 ? 1.5f : -1.5f), 0.5f * float(k), (k & 2 ? 1.5f : -1.5f)), simMs_);
    particles_.trail(mid, mid + Vec3(0.0f, 6.0f, 0.0f), 140, simMs_, 2.5f);
    toolSfx_.knock();
    std::printf("v2: plane -- WRECKED: the %s broke into %d piece(s)\n", sp.name.c_str(), pieces);
    std::fflush(stdout);
    const bool aboard = c.on;
    // THE PLANE IS GONE (an open-world /plane: as a level opening takes it -- tickCar's own reset)
    c.on = false;
    c.w = c.s = c.a = c.d = c.q = c.e = false;
    c.shown = false;
    carScript_.clear();
    c = Car{};
    if (aboard) {
        // YOU, WHERE IT CAME DOWN -- and dead
        player_.pos = Vec3(at.x, at.y + 0.05f, at.z);
        player_.vy = 0.0f;
        pos_ = player_.eyePosition();
        vitals_.hurt(100000, "your plane crashed", /*bypass=*/true);
    }
}

// THE ENGINE NOTE (user 2026-11-12: "add high quality sounds to the car and plane"): loops cut from real recordings
// (game/sound/vehicles -- Sonniss GDC: Pole Position's Porsche 911 SC onboard, the 930's flat six; Sound Spark's Cessna
// 172 in flight; ShapingWaves' Boeing 757 in cruise), two takes crossfaded by the engine speed and each resampled to it,
// so a rev is the real engine at a nearby rpm rather than one take stretched. Silent out of the vehicle.
void ForestApp::tickVehicleSound(float dt) {
    Car &c = car_;
    const CarSpec &sp = carSpec_;
    const bool here = c.placed && c.on;
    const std::string kind = !here ? vehSndKind_ : !sp.plane() ? "car" : sp.name == "a320" ? "jet" : "prop";
    if (here && kind != vehSndKind_) {
        vehSndKind_ = kind;
        const std::string d = opt_.soundDir + "/vehicles/";
        const float g = 0.9f * opt_.sfx;
        vehLow_.stop();
        vehHigh_.stop();
        if (kind == "car") {
            vehLow_.open(audio_, d + "car_low.wav", g);
            vehHigh_.open(audio_, d + "car_high.wav", g);
        } else if (kind == "prop") {
            vehLow_.open(audio_, d + "prop_low.wav", g);
            vehHigh_.open(audio_, d + "prop_high.wav", g);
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
    } else if (here && kind == "prop") {
        // THE PROPELLER: the governor holds the rpm, the throttle sets it -- idle on the low take, cruise on the high
        const float want = 58.0f + 56.0f * c.throttle;
        if (c.rpmHz < 50.0f) c.rpmHz = 58.0f;
        c.rpmHz += (want - c.rpmHz) * std::min(1.0f, 2.0f * dt);
        const float hz = c.rpmHz;
        const float h = std::clamp((hz - 66.0f) / 36.0f, 0.0f, 1.0f);
        rLow = hz / 58.0f, rHigh = hz / 109.0f;
        low = 0.85f * std::sqrt(1.0f - h), high = (0.7f + 0.3f * c.throttle) * std::sqrt(h);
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

}   // namespace v2
