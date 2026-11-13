// ---------------------------------------------------------------------------
// app_mapedit.cpp -- the BODIES of the ForestApp methods declared in player/app_mapedit.inl: THE MAP EDITOR.
//
// (user 2026-11-12, fps.bat: "make fps.bat designed to be a level editor when pressing a certain key. it takes me out of
//  the gameplay element and puts me into map design mode where I can select objects, and move them around the map and
//  rotate them")
//
// Read the .inl first. The objects' model axes are the flyer models' (World::addFlyerModel): x across, y up, z along --
// drawn as the car's body is, `into` = -forward.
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
constexpr float kEditRadToDeg = 57.2957795f;
constexpr float kEditReachM = 250.0f;        // the crosshair finds objects and floor this far
constexpr float kEditTurnNotch = 15.0f;      // degrees a wheel notch
constexpr float kEditTurnRate = 90.0f;       // degrees a second, Q / E held
constexpr float kEditLiftM = 0.15f;          // a held one rides this far off the floor (it reads as picked up)
constexpr float kEditFlyMul = 0.35f;         // the flight speed the editor starts at (the wood's x10 walk is a lot of 64 m)
constexpr size_t kEditUndoMax = 64;

// THE CATALOG WHEN THERE IS NO editor.txt -- [1]..[9]
struct EditDefault { const char *name, *file; };
constexpr EditDefault kEditDefaults[] = {
    {"barrel", "game/assets/decoration/barrel_1.vox"},
    {"keg", "game/assets/decoration/barrel_2.vox"},
    {"chest", "library/props/chest_treasure_01.vox"},
    {"log", "game/assets/decoration/log.vox"},
    {"boulder", "library/rocks/037_boulder_140cm.vox"},
    {"big-boulder", "library/rocks/061_boulder_260cm.vox"},
    {"huge-boulder", "library/rocks/085_boulder_460cm.vox"},
    {"pine", "game/assets/decoration/pine_skinny.vox"},
    {"cabin", "game/assets/build/cozy_cabin.vox"},
};

Vec3 editFwd(float yaw) { return Vec3(std::sin(yaw), 0.0f, std::cos(yaw)); }

// THE RAY AGAINST A TURNED BOX, slab by slab in the box's own frame (carClick's): the entry distance, or -1
float rayBox(const Vec3 &o, const Vec3 &d, const Vec3 &c, const Vec3 ax[3], const float half[3], float reach) {
    float t0 = 0.0f, t1 = reach;
    for (int i = 0; i < 3; ++i) {
        const float e = dot(ax[i], c - o), fd = dot(ax[i], d);
        if (std::fabs(fd) < 1e-6f) {
            if (std::fabs(e) > half[i]) return -1.0f;
            continue;
        }
        float ta = (e - half[i]) / fd, tb = (e + half[i]) / fd;
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta), t1 = std::min(t1, tb);
        if (t0 > t1) return -1.0f;
    }
    return t0;
}
}   // namespace

std::string ForestApp::editLevelBase() const {
    const char *env = std::getenv("V2_LEVEL_VOX");
    if (!env || !*env) return std::string();
    std::string path = asset(env);
    const size_t dot = path.find_last_of('.');
    if (dot != std::string::npos) path.resize(dot);
    return path;
}

ForestApp::EditObj *ForestApp::editObjAt(int i) {
    return i >= 0 && i < int(editObjs_.size()) ? &editObjs_[size_t(i)] : nullptr;
}

void ForestApp::editSay(const std::string &s) {
    editNote_ = s;
    editNoteAtMs_ = simMs_;
    std::printf("v2: editor -- %s\n", s.c_str()), std::fflush(stdout);
}

// ONE KIND'S MODEL, the first time it is needed -- its colours FORCED onto the nearest the world holds, as the car's and
// the barrels' are (a colour minted into a private table was drawn as a stranger)
bool ForestApp::editLoadKind(int k) {
    if (k < 0 || k >= int(editKinds_.size())) return false;
    EditKind &K = editKinds_[size_t(k)];
    if (K.tried) return K.model >= 0;
    K.tried = true;
    VoxModel mo;
    std::string err;
    if (!voxLoad(asset(K.file), &mo, &err)) {
        std::printf("v2: editor -- %s (%s) did not load: %s\n", K.name.c_str(), K.file.c_str(), err.c_str());
        std::fflush(stdout);
        return false;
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
    K.model = world_.addFlyerModel(mo, "editor " + K.name, &K.sx, &K.sy, &K.sz, /*keepVoxels=*/true, 0);   // (its voxels: the hitbox)
    world_.forcedColour_.resize(forcedWas);
    return K.model >= 0;
}

// THE CATALOG (<level dir>/editor.txt: "name file" lines, else kEditDefaults) AND THE LEVEL'S OBJECTS (<level>.props)
void ForestApp::loadEditor() {
    editTried_ = true;
    const std::string base = editLevelBase();
    if (base.empty()) return;
    editKinds_.clear();
    {
        std::string dir = base;
        const size_t slash = dir.find_last_of("/\\");
        dir.resize(slash == std::string::npos ? 0 : slash + 1);
        if (FILE *f = std::fopen((dir + "editor.txt").c_str(), "r")) {
            char line[512], name[64], file[400];
            while (std::fgets(line, sizeof line, f))
                if (line[0] != '#' && std::sscanf(line, "%63s %399s", name, file) == 2) {
                    EditKind k;
                    k.name = name, k.file = file;
                    editKinds_.push_back(k);
                }
            std::fclose(f);
        }
        if (editKinds_.empty())
            for (const EditDefault &d : kEditDefaults) {
                EditKind k;
                k.name = d.name, k.file = d.file;
                editKinds_.push_back(k);
            }
    }
    editObjs_.clear();
    int n = 0, lost = 0;
    if (FILE *f = std::fopen((base + ".props").c_str(), "r")) {
        char line[512], kind[64], map[64];
        float x = 0.0f, z = 0.0f, yawDeg = 0.0f;
        while (std::fgets(line, sizeof line, f)) {
            if (line[0] == '#' || std::sscanf(line, "%63s %63s %f %f %f", kind, map, &x, &z, &yawDeg) != 5) continue;
            int k = -1;
            for (int i = 0; i < int(editKinds_.size()); ++i)
                if (editKinds_[size_t(i)].name == kind) k = i;
            const World::LevelMap *m = world_.findLevelMap(map);
            if (k < 0 || !m || !editLoadKind(k) || int(editObjs_.size()) >= kEditSlots) {
                ++lost;
                continue;
            }
            EditObj o;
            o.kind = k;
            o.pos = Vec3(world_.levelMapMinX(*m) + x, world_.levelSpawn().y, world_.levelMapMinZ(*m) + z);
            const float gy = levelGroundY(o.pos.x, o.pos.z, o.pos.y);
            if (std::isfinite(gy)) o.pos.y = gy;
            o.yaw = yawDeg / kEditRadToDeg;
            editObjs_.push_back(o);
            ++n;
        }
        std::fclose(f);
    }
    std::printf("v2: editor -- %d kinds in the catalog, %d object(s) placed from %s.props%s\n", int(editKinds_.size()), n,
                base.c_str(), lost ? " (some named a kind or map this level has not -- skipped)" : "");
    std::fflush(stdout);
}

// EVERY CHANGE IS WRITTEN AT ONCE: <level>.props, and the car's spot in <level>.car
void ForestApp::saveEditor() {
    const std::string base = editLevelBase();
    if (base.empty() || world_.levelMaps().empty()) return;
    auto local = [&](const Vec3 &p, const World::LevelMap **m) {
        const World::LevelMap *at = world_.levelMapAt(p.x, p.z);
        *m = at ? at : &world_.levelMaps().front();
        return Vec3(p.x - world_.levelMapMinX(**m), 0.0f, p.z - world_.levelMapMinZ(**m));
    };
    if (FILE *f = std::fopen((base + ".props").c_str(), "w")) {
        std::fprintf(f, "# the map editor's objects (fps.bat: [Tab]) -- kind map x z yawdeg, metres from that map's corner. "
                        "Written by the game on every change (player/app_mapedit.cpp)\n");
        for (const EditObj &o : editObjs_) {
            const World::LevelMap *m = nullptr;
            const Vec3 l = local(o.pos, &m);
            std::fprintf(f, "%s %s %.2f %.2f %.1f\n", editKinds_[size_t(o.kind)].name.c_str(), m->name.c_str(), double(l.x),
                         double(l.z), double(o.yaw * kEditRadToDeg));
        }
        std::fclose(f);
    }
    if (car_.placed) {
        if (FILE *f = std::fopen((base + ".car").c_str(), "w")) {
            const World::LevelMap *m = nullptr;
            const Vec3 l = local(car_.pos, &m);
            std::fprintf(f, "# the drivable vehicle (player/app_car.cpp): map x z dirx dirz [vehicle] -- metres from the map corner "
                            "(last moved in the map editor)\n");
            std::fprintf(f, "%s %.2f %.2f %.4f %.4f%s%s\n", m->name.c_str(), double(l.x), double(l.z), double(std::sin(car_.yaw)),
                         double(std::cos(car_.yaw)), carSpec_.name == "car" ? "" : " ", carSpec_.name == "car" ? "" : carSpec_.name.c_str());
            std::fclose(f);
        }
    }
}

void ForestApp::editSnap() {
    EditSnap s;
    s.objs = editObjs_;
    s.carPos = car_.pos, s.carYaw = car_.yaw;
    editUndo_.push_back(std::move(s));
    if (editUndo_.size() > kEditUndoMax) editUndo_.erase(editUndo_.begin());
}

// THE CROSSHAIR'S POINT ON THE FLOOR: the first solid voxel along the look, then the top of the ground there
bool ForestApp::editAim(Vec3 *floor) const {
    const Vec3 o = pos_, d = forward();
    for (float t = 0.2f; t < kEditReachM; t += 0.05f) {
        const Vec3 p = o + d * t;
        if (!world_.levelSolidAtM(p)) continue;
        const float gy = levelGroundY(p.x, p.z, p.y);
        *floor = Vec3(p.x, std::isfinite(gy) ? gy : p.y, p.z);
        return true;
    }
    return false;
}

// THE OBJECT THE CROSSHAIR IS ON: the nearest box the look enters (the car's own box, the objects' model boxes)
int ForestApp::editPick(float *tOut) const {
    const Vec3 o = pos_, d = forward(), up(0.0f, 1.0f, 0.0f);
    int best = kEditNone;
    float bestT = kEditReachM;
    if (car_.placed) {
        const Vec3 f = editFwd(car_.yaw);
        const Vec3 ax[3] = {f, Vec3(f.z, 0.0f, -f.x), up};
        const float half[3] = {carSpec_.halfLong, carSpec_.halfWide, carSpec_.halfTall};
        const float t = rayBox(o, d, car_.pos + up * carSpec_.halfTall, ax, half, bestT);
        if (t >= 0.0f && t < bestT) bestT = t, best = kEditCar;
    }
    for (int i = 0; i < int(editObjs_.size()); ++i) {
        const EditObj &ob = editObjs_[size_t(i)];
        const EditKind &K = editKinds_[size_t(ob.kind)];
        if (K.model < 0) continue;
        const Vec3 f = editFwd(ob.yaw);
        const Vec3 ax[3] = {Vec3(f.z, 0.0f, -f.x), up, f};
        const float half[3] = {K.sx * VOXEL_M * 0.5f, K.sy * VOXEL_M * 0.5f, K.sz * VOXEL_M * 0.5f};
        const float t = rayBox(o, d, ob.pos + up * half[1], ax, half, bestT);
        if (t >= 0.0f && t < bestT) bestT = t, best = i;
    }
    if (tOut) *tOut = bestT;
    return best;
}

// THE HELD ONE IS CARRIED, as a physics gun carries: the point you took it by stays editGrabD_ ahead of you along your
// look (level), so turning swings it round you and flying carries it -- a drag across a plane at the grab's height jumped
// it under your feet the moment you looked down at something you took at eye level
bool ForestApp::editDragAim(Vec3 *at) const {
    const Vec3 f = forward();
    Vec3 flat(f.x, 0.0f, f.z);
    if (lengthSq(flat) < 1e-6f) return false;   // (straight up or down: it stays put)
    flat = normalize(flat);
    const Vec3 p = pos_ + flat * editGrabD_;
    const EditObj *o = editHeld_ >= 0 && editHeld_ < int(editObjs_.size()) ? &editObjs_[size_t(editHeld_)] : nullptr;
    *at = Vec3(p.x, editHeld_ == kEditCar ? car_.pos.y : o ? o->pos.y - kEditLiftM : p.y, p.z);
    return true;
}

void ForestApp::toggleEditor() {
    if (!editOn_) {
        if (car_.on) carExit();
        if (!editTried_) loadEditor();
        editOn_ = true;
        editHeld_ = editHover_ = kEditNone;
        editFlyMulWas_ = player_.flySpeedMul;
        player_.fly = true;
        player_.flySpeedMul = kEditFlyMul;
        player_.vy = 0.0f;
        editSay("MAP EDITOR -- tab to play");
        return;
    }
    if (editHeld_ != kEditNone) {   // (a held one is set down where it is)
        editHeld_ = kEditNone;
        saveEditor();
    }
    editOn_ = false;
    editHover_ = kEditNone;
    player_.fly = false;
    player_.flySpeedMul = editFlyMulWas_;
    player_.vy = 0.0f;
    // DOWN ONTO THE FLOOR UNDER YOU -- not a fall from where you flew (or back to the spawn, off the map)
    float gy = std::numeric_limits<float>::quiet_NaN();
    for (float y = player_.pos.y; y > world_.levelSpawn().y - 12.0f && !std::isfinite(gy); y -= 7.5f)
        gy = levelGroundY(player_.pos.x, player_.pos.z, y);
    if (std::isfinite(gy) && world_.levelMapAt(player_.pos.x, player_.pos.z)) player_.pos.y = gy;
    else player_.pos = world_.levelSpawn();
    player_.onGround = true;
    pos_ = player_.eyePosition();
    editSay("back to play -- tab for the map editor");
}

bool ForestApp::editKey(const Falcor::KeyboardEvent &e) {
    using Falcor::KeyboardEvent;
    const bool press = e.type == KeyboardEvent::Type::KeyPressed;
    // [TAB]: ON AND OFF, in a level (fps.bat) -- never in the players' build
    if (e.key == Input::Key::Tab && world_.levelOn() && !consoleOpen_ && !menuOpen_ && !opt_.playerBuild && !craftOpen_) {
        if (press) toggleEditor();
        return true;
    }
    if (!editOn_ || consoleOpen_ || menuOpen_) return false;
    const uint32_t k = uint32_t(e.key);
    // [1]..[9]: A NEW ONE FROM THE CATALOG, already in hand
    if (k >= uint32_t(Input::Key::Key1) && k <= uint32_t(Input::Key::Key9)) {
        const int kind = int(k - uint32_t(Input::Key::Key1));
        if (!press) return true;
        if (editHeld_ != kEditNone) return true;   // (set the held one down first)
        if (kind >= int(editKinds_.size())) return true;
        if (int(editObjs_.size()) >= kEditSlots) {
            editSay("the map is full -- " + std::to_string(kEditSlots) + " objects");
            return true;
        }
        if (!editLoadKind(kind)) {
            editSay(editKinds_[size_t(kind)].name + " did not load");
            return true;
        }
        Vec3 at;
        if (!editAim(&at)) {
            const Vec3 f = forward();
            at = player_.pos + normalize(Vec3(f.x, 0.0f, f.z)) * 6.0f;
            const float gy = levelGroundY(at.x, at.z, player_.pos.y);
            if (std::isfinite(gy)) at.y = gy;
        }
        editSnap();
        EditObj o;
        o.kind = kind;
        o.pos = at;
        const Vec3 f = forward();
        o.yaw = std::atan2(f.x, f.z);   // (facing the way you look)
        editObjs_.push_back(o);
        editHeld_ = int(editObjs_.size()) - 1;
        editHeldNew_ = true;
        editHeldWasPos_ = o.pos, editHeldWasYaw_ = o.yaw;
        editGrabOff_ = Vec3(0.0f, 0.0f, 0.0f);
        editGrabD_ = std::max(3.0f, std::hypot(at.x - pos_.x, at.z - pos_.z));   // (carried as far off as it was made)
        editSay("new " + editKinds_[size_t(kind)].name + " -- left click to set it down");
        return true;
    }
    // [DELETE] / [BACKSPACE]: THE HELD ONE, else the one the crosshair is on
    if (e.key == Input::Key::Del || e.key == Input::Key::Backspace) {
        if (!press) return true;
        const int t = editHeld_ != kEditNone ? editHeld_ : editPick();
        if (t == kEditCar) {
            editSay("the bus stays -- move it instead");
            return true;
        }
        if (!editObjAt(t)) return true;
        if (!(editHeld_ == t && editHeldNew_)) {
            if (editHeld_ == t) {   // (the snapshot is from before the pick: put it back first, so undo restores it there)
                editObjs_[size_t(t)].pos = editHeldWasPos_, editObjs_[size_t(t)].yaw = editHeldWasYaw_;
            } else {
                editSnap();
            }
        } else if (!editUndo_.empty()) {
            editUndo_.pop_back();   // (a new one, never set down: as if it was never made)
        }
        const std::string name = editKinds_[size_t(editObjs_[size_t(t)].kind)].name;
        editObjs_.erase(editObjs_.begin() + t);
        editHeld_ = editHover_ = kEditNone;
        saveEditor();
        editSay("removed the " + name);
        return true;
    }
    // CTRL+Z: THE LAST CHANGE UNDONE
    if (e.key == Input::Key::Z && e.hasModifier(Input::Modifier::Ctrl)) {
        if (!press) return true;
        if (editUndo_.empty()) {
            editSay("nothing to undo");
            return true;
        }
        EditSnap s = std::move(editUndo_.back());
        editUndo_.pop_back();
        editObjs_ = std::move(s.objs);
        car_.pos = s.carPos, car_.yaw = s.carYaw;
        editHeld_ = editHover_ = kEditNone;
        saveEditor();
        editSay("undone");
        return true;
    }
    // THE PLAY KEYS ARE NOT THE EDITOR'S: no throw, reload, menus, respawn or landing (the hotbar's digits are above)
    switch (e.key) {
    case Input::Key::Q: case Input::Key::E: case Input::Key::R: case Input::Key::G: case Input::Key::F:
    case Input::Key::X: case Input::Key::B: case Input::Key::Key0:
        return true;
    default:
        return false;
    }
}

bool ForestApp::editMouse(const Falcor::MouseEvent &e) {
    using Falcor::MouseEvent;
    if (!editOn_ || menuOpen_ || consoleOpen_ || pauseOpen_) return false;
    if (e.type == MouseEvent::Type::Move) return false;
    if (e.type == MouseEvent::Type::Wheel) {
        const float notch = e.wheelDelta.y != 0.0f ? e.wheelDelta.y : e.wheelDelta.x;
        const float s = notch > 0.0f ? 1.0f : notch < 0.0f ? -1.0f : 0.0f;
        if (editHeld_ == kEditCar) car_.yaw += s * kEditTurnNotch / kEditRadToDeg;
        else if (EditObj *o = editObjAt(editHeld_)) o->yaw += s * kEditTurnNotch / kEditRadToDeg;
        else player_.nudgeFlySpeed(s);   // (nothing held: the flight speed, as flying anywhere)
        return true;
    }
    if (e.type != MouseEvent::Type::ButtonDown) return true;
    if (!looking_) {   // (the click that takes the pointer is only that)
        setCapture(true);
        return true;
    }
    if (e.button == Input::MouseButton::Left) {
        if (editHeld_ != kEditNone) {   // SET DOWN
            const std::string name = editHeld_ == kEditCar ? carSpec_.name : editKinds_[size_t(editObjs_[size_t(editHeld_)].kind)].name;
            if (EditObj *o = editObjAt(editHeld_)) {
                const float gy = levelGroundY(o->pos.x, o->pos.z, o->pos.y);
                if (std::isfinite(gy)) o->pos.y = gy;
            }
            editHeld_ = kEditNone;
            editHeldNew_ = false;
            saveEditor();
            editSay("set the " + name + " down");
            return true;
        }
        float tHit = 0.0f;
        const int p = editPick(&tHit);   // PICK UP
        if (p == kEditNone) return true;
        editSnap();
        editHeld_ = p;
        editHeldNew_ = false;
        const Vec3 at = p == kEditCar ? car_.pos : editObjs_[size_t(p)].pos;
        editHeldWasPos_ = at;
        editHeldWasYaw_ = p == kEditCar ? car_.yaw : editObjs_[size_t(p)].yaw;
        // (TAKEN BY THE POINT THE LOOK ENTERED IT: carried that far ahead of you, that far from its middle -- the floor's
        //  point along the look is behind it, and was the first grab's mistake: the bus jumped half the map)
        const Vec3 grab = pos_ + forward() * tHit;
        editGrabD_ = std::max(1.5f, std::hypot(grab.x - pos_.x, grab.z - pos_.z));
        editGrabOff_ = Vec3(at.x - grab.x, 0.0f, at.z - grab.z);
        editSay("picked up the " + (p == kEditCar ? carSpec_.name : editKinds_[size_t(editObjs_[size_t(p)].kind)].name));
        return true;
    }
    if (e.button == Input::MouseButton::Right && editHeld_ != kEditNone) {   // PUT BACK
        if (editHeld_ == kEditCar) {
            car_.pos = editHeldWasPos_, car_.yaw = editHeldWasYaw_;
        } else if (editHeldNew_) {
            editObjs_.erase(editObjs_.begin() + editHeld_);
        } else if (EditObj *o = editObjAt(editHeld_)) {
            o->pos = editHeldWasPos_, o->yaw = editHeldWasYaw_;
        }
        if (!editUndo_.empty()) editUndo_.pop_back();   // (nothing changed after all)
        editHeld_ = kEditNone;
        editHeldNew_ = false;
        editSay("put back");
        return true;
    }
    return true;
}

// -- THE HITBOXES (user 2026-11-12: "give the bus hitbox. everything should have a hitbox on fps.bat") ----------------
// ONE OBJECT'S VOXELS, TURNED TO ITS YAW, IN A WORLD-AXIS GRID: every solid model voxel is stamped at four points across
// its footprint (a quarter voxel in from each side) -- a one-voxel wall turned 45 degrees comes out unbroken, a single
// centre sample left holes in it. Its height rows are the model's own (the yaw only turns it about the vertical).
void ForestApp::editBuildCollider(EditCollider *c, int model, int msx, int msy, int msz, const Vec3 &pos, float yaw,
                                  float bottomY) {
    c->ok = false;
    c->model = model, c->pos = pos, c->yaw = yaw;
    const std::vector<uint8_t> &mv = world_.flyerVoxels(model);
    static int said = 0;   // (the first few builds, said -- the check that the voxels were kept)
    if (model < 0 || msx <= 0 || msy <= 0 || msz <= 0 || mv.size() != size_t(msx) * size_t(msy) * size_t(msz)) {
        if (said < 12) ++said, std::printf("v2: editor -- NO hitbox for model %d: %zu voxels kept, %d x %d x %d wanted\n", model,
                                           mv.size(), msx, msy, msz), std::fflush(stdout);
        return;
    }
    const Vec3 up(0.0f, 1.0f, 0.0f);
    const Vec3 into = editFwd(yaw) * -1.0f, right = cross(up, into);
    const Vec3 centre = pos + up * (float(msy) * VOXEL_M * 0.5f);
    const Vec3 o = centre - right * (float(msx) * VOXEL_M * 0.5f) - into * (float(msz) * VOXEL_M * 0.5f);   // model (0, *, 0)
    float minX = 1e30f, maxX = -1e30f, minZ = 1e30f, maxZ = -1e30f;
    for (int k = 0; k < 4; ++k) {
        const Vec3 q = o + right * (float((k & 1) * msx) * VOXEL_M) + into * (float((k >> 1) * msz) * VOXEL_M);
        minX = std::min(minX, q.x), maxX = std::max(maxX, q.x), minZ = std::min(minZ, q.z), maxZ = std::max(maxZ, q.z);
    }
    c->tx = std::floor(minX / VOXEL_M) * VOXEL_M - VOXEL_M;
    c->tz = std::floor(minZ / VOXEL_M) * VOXEL_M - VOXEL_M;
    c->sx = int(std::ceil((maxX - c->tx) / VOXEL_M)) + 2;
    c->sz = int(std::ceil((maxZ - c->tz) / VOXEL_M)) + 2;
    c->sy = msy;
    c->baseY = bottomY;
    // (room for every yaw at once, so a turn never moves the buffers a Solid handed out this frame points at)
    const int diag = int(std::ceil(std::sqrt(float(msx) * float(msx) + float(msz) * float(msz)))) + 4;
    c->vol.reserve(size_t(diag) * size_t(diag) * size_t(msy));
    c->col.reserve(size_t(diag) * size_t(diag));
    c->vol.assign(size_t(c->sx) * size_t(c->sz) * size_t(msy), 0);
    c->col.assign(size_t(c->sx) * size_t(c->sz), 0);
    const size_t plane = size_t(c->sx) * size_t(c->sz);
    for (int y = 0; y < msy; ++y)
        for (int z = 0; z < msz; ++z)
            for (int x = 0; x < msx; ++x) {
                const uint8_t v = mv[size_t(x) + size_t(z) * size_t(msx) + size_t(y) * size_t(msx) * size_t(msz)];
                if (!v) continue;
                for (int s = 0; s < 4; ++s) {
                    const float a = (s & 1) ? 0.75f : 0.25f, b = (s & 2) ? 0.75f : 0.25f;
                    const Vec3 p = o + right * ((float(x) + a) * VOXEL_M) + into * ((float(z) + b) * VOXEL_M);
                    const int ix = int(std::floor((p.x - c->tx) / VOXEL_M)), iz = int(std::floor((p.z - c->tz) / VOXEL_M));
                    if (ix < 0 || iz < 0 || ix >= c->sx || iz >= c->sz) continue;
                    const size_t q = size_t(ix) + size_t(iz) * size_t(c->sx);
                    c->vol[q + size_t(y) * plane] = v;
                    if (c->col[q] < y + 1) c->col[q] = int16_t(y + 1);
                }
            }
    c->ok = true;
    if (said < 12) {
        ++said;
        size_t solid = 0;
        for (uint8_t v : c->vol) solid += v != 0;
        std::printf("v2: editor -- hitbox for model %d: %d x %d x %d at (%.1f, %.1f), %zu solid\n", model, c->sx, c->sy, c->sz,
                    double(c->tx), double(c->tz), solid), std::fflush(stdout);
    }
}

// ONCE A FRAME (tickEditor): every object that moved since its grid was built, and the car -- a held one waits for its
// setting down
void ForestApp::editRefreshColliders() {
    if (editCol_.size() != editObjs_.size()) editCol_.resize(editObjs_.size());
    for (int i = 0; i < int(editObjs_.size()); ++i) {
        const EditObj &o = editObjs_[size_t(i)];
        EditCollider &c = editCol_[size_t(i)];
        if (editOn_ && editHeld_ == i) {
            c.ok = false;
            continue;
        }
        const EditKind &K = editKinds_[size_t(o.kind)];
        if (c.ok && c.model == K.model && c.pos.x == o.pos.x && c.pos.y == o.pos.y && c.pos.z == o.pos.z && c.yaw == o.yaw) continue;
        editBuildCollider(&c, K.model, K.sx, K.sy, K.sz, o.pos, o.yaw, o.pos.y);
    }
    if (car_.placed && carBodyModel_ >= 0) {
        if (editOn_ && editHeld_ == kEditCar) {
            carCol_.ok = false;
        } else if (!carCol_.ok || carCol_.model != carBodyModel_ || std::fabs(carCol_.pos.x - car_.pos.x) > 0.02f ||
                   std::fabs(carCol_.pos.y - car_.pos.y) > 0.02f || std::fabs(carCol_.pos.z - car_.pos.z) > 0.02f ||
                   std::fabs(carCol_.yaw - car_.yaw) > 0.003f) {
            // (the body's bottom row: its middle is bodyUpVox over the ground)
            const float bottom = car_.pos.y + carSpec_.bodyUpVox * VOXEL_M - float(carBodySy_) * VOXEL_M * 0.5f;
            editBuildCollider(&carCol_, carBodyModel_, carBodySx_, carBodySy_, carBodySz_, car_.pos, car_.yaw, bottom);
        }
    }
}


void ForestApp::editSolids(std::vector<Solid> *out, float reachM, const Vec3 &at, bool withCar) const {
    if (!world_.levelOn()) return;
    auto add = [&](const EditCollider &c) {
        if (!c.ok) return;
        const float hx = float(c.sx) * VOXEL_M * 0.5f, hz = float(c.sz) * VOXEL_M * 0.5f;
        const float dx = std::max(0.0f, std::fabs(at.x - (c.tx + hx)) - hx), dz = std::max(0.0f, std::fabs(at.z - (c.tz + hz)) - hz);
        if (dx * dx + dz * dz > reachM * reachM) return;
        // A BUILDING'S RECIPE (ForestApp::houseSolid, World::levelSolid): its floors are stood on, its walls stop you,
        // voxel by voxel
        Solid s;
        s.interior = true;
        s.standable = true;
        s.hx = hx, s.hz = hz;
        s.cx = c.tx + hx, s.cz = c.tz + hz;
        s.top = c.baseY + float(c.sy) * VOXEL_M;
        s.col = c.col.data();
        s.msx = int16_t(c.sx), s.msz = int16_t(c.sz);
        s.vol = c.vol.data();
        s.vsy = int16_t(c.sy);
        s.yaw = 0;
        s.tx = c.tx, s.tz = c.tz;
        s.baseY = c.baseY;
        out->push_back(s);
    };
    for (const EditCollider &c : editCol_) add(c);
    if (withCar) add(carCol_);
}

bool ForestApp::editSolidAtM(const Vec3 &p, bool withCar) const {
    auto hit = [&](const EditCollider &c) {
        if (!c.ok) return false;
        const int x = int(std::floor((p.x - c.tx) / VOXEL_M)), z = int(std::floor((p.z - c.tz) / VOXEL_M));
        const int y = int(std::floor((p.y - c.baseY) / VOXEL_M));
        if (x < 0 || z < 0 || y < 0 || x >= c.sx || z >= c.sz || y >= c.sy) return false;
        return c.vol[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz)] != 0;
    };
    for (const EditCollider &c : editCol_)
        if (hit(c)) return true;
    return withCar && hit(carCol_);
}

void ForestApp::tickEditor(float dt) {
    if (!world_.levelOn()) {
        if (editOn_) {
            editOn_ = false;
            player_.fly = false;
            player_.flySpeedMul = editFlyMulWas_;
        }
        for (int i = 0; i < editShownN_; ++i)
            world_.publishProp(kEditSlot0 + i, false, 0, 1, 1, 1, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        if (editShownN_ > 0) world_.flushFlyerInstances();
        editShownN_ = 0;
        return;
    }
    if (!editTried_) loadEditor();
    dt = std::clamp(dt, 0.0f, 0.05f);
    if (editOn_) {
        player_.fly = true;   // (F does not land you in the editor)
        // Q / E TURN THE HELD ONE, smoothly
        const auto &in = getInputState();
        const float turn = (consoleOpen_ || menuOpen_) ? 0.0f
                           : float(in.isKeyDown(Falcor::Input::Key::Q)) - float(in.isKeyDown(Falcor::Input::Key::E));
        const float dyaw = turn * kEditTurnRate / kEditRadToDeg * dt;
        // THE HELD ONE RIDES THE CROSSHAIR over the floor
        Vec3 aim;
        const bool aimed = editHeld_ != kEditNone && editDragAim(&aim);
        if (editHeld_ == kEditCar) {
            car_.yaw += dyaw;
            if (aimed) {
                Vec3 p = aim + editGrabOff_;
                const float gy = levelGroundY(p.x, p.z, aim.y);
                if (std::isfinite(gy)) p.y = gy, car_.pos = p;   // (off the map's floor: it waits at the edge)
            }
        } else if (EditObj *o = editObjAt(editHeld_)) {
            o->yaw += dyaw;
            if (aimed) {
                Vec3 p = aim + editGrabOff_;
                const float gy = levelGroundY(p.x, p.z, aim.y);
                if (std::isfinite(gy)) p.y = gy + kEditLiftM, o->pos = p;   // (off the map's floor: it waits at the edge)
            }
        }
        editHover_ = editHeld_ != kEditNone ? editHeld_ : editPick();
    }
    // EVERY OBJECT, in play as in the editor
    const Vec3 up(0.0f, 1.0f, 0.0f);
    int n = 0;
    for (const EditObj &o : editObjs_) {
        if (n >= kEditSlots) break;
        const EditKind &K = editKinds_[size_t(o.kind)];
        if (K.model < 0) continue;
        const Vec3 into = editFwd(o.yaw) * -1.0f, right = cross(up, into);
        world_.publishProp(kEditSlot0 + n, true, K.model, K.sx, K.sy, K.sz, o.pos + up * (K.sy * VOXEL_M * 0.5f), right, up, into,
                           false);
        ++n;
    }
    for (int i = n; i < editShownN_; ++i)
        world_.publishProp(kEditSlot0 + i, false, 0, 1, 1, 1, pos_, Vec3(1, 0, 0), up, Vec3(0, 0, 1), false);
    if (n > 0 || editShownN_ > 0) world_.flushFlyerInstances();
    editShownN_ = n;
    editRefreshColliders();
}

// THE EDITOR'S WORDS: its name at the top, the keys along the bottom, the catalog over them, what the crosshair is on
// under it, and the last thing done
void ForestApp::drawEditorHud(Gui *pGui, float cw, float ch) {
    if (!editOn_ || !pGui) return;
    const ImVec4 gold(1.0f, 0.82f, 0.32f, 1.0f), white(1.0f, 1.0f, 1.0f, 1.0f), grey(0.85f, 0.85f, 0.85f, 1.0f);
    // DARK GLASS UNDER THE WORDS: the platform is white, and white words on it were not there at all (the first look)
    {
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        const float u = noticeUi_, r = 10.0f * u;
        const ImU32 glass = IM_COL32(4, 5, 8, 228);
        dl->AddRectFilled(ImVec2(cw * 0.5f - 230.0f * u, ch * 0.035f - 12.0f * u), ImVec2(cw * 0.5f + 230.0f * u, ch * 0.035f + 76.0f * u),
                          glass, r);
        dl->AddRectFilled(ImVec2(cw * 0.5f - 560.0f * u, ch - 112.0f * u), ImVec2(cw * 0.5f + 560.0f * u, ch - 22.0f * u), glass, r);
        if (editHover_ != kEditNone)
            dl->AddRectFilled(ImVec2(cw * 0.5f - 150.0f * u, ch * 0.5f + 26.0f * u), ImVec2(cw * 0.5f + 150.0f * u, ch * 0.5f + 64.0f * u),
                              glass, r);
    }
    noticeText(pGui, "map editor", cw * 0.5f, ch * 0.035f, 0.75f, 1.0f, gold, 2.0f);
    std::string cat;
    for (int i = 0; i < int(editKinds_.size()) && i < 9; ++i) cat += (i ? "   " : "") + std::to_string(i + 1) + " " + editKinds_[size_t(i)].name;
    noticeText(pGui, cat.c_str(), cw * 0.5f, ch - 98.0f * noticeUi_, 0.45f, 0.95f, white, 1.0f);
    noticeText(pGui, editHeld_ != kEditNone ? "left click set down   right click put back   wheel / q e turn   delete remove   ctrl+z undo"
                                             : "left click pick up   1-9 new   delete remove   ctrl+z undo   wheel fly speed   tab play",
               cw * 0.5f, ch - 60.0f * noticeUi_, 0.45f, 0.95f, grey, 1.0f);
    if (editHover_ != kEditNone) {
        const bool car = editHover_ == kEditCar;
        const EditObj *o = car ? nullptr : editObjAt(editHover_);
        if (car || o) {
            float yaw = car ? car_.yaw : o->yaw;
            yaw = std::fmod(yaw * kEditRadToDeg, 360.0f);
            if (yaw < 0.0f) yaw += 360.0f;
            char buf[128];
            std::snprintf(buf, sizeof buf, "%s%s  %.0f deg", editHeld_ != kEditNone ? "holding " : "",
                          car ? carSpec_.name.c_str() : editKinds_[size_t(o->kind)].name.c_str(), double(yaw));
            noticeText(pGui, buf, cw * 0.5f, ch * 0.5f + 34.0f * noticeUi_, 0.5f, 1.0f, editHeld_ != kEditNone ? gold : white, 1.5f);
        }
    }
    const double age = simMs_ - editNoteAtMs_;
    if (age >= 0.0 && age < 2500.0 && !editNote_.empty()) {
        const float a = age > 1800.0 ? float((2500.0 - age) / 700.0) : 1.0f;
        noticeText(pGui, editNote_.c_str(), cw * 0.5f, ch * 0.035f + 44.0f * noticeUi_, 0.45f, a, white, 1.5f);
    }
}

}   // namespace v2
