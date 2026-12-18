// ---------------------------------------------------------------------------
// world_arcade.cpp -- World's the arcade: its buttons, its maps, lamps by hand, the pause menu.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"

#include <chrono>
#include <map>

namespace v2 {

// -- THE COMPASS WHERE THE WRENCH WAS (user 2026-10-07: "put the compass asset where
//    the wrench was. I want the blue and red voxels facing the player" / "and I want
//    it to be animated. it already is animated") ----------------------------------------
// game/assets/stone_tools/compass.vox (the user's source/wip/technology one): its
// "BASE" node carries eight 5x5x3 needle positions and a 124-frame order that swings
// the needle and lets it settle -- the loader hands that node's frames over one piece
// each, in order (see VoxScene::Piece::shape). The distinct frames become flyer
// models, the order a table, played at kCompassFps on button 3's slot. The needle is
// on the model's top (+z), turned to face the player. (The file's small gold piece is
// a node of its own and is not drawn.)
// LOADED AT START-UP, in prewarmRoom with the buttons: a flyer model added after the
// per-model material tables are assigned has none, and its colours came back as
// whatever the full shared table held there -- a white dial, a white red.
static int gCompassModel[16] = {}, gCompassSx[16] = {}, gCompassSy[16] = {}, gCompassSz[16] = {};
static uint8_t gCompassSeq[256] = {};
static int gCompassFrames = 0;
// THE ESC COMPASS ALONE (user 2026-11-15: "when the users presses esc once, just show the compass, then the user can click on
// it to show the other locations"): >= 0 -- only that button of the panel is drawn (ui/app_room.cpp picks and places it)
int gButtonOnly = -1;
static bool gCompassTried = false;
static double gCompassT0 = -1.0;
static float gCompassPivot[3] = {};   // the dial's middle, in the model's own voxels
static constexpr double kCompassFps = 10.0;

// THE COMPASS'S MODELS, off the file: its distinct frames (each with the gold bar laid in), the order they play in
// (indices into them) and the dial's middle -- the pause menu's flyers, and since 2026-10-25 the inventory's held
// compass (app_load.cpp; user: "put the feather, pencil, hammer, clippers, and compass in the inventory")
bool compassVoxModels(std::vector<VoxModel> *models, std::vector<uint8_t> *seq, float pivot[3], std::string *err) {
    models->clear(), seq->clear();
    std::vector<uint8_t> raw;
    VoxScene sc;
    if (!voxLoadScene(asset("game/assets/stone_tools/compass.vox"), &raw, &sc, err)) return false;
    // THE ANIMATED NODE: the shape with the most pieces
    std::map<int, int> per;
    for (const VoxScene::Piece &p : sc.pieces) ++per[p.shape];
    int shape = -1, most = 0;
    for (const auto &kv : per)
        if (kv.second > most) shape = kv.first, most = kv.second;
    // -- ...AND THE GOLD PIECE, IN EVERY FRAME (user 2026-10-07: "also add the gold
    //    voxels to the compass") -- the file's other node, a 2x1x4 gold bar authored
    //    TURNED (_r 40: x stays, y = -z, z = y), which voxLoadScene does not apply
    //    (translation only -- see the note over it). Turned here about MagicaVoxel's
    //    integer pivot (size / 2), and laid into each frame in file space.
    struct FileVox {
        long long x, y, z;
        uint8_t c;
    };
    std::vector<FileVox> extra;
    for (const VoxScene::Piece &p : sc.pieces) {
        if (p.shape == shape) continue;
        const long long tx = p.ox + p.sx / 2, ty = p.oy + p.sy / 2, tz = p.oz + p.sz / 2;
        for (size_t q = 0; q + 4 <= p.voxelBytes; q += 4) {
            const long long x = p.voxels[q] - p.sx / 2, y = p.voxels[q + 1] - p.sy / 2,
                            z = p.voxels[q + 2] - p.sz / 2;
            extra.push_back({tx + x, ty - z, tz + y, p.voxels[q + 3]});
        }
    }
    const uint8_t *seen[16] = {};
    int distinct = 0;
    for (const VoxScene::Piece &p : sc.pieces) {
        if (p.shape != shape || seq->size() >= 256) continue;
        int id = -1;
        for (int k = 0; k < distinct; ++k)
            if (seen[k] == p.voxels) id = k;
        if (id < 0 && distinct < 16) {
            // the frame and the gold, boxed together in file space
            long long lo[3] = {p.ox, p.oy, p.oz}, hi[3] = {p.ox + p.sx, p.oy + p.sy, p.oz + p.sz};
            for (const FileVox &v : extra) {
                const long long c[3] = {v.x, v.y, v.z};
                for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], c[a]), hi[a] = std::max(hi[a], c[a] + 1);
            }
            VoxModel mo;
            mo.sx = int(hi[0] - lo[0]), mo.sy = int(hi[1] - lo[1]), mo.sz = int(hi[2] - lo[2]);
            mo.pal = sc.pal;
            mo.m.assign(size_t(mo.sx) * size_t(mo.sy) * size_t(mo.sz), 0);
            auto put = [&](long long x, long long y, long long z, uint8_t c) {
                x -= lo[0], y -= lo[1], z -= lo[2];
                uint8_t &dst = mo.m[size_t(x) + size_t(y) * size_t(mo.sx) + size_t(z) * size_t(mo.sx) * size_t(mo.sy)];
                if (!dst) dst = c;   // the dial wins where the two touch
            };
            for (size_t q = 0; q + 4 <= p.voxelBytes; q += 4) {
                const int x = p.voxels[q], y = p.voxels[q + 1], z = p.voxels[q + 2];
                if (x >= p.sx || y >= p.sy || z >= p.sz) continue;
                put(p.ox + x, p.oy + y, p.oz + z, p.voxels[q + 3]);
            }
            for (const FileVox &v : extra) put(v.x, v.y, v.z, v.c);
            // THE DIAL'S MIDDLE, in this model's voxels: what sits on the button's
            // centre, so the gold hangs off the side instead of shifting the dial
            pivot[0] = float(p.ox - lo[0]) + 0.5f * float(p.sx);
            pivot[1] = float(p.oy - lo[1]) + 0.5f * float(p.sy);
            pivot[2] = float(p.oz - lo[2]) + 0.5f * float(p.sz);
            models->push_back(std::move(mo));
            seen[distinct] = p.voxels;
            id = distinct++;
        }
        if (id >= 0) seq->push_back(uint8_t(id));
    }
    return !models->empty();
}

void World::loadPauseCompass() {
    if (gCompassTried) return;
    gCompassTried = true;
    std::vector<VoxModel> models;
    std::vector<uint8_t> seq;
    std::string err;
    if (compassVoxModels(&models, &seq, gCompassPivot, &err)) {
        for (size_t k = 0; k < models.size(); ++k)
            gCompassModel[k] = addFlyerModel(models[k], "pause compass", &gCompassSx[k], &gCompassSy[k], &gCompassSz[k],
                                             false, 0);
        for (const uint8_t id : seq) gCompassSeq[gCompassFrames++] = id;
        std::printf("  room     compass.vox: %d frames of %d distinct models\n", gCompassFrames, int(models.size()));
    } else {
        std::printf("  room     compass.vox: %s -- the wrench's slot stays empty\n", err.c_str());
    }
    std::fflush(stdout);
}

void World::publishButtons(bool show, const Vec3 *centre, const Vec3 &panelRight, const Vec3 &up,
                        const Vec3 &panelInto, float spin) {
    if (btnModel_[0] < 0) return;
    // THE TURN (user 2026-11-01: "have all the icons on the middle esc menu, turns slowly"): the panel's right and into
    // turned about its up, as the crafting grid turns its items -- every button about its own centre
    const float cs = cosf(spin), sn = sinf(spin);
    const Vec3 right = panelRight * cs + panelInto * sn;
    const Vec3 into = panelInto * cs - panelRight * sn;
    // THE TRANSLATION IS THE MODEL'S CORNER, NOT ITS CENTRE. place() writes
    // tx/ty/tz straight into the transform and uses the half-box only to
    // work out where the middle ended up for the motion vector -- so a
    // caller that hands it a centre gets a model displaced by half its own
    // size, which is exactly what the first render showed: three buttons
    // sitting up and to the right of the bezels they belong in. The
    // butterflies' own note says the same thing from the other side.
    // COLUMNS ARE WHERE THE MODEL'S OWN AXES GO, because place() reads the
    // matrix by ROWS -- the same note birds.h and birdflock.h carry.
    const float m[9] = {right.x, up.x, into.x,
                        right.y, up.y, into.y,
                        right.z, up.z, into.z};
    for (int b = 0; b < kButtonSlots; ++b) {
        const bool vis = show && (gButtonOnly < 0 || b == gButtonOnly);   // (the compass alone -- gButtonOnly)
        // A HALF-BOX PER TOOL: a pencil is one voxel wide and a hammer
        // five, so one shared box would hang three of them off centre.
        const float hx = 0.5f * float(btnSx_[b]) * VOXEL_M;
        const float hy = 0.5f * float(btnSy_[b]) * VOXEL_M;
        const float hz = 0.5f * float(btnSz_[b]) * VOXEL_M;
        const float ox = m[0] * hx + m[1] * hy + m[2] * hz;
        const float oy = m[3] * hx + m[4] * hy + m[5] * hz;
        const float oz = m[6] * hx + m[7] * hy + m[8] * hz;
        const Vec3 c = centre[b];
        // THE ANIMAL, NOT ITS BOX -- the button's own centre, so a press is
        // its own few cm of motion vector and the rotated half-box is not in it.
        const float anchor[3] = {c.x, c.y, c.z};
        // THE SETTINGS WRENCH (button 3) IS NOT SHOWN (user 2026-10-07: "remove the
        // settings wrench icon from the main menu") -- the settings are the panel's
        // two wings now, always up with it. Its slot plays the compass instead
        // (above): x right, y up, and its top (+z, the needle) toward the eye.
        if (b == 3) {
            int mi = -1, f = 0;
            if (gCompassFrames > 0) {
                const double now = std::chrono::duration<double>(
                                       std::chrono::steady_clock::now().time_since_epoch()).count();
                if (gCompassT0 < 0.0) gCompassT0 = now;
                f = gCompassSeq[size_t(static_cast<long long>((now - gCompassT0) * kCompassFps) % gCompassFrames)];
                mi = gCompassModel[f];
            }
            // (the mesh is the .vox with y and z swapped -- toWorldWhole -- so its
            //  y is the needle's +z: that goes to the eye, and its z, the dial's
            //  +y, goes up: the face exactly as MagicaVoxel's top view shows it)
            const float mc[9] = {right.x, -into.x, up.x, right.y, -into.y, up.y, right.z, -into.z, up.z};
            // the DIAL's middle on the button's centre (the gold hangs off it) -- in the
            // mesh's axes, which are the model's x, z, y
            const float cx = gCompassPivot[0] * VOXEL_M;
            const float cy = gCompassPivot[2] * VOXEL_M;
            const float cz = gCompassPivot[1] * VOXEL_M;
            setFlyerInstance(kButtonSlot0 + b, mi >= 0 ? mi : btnModel_[b], mc,
                             c.x - (mc[0] * cx + mc[1] * cy + mc[2] * cz),
                             c.y - (mc[3] * cx + mc[4] * cy + mc[5] * cz),
                             c.z - (mc[6] * cx + mc[7] * cy + mc[8] * cz), nullptr, vis && mi >= 0,
                             nullptr, anchor);
            continue;
        }
        setFlyerInstance(kButtonSlot0 + b, btnModel_[b], m, c.x - ox, c.y - oy, c.z - oz,
                         nullptr, vis && btnModel_[b] >= 0, nullptr, anchor);
    }
    flushFlyerInstances();
}

void World::publishVolumeSliders(bool show, const SliderRow *rows, int n) {
    if (volKnobModel_ < 0) return;   // (loadVolumeSlider fills the bars and the knob together)
    const int full = kVolBarVox;
    // BY ITS CENTRE: the corner is the centre less half the box on each axis --
    // see publishButtons, which had to learn this about place()
    auto put = [&](int slot, int model, int sx, int sy, int sz, const Vec3 &c, const float *m, bool on) {
        const float hx = 0.5f * float(sx) * VOXEL_M, hy = 0.5f * float(sy) * VOXEL_M, hz = 0.5f * float(sz) * VOXEL_M;
        const float ox = m[0] * hx + m[1] * hy + m[2] * hz;
        const float oy = m[3] * hx + m[4] * hy + m[5] * hz;
        const float oz = m[6] * hx + m[7] * hy + m[8] * hz;
        const float anchor[3] = {c.x, c.y, c.z};
        setFlyerInstance(slot, model, m, c.x - ox, c.y - oy, c.z - oz, nullptr, on, nullptr, anchor);
    };
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    for (int r = 0; r < kSliderRows; ++r) {
        const bool on = show && rows && r < n;
        const int bar = kSliderSlot0 + 3 * r, knob = bar + 1, glass = bar + 2;
        // hidden (or no gold: the knob at the left end): the slot keeps a live model and goes dark
        const int g = on ? mini(maxi(rows[r].gold, 0), kVolBarVox) : 0;
        if (!on || g == 0)
            put(bar, volBarModel_[full], volBarSx_[full], volBarSy_[full], volBarSz_[full], Vec3(0.0f, 0.0f, 0.0f),
                kI, false);
        // the glass past the knob (2026-10-28): its run, faded -- or hidden, its slot keeping a live model
        const int gn = on ? mini(maxi(rows[r].glassN, 0), kVolBarVox) : 0;
        if (gn == 0 || volGlassModel_[1] <= 0) {
            put(glass, volBarModel_[full], volBarSx_[full], volBarSy_[full], volBarSz_[full], Vec3(0.0f, 0.0f, 0.0f), kI,
                false);
            setFlyerFade(glass, 0.0f);
        }
        if (!on) {
            put(knob, volKnobModel_, volKnobSx_, volKnobSy_, volKnobSz_, Vec3(0.0f, 0.0f, 0.0f), kI, false);
            continue;
        }
        const SliderRow &s = rows[r];
        const float m[9] = {s.right.x, s.up.x, s.into.x,
                            s.right.y, s.up.y, s.into.y,
                            s.right.z, s.up.z, s.into.z};
        if (g > 0) put(bar, volBarModel_[g], volBarSx_[g], volBarSy_[g], volBarSz_[g], s.bar, m, true);
        put(knob, volKnobModel_, volKnobSx_, volKnobSy_, volKnobSz_, s.knob, m, true);
        if (gn > 0 && volGlassModel_[1] > 0) {
            put(glass, volGlassModel_[gn], volGlassSx_[gn], volGlassSy_[gn], volGlassSz_[gn], s.glass, m, true);
            setFlyerFade(glass, kMenuGlassFade);
        }
    }
    flushFlyerInstances();
}

void World::publishSwitches(bool show, const Vec3 *centre, const bool *on, int n, const Vec3 &right,
                            const Vec3 &up, const Vec3 &into) {
    if (switchModel_[0] < 0 || switchModel_[1] < 0) return;
    const float m[9] = {right.x, up.x, into.x, right.y, up.y, into.y, right.z, up.z, into.z};
    for (int i = 0; i < kSwitchSlots; ++i) {
        const bool vis = show && centre && on && i < n;
        const int k = vis && on[i] ? 1 : 0;
        // BY ITS CENTRE -- see publishButtons, which had to learn this about place()
        const float h = 0.5f * VOXEL_M;
        const Vec3 c = vis ? centre[i] : Vec3(0.0f, 0.0f, 0.0f);
        const float ox = (m[0] + m[1] + m[2]) * h, oy = (m[3] + m[4] + m[5]) * h, oz = (m[6] + m[7] + m[8]) * h;
        const float anchor[3] = {c.x, c.y, c.z};
        setFlyerInstance(kSwitchSlot0 + i, switchModel_[k], m, c.x - ox, c.y - oy, c.z - oz, nullptr, vis,
                         nullptr, anchor);
    }
    flushFlyerInstances();
}

void World::publishCraftVoxels(const int *kind, const Vec3 *centre, const Vec3 &right, const Vec3 &up, const Vec3 &into) {
    if (voxKindModel_[0] < 0) return;   // not made yet (loadVolumeSlider)
    const float m[9] = {right.x, up.x, into.x, right.y, up.y, into.y, right.z, up.z, into.z};
    for (int i = 0; i < kCraftVoxSlots; ++i) {
        // (NOT THE MIDDLE CELL: the crafting showcase's item is drawn there -- publishCraftItem -- and placing it
        //  hidden at the origin first, every frame, made its last-frame pose the origin's: the motion vectors said it
        //  flew in from there and Ray Reconstruction smeared it as it turned -- the ghosting, user 2026-10-12)
        // ...NOR ANY GRID CELL now: the showcase's items are drawn in all nine (user 2026-10-25: two rows of three)
        if (i < kCraftSlots) continue;
        const int k = kind ? kind[i] : -1;
        // the grid's cells wear the kind's 3 x 3 SQUARE, the voxel bar its one voxel
        const bool square = i < kCraftSlots;
        const int model = k >= 0 && k < kVoxKinds ? (square ? voxKindSquare_[k] : voxKindModel_[k]) : -1;
        const bool vis = model >= 0 && centre;
        // BY ITS CENTRE -- see publishSwitches (a square is 1.5 voxels to its middle across and up)
        const float hx = (square ? 1.5f : 0.5f) * VOXEL_M, hy = hx, hz = 0.5f * VOXEL_M;
        const Vec3 c = vis ? centre[i] : Vec3(0.0f, 0.0f, 0.0f);
        const float ox = m[0] * hx + m[1] * hy + m[2] * hz, oy = m[3] * hx + m[4] * hy + m[5] * hz,
                    oz = m[6] * hx + m[7] * hy + m[8] * hz;
        const float anchor[3] = {c.x, c.y, c.z};
        // (a hidden slot still names a live model -- any of the kinds')
        setFlyerInstance(kCraftVoxSlot0 + i, vis ? model : voxKindModel_[0], m, c.x - ox, c.y - oy, c.z - oz, nullptr, vis,
                         nullptr, anchor);
    }
    flushFlyerInstances();
}

void World::publishCraftItem(bool show, int model, int sx, int sy, int sz, const Vec3 &centre, const Vec3 &right,
                             const Vec3 &up, const Vec3 &into, int cell, float fade) {
    if (voxKindModel_[0] < 0 || cell < 0 || cell >= kCraftSlots) return;
    const bool vis = show && model >= 0;
    const float m[9] = {right.x, up.x, into.x, right.y, up.y, into.y, right.z, up.z, into.z};
    const float hx = 0.5f * float(sx) * VOXEL_M, hy = 0.5f * float(sy) * VOXEL_M, hz = 0.5f * float(sz) * VOXEL_M;
    const float ox = m[0] * hx + m[1] * hy + m[2] * hz, oy = m[3] * hx + m[4] * hy + m[5] * hz,
                oz = m[6] * hx + m[7] * hy + m[8] * hz;
    const float anchor[3] = {centre.x, centre.y, centre.z};
    setFlyerInstance(kCraftVoxSlot0 + cell, vis ? model : voxKindModel_[0], m, centre.x - ox, centre.y - oy,
                     centre.z - oz, nullptr, vis, nullptr, anchor);
    setFlyerFade(kCraftVoxSlot0 + cell, vis ? fade : 0.0f);
    flushFlyerInstances();
}

void World::publishTrophy(bool show, int model, int sx, int sy, int sz, const Vec3 &centre, const Vec3 &right,
                          const Vec3 &up, const Vec3 &into) {
    publishProp(kTrophySlot0, show, model, sx, sy, sz, centre, right, up, into);
}

void World::publishProp(int slot, bool show, int model, int sx, int sy, int sz, const Vec3 &centre, const Vec3 &right,
                        const Vec3 &up, const Vec3 &into, bool flush) {
    if (model < 0) return;   // (nothing loaded: the slot was never given one)
    const float m[9] = {right.x, up.x, into.x, right.y, up.y, into.y, right.z, up.z, into.z};
    const float hx = 0.5f * float(sx) * VOXEL_M, hy = 0.5f * float(sy) * VOXEL_M, hz = 0.5f * float(sz) * VOXEL_M;
    const float ox = m[0] * hx + m[1] * hy + m[2] * hz, oy = m[3] * hx + m[4] * hy + m[5] * hz,
                oz = m[6] * hx + m[7] * hy + m[8] * hz;
    const float anchor[3] = {centre.x, centre.y, centre.z};
    setFlyerInstance(slot, model, m, centre.x - ox, centre.y - oy, centre.z - oz, nullptr, show, nullptr, anchor);
    if (flush) flushFlyerInstances();
}

bool World::eyesOfModel(int model, float out[2][3]) {
    auto it = modelEyes_.find(model);
    if (it == modelEyes_.end()) {
        std::array<float, 7> e{};
        if (model >= 0 && model < int(flyers_.size()) && !flyers_[size_t(model)].vol.empty()) {
            const HeldModel &fm = flyers_[size_t(model)];
            const int sx = fm.sx, sy = fm.sy, sz = fm.sz;   // (x, UP, forward -- the nose at z 0)
            auto at = [&](int x, int y, int z) { return fm.vol[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)] != 0; };
            // THE SNOUT IS ON THE MIDDLE LINE (user 2026-10-13: "the moose has green voxel eyes on his antlers"): a moose's
            // palms reach out AND FORWARD past its nose, so the front-most voxel of all was an antler tip and the eyes went
            // up into it. The nose is found within kMid voxels of the model's middle across -- antlers grow to the sides
            const float midX = 0.5f * float(sx), kMid = 2.0f;
            auto mid = [&](int x) { return std::fabs(float(x) + 0.5f - midX) <= kMid; };
            int zFront = sz;
            for (int z = 0; z < sz && zFront == sz; ++z)
                for (int y = 0; y < sy && zFront == sz; ++y)
                    for (int x = 0; x < sx; ++x)
                        if (mid(x) && at(x, y, z)) { zFront = z; break; }
            if (zFront < sz) {
                const int zEnd = std::min(sz, zFront + std::max(2, sz / 4));   // the front quarter: the head
                // FROM THE NOSE, NOT THE TOP (user 2026-10-13: "the green eyes on the deer are in its antlers. same thing
                // with the moose"): the top of the front quarter was an antler's tine. The eyes sit a voxel over the
                // snout's own top (its first two slices), a little back from its tip -- never up in what grows above
                int yNose = -1;
                for (int z = zFront; z <= std::min(sz - 1, zFront + 1); ++z)
                    for (int y = sy - 1; y > yNose; --y)
                        for (int x = 0; x < sx; ++x)
                            if (mid(x) && at(x, y, z)) { yNose = std::max(yNose, y); break; }
                int yEye = -1, zEye = -1;
                for (int yy = std::min(sy - 1, yNose + 1); yy >= std::max(0, yNose) && zEye < 0; --yy)
                    for (int z = zFront; z < std::min(zEnd, zFront + 4) && zEye < 0; ++z)
                        for (int x = 0; x < sx; ++x)
                            if (at(x, yy, z)) { zEye = z, yEye = yy; break; }
                if (zEye >= 0) {
                    int xmin = sx, xmax = -1;
                    for (int z = zEye; z <= std::min(sz - 1, zEye + 1); ++z)
                        for (int x = 0; x < sx; ++x)
                            if (at(x, yEye, z)) xmin = std::min(xmin, x), xmax = std::max(xmax, x);
                    if (xmax >= xmin) {
                        e[0] = 1.0f;
                        e[1] = float(xmin) * VOXEL_M, e[2] = (float(yEye) + 0.5f) * VOXEL_M, e[3] = (float(zEye) + 0.5f) * VOXEL_M;   // its left face
                        e[4] = float(xmax + 1) * VOXEL_M, e[5] = e[2], e[6] = e[3];                                                 // its right
                    }
                }
            }
        }
        it = modelEyes_.emplace(model, e).first;
    }
    const std::array<float, 7> &e = it->second;
    if (e[0] == 0.0f) return false;
    for (int a = 0; a < 3; ++a) out[0][a] = e[size_t(1 + a)], out[1][a] = e[size_t(4 + a)];
    return true;
}

void World::nightEyes(int slot0, int n, const Vec3 &centre, int max, std::vector<NightEye> *out) {
    for (int s = slot0; s < slot0 + n; ++s) {
        float m[9], t[3];
        if (!flyerTransform(s, m, t)) continue;
        float l[2][3];
        if (!eyesOfModel(flyerModel_[size_t(s)], l)) continue;
        NightEye ne;
        ne.slot = s;
        {   // (where on its body, for V2_EYE_PROBE: the eye's height and its place along it, nose 0 .. tail 1)
            const HeldModel &fm = flyers_[size_t(flyerModel_[size_t(s)])];
            ne.upFrac = l[0][1] / std::max(1e-3f, float(fm.sy) * VOXEL_M);
            ne.fwdFrac = l[0][2] / std::max(1e-3f, float(fm.sz) * VOXEL_M);
        }
        for (int k = 0; k < 2; ++k)
            ne.eye[k] = Vec3(m[0] * l[k][0] + m[1] * l[k][1] + m[2] * l[k][2] + t[0], m[3] * l[k][0] + m[4] * l[k][1] + m[5] * l[k][2] + t[1],
                             m[6] * l[k][0] + m[7] * l[k][1] + m[8] * l[k][2] + t[2]);
        // its size with the instance's own scale (a 1 cm bake drawn at 0.1 has eyes to match)
        ne.size = 0.05f * std::cbrt(std::fabs(m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) +
                                              m[2] * (m[3] * m[7] - m[4] * m[6])));
        const Vec3 d = ne.eye[0] - centre;
        ne.d2 = d.x * d.x + d.y * d.y + d.z * d.z;
        out->push_back(ne);
    }
    std::sort(out->begin(), out->end(), [](const NightEye &a, const NightEye &b) { return a.d2 < b.d2; });
    if (int(out->size()) > max) out->resize(size_t(max));
}

void World::publishLoadBar(bool show, const Vec3 &left, const Vec3 &right, const Vec3 &up, const Vec3 &into,
                           int gold) {
    if (volKnobModel_ < 0) return;
    const int full = kVolBarVox;
    const int g = show ? mini(maxi(gold, 0), full) : 0;
    // THE BAR ON ITS SIDE, as a slider row's: its model stands up its own y, so y
    // goes along the row (right) and x down it (-up) -- see tickVolume3d's pose
    const Vec3 r = up * -1.0f, u = right;
    const float m[9] = {r.x, u.x, into.x, r.y, u.y, into.y, r.z, u.z, into.z};
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    // BY ITS CENTRE -- see publishButtons, which had to learn this about place()
    auto put = [&](int slot, int model, int sx, int sy, int sz, const Vec3 &c, const float *mm, bool on) {
        const float hx = 0.5f * float(sx) * VOXEL_M, hy = 0.5f * float(sy) * VOXEL_M, hz = 0.5f * float(sz) * VOXEL_M;
        const float ox = mm[0] * hx + mm[1] * hy + mm[2] * hz;
        const float oy = mm[3] * hx + mm[4] * hy + mm[5] * hz;
        const float oz = mm[6] * hx + mm[7] * hy + mm[8] * hz;
        const float anchor[3] = {c.x, c.y, c.z};
        setFlyerInstance(slot, model, mm, c.x - ox, c.y - oy, c.z - oz, nullptr, on, nullptr, anchor);
    };
    const int bar = kSliderSlot0, knob = bar + 1;
    if (g > 0)
        put(bar, volBarModel_[g], volBarSx_[g], volBarSy_[g], volBarSz_[g], left + right * (0.5f * VOXEL_M * float(g)), m,
            true);
    else   // hidden (or nothing loaded yet): the slot keeps a live model and goes dark
        put(bar, volBarModel_[full], volBarSx_[full], volBarSy_[full], volBarSz_[full], Vec3(0.0f, 0.0f, 0.0f), kI,
            false);
    put(knob, volKnobModel_, volKnobSx_, volKnobSy_, volKnobSz_, Vec3(0.0f, 0.0f, 0.0f), kI, false);
    flushFlyerInstances();
}

bool World::setLevel(bool on) {
    if (on == level_) return level_;
    if (on) {
        buildLevelBlas();
        if (levelBlocks_.empty()) return false;   // nothing to travel to
    }
    level_ = on;
    // -- THE PER-PLACE MATERIAL TABLE IS LIVE, AND THIS IS NOT WHERE IT --
    //
    // (user 2026-09-17: "surely we can have multiple color paletes for
    // multiple worlds?", then 2026-09-18: "cant you give me seperate
    // tables? one palete table for the sandbox world and one for the
    // arcade with the fps maps".)
    //
    // TWO ATTEMPTS BEFORE THIS ONE SWAPPED THE DEVICE'S TABLE HERE, at the
    // door, and neither ever reached the screen -- see uploadMaterials,
    // which carries what was measured. The third does not swap anything:
    // the buffer holds BOTH tables at once and `World::matBase()` picks a
    // half. So there is nothing to do here, and that is the fix.
    //
    // What DOES still have to happen at the door is the TLAS rebuild, and
    // matBase is read from `level_` by the tracer every frame -- so this
    // assignment above is the whole of the switch.
    //
    rebuildTlas();
    return level_;
}

auto World::levelSpawn() const -> Vec3 {
    const float spanX = float(levelAsset_.sx) * VOXEL_M;
    const float spanZ = float(levelAsset_.sz) * VOXEL_M;
    const float idealX = kLevelAtX + spanX * 0.5f;
    const float idealZ = kLevelAtZ + spanZ - 4.0f;
    if (levelColTop_.empty())
        return Vec3(idealX, kLevelAtY, idealZ);
    // THE MAP A LAUNCHER NAMES (V2_LEVEL_ARRIVE -- the main menu's buttons, platform/mapchoice.h, 2026-12-18): arcade.vox holds
    // two maps and its far edge, where the search below starts, is the other one
    if (const char *a = std::getenv("V2_LEVEL_ARRIVE"); a && *a) {
        char name[64] = {};
        int ax = -1, az = -1;
        if (std::sscanf(a, "%63s %d %d", name, &ax, &az) >= 1)
            if (const LevelMap *m = findLevelMap(name)) return levelMapSpawnNear(*m, ax, az);
    }
    // A MAP THAT NAMES ITS ARRIVAL IS TAKEN AT ITS WORD (LevelMap::spawnX -- earth.bat's live-data maps): on that column's
    // top, which its generator chose as open ground
    for (const LevelMap &m : levelMaps_)
        if (m.spawnX >= 0 && m.spawnZ >= 0 && m.spawnX < levelAsset_.sx && m.spawnZ < levelAsset_.sz) {
            const int t = int(levelColTop_[size_t(m.spawnX) + size_t(m.spawnZ) * size_t(levelAsset_.sx)]);
            return Vec3(kLevelAtX + (float(m.spawnX) + 0.5f) * VOXEL_M, kLevelAtY + float(t) * VOXEL_M,
                        kLevelAtZ + (float(m.spawnZ) + 0.5f) * VOXEL_M);
        }

    // -- WHAT COUNTS AS OPEN GROUND IS MEASURED, NOT NAMED ---------------
    //
    // (user 2026-09-17: "when the player spawns into nuketown, he spawns in
    // the ground".)
    //
    // THIS WAS AN ABSOLUTE HEIGHT AND IT STOPPED BEING TRUE. It read "a
    // column with more than one metre in it is something you would be
    // standing inside" -- ten voxels -- which was right when the map sat
    // on a 7-row foundation. The 3x rebuild put the ground at row 11 and
    // every open column on the map now answers TWELVE, so the test rejected
    // all of them, the ring search ran to its radius and fell out of the
    // bottom, and the fallback below returned kLevelAtY: the BASE of the
    // grid, which is half a metre under the concrete. The player spawned
    // inside the foundation.
    //
    // So the ground is read off the asset the way the voxelizer reads it --
    // the most common column top is the floor of the place, because a map
    // is mostly floor -- and "open" is that plus a metre of clutter. It is
    // right at any scale because it is not a height.
    const int ground = levelGroundRow();
    constexpr float kOpenM = 1.0f;
    const int top = ground + int(kOpenM / VOXEL_M);
    const int cx = int((idealX - kLevelAtX) / VOXEL_M);
    const int cz = int((idealZ - kLevelAtZ) / VOXEL_M);
    auto colAt = [&](int x, int z) {
        return int(levelColTop_[size_t(x) + size_t(z) * size_t(levelAsset_.sx)]);
    };
    // Rings outward from the ideal, so the nearest open ground to it wins
    // and the search is over as soon as it starts on an ordinary map. The
    // radius is half the map: past that there is nowhere left to look.
    const int maxR = std::max(levelAsset_.sx, levelAsset_.sz) / 2;
    for (int r = 0; r <= maxR; ++r)
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                // The ring, not the disc -- the inside of it was tested on
                // an earlier pass and testing it again would make this
                // quadratic in the radius for no new answers.
                if (r > 0 && std::abs(dx) != r && std::abs(dz) != r) continue;
                const int x = cx + dx, z = cz + dz;
                // TWO VOXELS IN FROM THE EDGE, so App::clampToLevel's fence
                // is not already pressing on the body when it lands.
                if (x < 2 || z < 2 || x >= levelAsset_.sx - 2 || z >= levelAsset_.sz - 2)
                    continue;
                const int t = colAt(x, z);
                // BELOW the ground is a pit or a lake bed and is not
                // somewhere to arrive either; above it by more than a metre
                // is standing on something.
                if (t < ground || t > top) continue;
                return Vec3(kLevelAtX + (float(x) + 0.5f) * VOXEL_M,
                            kLevelAtY + float(t) * VOXEL_M,
                            kLevelAtZ + (float(z) + 0.5f) * VOXEL_M);
            }
    // ...AND EVEN THE FALLBACK STANDS ON THE FLOOR. It used to return
    // kLevelAtY, which is the bottom of the GRID and not the bottom of the
    // map -- see above for what that did.
    return Vec3(idealX, kLevelAtY + float(maxi(ground, 1)) * VOXEL_M, idealZ);
}

auto World::levelMapSpawn(const LevelMap &m) const -> Vec3 { return levelMapSpawnNear(m, -1, -1); }

// ...FROM A POINT A LAUNCHER NAMES (V2_LEVEL_ARRIVE "map x z", grid voxels -- the main menu, 2026-12-18): the same search for
// open ground with a clear yard round it, outward from (ax, az) instead of from the map's middle -- the TDM's two ends are
// where you arrive and that turned through the middle, so an arrival in the middle put both teams on one spot
auto World::levelMapSpawnNear(const LevelMap &m, int fromX, int fromZ) const -> Vec3 {
    // A MAP THAT NAMES ITS ARRIVAL IS TAKEN AT ITS WORD here too (fps.bat's maps, 2026-11-12 -- [,] / [.] arrive through
    // this; levelSpawn already did): on that column's top
    if (fromX < 0 && !levelColTop_.empty() && m.spawnX >= 0 && m.spawnZ >= 0 && m.spawnX < levelAsset_.sx && m.spawnZ < levelAsset_.sz) {
        const int t = int(levelColTop_[size_t(m.spawnX) + size_t(m.spawnZ) * size_t(levelAsset_.sx)]);
        return Vec3(kLevelAtX + (float(m.spawnX) + 0.5f) * VOXEL_M, kLevelAtY + float(t) * VOXEL_M,
                    kLevelAtZ + (float(m.spawnZ) + 0.5f) * VOXEL_M);
    }
    const bool fromPt = fromX >= m.x0 && fromX < m.x1 && fromZ >= m.z0 && fromZ < m.z1;
    const int cx = fromPt ? fromX : (m.x0 + m.x1) / 2, cz = fromPt ? fromZ : (m.z0 + m.z1) / 2;
    const float fx = kLevelAtX + (float(cx) + 0.5f) * VOXEL_M;
    const float fz = kLevelAtZ + (float(cz) + 0.5f) * VOXEL_M;
    if (levelColTop_.empty()) return Vec3(fx, kLevelAtY, fz);
    const int ground = levelGroundRow();
    const int top = ground + int(1.0f / VOXEL_M);
    auto colAt = [&](int x, int z) {
        return int(levelColTop_[size_t(x) + size_t(z) * size_t(levelAsset_.sx)]);
    };
    const int maxR = std::max(m.x1 - m.x0, m.z1 - m.z0) / (fromPt ? 1 : 2);   // (from a point off the middle: all of it)
    for (int r = 0; r <= maxR; ++r)
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                if (r > 0 && std::abs(dx) != r && std::abs(dz) != r) continue;
                const int x = cx + dx, z = cz + dz;
                // INSIDE THIS MAP and two voxels off the grid's own edge --
                // the second is App::clampToLevel's fence, the first is
                // what makes this "locate the canyon" and not "locate
                // somewhere near the canyon".
                if (x < m.x0 + 1 || z < m.z0 + 1 || x >= m.x1 - 1 || z >= m.z1 - 1) continue;
                if (x < 2 || z < 2 || x >= levelAsset_.sx - 2 || z >= levelAsset_.sz - 2)
                    continue;
                const int t = colAt(x, z);
                if (t < ground || t > top) continue;
                // -- AND A CLEAR YARD ROUND IT (user 2026-09-29: "I spawned on
                //    an invisible ceiling ... spawn the player on the ground").
                // The old Nuketown's centre column was bare ground in a
                // one-metre slot between a house wall and a slab 4.8 m up:
                // arriving there wedged the player under the overhang. Every
                // column within 8 m must be open ground as well, so nothing
                // stands or hangs over where you arrive.
                bool clear = true;
                for (int qz = -80; qz <= 80 && clear; qz += 4)
                    for (int qx = -80; qx <= 80 && clear; qx += 4) {
                        if (qx * qx + qz * qz > 6400) continue;   // 8 m: the old map is at 3x
                        const int ax = x + qx, az = z + qz;
                        if (ax < 0 || az < 0 || ax >= levelAsset_.sx || az >= levelAsset_.sz) { clear = false; break; }
                        const int u = colAt(ax, az);
                        if (u > top || u < ground - 2) clear = false;
                    }
                if (!clear) continue;
                return Vec3(kLevelAtX + (float(x) + 0.5f) * VOXEL_M,
                            kLevelAtY + float(t) * VOXEL_M,
                            kLevelAtZ + (float(z) + 0.5f) * VOXEL_M);
            }
    return Vec3(fx, kLevelAtY + float(maxi(ground, 1)) * VOXEL_M, fz);
}

bool World::placeLevelBulb(const Vec3 &at) {
    if (!levelPaletteReady_ || levelGlassMtl_ == mat::AIR) return false;
    if (int(levelBulbs_.size()) >= kLevelBulbMax) return false;
    const int bx = int((at.x - kLevelAtX) / VOXEL_M);
    const int bz = int((at.z - kLevelAtZ) / VOXEL_M);
    int y = int((at.y - kLevelAtY) / VOXEL_M);
    if (bx < 2 || bz < 2 || bx >= levelAsset_.sx - 2 || bz >= levelAsset_.sz - 2) return false;
    if (y < 0) y = 0;
    if (y >= levelAsset_.sy) y = levelAsset_.sy - 1;
    auto solidAt = [&](int py) {
        return levelVol_[size_t(bx) + size_t(bz) * size_t(levelAsset_.sx) +
                         size_t(py) * size_t(levelAsset_.sx) * size_t(levelAsset_.sz)] !=
               mat::AIR;
    };
    // UP TO THE FIRST THING OVERHEAD. If the aim landed inside solid, climb
    // out of it first -- pointing at a wall should hang the lamp off the
    // ceiling above that wall rather than refusing.
    while (y < levelAsset_.sy - 1 && solidAt(y)) ++y;
    int roof = y;
    while (roof + 1 < levelAsset_.sy && !solidAt(roof + 1)) ++roof;
    noteBulb(bx, bz, roof, levelAsset_.sx, levelAsset_.sz, levelAsset_.sy);
    rebuildLevelBlas();
    return true;
}

bool World::takeLevelBulbNear(Physics *ph, const Vec3 &at, float reach, double nowMs,
                           bool shatter) {
    int best = -1;
    float bd = reach * reach;
    for (size_t i = 0; i < levelBulbs_.size(); ++i) {
        const Vec3 d = levelBulbs_[i] - at;
        const float q = lengthSq(d);
        if (q < bd) {
            bd = q;
            best = int(i);
        }
    }
    if (best < 0) return false;
    const Vec3 bulb = levelBulbs_[size_t(best)];
    levelBulbs_.erase(levelBulbs_.begin() + best);

    // ---- the glass, out of the display grid --------------------------
    const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
    if (levelDisplay_.a.empty() || levelGlassMtl_ == mat::AIR) {
        rebuildTlas();
        return true;
    }
    const int cx = int((bulb.x - kLevelAtX) / VOXEL_M);
    const int cy = int((bulb.y - kLevelAtY) / VOXEL_M);
    const int cz = int((bulb.z - kLevelAtZ) / VOXEL_M);
    // The model's own size plus a voxel, which is the honest bound on how
    // far its glass can reach from the position that was recorded for it.
    const int r = maxi(2, maxi(levelBulbAsset_.sx, maxi(levelBulbAsset_.sy,
                                                        levelBulbAsset_.sz)));
    const int n = r * 2 + 1;
    std::vector<uint8_t> vol(size_t(n) * size_t(n) * size_t(n), mat::AIR);
    int got = 0;
    int b0x = levelBX_, b1x = -1, b0z = levelBZ_, b1z = -1;
    for (int y = maxi(0, cy - r); y <= mini(SY - 1, cy + r); ++y)
        for (int z = maxi(0, cz - r); z <= mini(SZ - 1, cz + r); ++z)
            for (int x = maxi(0, cx - r); x <= mini(SX - 1, cx + r); ++x) {
                const size_t k = size_t(x) + size_t(z) * size_t(SX) +
                                 size_t(y) * size_t(SX) * size_t(SZ);
                if (levelDisplay_.a[k] != levelGlassMtl_) continue;
                vol[size_t(x - cx + r) + size_t(z - cz + r) * size_t(n) +
                    size_t(y - cy + r) * size_t(n) * size_t(n)] = levelDisplay_.a[k];
                levelDisplay_.a[k] = mat::AIR;
                ++got;
                const int bx = x / kLevelBlockVox, bz = z / kLevelBlockVox;
                b0x = mini(b0x, bx);
                b1x = maxi(b1x, bx);
                b0z = mini(b0z, bz);
                b1z = maxi(b1z, bz);
            }
    if (got) {
        const auto t0 = std::chrono::steady_clock::now();
        int blocks = 0;
        for (int bz = maxi(0, b0z); bz <= mini(levelBZ_ - 1, b1z); ++bz)
            for (int bx = maxi(0, b0x); bx <= mini(levelBX_ - 1, b1x); ++bx) {
                meshLevelBlock(bz * levelBX_ + bx, /*live=*/true);
                ++blocks;
            }
        size_t total = 0;
        for (size_t t : levelBlockTris_) total += t;
        levelTris_ = total;
        if (carveLog) {
            std::printf("v2: bulb out -- %d glass voxels, %d block(s) re-meshed in "
                        "%.1f ms\n", got, blocks,
                        std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - t0)
                            .count());
            std::fflush(stdout);
        }
    }

    // ---- ...AND IT FALLS, IN PIECES ----------------------------------
    //
    // SPLIT INTO OCTANTS about the glass's own middle, which is v1's
    // phShatter and the same split shatterFlyer uses on a corpse -- each
    // piece is a contiguous corner of the thing rather than confetti. A
    // bulb is small, so most octants are a voxel or two and kMinBodyVoxels
    // being 1 is what lets them all be real.
    //
    // A LITTLE OUTWARD, NOT A LAUNCH. Glass that drops straight down in
    // eight touching pieces reads as one object falling; a metre a second
    // apart is enough to read as breaking, and small enough that nothing
    // is thrown across the room.
    if (shatter && ph && got > 0) {
        for (int oct = 0; oct < 8; ++oct) {
            std::vector<uint8_t> part(vol.size(), mat::AIR);
            int pn = 0;
            for (int y = 0; y < n; ++y)
                for (int z = 0; z < n; ++z)
                    for (int x = 0; x < n; ++x) {
                        const size_t k = size_t(x) + size_t(z) * size_t(n) +
                                         size_t(y) * size_t(n) * size_t(n);
                        if (vol[k] == mat::AIR) continue;
                        const int o = ((x >= r) ? 1 : 0) | ((y >= r) ? 2 : 0) |
                                      ((z >= r) ? 4 : 0);
                        if (o != oct) continue;
                        part[k] = vol[k];
                        ++pn;
                    }
            if (!pn) continue;
            const Vec3 centre{kLevelAtX + (float(cx) + 0.5f) * VOXEL_M,
                              kLevelAtY + (float(cy) + 0.5f) * VOXEL_M,
                              kLevelAtZ + (float(cz) + 0.5f) * VOXEL_M};
            const Vec3 away{((oct & 1) ? 1.0f : -1.0f) * kBulbBurstMs,
                            ((oct & 2) ? 0.6f : -0.2f) * kBulbBurstMs,
                            ((oct & 4) ? 1.0f : -1.0f) * kBulbBurstMs};
            const Vec3 spin{0.0f, 0.0f, 0.0f};
            // severed=false: an octant is already a piece -- see Debris::severed.
            markLeftLying(spawnDebris(*ph, part, n, centre, away, spin, nowMs, 0.0f,
                                      nullptr, uint8_t(kDebrisStone), kArrowAbsorbM, 0,
                                      /*severed=*/false),
                          kLevelChipLifeMs);   // see carveLevelToBody
        }
    }
    rebuildTlas();
    return true;
}

uint32_t World::assignModelTables() {
    // THE STRIDE IS READ OFF THE TABLE, NOT RESTATED AS mat::COUNT. They
    // are the same number today (Palette::look_ is built mat::COUNT long
    // and never resized) and uploadMaterials calls it `half`. Written out
    // twice, a resize of one would move every model's table out from under
    // a base computed with the other, and what that renders is not an
    // error -- it is the neighbouring model's colours.
    const uint32_t stride = uint32_t(palette.table().size());
    uint32_t slot = modelTables_;
    const uint32_t oldTables = modelTables_;
    bool reused = false;
    std::vector<uint32_t> reusedBases;   // (the released tables handed out again -- uploadMaterialsGrow rewrites them)
    auto take = [&](uint32_t &dst) {
        if (dst != 0u) return;              // already has one
        if (!freeTables_.empty()) {         // a released model's first (drainFlyerReleases)
            dst = freeTables_.back();
            freeTables_.pop_back();
            reused = true;
            reusedBases.push_back(dst);
            return;
        }
        dst = (2u + slot) * stride;
        ++slot;
    };
    for (std::vector<ModelTemplate> *v : {&pines_, &rocks_, &flowers_, &mushrooms_,
                                          &pinecones_, &cacti_, &shrubs_, &hives_, &fruit_,
                                          &chaparral_, &structures_})
        for (ModelTemplate &t : *v) take(t.matBase);
    for (HeldModel &h : held_) take(h.matBase);
    for (HeldModel &h : flyers_) take(h.matBase);
    // THE DESERT'S GROUND, a table like a model's: see desertTable_.
    if (terrain.hasDesertMap() && terrain.joinRamp("desert")) take(desertTable_);
    // ...AND THE ARCTIC'S, the same way (its block kept its own ramp: vbjoin --append-east).
    if (terrain.hasArcticMap() && terrain.joinRamp("arctic")) take(arcticTable_);
    // ...AND THE ISLAND'S SAND AND LITTER (2026-10-01).
    if (terrain.hasTropicsMap() && terrain.joinRamp("tropics")) take(tropicsTable_);
    if (slot == modelTables_) {
        // (a reused table filled with its new model's colours -- only those tables up, when nothing else moved)
        if (reused && !uploadMaterialsGrow(oldTables, reusedBases)) uploadMaterials();
        return modelTables_;             // nothing new to do
    }
    modelTables_ = slot;
    // THE CAPACITY CHANGES HERE AND ONLY HERE, which is what lets
    // uploadMaterials keep its in-place fast path for every later caller.
    // Both calls happen during the load, before a frame is drawn, and the
    // three shader binds all re-read materialBuffer() at dispatch.
    // ...AND A FEW NEW TABLES AT RUN TIME (a cave going live, 2026-11-12: the whole ~110 MB went up in one 46 ms frame) go
    // up ON THEIR OWN into the buffer's spare room -- uploadMaterialsGrow; the full rebuild when it cannot
    if (!uploadMaterialsGrow(oldTables, reusedBases)) uploadMaterials();
    return modelTables_;
}

uint8_t World::privateModelEntry(const std::array<uint8_t, 4> &c, bool conifer, bool exact,
                              const std::vector<uint8_t> &used,
                              std::vector<std::pair<uint8_t, MaterialLook>> *priv) {
    // -- THE SIDE POOL FILLS TOO, AND WHEN IT DID IT WENT BLACK ---------
    //
    // (user 2026-09-20: "the cactus shrub pallete is rendering the wrong
    //  color/missing color (black)".)
    //
    // overflowPal_ IS A PALETTE, so it has the same 255 entries everything
    // else here does -- 174 usable above TREE_BASE. That was ample when
    // only the colours the wood REFUSED reached it: there were 54. Exact
    // minting made it 3998, the pool filled after ~174, and every call past
    // that took ITS OWN overflow path -- `nearestModelColor` against a bag
    // of colours accumulated from every model in the game. The entry handed
    // back was then some other model's shade, which is what put BLACK
    // voxels through the shrubs.
    //
    // IT IS RESET INSTEAD OF GROWN, because the id it returns is never used
    // for anything: it is read back on the very next line and thrown away.
    // Nothing points into this table, so emptying it costs nothing and
    // guarantees the mint is exact and classified correctly every time.
    if (overflowPal_.used() >= int(mat::COUNT) - 4) overflowPal_ = Palette();
    const uint8_t oid = overflowPal_.forModelColor(c, conifer, exact);
    if (oid == mat::AIR) return mat::AIR;
    // -- THE SLOT MUST AGREE WITH THE WOOD ABOUT WHAT THIS *IS* ---------
    //
    // `foliage_` and `blossomId_` are set as forModelColor MINTS, and this
    // colour was minted in overflowPal_, so the wood's bits at whatever id
    // we choose belong to an unrelated colour. Every reader of those bits
    // holds a BARE id and cannot know which table is in force:
    // World::fellTree builds a felled trunk's collider from the wood and
    // not the crown by asking `palette.isFoliage(mv)` (world.h:4426, 8162).
    //
    // So do not fight it -- LAND ON AN ID THAT ALREADY AGREES. The wood's
    // bit at the chosen slot then happens to be the right answer for this
    // voxel, by construction, and every existing reader keeps working with
    // no idea any of this happened. If no slot agrees we return AIR and the
    // caller keeps the snap, which is the safe direction.
    const bool wantFoliage = overflowPal_.isFoliage(oid);
    const bool wantBlossom = overflowPal_.isBlossom(oid);
    for (int id = 251; id >= int(mat::TREE_BASE); --id) {
        if (used[size_t(id)]) continue;
        if (palette.noShare(uint8_t(id))) continue;   // a light's id -- see Palette::setNoShare
        if (palette.isFoliage(uint8_t(id)) != wantFoliage) continue;
        if (palette.isBlossom(uint8_t(id)) != wantBlossom) continue;
        bool taken = false;
        for (const auto &p : *priv)
            if (p.first == uint8_t(id)) { taken = true; break; }
        if (taken) continue;
        MaterialLook look = overflowPal_[oid];
        // -- A PROBE, AND THE ONLY WAY TO SEE THIS PATH AT ALL ----------
        //
        // A private entry is by construction a colour the wood had no room
        // for, so the voxels wearing it are a handful on one animal and a
        // frame that does not happen to contain that animal is BIT-FOR-BIT
        // identical whether this function works or does nothing. That is
        // what the first step-3 render was, and it proves nothing either
        // way.
        //
        // With V2_PRIVATE_MAGENTA set, every private entry is forced to
        // pure magenta: if the path reaches the GPU the life wears it, and
        // if it does not the frame is unchanged. An env var rather than a
        // flag because main.cpp's argument chain is at MSVC's nesting
        // limit -- see [[v2-water-panel]].
        static const bool kMagenta = std::getenv("V2_PRIVATE_MAGENTA") != nullptr;   // read once -- see exactModels
        if (kMagenta) look.albedo = Vec3(1.0f, 0.0f, 1.0f);
        priv->emplace_back(uint8_t(id), look);
        ++privateEntries_;
        static const bool kReport = std::getenv("V2_PRIVATE_REPORT") != nullptr;   // read once
        if (kReport)
            std::printf("  private  local id %3u  authored (%3u,%3u,%3u)\n",
                        unsigned(id), unsigned(c[0]), unsigned(c[1]),
                        unsigned(c[2]));
        return uint8_t(id);
    }
    return mat::AIR;
}

int World::carveLevelToBody(Physics &ph, const Vec3 &at, int radiusVox, double nowMs,
                         float absorbR, int *nVox, Vec3 *atOut) {
    if (nVox) *nVox = 0;
    // NOT clearHangReport() -- see lastHangVox_. Clearing per carve is
    // how the first shot's 2 x 2 x 25 rod hid behind the second shot's
    // four specks for three builds. The caller clears it when it wants
    // a fresh count; a carve only adds to it.
    std::vector<uint8_t> vol;
    int n = 0;
    Vec3 spoilAt{0.0f, 0.0f, 0.0f};
    // -- THE CHIP WANTS A SLOT TOO --------------------------------------
    //
    // (user 2026-09-18: "the pole just deleted itself".)
    //
    // Same reason the hanger sweep reserves one -- see the block in
    // dropLevelHangers. A full pool is the ordinary state of this map after
    // a magazine and a half, and every round after that was cutting a hole
    // that nothing came out of. Retiring the oldest settled chip to make
    // room is what the player would expect anyway: the litter of a firefight
    // is a rolling window, not the first sixty-four holes for ever.
    //
    // IT STILL CARVES IF THERE IS NO ROOM, which is the one place this
    // differs from the hanger. A hanger refused a slot is left standing and
    // the map is unchanged; a round refused one has to leave its mark or
    // the weapon stops marking walls -- reported three times -- and the
    // seven voxels it costs are the bite itself rather than a piece of
    // architecture.
    const auto tCarve = std::chrono::steady_clock::now();
    if (!carveLevel(at, radiusVox, &vol, &n, &spoilAt) || n <= 0) return -1;
    chipCarveMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tCarve).count();
    int solid = 0;
    for (uint8_t v : vol)
        if (v != mat::AIR) ++solid;
    // ASKED AFTER THE CARVE BECAUSE THE SIZE IS THE ARGUMENT. What a piece
    // may evict is anything no bigger than itself (see makeRoomForBodies),
    // and how big this chip is is not known until the bite has been taken.
    // Unlike the hanger, the carve above is not conditional on finding a
    // slot -- see the note at the top of this function.
    if (debrisFree() < 1) makeRoomForBodies(ph, 1, solid);
    if (nVox) *nVox = solid;
    if (atOut) *atOut = spoilAt;
    // Dropped where it came from with no throw and no spin, stopped by the
    // map it was cut out of, and collected by walking up to it.
    const Vec3 kNoVel{0.0f, 0.0f, 0.0f};
    const int slot = spawnDebris(ph, vol, n, spoilAt, kNoVel, kNoVel, nowMs, 0.0f, nullptr,
                                 uint8_t(kDebrisStone), absorbR);
    // -- NOBODY PICKS ANYTHING UP IN HERE ----------------------------
    //
    // (user 2026-09-17: "in the fps map, dont have the player absorb the
    //  chunks caused by the bullet. just leave them there. have them be
    //  removed after 100 seconds.")
    //
    // APPLIED AT THE SPAWN, NOT AT THE CALL SITE, and for the reason the
    // carve and the spawn were fused in the first place: a rule that
    // depends on every caller remembering a second line is a rule that has
    // already been deleted once here. Every body the LEVEL makes gets this
    // -- the chips, the hangers and the bulb glass -- because the level has
    // no gathering mechanic at all: the kit is stowed on the way in and
    // only the rifle is in the hand, so a chunk flying into the player was
    // never collecting anything, it was just disappearing.
    //
    // `absorbR` stays on the signature because the argument is what the
    // WOOD's callers use, and this function is shared.
    markLeftLying(slot, kLevelChipLifeMs);
    // ON THE FRAME IT IS CUT, beside the hole it came out of. The band is
    // otherwise written by updateDebris, which has already run by the time
    // the bullet drain gets here, so the hole was drawn one frame before
    // its chip -- V2_FIRE_LIVE counted it on every round.
    if (slot >= 0)
        setDebrisInstance(slot, debris_[size_t(slot)].pos, debris_[size_t(slot)].quat);
    // -- ...AND WHATEVER THE CUT LEFT STANDING ON AIR -------------------
    //
    // THE OTHER HALF OF THE RULE. kMinBodyVoxels' note says voxels that
    // leave the static world become a body; this is the case where the
    // voxels that have to become a body are the ones the carve did NOT
    // touch. Cut a light pole at the ankle and every voxel above the cut
    // is still in the grid, still drawn, and no longer attached to
    // anything -- which is the NOTHING FLOATS rule, broken by the one
    // static thing that had no sweep to catch it.
    //
    // INSIDE carveLevelToBody, so it cannot be forgotten by a caller for
    // the same reason the spawn above cannot be: they are one act.
    const auto tHang = std::chrono::steady_clock::now();
    dropLevelHangers(ph, at, radiusVox, nowMs);
    chipHangMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tHang).count();
    return slot;
}

bool World::levelSolid(Solid *out) const {
    if (!levelLoaded_ || levelVol_.empty()) return false;
    Solid s;
    s.interior = true;
    s.standable = true;
    s.cx = kLevelAtX + float(levelAsset_.sx) * VOXEL_M * 0.5f;
    s.cz = kLevelAtZ + float(levelAsset_.sz) * VOXEL_M * 0.5f;
    s.hx = float(levelAsset_.sx) * VOXEL_M * 0.5f;
    s.hz = float(levelAsset_.sz) * VOXEL_M * 0.5f;
    s.top = kLevelAtY + float(levelAsset_.sy) * VOXEL_M;
    s.col = levelColTop_.data();
    s.msx = int16_t(levelAsset_.sx);
    s.msz = int16_t(levelAsset_.sz);
    s.svol = &levelVol_;   // (sparse since 2026-11-10 -- collide.h volAt reads it)
    s.vsy = int16_t(levelAsset_.sy);
    s.yaw = 0;
    s.tx = kLevelAtX;
    s.tz = kLevelAtZ;
    s.baseY = kLevelAtY;
    *out = s;
    return true;
}

auto World::profile() const -> Profile {
    Profile p = prof_;
    p.poolMb = double(vertPool_.bytes() + idxPool_.bytes() + scratchPool_.bytes() +
                      rawPool_.bytes()) /
               (1024.0 * 1024.0);
    p.poolBuffers =
        vertPool_.count() + idxPool_.count() + scratchPool_.count() + rawPool_.count();
    p.pendingCompactions = pendingItems();
    p.bAcq = blasAcquireMs_;
    p.bUpd = blasUpdateMs_;
    p.bPre = blasPrebuildMs_;
    p.bRes = blasResultMs_;
    p.bigTris = bigTris_, p.bigCx = bigCx_, p.bigCz = bigCz_, p.bigFar = bigFar_;
    p.bCre = blasCreateMs_;
    return p;
}

bool World::build(const ref<Device> &device, RenderContext *ctx) {
    device_ = device;
    ctx_ = ctx;
    blasSnap(blasSnapBuild_);
    // THE LEVEL'S FILE, READ BESIDE THE MODELS (user 2026-09-29, the
    // boot-time pass). The arcade map is 470 M voxels; reading it and
    // turning it the world's way up was 1.2 s of the main thread, and none
    // of it touches the palette (loadLevel defers the colours). So it is
    // read on a thread from here and collected where loadLevel always ran.
    if (!levelLoaded_ && !levelPrefetch_.valid())
        levelPrefetch_ = std::async(std::launch::async, [path = std::string(kLevelVox())] {
            LevelPrefetch r;
            // (STRAIGHT INTO SPARSE BRICKS since 2026-11-10 -- loadLevelSparse: no dense copy of the map, ever)
            r.ok = loadLevelSparse(path, &r.src, &r.sx, &r.sy, &r.sz, &r.mo.pal, &r.err);
            return r;
        });

    // The pool has to hold the resident ring plus the models. A chunk over
    // this terrain meshes to roughly 200k triangles; kChunkUnits is that
    // with a margin, and the pool grows if the ground turns out to be
    // rougher than that. Models are a rounding error beside it.
    //
    // THE DISC'S AREA, NOT THE SQUARE'S -- and until 2026-09-18 this said
    // so in a comment while the code below multiplied (2R+1)^2. It was
    // over-allocating by 21%, which is 81 MB at the default and 250 MB at
    // --view 24, none of which could ever be reached because rering will
    // not make those chunks resident.
    //
    // THE OVER-ALLOCATION WAS ALSO THE ONLY SLACK, so replacing it with an
    // exact count needs the slack put back explicitly. kPoolSlack is that,
    // and it is a real margin rather than an artefact of a wrong formula:
    // the pool grows by copying itself device-side, so the size is chosen
    // to make that rare, not impossible.
    // THE MODELS' TRIANGLES ONLY (no chunk ring since the terrain went, 2026-10-09):
    // the kit, the life, the particles, the level -- the pool grows if they need more
    poolStreamUnits_ = size_t(64) << 20;
    pool_.init(device_, poolStreamUnits_);
    // ITS UPLOADS THROUGH THE STAGING RING (2026-10-08 lows pass) -- see TriPool::upload.
    // V2_TRIPOOL_UPLOAD_OLD=1 leaves them on updateBuffer, for A/B.
    if (!std::getenv("V2_TRIPOOL_UPLOAD_OLD")) {
        pool_.stage = [this](Buffer *dst, size_t dstOff, const void *src, size_t bytes) {
            if (!upRing_.buf && !upRingTried_) {
                upRingTried_ = true;
                upRing_.init(device_, kUpRingBytes);
            }
            uint64_t off = 0;
            if (!bytes || !upRing_.alloc(bytes, epoch_, &off)) return false;
            copyWide(upRing_.ptr + off, src, bytes);
            ctx_->copyBufferRegion(dst, dstOff, upRing_.buf.get(), off, bytes);
            return true;
        };
    }
    // The worker that re-meshes broken models -- see Remesher.
    // ...and the one that partitions a felled tree -- see shatterFelled.

    // THE WORKER THAT PARTITIONS A FELLED TREE -- see shatterFelled. The terrain rip (2026-10-09) took
    // this line out with the remesher's; without it a felled tree's partition was never run, so it
    // "GAVE UP on a partition after 10 s" and never broke into pieces (2026-10-11, the streamed wood's
    // felling). ~Shatterer stops and joins it.
    shatterer_.start();

    fence_ = device_->createFence();
    vertPool_.init(device_, ResourceBindFlags::ShaderResource, "v2::blasVerts");
    idxPool_.init(device_, ResourceBindFlags::ShaderResource, "v2::blasIndices");
    scratchPool_.init(device_, ResourceBindFlags::UnorderedAccess, "v2::blasScratch");
    rawPool_.init(device_, ResourceBindFlags::AccelerationStructure, "v2::blasRaw");
    scratchPool_.setFloor(size_t(32) << 20);   // see TransientPool::floor_
    rawPool_.setFloor(size_t(32) << 20);
    looseRawPool_.init(device_, ResourceBindFlags::AccelerationStructure, "v2::looseRaw");

    // Templates first: the terrain's grass and soil colours are sampled
    // from the palette the models bring with them.
    // Started beside the spawn search if the app asked -- see
    // prefetchGenerated -- and collected here; otherwise run here.
    loadLevel();
    loadMark("  build: the level");
    assignModelTables();

    uploadMaterials();
    loadMark("  build: model tables, materials");

    // (no models to scatter and no mesher to start: the terrain went 2026-10-09)
    return true;
}

}  // namespace v2
