// ---------------------------------------------------------------------------
// treestream.cpp -- see treestream.h.
// ---------------------------------------------------------------------------
#include "world/treestream.h"
#include "platform/framebudget.h"   // the frame's streaming slice -- the fills ask it
#include "platform/sampleprof.h"   // V2_SAMPLE_PROF: the frame thread registered from update (the 11-23 tree-LOD pass)
#include "world/clipground.h"
#include "world/pinegen.h"   // generatePines -- the tree models
#include "world/desertgen.h"   // v1.5's Sonoran desert plants (the makeshift desert, 2026-10-24)
#include "world/birchgen.h"  // ...and the quaking aspens (the Kebler prototype)
#include "world/shrubgen.h"  // ...and the Colorado shrubs
#include "world/plantgen.h"  // ...and v1.6's flowers
#include "world/understorygen.h"  // ...and the forest floor's understory
#include "world/stonegen.h"  // ...and the boulders (generateBoulderLibrary)
#include "world/place.h"     // ...and the map's place (Yosemite's own trees -- generateModels)
#include "world/desertstone.h"   // ...and the desert's volcanic stones (v1.5's, restored 2026-10-25)
#include "world/palmgen.h"       // the oasis's palms and hala (v1.7's Kualoa, back 2026-10-25)
#include <map>   // (the species census)
#include "world/islandgen.h"     // ...its broadleaves: kukui, hau, monkeypod, ironwood, 'ohi'a
#include "world/basaltgen.h"     // ...and its lava rock
#include "world/shellscan.h"     // ...and the seashells' scanned shapes (shellModel)
#include "ai/mammalgen.h"       // ...and the beach's ghost crab, on the lake bed too (walkFrameFor "gen_crab")

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "world/mapstream.h"
#include <atomic>
#include <execution>
#include <mutex>

namespace v2 {
extern uint32_t gWaterExtraBits;   // (ui/app_gui.cpp -- the underwater pass's [L] switches: 16 lakebed rocks, 17 seaweed variety)
// THE LAKE BED'S CRABS' WALK -- the beach crab's 16 frames (see crayModel_'s load) and frame 0's box, voxels (x, up, z)
// (EXTERNAL, NOT `static` -- user 2026-12-01: "why didnt it compile under blink" / "do it": a blink reload of this file
//  gave each `static` its own fresh copy -- and a std::unordered_set's comes back unconstructed, so the first count()
//  crashed and blink undid every treestream reload. An external global is bound to the running game's own, which is
//  built and full; the gTs prefix keeps the names this file's own)
std::vector<int> gTsCrabWalk;
int gTsCrabSX = 7, gTsCrabSY = 2, gTsCrabSZ = 5;
// THE STICK OFF THE TERRAIN (user 2026-12-04: "remove the stick from earth.bat terrain. the stick thats 5 voxels in
// length"): stick_1.vox (5 x 3 x 1) -- the understory sticks' variants 0 (alone), 2 (turned) and 3 (crossed with stick_2)
// are not laid; variant 1, stick_2 alone, stays as it was. The held / crafted stick_1 is untouched
// ...AND NOW EVERY STICK (user 2026-12-08: "also remove the sticks from the ground in earth.bat" -- a photo of stick_2, the
// 10 x 8 x 3 branch with its leaf tufts): variant 1 goes too, so no understory stick is laid at all. The held / crafted
// sticks are untouched. kStickTwoStays = true: stick_2 back on the floor
inline bool stickOneOnFloor(int sp) {
    if (understorygen::plantOf(sp) != understorygen::kSticks) return false;
    constexpr bool kStickTwoStays = false;
    return !kStickTwoStays || sp - understorygen::firstOf(understorygen::kSticks) != 1;
}
bool gTsStickOneSwept = false;   // (TreeStream::update: the one sweep of the regions already out -- external, as above)
bool gTsStickAllSwept = false;   // (...and the 12-08 one, for stick_2 in a game already running)
// THE PEBBLE BEDS (user 2026-12-01: "can you also create piles of pebbles like this" (a photo: a clear lake bed packed with smooth round pebbles -- white, grey, slate, tan-gold, green)): 28 smooth
// round pebbles -- four sizes x seven colours -- packed on a 0.4 m lattice wherever a slow noise says this is a pebble
// bed, to 60 m round the eye; they ride the lakebed rocks' switch. Their keys are kind 7 (kPebbleKey), a stone's own rules
// (THE LILY PADS' REACH -- user 2026-12-01: "triple the render distance of the pebbles" -> "make it the same as the
//  lillypads": 60 -> 384 m, LakeLife::padReachM on earth.bat (--view 15 x 25.6 m). Nearest first to kPebbleCap, so the
//  pool's share decides how far a lake full of beds reaches)
std::vector<int> gTsPebbleModel;
std::vector<std::array<int, 3>> gTsPebbleSize;   // (x, up, z voxels)
constexpr uint64_t kPebbleKey = 7;
// V2_BED_LOG: each lakebed pick's cost -- the probe, the new blocks, the candidates (TreeStream::weedUpdate's worker).
// TEMP ON BY DEFAULT (2026-12-01, the water's performance pass: measured in the user's next launch); V2_BED_LOG=0 off
// (asked each time, not a static: blink does not run a reloaded file's static initialisers -- it read false after a reload)
#define gTsBedLog (!(std::getenv("V2_BED_LOG") && std::getenv("V2_BED_LOG")[0] == '0'))
// THE LAKEBED PICK SENDS A DIFF (weedUpdate): the worker's own record of the keys its last pick sent (a pointer -- no
// constructor to run, so a live reload can add it), and the main thread's ask for a whole list next time (1: the pool was
// emptied or ran full, or a pick was integrated whole for another reason)
std::unordered_set<uint64_t> *gTsBedPrev = nullptr;
std::atomic<int> gTsBedFull{1};
// THE POOL'S MOVERS, BY SLOT (user 2026-12-01: "the performance is awful on the water now", measured: the crabs' walk and the
// sway each went through EVERY slot of the pool every frame -- ~450 k since the reach x3, for 66 crabs and the seaweed): the
// crabs' slots and the swaying kinds' slots (seaweed, reeds), kept from each pick's changes (weedUpdate); and each pick,
// the swaying ones within kWeedSwayM of its eye, in slot order -- the frame walks those. (Pointers: a live reload can add them)
std::unordered_set<int> *gTsCrabSet = nullptr, *gTsSwaySet = nullptr;
std::vector<int> *gTsSwayNear = nullptr, *gTsCrabList = nullptr;
std::vector<int> gTsCrabMovedWas;   // (the crab slots that walked last frame -- their motion zeroed when they stop: World::setTreeMotion)
constexpr double kWeedSwayM = 200.0;   // (past it a seaweed stands still: under the water at that range its lean is not seen)
// THE CRABS STEP 10 TIMES A SECOND, NOT EVERY FRAME (user 2026-12-01: "optimize the water. the performance is poor near
// water", measured headless at the lake: each frame a crab moved re-sent the band, and the near structure -- with the whole
// lakebed pool in it, ~595 k instances -- was rebuilt on 1445 of 1450 frames (975 with the pool off), 2.95 ms of GPU
// "nearbuild" each and the upload on the main thread). A 0.4 m/s crab moves 4 cm a step -- unseen under the water
float gTsCrabAcc = 0.0f;
constexpr float kCrabStepS = 0.1f;
// (...AND x3, 384 -> 1152 m, the same evening -- "triple the render distance of the seaweed, pebbles, and rocks")
constexpr double kPebbleCellM = 0.7, kPebbleReachM = 1152.0;   // (0.4 -> 0.7 m with the pebbles twice the size)
// (the 90 m "under every level's water" rule (ClipGround::wetOverAllLevels) went the same evening -- user: "the rocks and
//  pebbles are still appearing right in front of me": it held them out past 90 m wherever a coarse level disagreed, so
//  they came in at 90 m. One rule at every distance now)
// (24000 -> 300000 with the 384 m: ~a third of the disc's cells, the pool +276,000)
// (...300000 -> 100000 -- user 2026-12-01: "cut the pebble cap as well", the water's performance pass: 300 k of the pool's
//  ~440 k instances were pebbles, at their cap, riding every near rebuild and ~70 MB of VRAM over budget; nearest first, so
//  the near beds are unchanged and the far edge comes in)
constexpr int kPebbleCap = 100000;
static VoxModel snowDress(const VoxModel &m, uint32_t seed, int cap);   // (addSnowStages, below)
// THE FALLING SNOW'S OWN COLOURS, one per row over the surface it lies on: forced to mat::SNOW_0..2 (addSnowStages),
// which no other model colour can reach, so the tracer knows a voxel of it and its row (treeSnowHidden)
static const uint8_t kTreeSnowRgb[3][3] = {{246, 248, 251}, {246, 248, 252}, {246, 248, 253}};

bool TreeStream::readRecs(const std::string &path, std::vector<float> *rec, std::string *err) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) {
        if (err) *err = "cannot open " + path;
        return false;
    }
    char magic[8] = {};
    int32_t n = 0;
    rec->clear();
    if (std::fread(magic, 8, 1, f) == 1 && std::memcmp(magic, "VBTREE1", 7) == 0 && std::fread(&n, 4, 1, f) == 1 && n > 0) {
        rec->resize(size_t(n) * 4);
        if (std::fread(rec->data(), 16, size_t(n), f) != size_t(n)) rec->clear();
    }
    std::fclose(f);
    if (rec->empty()) {
        if (err) *err = "not a VBTREE1 file";
        return false;
    }
    return true;
}

void TreeStream::enableFlowers() {
    Layer &L = lay_[kFlowerL];
    L.base = kFrontSlots, L.slots = kFlowerSlots;   // (after the sway kits' piece pool and the grass pool)
    L.free.assign(1, {kFrontSlots, kFlowerSlots});
    L.radius = kFlowerRadiusM;
    if (const char *e = std::getenv("V2_FLOWER_RADIUS")) L.radius = float(std::atof(e));
    L.on = !std::getenv("V2_NO_FLOWERS");
}

namespace {
// -- THE MUSHROOMS REGROW LIVE (user 2026-10-11: "you cant run that change live?") ----------------
// plantgen's mushroom models are grown once, in loadModels -- so a change to the grower (the rings
// taken off) reached a running game only through a restart. kMushGenRev is the grower's revision:
// BUMP IT with any change to plantgen's plShroomRaw and its parts, and the running game (blink)
// regrows every mushroom model on its next update and puts the near ones back with them
// (TreeStream::update). gMushBuiltRev is what this game grew; a fresh launch sets it in loadModels.
//   rev 1  the four species, the look picked (recordings/0_forest_mushrooms_generated)
//   rev 2  no stem rings (plantgen kShroomRings, user: "can you remove that")
constexpr int kMushGenRev = 2;
int gMushBuiltRev = 0;
// ...KEPT IN THE PROCESS'S ENVIRONMENT TOO (user 2026-10-12: "the mushroom are currently broken again ( the pallete
// colors)"): a live reload of this file gives it a fresh gMushBuiltRev of 0, so EVERY reload regrew the mushrooms
// (2.3 s) -- and the regrow was what broke their colours (see update). The environment outlives the reload.
static int mushBuiltRev() {
    const char *e = std::getenv("V2_MUSH_BUILT_REV");
    return e ? std::atoi(e) : gMushBuiltRev;
}
static void setMushBuiltRev(int rev) {
    gMushBuiltRev = rev;
    _putenv_s("V2_MUSH_BUILT_REV", std::to_string(rev).c_str());
}
// one variant of one species, on the seeds of the look picked (recordings/0_forest_mushrooms_generated)
VoxModel mushModel(int sp, int i) {
    return plantgen::plBuildChecked(0x5A00u + uint32_t(sp), uint32_t(i),
                                    [sp, i](plantgen::PlRng &r, bool full) { return plantgen::plShroomRaw(sp, i, r, full); });
}
// a model's column tops (the walk lands on them -- mushroomsNear): world column (x, z) is vox (x, y);
// empty if the World turned the model's axes some other way
std::vector<int16_t> colTopOf(const VoxModel &vm, int sx, int sy, int sz) {
    std::vector<int16_t> top;
    if (vm.sx != sx || vm.sy != sz || vm.sz != sy) return top;
    top.assign(size_t(sx) * size_t(sz), 0);
    for (int y = 0; y < vm.sy; ++y)
        for (int x = 0; x < vm.sx; ++x)
            for (int h = vm.sz - 1; h >= 0; --h)
                if (vm.at(x, y, h)) { top[size_t(x) + size_t(y) * size_t(sx)] = int16_t(h + 1); break; }
    return top;
}
uint32_t flHash(int x, int z, uint32_t s) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(z) * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
// THE FOREST THINNED (user 2026-11-27: "the trees are so dense I cant really move through the forest" -> "lets try to thin out
// the forest by 25%"): V2_FOREST_THIN=<percent> leaves that share of the tree layer's crowns out, each by a fixed hash of
// where it stands -- the same trees every launch, on every map. A thinned crown keeps its RECORD (its index is its TreeId and
// seeds every later tree's species -- deleting it would re-roll the forest and point the saves' felled trees at others):
// fill gives it an empty slot, so it has no model, no trunk to walk into, no share of the far ground's canopy tint, and no
// web or beehive hung on it. 0 / unset: every crown, as before.
static int forestThinPermille() {
    static const int v = [] {
        const char *e = std::getenv("V2_FOREST_THIN");
        const double p = e && *e ? std::atof(e) : 0.0;
        return int(std::clamp(p, 0.0, 100.0) * 10.0 + 0.5);
    }();
    return v;
}
static bool forestThinned(float x, float z) {
    const int pm = forestThinPermille();
    return pm > 0 && int(flHash(int(std::lround(x * 10.0f)), int(std::lround(z * 10.0f)), 0x7A1Bu) % 1000u) < pm;
}
float flNoise(double x, double z, double cell, uint32_t s) {   // 0..1, smooth, on a cell lattice
    const double fx = x / cell, fz = z / cell;
    const int ix = int(std::floor(fx)), iz = int(std::floor(fz));
    const float tx = float(fx - ix), tz = float(fz - iz);
    const float sx = tx * tx * (3 - 2 * tx), sz = tz * tz * (3 - 2 * tz);
    auto v = [&](int a, int b) { return float(flHash(a, b, s) & 1023u) / 1023.0f; };
    const float a0 = v(ix, iz) + (v(ix + 1, iz) - v(ix, iz)) * sx;
    const float a1 = v(ix, iz + 1) + (v(ix + 1, iz + 1) - v(ix, iz + 1)) * sx;
    return a0 + (a1 - a0) * sz;
}
}  // namespace

// A REGION'S FLOWERS: a 1 m lattice, each cell a chance by the cover's class
// (geobake: 2 green meadow, 8 aspen floor, 7 dry meadow, 1 the woods), raised
// inside colonies (a 9 m noise) and nothing outside them; each colony is one or
// two kinds (a 21 m noise picks them) from what that ground grows. plantgen's
// slots: 0 shooting star, 1 pussypaws, 2 penstemon, 3 lupine, 4 mule's ears, 5 paintbrush.
// (the vegetables -- see enableVeg, below with the hives)
extern std::string gVegPath[2];
bool carrotPicked(double x, double z);
bool vegPlanted(int veg, VoxModel *out);

void TreeStream::genFlowers(ClipGround &ground, int64_t k) {
    genFlowers(ground, k, lay_[kFlowerL].regions[k]);
}

// (into OUT, touching nothing of the stream's own -- so update can grow several regions' flowers on the pool at once,
//  2026-11-12 earth.bat: Diablo's meadows made each update's flower fills 13 ms median, 36 ms worst, on the main thread)
void TreeStream::genFlowers(ClipGround &ground, int64_t k, std::vector<Rec> &out) const {
    out.clear();
    const int rx = int(k >> 32), rz = int(int32_t(uint32_t(k)));
    const double x0 = rx * double(kRegionM), z0 = rz * double(kRegionM);
    // (21 m of margin: the peaks' snow reads the slope 20 m round a flower)
    const DemTiles::View v = ground.viewWorld(x0 - 21.0, z0 - 21.0, x0 + kRegionM + 21.0, z0 + kRegionM + 21.0);
    if (v.w <= 0) return;
    // (ON EVERY CORE, sixteen rows a piece -- the streaming core, 2026-11-15: one region grown alone was 13 ms median and
    //  36 ms worst on update's thread, a hitch at every 256 m walked through a meadow; the pieces go into `out` in the rows'
    //  own order, so the records and their indices are what they were. V2_FILL_SERIAL=1: one piece after another)
    constexpr int kRowsPer = 16;
    const int nRows = int(kRegionM), nPieces = (nRows + kRowsPer - 1) / kRowsPer;
    std::vector<std::vector<Rec>> pieces(static_cast<size_t>(nPieces));
    // THE UNDERSTORY (kUnderGroup, world/understorygen.h -- the ecological floor's phase 3, user 2026-11-17: "continue with
    // the understory plants" + "add pinecones to the forest floor"): a 1 m lattice of its own, each spot's chances by
    // where it is -- under the lidar crowns (ClipGround::crownCoverAt), at the woods' edge, or in the open -- and by the
    // floor's wetness (floorWetAt, the floor's own rule): sword ferns and sedge in the damp shade, huckleberry through the
    // woods' middle, beargrass and kinnikinnick on the dry rises and edges, sedge in a meadow's wet hollows, and fallen
    // cones under every crown. Each plant in its own ~8 m colonies (none outside them, twice at their hearts) so a slope
    // is a fern bank here and a huckleberry thicket there; the cones strewn evenly. Every map one rule (no crown cover --
    // a map streamed in sections: the "forest" class stands in for the crowns). V2_NO_UNDERSTORY=1: none (the A/B)
    static const bool kNoUnder = std::getenv("V2_NO_UNDERSTORY") != nullptr;
    // ...THE CONES ONLY UNDER A TREE (user, the same day: "only add pinecones where there are trees"): a 1 m mask of this
    // region's real crowns -- every lidar crown's disc (canopyIn: the trees loaded, any map) -- and a cone only inside it
    std::vector<uint8_t> crownMask;
    const int x0i = int(std::floor(x0)), z0i = int(std::floor(z0));
    if (!kNoUnder) {
        crownMask.assign(size_t(kRegionM) * size_t(kRegionM), 0);
        std::vector<CanopyCrown> cs;
        canopyIn(x0 - 9.0, z0 - 9.0, x0 + kRegionM + 9.0, z0 + kRegionM + 9.0, &cs);
        for (const CanopyCrown &cc : cs) {
            if (cc.h < 2.0f) continue;
            const float r = std::clamp(cc.r, 1.0f, 8.0f);
            const int i0 = std::max(0, int(std::floor(cc.x - r)) - x0i), i1 = std::min(int(kRegionM) - 1, int(std::floor(cc.x + r)) - x0i);
            const int j0 = std::max(0, int(std::floor(cc.z - r)) - z0i), j1 = std::min(int(kRegionM) - 1, int(std::floor(cc.z + r)) - z0i);
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) {
                    const float dx = float(x0i + i) + 0.5f - cc.x, dz = float(z0i + j) + 0.5f - cc.z;
                    if (dx * dx + dz * dz <= r * r) crownMask[size_t(j) * size_t(kRegionM) + size_t(i)] = 1;
                }
        }
    }
    auto underCrown = [&](double x, double z) {
        const int i = int(std::floor(x)) - x0i, j = int(std::floor(z)) - z0i;
        return i >= 0 && j >= 0 && i < int(kRegionM) && j < int(kRegionM) && crownMask[size_t(j) * size_t(kRegionM) + size_t(i)];
    };
    auto growUnder = [&](int gx, int gz, std::vector<Rec> &mine) {
        const uint32_t h = flHash(gx, gz, 0x0DE57u);
        const float u = float(h & 4095u) / 4095.0f;
        if (u > 0.85f) return;   // (the most any spot asks for, a cheap early out -- 0.45 until the ferns' 12-03 raise)
        const double x = gx + 0.1 + 0.8 * float((h >> 12) & 255u) / 255.0f, z = gz + 0.1 + 0.8 * float((h >> 20) & 255u) / 255.0f;
        const int cls = v.cover(x, z) >> 4;
        if (cls != 1 && cls != 2 && cls != 6 && cls != 7 && cls != 8) return;
        const float sx = float(v.heightM(x + 1.0, z) - v.heightM(x - 1.0, z)) * 0.5f;
        const float sz = float(v.heightM(x, z + 1.0) - v.heightM(x, z - 1.0)) * 0.5f;
        if (sx * sx + sz * sz > 1.0f) return;   // (past 45 degrees: scree and rock)
        const float c = ground.hasCrownCover() ? ground.crownCoverAt(x, z) : (cls == 1 ? 0.7f : 0.0f);
        const float wet = ground.floorWetAt(v, x, z);
        float pr[understorygen::kPlants] = {};   // a square metre's chance of each, before the colonies
        float &pF = pr[understorygen::kFern], &pH = pr[understorygen::kHuckle], &pB = pr[understorygen::kBeargrass];
        float &pK = pr[understorygen::kKinnik], &pS = pr[understorygen::kSedge], &pC = pr[understorygen::kCones];
        if (underCrown(x, z)) pC = 0.06f;   // (a tree's own crown over it, whatever the cover round it)
        // STICKS (user 2026-11-20: "add sticks under the trees"): under a tree's own crown, as the cones, a little more often
        if (underCrown(x, z)) pr[understorygen::kSticks] = 0.08f;
        // APPLES (user 2026-11-20: "scatter the apple.vox around the pine forest... make it somewhat rare though" + "put
        // them on the ground... not in trees"): on the forest floor -- under a crown or in the woods, open ones too -- ~3 in
        // 1000 square metres, scattered evenly (no colonies), never hung in a tree
        // ...TWICE AS RARE (user 2026-11-21: "make the apples twice as rare"): ~1.5 in 1000 square metres (was 0.003)
        // ...AND TWICE AS RARE AGAIN (user 2026-11-23, the same words): ~0.75 in 1000 square metres (was 0.0015)
        // ...AND AGAIN (user 2026-11-23 evening: "make the apple 2x as rare"): ~0.375 in 1000 square metres (was 0.00075)
        if (underCrown(x, z) || c > 0.12f) pr[understorygen::kApples] = 0.0001875f;   // (half again -- user 2026-11-24: "make the apples twice as rare again"; was 0.000375)
        if (c > 0.4f) {   // under the crowns
            // THE FERNS 2.5x (user 2026-12-03, ours ~15% ground cover in the damp shade against the real ~40% of a
            // hemlock / sword fern forest -- NPS Mount Rainier: "do this"): 0.12 -> 0.30 damp, 0.03 -> 0.08 between
            if (wet > 0.3f) pF = 0.30f, pS = wet > 0.75f ? 0.03f : 0.0f, pH = 0.02f;
            else if (wet > -0.3f) pH = 0.05f, pF = 0.08f, pB = 0.006f;
            else pK = 0.03f, pB = 0.025f, pH = 0.015f;
        } else if (c > 0.12f) {   // the woods' edge, open woods
            pH = 0.05f, pB = wet < 0.2f ? 0.03f : 0.008f;
            pF = wet > 0.0f ? 0.03f : 0.0f, pK = wet < -0.3f ? 0.02f : 0.0f;
        } else {   // the open
            pS = wet > 0.5f ? 0.06f : 0.0f, pH = 0.003f;
            if (cls != 2 && cls != 8) pB = wet < -0.2f ? 0.006f : 0.0f;
            if (cls == 6) pK = wet < 0.0f ? 0.01f : 0.0f;
            // THE MEADOWS' OWN (user 2026-11-20, an open subalpine meadow one flat green -- "heather, huckleberry and
            // wildflower patches (lupine, paintbrush) in clumps"): the heather's mats on the drier ground, the lupine through
            // the middle, the paintbrush scattered in both, the huckleberry's thickets -- each in its own ~8 m colonies (the
            // loop below), so a slope is a lupine field here and a heather bench there, never an even sprinkle
            if (cls == 2 || cls == 7 || cls == 8) {
                pr[understorygen::kHeather] = wet < 0.3f ? 0.08f : 0.0f;
                pr[understorygen::kLupine] = wet > -0.4f && wet < 0.6f ? 0.06f : 0.0f;
                pr[understorygen::kPaintbrush] = wet < 0.5f ? 0.025f : 0.0f;
                pH = wet < 0.4f ? 0.03f : 0.003f;
            }
        }
        float acc = 0.0f;
        for (int p = 0; p < understorygen::kPlants; ++p) {
            if (pr[p] <= 0.0f) continue;
            const float col = (p == understorygen::kCones || p == understorygen::kSticks || p == understorygen::kApples)
                                  ? 1.0f
                                  : std::clamp((flNoise(x, z, 8.0, 0xC0100u + uint32_t(p) * 977u) - 0.35f) * 4.0f, 0.0f, 2.0f);
            acc += pr[p] * col;
            if (u >= acc) continue;
            if (ground.peakSnowAt(v, x, z) >= 0.05f || ground.onRoad(x, z, 0.8)) return;
            if (carrotPicked(float(x), float(z))) return;   // (picked up -- takeVeg -- or knocked out -- cutPlant)
            Rec r;
            r.x = float(x), r.z = float(z), r.h = 0.0f, r.r = 0.0f;
            r.group = kUnderGroup;
            r.sp = uint8_t(understorygen::firstOf(p) + int((h >> 28) % uint32_t(understorygen::kVariants[p])));
            if (stickOneOnFloor(int(r.sp))) return;   // (stick_1 off the terrain -- user 2026-12-04, see stickOneOnFloor)
            mine.push_back(r);
            return;
        }
    };
    auto grow = [&](int piece) {
    std::vector<Rec> &mine = pieces[size_t(piece)];
    for (int j = piece * kRowsPer; j < std::min(nRows, (piece + 1) * kRowsPer); ++j)
        for (int i = 0; i < int(kRegionM); ++i) {
            const int gx = int(std::floor(x0)) + i, gz = int(std::floor(z0)) + j;
            if (!kNoUnder) growUnder(gx, gz, mine);
            const uint32_t h = flHash(gx, gz, 0xF10u);
            const float u = float(h & 4095u) / 4095.0f;
            if (u > 0.18f) continue;   // the most any class asks for, a cheap early out
            const double x = gx + 0.15 + 0.7 * float((h >> 12) & 255u) / 255.0f;
            const double z = gz + 0.15 + 0.7 * float((h >> 20) & 255u) / 255.0f;
            const int cls = v.cover(x, z) >> 4;
            // (TWICE v1.6's first density, user 2026-10-10: "can you double the frequency of the flowers")
            float p = cls == 2 ? 0.09f : cls == 8 ? 0.06f : cls == 7 ? 0.04f : cls == 1 ? 0.008f : 0.0f;
            if (p <= 0.0f) continue;
            const float colony = flNoise(x, z, 9.0, 0xC010u);
            if (cls == 1) {
                // THE WOODS AT v1.6's RATE (user 2026-10-10: "I want to see more flowers in the
                // forest. make it match the frequency of v1.6"): v1.6 (chunks.h at 32473a32) put a
                // candidate every 0.8 m at 0.12 over HALF its 10 m species regions (colonyCoverage
                // 0.5) -- ~5 flowers a live group, 0.025 a square metre over the floor. So: half
                // the colonies live, and a flat 0.05 a square metre inside them.
                p = colony > 0.5f ? 0.05f : 0.0f;
            } else {
                p *= std::clamp((colony - 0.35f) * 5.0f, 0.0f, 2.0f);   // 0 outside a colony, x2 at its heart
            }
            if (u >= p) continue;
            if (ground.peakSnowAt(v, x, z) >= 0.05f) continue;   // none in the peaks' snow
            if (ground.onRoad(x, z, 0.5)) continue;   // none on a road (user 2026-11-12: "dont grow wheat on the roads")
            if (carrotPicked(x, z)) continue;   // (knocked out this session -- cutPlant)
            // the colony's two kinds, from what this ground grows
            const float pick = flNoise(x, z, 21.0, 0x5BEC1u);
            static const int kDry[3] = {4, 4, 5}, kMeadow[6] = {3, 3, 0, 2, 5, 4}, kAspenFl[4] = {3, 3, 2, 5}, kWood[2] = {2, 1};
            const int *set = cls == 7 ? kDry : cls == 2 ? kMeadow : cls == 8 ? kAspenFl : kWood;
            const int nset = cls == 7 ? 3 : cls == 2 ? 6 : cls == 8 ? 4 : 2;
            const int a = set[std::min(nset - 1, int(pick * float(nset)))];
            const int b = set[std::min(nset - 1, int(std::fmod(pick * 7.31f, 1.0f) * float(nset)))];
            Rec r;
            r.x = float(x), r.z = float(z), r.h = 0.0f, r.r = 0.0f;
            r.group = uint8_t(kFlowerGroup + (((h >> 28) & 7u) < 5u ? a : b));
            mine.push_back(r);
        }
    };
    {
        static const bool kGrowSerial = std::getenv("V2_FILL_SERIAL") != nullptr || std::getenv("V2_CORE_OLD") != nullptr;
        std::vector<int> ids(static_cast<size_t>(nPieces));
        for (int q = 0; q < nPieces; ++q) ids[size_t(q)] = q;
        if (kGrowSerial) std::for_each(ids.begin(), ids.end(), grow);
        else std::for_each(std::execution::par, ids.begin(), ids.end(), grow);
        size_t total = 0;
        for (const auto &pc : pieces) total += pc.size();
        out.reserve(total + 64);
        for (const auto &pc : pieces) out.insert(out.end(), pc.begin(), pc.end());
    }
    // -- THE CARROTS' PATCHES (see enableCarrots): a kCarrotCellM lattice, one cell in kCarrotPatchOdds a patch -- on
    //    the woods' floor, the meadow and the aspens, never in water or the peaks' snow -- of 3 to 7 carrots strewn
    //    kCarrotSpreadM round its middle, each a hash of the cell; and one patch always at the first spawn (world
    //    -7651, 13491: the carrot planted there first). A carrot pulled up stays pulled (gCarrotPicked).
    for (int veg = 0; veg < kVegKinds; ++veg) {
        if (gVegPath[veg].empty()) continue;
        static constexpr double kCarrotCellM = 16.0, kCarrotSpreadM = 0.9;
        static constexpr uint32_t kCarrotPatchOdds = 40;
        const uint32_t salt = veg == kVegOnion ? 0x0410Au : 0u;   // (the onions' patches are their own)
        const auto patch = [&](double cx, double cz, uint32_t h) {
            const int n = 3 + int((h >> 8) % 5u);
            for (int c = 0; c < n; ++c) {
                const uint32_t hc = flHash(int(h & 0xFFFFu) + c * 7919, int(h >> 16) - c * 104729, 0xCA770u ^ salt);
                const double ang = 6.283185307 * double(hc & 1023u) / 1024.0;
                const double rad = kCarrotSpreadM * std::sqrt(double((hc >> 10) & 1023u) / 1024.0);
                const double x = cx + std::cos(ang) * rad, z = cz + std::sin(ang) * rad;
                if (x < x0 || z < z0 || x >= x0 + kRegionM || z >= z0 + kRegionM) continue;   // (the next region's own)
                if (carrotPicked(x, z)) continue;
                const int cls = v.cover(x, z) >> 4;
                if (cls != 1 && cls != 2 && cls != 8) continue;
                if (ground.peakSnowAt(v, x, z) >= 0.05f) continue;
                if (ground.onRoad(x, z, 0.5)) continue;   // (none on a road)
                // ...AND NONE ON A CLIFF (user 2026-11-18, a patch of carrots up a talus face: "make sure carrots dont spawn in
                // the cliff"): the ground goes to rock and talus with the slope (ClipGround::texelAt -- talus through the grass
                // from 0.45, all rock past 0.84-1.19), whatever the photograph's class says -- so only gentle ground, under
                // ~22 degrees over the DEM's own metre, grows them
                {
                    const float gx = float((v.heightM(x + 1.0, z) - v.heightM(x - 1.0, z)) * 0.5);
                    const float gz = float((v.heightM(x, z + 1.0) - v.heightM(x, z - 1.0)) * 0.5);
                    if (gx * gx + gz * gz > 0.40f * 0.40f) continue;
                }
                Rec r;
                r.x = float(x), r.z = float(z), r.h = 0.0f, r.r = 0.0f;
                r.group = uint8_t(kFlowerGroup + kCarrotFlower + veg);
                out.push_back(r);
            }
        };
        const int c0x = int(std::floor(x0 / kCarrotCellM)), c0z = int(std::floor(z0 / kCarrotCellM));
        const int c1x = int(std::floor((x0 + kRegionM) / kCarrotCellM)), c1z = int(std::floor((z0 + kRegionM) / kCarrotCellM));
        for (int cz = c0z; cz <= c1z; ++cz)
            for (int cx = c0x; cx <= c1x; ++cx) {
                const uint32_t h = flHash(cx, cz, 0xCA7707u ^ salt);
                if (h % kCarrotPatchOdds != 0u) continue;
                patch((cx + 0.2 + 0.6 * double((h >> 12) & 255u) / 255.0) * kCarrotCellM,
                      (cz + 0.2 + 0.6 * double((h >> 20) & 255u) / 255.0) * kCarrotCellM, h);
            }
        if (veg == kVegCarrot) patch(-7651.0, 13491.0, 0x5EED0007u);   // (the first carrot's patch)
        else patch(-7643.0, 13497.0, 0x5EED0011u);                       // (...and an onion patch beside it)
    }
}

namespace {
std::string gHivePath;          // enableHives: v1.6's beehive.vox
bool gHiveTreesShown = true;    // the trees' switch the hives were last placed under (update)
}

void TreeStream::enableHives(const std::string &voxPath) { gHivePath = voxPath; }

// AN ICE SPIKE, GROWN (kIceGroup -- the island's Antarctica): 10 cm voxels, z up. Variant v: 0-2 one spire (3, 5.5 and
// 8.5 m), 3-5 a cluster of three to five leaning round a tallest one. Each spire a tapered cone, faceted by its noise,
// leaning a little; pale ice outside, a deeper blue core showing on the faces, white frost on the tops. Its foot sinks a
// voxel (the mushrooms' layer) so it stands out of the snow, not on it
static VoxModel iceSpikeModel(int v) {
    struct Spire { float x, y, h, r, lx, ly; };
    std::vector<Spire> sp;
    auto rnd = [](uint32_t a, uint32_t b) { return float(flHash(int(a), int(b), 0x1CE5u) & 4095u) / 4095.0f; };
    if (v < 3) {
        const float h = v == 0 ? 3.0f : v == 1 ? 5.5f : 8.5f;
        sp.push_back({0.0f, 0.0f, h, 0.28f + 0.11f * h, 0.06f * (rnd(v, 1) - 0.5f), 0.06f * (rnd(v, 2) - 0.5f)});
    } else {
        const int n = v + 0;   // 3, 4, 5
        const float H = 4.5f + 1.6f * float(v - 3);
        sp.push_back({0.0f, 0.0f, H, 0.3f + 0.1f * H, 0.0f, 0.0f});
        for (int k = 1; k < n; ++k) {
            const float a = 6.2831853f * (float(k) + rnd(v, uint32_t(k)) * 0.6f) / float(n - 1);
            const float d = 1.1f + 0.9f * rnd(v, uint32_t(k + 10));
            const float h = H * (0.35f + 0.4f * rnd(v, uint32_t(k + 20)));
            sp.push_back({d * std::cos(a), d * std::sin(a), h, 0.25f + 0.1f * h, 0.18f * std::cos(a), 0.18f * std::sin(a)});
        }
    }
    float x0 = 0, x1 = 0, y0 = 0, y1 = 0, top = 0;
    for (const Spire &s : sp) {
        x0 = std::min(x0, s.x - s.r + std::min(0.0f, s.lx * s.h)), x1 = std::max(x1, s.x + s.r + std::max(0.0f, s.lx * s.h));
        y0 = std::min(y0, s.y - s.r + std::min(0.0f, s.ly * s.h)), y1 = std::max(y1, s.y + s.r + std::max(0.0f, s.ly * s.h));
        top = std::max(top, s.h);
    }
    VoxModel m;
    m.sx = int(std::ceil((x1 - x0) / VOXEL_M)) + 2, m.sy = int(std::ceil((y1 - y0) / VOXEL_M)) + 2;
    m.sz = int(std::ceil(top / VOXEL_M)) + 2;
    m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
    m.pal[0] = {214, 238, 248, 255};   // pale ice
    m.pal[1] = {168, 214, 238, 255};   // ice
    m.pal[2] = {112, 172, 220, 255};   // the deep blue core
    m.pal[3] = {246, 251, 255, 255};   // frost
    for (int z = 0; z < m.sz; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x) {
                const float px = x0 + (float(x) - 0.5f) * VOXEL_M, py = y0 + (float(y) - 0.5f) * VOXEL_M, pz = (float(z) - 0.5f) * VOXEL_M;
                uint8_t best = 0;
                for (const Spire &s : sp) {
                    if (pz > s.h) continue;
                    const float f = 1.0f - pz / s.h;   // 1 at the foot, 0 at the point
                    const float cx = s.x + s.lx * pz, cy = s.y + s.ly * pz;
                    const float dx = px - cx, dy = py - cy;
                    const float ang = std::atan2(dy, dx);
                    const float facet = 1.0f + 0.12f * std::sin(5.0f * ang + s.h) + 0.06f * std::sin(11.0f * ang + 2.0f * pz);
                    const float rr = s.r * std::pow(f, 0.85f) * facet;
                    const float d = std::sqrt(dx * dx + dy * dy);
                    if (d > rr) continue;
                    const float edge = rr - d;
                    uint8_t c = edge < 0.12f ? 1 : edge < 0.3f ? 2 : 3;   // the faces pale, then ice, the core deep blue
                    if (f < 0.12f || (pz > s.h * 0.75f && edge < 0.12f && rnd(uint32_t(x * 31 + y), uint32_t(z)) < 0.5f)) c = 4;
                    best = std::max(best, c == 3 ? uint8_t(3) : c);
                }
                if (best) m.m[size_t(x) + size_t(y) * m.sx + size_t(z) * m.sx * m.sy] = best;
            }
    return m;
}

// A SEASHELL, GROWN (kShellGroup; user 2026-10-31: "procedurally generate seashells on the beaches of various colors. do
// orange, purple, and cyan seashells"): 10 cm voxels, z up (the .vox's axes), its BOTTOM row buried by the fill (the
// mushrooms' layer sinks a voxel), so what shows is the top -- shape 0 a scallop (a 3 x 3 fan, its ribs light and dark,
// the hinge's two ears), 1 a clam (2 x 2, a domed middle), 2 a conch (3 long on its side, the body to the spire, a cream
// lip); colour 0 orange, 1 purple, 2 cyan
static VoxModel shellModel(int shape, int colour) {
    static const uint8_t kCol[3][3][3] = {{{230, 120, 40}, {250, 178, 98}, {186, 84, 24}},     // orange: base, light, dark
                                          {{142, 70, 172}, {192, 132, 216}, {96, 44, 126}},    // purple
                                          {{38, 188, 200}, {132, 226, 232}, {24, 138, 152}}};  // cyan
    VoxModel m;
    for (int c = 0; c < 3; ++c) m.pal[size_t(c)] = {kCol[colour][c][0], kCol[colour][c][1], kCol[colour][c][2], 255};
    m.pal[3] = {244, 230, 208, 255};   // a cream lip
    // ...FROM REAL SCANS, TWICE THE SIZE (user 2026-12-01: "revoxelize the seashells to be twice as big. find a high quality
    // seashell model somewhere that free and open, then voxelize it for the different colors we have"): world/shellscan.h --
    // three CC0 Smithsonian scans voxelised (6x5, 4x3, 6x3 where they were 3x3, 2x2, 3x2 -- doubled again for an hour, then
    // back, user 2026-12-01: "restore the size of the previous seashells"), each voxel's tone from the
    // scan's own light and dark (1 base, 2 light, 3 dark -- this palette's order); z 0 the row the sand takes. The
    // hand-drawn three are gone; the cream lip's entry stays in the palette, unused
    const ShellScan &sc = kShellScan[std::clamp(shape, 0, 2)];
    m.sx = sc.sx, m.sy = sc.sy, m.sz = sc.sz;
    m.m.assign(size_t(m.sx * m.sy * m.sz), 0);
    for (size_t i = 0; i < m.m.size() && sc.tone[i]; ++i) m.m[i] = uint8_t(sc.tone[i] - '0');
    return m;
}

// -- THE VEGETABLES -- see enableVeg -----------------------------------------------------------------------------
// vegPlanted: the .vox as it stands in the ground, its bottom kVegBuryRows rows sunk under the soil. (Its green was
// the grass blades' ramp for an hour -- "make the green stem of the carrot match the grass strands" -- and is the
// model's own again: "match the color stem of the hand held carrot like before".)
std::string gVegPath[2];
std::unordered_set<int64_t> gCarrotPicked;   // the vegetables pulled up this session, by world decimetre
// how many rows of each sit in the soil -- ONE coloured row out (user 2026-10-20): the carrot's root 4 of its 5 (its
// orange shoulder showing), the onion's bulb 2 of its 3 (its top)
static constexpr int kVegBuryRows[2] = {4, 2};
static int64_t carrotKey(double x, double z) { return (int64_t(std::llround(x * 10.0)) << 32) ^ int64_t(uint32_t(std::llround(z * 10.0))); }
bool carrotPicked(double x, double z) { return gCarrotPicked.count(carrotKey(x, z)) > 0; }
// ...WHOLE AND IN ITS OWN COLOURS, SUNK (user 2026-10-20: "make the carrots in the terrain match the color stem of the
// hand held carrot like before" + "the onions are flickering in the ground"): the .vox as it is -- the green the hand
// holds -- and its buried rows LEFT ON and sunk into the ground (fill: kVegBuryRows under the footing) rather than
// cut off. Cut, its bottom row stood exactly on the ground's top face, the onion's whole bulb coplanar with it: the two
// surfaces fought for every pixel. Sunk, that row is inside the ground and nothing is shared.
bool vegPlanted(int veg, VoxModel *out) {
    if (veg < 0 || veg > 1 || gVegPath[veg].empty()) return false;
    std::string err;
    if (!voxLoad(gVegPath[veg], out, &err) || out->sz <= kVegBuryRows[veg]) {
        std::printf("  veg      %s not loaded: %s%c", gVegPath[veg].c_str(), err.c_str(), 10);
        return false;
    }
    std::printf("  veg      %s: %d x %d x %d, %d rows of it sunk into the ground%c", gVegPath[veg].c_str(), out->sx, out->sy,
                out->sz, kVegBuryRows[veg], 10);
    return true;
}
void TreeStream::enableVeg(int veg, const std::string &voxPath) {
    if (veg >= 0 && veg < kVegKinds) gVegPath[veg] = voxPath;
}

int TreeStream::takeVeg(World &world, const Vec3 &eye, const Vec3 &dir, float reachM, Vec3 *at) {
    const Layer &L = lay_[kFlowerL];
    if (!L.on) return -1;
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    int best = -1, bestVeg = -1;
    float bestT = 1e30f;
    Vec3 bestAt{0, 0, 0};
    double bestWx = 0.0, bestWz = 0.0;
    for (const auto &kv : L.active) {
        const auto rit = L.regions.find(kv.first);
        if (rit == L.regions.end()) continue;
        const std::vector<Rec> &rs = rit->second;
        for (int i = 0; kv.second.step == 1 && i < kv.second.n && i < int(rs.size()); ++i) {
            const Rec &r = rs[size_t(i)];
            const bool apple = r.group == kUnderGroup && understorygen::plantOf(int(r.sp)) == understorygen::kApples;
            if (!apple && (r.group < kFlowerGroup + kCarrotFlower || r.group >= kFlowerGroup + kCarrotFlower + kVegKinds)) continue;
            const int s = kv.second.start + i;
            if (s < 0 || size_t(s) >= slots_.size() || slots_[size_t(s)].model < 0) continue;
            const World::TreeSlot &sl = slots_[size_t(s)];
            const auto km = kindOfModel_.find(sl.model);
            if (km == kindOfModel_.end()) continue;
            const Kind &k = kinds_[size_t(km->second)];
            const float hx = 0.5f * float(k.sx) * VOXEL_M, hz = 0.5f * float(k.sz) * VOXEL_M;
            const float c = kC[sl.turn & 3u], sn = kS[sl.turn & 3u];
            const float sunk = apple ? 0.0f : float(kVegBuryRows[int(r.group) - (kFlowerGroup + kCarrotFlower)]) * VOXEL_M;   // (see vegPlanted)
            const Vec3 mid(sl.x + (c * hx + sn * hz), sl.y + sunk + 0.5f * (k.hM - sunk), sl.z + (-sn * hx + c * hz));
            // THE RAY AGAINST THE WHOLE PLANT (user 2026-10-21: "when IM CLEARLY clicking the carrot with the left mouse
            // buttton, but its not registering ... the hit detection is inconsistent"): it was a 0.32 m ball round the
            // plant's middle, so its leafy top, the root at the ground and a stalk swayed aside all missed. Now a box
            // from the ground to the top of its leaves, as wide as its footprint (and never under kVegHitHalfM a side),
            // with kVegHitPadM round it for the sway
            static constexpr float kVegHitHalfM = 0.20f, kVegHitPadM = 0.08f;
            const float bh = std::max(kVegHitHalfM, std::max(hx, hz)) + kVegHitPadM;
            const Vec3 lo(mid.x - bh, sl.y + sunk - kVegHitPadM, mid.z - bh), hi(mid.x + bh, sl.y + k.hM + kVegHitPadM, mid.z + bh);
            float t0 = 0.0f, t1 = reachM;
            bool miss = false;
            for (int ax = 0; ax < 3 && !miss; ++ax) {
                const float o = ax == 0 ? eye.x : ax == 1 ? eye.y : eye.z, dd = ax == 0 ? dir.x : ax == 1 ? dir.y : dir.z;
                const float a = ax == 0 ? lo.x : ax == 1 ? lo.y : lo.z, b = ax == 0 ? hi.x : ax == 1 ? hi.y : hi.z;
                if (std::fabs(dd) < 1e-6f) {
                    if (o < a || o > b) miss = true;
                    continue;
                }
                float ta = (a - o) / dd, tb = (b - o) / dd;
                if (ta > tb) std::swap(ta, tb);
                t0 = std::max(t0, ta), t1 = std::min(t1, tb);
                if (t0 > t1) miss = true;
            }
            if (miss) continue;
            const float t = t0;
            if (t < bestT)
                bestT = t, best = s, bestAt = Vec3(mid.x, sl.y + sunk, mid.z), bestWx = r.x, bestWz = r.z,
                bestVeg = apple ? kVegApple : int(r.group) - (kFlowerGroup + kCarrotFlower);
        }
    }
    if (best < 0) return -1;
    gCarrotPicked.insert(carrotKey(bestWx, bestWz));
    slots_[size_t(best)] = World::TreeSlot{};
    world.setTreeBand(slots_, {{best, best + 1}}, false);
    *at = bestAt;
    return bestVeg;
}

// THE FOLIAGE AND THE FLOWERS TAKE A BLOW (user 2026-11-23: "my bullets are not effecting these plants" -> "my fists do
// nothing either.. make them hittable" -> "all foilage and flowers should be hittable"): the forest floor's understory
// (ferns, huckleberry, beargrass, kinnikinnick, sedge, the meadow's flowers) and v1.6's flowers -- the flower layer, not a
// solid to anything -- along the ray from `eye` (local) within reachM: the nearest one is knocked out, for the session
// (gCarrotPicked, as a pulled carrot is), and where it stood and how far are given back. The pickings stay picks: the
// vegetables, the apples, the cones and the sticks are not cut (the right button takes them -- takeVeg)
bool TreeStream::cutPlant(World &world, const Vec3 &eye, const Vec3 &dir, float reachM, Vec3 *at, float *dist) {
    const Layer &L = lay_[kFlowerL];
    if (!L.on) return false;
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    int best = -1;
    float bestT = 1e30f;
    Vec3 bestAt{0, 0, 0};
    double bestWx = 0.0, bestWz = 0.0;
    for (const auto &kv : L.active) {
        const auto rit = L.regions.find(kv.first);
        if (rit == L.regions.end()) continue;
        const std::vector<Rec> &rs = rit->second;
        for (int i = 0; kv.second.step == 1 && i < kv.second.n && i < int(rs.size()); ++i) {
            const Rec &r = rs[size_t(i)];
            if (r.group == kUnderGroup) {
                const int p = understorygen::plantOf(int(r.sp));
                if (p == understorygen::kApples || p == understorygen::kCones || p == understorygen::kSticks) continue;
            } else if (r.group < kFlowerGroup || r.group >= kFlowerGroup + kCarrotFlower) {
                continue;   // (a vegetable: pulled, not cut)
            }
            const int s = kv.second.start + i;
            if (s < 0 || size_t(s) >= slots_.size() || slots_[size_t(s)].model < 0) continue;
            const World::TreeSlot &sl = slots_[size_t(s)];
            const auto km = kindOfModel_.find(sl.model);
            if (km == kindOfModel_.end()) continue;
            const Kind &k = kinds_[size_t(km->second)];
            if (k.genKind == 3) continue;   // (one that bites -- plantAlong: a chunk out, never the whole plant)
            const float hx = 0.5f * float(k.sx) * VOXEL_M, hz = 0.5f * float(k.sz) * VOXEL_M;
            const float c = kC[sl.turn & 3u], sn = kS[sl.turn & 3u];
            const Vec3 mid(sl.x + (c * hx + sn * hz), sl.y, sl.z + (-sn * hx + c * hz));
            // the plant's box from the ground to its top, its footprint wide (never under 0.15 m a side) + a little sway
            static constexpr float kHalfMinM = 0.15f, kPadM = 0.06f;
            const float bh = std::max(kHalfMinM, std::max(hx, hz)) + kPadM;
            const Vec3 lo(mid.x - bh, sl.y - kPadM, mid.z - bh), hi(mid.x + bh, sl.y + k.hM + kPadM, mid.z + bh);
            float t0 = 0.0f, t1 = reachM;
            bool miss = false;
            for (int ax = 0; ax < 3 && !miss; ++ax) {
                const float o = ax == 0 ? eye.x : ax == 1 ? eye.y : eye.z, dd = ax == 0 ? dir.x : ax == 1 ? dir.y : dir.z;
                const float a = ax == 0 ? lo.x : ax == 1 ? lo.y : lo.z, b = ax == 0 ? hi.x : ax == 1 ? hi.y : hi.z;
                if (std::fabs(dd) < 1e-6f) {
                    if (o < a || o > b) miss = true;
                    continue;
                }
                float ta = (a - o) / dd, tb = (b - o) / dd;
                if (ta > tb) std::swap(ta, tb);
                t0 = std::max(t0, ta), t1 = std::min(t1, tb);
                if (t0 > t1) miss = true;
            }
            if (miss || t0 >= bestT) continue;
            bestT = t0, best = s, bestAt = Vec3(mid.x, sl.y + 0.5f * k.hM, mid.z), bestWx = r.x, bestWz = r.z;
        }
    }
    if (best < 0) return false;
    gCarrotPicked.insert(carrotKey(bestWx, bestWz));   // (not grown again this session -- see genFlowers)
    slots_[size_t(best)] = World::TreeSlot{};
    world.setTreeBand(slots_, {{best, best + 1}}, false);
    if (at) *at = bestAt;
    if (dist) *dist = bestT;
    return true;
}

// -- A CHUNK OUT, NOT THE WHOLE PLANT (user 2026-11-24: "when hitting this fower/bush it instantly dissapears... it should
//    only take a chunk out like everything else... nothing should instantly dissapear") --------------------------------
// The flower layer's plants that keep their voxels (genKind 3, loadModels) are found along the ray as cutPlant finds them
// and handed back as the shrubs are (shrubsNear): a toolOnly solid on its slot, carved by the same bite (World::carveModel)
bool TreeStream::plantAlong(const Vec3 &eye, const Vec3 &dir, float reachM, Solid *so, float *dist) const {
    const Layer &L = lay_[kFlowerL];
    if (!ok || !L.on || !shown_[kFlowerL]) return false;
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    int best = -1, bestKind = -1;
    float bestT = 1e30f;
    for (const auto &kv : L.active) {
        if (kv.second.step != 1) continue;
        // (the region's square against the ray's reach first: 256 m regions, a reach of a few to 120 m)
        const int rx = int(kv.first >> 32), rz = int(int32_t(uint32_t(kv.first)));
        (void)rx, (void)rz;
        for (int i = 0; i < kv.second.n; ++i) {
            const int s = kv.second.start + i;
            if (s < 0 || size_t(s) >= slots_.size()) continue;
            const World::TreeSlot &sl = slots_[size_t(s)];
            const int h = findHandle(s);
            if (sl.model < 0 && !(h >= 0 && !worked_[size_t(h)].felled)) continue;
            int kind = kindOfDrawn(sl.model);
            if (kind < 0 && h >= 0) kind = worked_[size_t(h)].kind;
            if (kind < 0 || size_t(kind) >= kinds_.size()) continue;
            const Kind &k = kinds_[size_t(kind)];
            if (k.genKind != 3 || layerOfGroup(k.group) != kFlowerL) continue;
            const float hx = 0.5f * float(k.sx) * VOXEL_M, hz = 0.5f * float(k.sz) * VOXEL_M;
            const float c = kC[sl.turn & 3u], sn = kS[sl.turn & 3u];
            const Vec3 mid(sl.x + (c * hx + sn * hz), sl.y, sl.z + (-sn * hx + c * hz));
            // (quick out: the plant's middle more than the reach and its size off the ray's start)
            const float ex = mid.x - eye.x, ez = mid.z - eye.z, ext = std::max(hx, hz) + 0.3f;
            if (ex * ex + ez * ez > (reachM + ext) * (reachM + ext)) continue;
            static constexpr float kHalfMinM = 0.15f, kPadM = 0.06f;
            const float bh = std::max(kHalfMinM, std::max(hx, hz)) + kPadM;
            const Vec3 lo(mid.x - bh, sl.y - kPadM, mid.z - bh), hi(mid.x + bh, sl.y + k.hM + kPadM, mid.z + bh);
            float t0 = 0.0f, t1 = reachM;
            bool miss = false;
            for (int ax = 0; ax < 3 && !miss; ++ax) {
                const float o = ax == 0 ? eye.x : ax == 1 ? eye.y : eye.z, dd = ax == 0 ? dir.x : ax == 1 ? dir.y : dir.z;
                const float a = ax == 0 ? lo.x : ax == 1 ? lo.y : lo.z, b = ax == 0 ? hi.x : ax == 1 ? hi.y : hi.z;
                if (std::fabs(dd) < 1e-6f) {
                    if (o < a || o > b) miss = true;
                    continue;
                }
                float ta = (a - o) / dd, tb = (b - o) / dd;
                if (ta > tb) std::swap(ta, tb);
                t0 = std::max(t0, ta), t1 = std::min(t1, tb);
                if (t0 > t1) miss = true;
            }
            if (miss || t0 >= bestT) continue;
            bestT = t0, best = s, bestKind = kind;
        }
    }
    if (best < 0) return false;
    const World::TreeSlot &sl = slots_[size_t(best)];
    const Kind &kd = kinds_[size_t(bestKind)];
    const float hx = 0.5f * float(kd.sx) * VOXEL_M, hz = 0.5f * float(kd.sz) * VOXEL_M;
    const float c = kC[sl.turn & 3u], sn = kS[sl.turn & 3u];
    Solid o;
    o.cx = sl.x + (c * hx + sn * hz), o.cz = sl.z + (-sn * hx + c * hz);
    o.hx = (sl.turn & 1) ? hz : hx, o.hz = (sl.turn & 1) ? hx : hz;
    o.top = sl.y + float(kd.sy) * VOXEL_M;
    o.standable = false;
    o.toolOnly = true;
    o.ownerChunk = World::kStreamTreeOwner;
    o.decorSlot = int32_t(best);
    o.modelIndex = int16_t(snowCode(bestKind, -1));
    o.tx = sl.x, o.tz = sl.z;
    o.yaw = uint8_t(sl.turn & 3u);
    o.baseY = sl.y;
    o.msx = int16_t(kd.sx), o.msz = int16_t(kd.sz), o.vsy = int16_t(kd.sy);
    if (so) *so = o;
    if (dist) *dist = bestT;
    return true;
}

float TreeStream::aspenShareNear(double wx, double wz, float r) const {
    const Layer &L = lay_[kTreeL];
    if (!ok || !L.on) return -1.0f;
    const int rx0 = int(std::floor((wx - r) / kRegionM)), rx1 = int(std::floor((wx + r) / kRegionM));
    const int rz0 = int(std::floor((wz - r) / kRegionM)), rz1 = int(std::floor((wz + r) / kRegionM));
    int n = 0, a = 0;
    for (int rz = rz0; rz <= rz1; ++rz)
        for (int rx = rx0; rx <= rx1; ++rx) {
            const auto it = L.regions.find(key(rx, rz));
            if (it == L.regions.end()) continue;
            for (const Rec &rc : it->second) {
                const double dx = double(rc.x) - wx, dz = double(rc.z) - wz;
                if (dx * dx + dz * dz > double(r) * double(r)) continue;
                ++n;
                if (rc.group == kAspen) ++a;
            }
        }
    return n ? float(a) / float(n) : -1.0f;
}

bool TreeStream::nearestVeg(int veg, const Vec3 &from, Vec3 *at) const {
    const Layer &L = lay_[kFlowerL];
    float bd = 1e30f;
    for (const auto &kv : L.active) {
        const auto rit = L.regions.find(kv.first);
        if (rit == L.regions.end()) continue;
        const std::vector<Rec> &rs = rit->second;
        for (int i = 0; kv.second.step == 1 && i < kv.second.n && i < int(rs.size()); ++i) {
            if (rs[size_t(i)].group != kFlowerGroup + kCarrotFlower + veg) continue;
            const int s = kv.second.start + i;
            if (s < 0 || size_t(s) >= slots_.size() || slots_[size_t(s)].model < 0) continue;
            const World::TreeSlot &sl = slots_[size_t(s)];
            const float dx = sl.x - from.x, dz = sl.z - from.z, d = dx * dx + dz * dz;
            if (d < bd) bd = d, *at = Vec3(sl.x, sl.y + float(kVegBuryRows[veg]) * VOXEL_M, sl.z);
        }
    }
    return bd < 1e29f;
}

// THE STICK A SPARK LANDED BY (see the header) -- takeVeg's walk over the flower layer's records, the understory's sticks
bool TreeStream::stickNear(const Vec3 &p, float r, Vec3 *mid, float *wx, float *wz) const {
    const Layer &L = lay_[kFlowerL];
    if (!L.on) return false;
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    float bd = r * r;
    bool got = false;
    for (const auto &kv : L.active) {
        const auto rit = L.regions.find(kv.first);
        if (rit == L.regions.end()) continue;
        const std::vector<Rec> &rs = rit->second;
        for (int i = 0; kv.second.step == 1 && i < kv.second.n && i < int(rs.size()); ++i) {
            const Rec &rc = rs[size_t(i)];
            if (rc.group != kUnderGroup || understorygen::plantOf(int(rc.sp)) != understorygen::kSticks) continue;
            const int s = kv.second.start + i;
            if (s < 0 || size_t(s) >= slots_.size() || slots_[size_t(s)].model < 0) continue;
            const World::TreeSlot &sl = slots_[size_t(s)];
            const auto km = kindOfModel_.find(sl.model);
            if (km == kindOfModel_.end()) continue;
            const Kind &k = kinds_[size_t(km->second)];
            const float hx = 0.5f * float(k.sx) * VOXEL_M, hz = 0.5f * float(k.sz) * VOXEL_M;
            const float c = kC[sl.turn & 3u], sn = kS[sl.turn & 3u];
            const Vec3 m(sl.x + (c * hx + sn * hz), sl.y, sl.z + (-sn * hx + c * hz));
            // (across the whole stick, not its middle alone: the box's half width as slack -- a spark on either end counts)
            const float slack = std::max(hx, hz);
            const float dx = m.x - p.x, dz = m.z - p.z, d = std::max(0.0f, std::sqrt(dx * dx + dz * dz) - slack);
            if (std::fabs(p.y - sl.y) > 0.6f || d * d > bd) continue;
            bd = d * d, got = true, *mid = m, *wx = rc.x, *wz = rc.z;
        }
    }
    return got;
}

bool TreeStream::burnStick(World &world, float wx, float wz) {
    const Layer &L = lay_[kFlowerL];
    for (const auto &kv : L.active) {
        const auto rit = L.regions.find(kv.first);
        if (rit == L.regions.end()) continue;
        const std::vector<Rec> &rs = rit->second;
        for (int i = 0; kv.second.step == 1 && i < kv.second.n && i < int(rs.size()); ++i) {
            const Rec &rc = rs[size_t(i)];
            if (rc.x != wx || rc.z != wz || rc.group != kUnderGroup) continue;
            const int s = kv.second.start + i;
            if (s < 0 || size_t(s) >= slots_.size() || slots_[size_t(s)].model < 0) return false;
            gCarrotPicked.insert(carrotKey(rc.x, rc.z));
            slots_[size_t(s)] = World::TreeSlot{};
            world.setTreeBand(slots_, {{s, s + 1}}, false);
            return true;
        }
    }
    return false;
}

namespace {
std::string gSpiderPath;   // enableWebs: the user's spider.vox

// A SPIDER WEB, grown (one generation rule: this is the web's only grower). A .vox (z up) one voxel thick, in its
// x (out from the bark) and z (up): AN ORB (user 2026-10-21: "instead of making the spider webs a triangle ... make the
// spider web circular on trees ... make the web 50% smaller" -- the triangle hung from bark and ground, 3 x 3.4 m, is
// gone): a frame ring kWebD across (1.7 m) touching the bark at its middle, two guy threads from the ring out to the
// bark above and below that, kWebSpokes spokes from a free zone round the hub out to the ring, and one ring inside.
// One voxel each (Bresenham, midpoint circles) or they merge into a felt. Palette entry 1 is the silk -- the string
// voxel's own cream (kVoxKindRgb[kVkString]). The spider is NOT in it: it walks the threads as its own two models
// (spiderPart, ForestApp::tickSpiders); hubU/V its rest, the orb's middle.
constexpr int kWebD = 17, kWebSpokes = 8;
VoxModel webModel(int *silk, int *hubU, int *hubV) {
    VoxModel vm;
    vm.sx = kWebD, vm.sy = 1, vm.sz = kWebD;
    vm.m.assign(size_t(kWebD) * size_t(kWebD), 0);
    vm.pal[0] = {kVoxKindRgb[kVkString][0], kVoxKindRgb[kVkString][1], kVoxKindRgb[kVkString][2], 255};
    auto put = [&](int x, int z) {
        if (x < 0 || z < 0 || x >= kWebD || z >= kWebD) return;
        vm.m[size_t(x) + size_t(z) * size_t(kWebD)] = 1;
    };
    auto line = [&](int x0, int z0, int x1, int z1) {
        const int dx = std::abs(x1 - x0), dz = -std::abs(z1 - z0), sx = x0 < x1 ? 1 : -1, sz = z0 < z1 ? 1 : -1;
        int e = dx + dz;
        for (;;) {
            put(x0, z0);
            if (x0 == x1 && z0 == z1) return;
            const int e2 = 2 * e;
            if (e2 >= dz) e += dz, x0 += sx;
            if (e2 <= dx) e += dx, z0 += sz;
        }
    };
    auto circle = [&](int cx, int cz, int r) {   // midpoint
        int x = r, z = 0, e = 1 - x;
        while (x >= z) {
            const int px[8] = {x, z, -z, -x, -x, -z, z, x}, pz[8] = {z, x, x, z, -z, -x, -x, -z};
            for (int q = 0; q < 8; ++q) put(cx + px[q], cz + pz[q]);
            ++z;
            if (e < 0) e += 2 * z + 1;
            else --x, e += 2 * (z - x) + 1;
        }
    };
    const int R = kWebD / 2, hx = R, hz = R;   // the hub, the orb's middle; the ring meets the bark (x 0) there
    circle(hx, hz, R);
    // the guy threads: from the ring's upper and lower left out to the bark, so it hangs from the wood along an edge
    line(int(std::lround(hx - R * 0.7071)), int(std::lround(hz + R * 0.7071)), 0, hz + R - 1);
    line(int(std::lround(hx - R * 0.7071)), int(std::lround(hz - R * 0.7071)), 0, hz - R + 1);
    constexpr double kFree = 1.5;   // the hub's free zone, voxels
    for (int k = 0; k < kWebSpokes; ++k) {
        const double ang = 6.283185307 * double(k) / kWebSpokes + 0.2;
        line(int(std::lround(hx + kFree * std::cos(ang))), int(std::lround(hz + kFree * std::sin(ang))),
             int(std::lround(hx + R * std::cos(ang))), int(std::lround(hz + R * std::sin(ang))));
    }
    circle(hx, hz, int(std::lround(0.55 * R)));   // ONE ring inside (two at 17 voxels ran together into a felt)
    int n = 0;
    for (const uint8_t v : vm.m) n += v == 1;
    if (silk) *silk = n;
    if (hubU) *hubU = hx;
    if (hubV) *hubV = hz;
    return vm;
}

// THE SPIDER'S TWO PARTS (user 2026-10-13: "the spider has an animation. play the animtaion"): spider.vox is a 12-frame
// MagicaVoxel clip of two models -- the 2 x 2 body (model 1: three black, one red) and a one-voxel LEG (model 0) that
// shuffles along under it -- each laid here as a standing .vox (its x/y in x/z, one deep), so it lies flat in a web
// (ForestApp::tickSpiders turns it along the thread it walks)
VoxModel spiderPart(const VoxModel &p) {
    VoxModel vm;
    vm.sx = p.sx, vm.sy = 1, vm.sz = p.sy;
    vm.m.assign(size_t(vm.sx) * size_t(vm.sz), 0);
    vm.pal = p.pal;
    for (int y = 0; y < p.sy; ++y)
        for (int x = 0; x < p.sx; ++x)
            for (int z = 0; z < p.sz; ++z)
                if (const uint8_t e = p.at(x, y, z)) vm.m[size_t(x) + size_t(y) * size_t(vm.sx)] = e;
    return vm;
}
}   // namespace

// THE SAME ORB FOR THE CAVES (user 2026-10-27: "add spider webs to the caves" -> "same ones on the trees") --
// cave::build hangs it from their walls (declared in world/cavegen.h)
VoxModel orbWebModel(int *silk, int *hubU, int *hubV) { return webModel(silk, hubU, hubV); }

void TreeStream::enableWebs(const std::string &spiderVox) { gSpiderPath = spiderVox; }

namespace {
// THE TREE PACK, AGAIN (user 2026-10-26: "also update the folder with all the tree .vox files in it" -- the CC BY pack,
// source/tree-pack/voxelbit-tahoe-trees, last made 10-17 with 79 trees): V2_EXPORT_TREES=<folder> writes every model
// the world registers as a TREE -- what the asset editor's deck cycles through -- as <species>_<height>m_<n>.vox
// (voxSave), then reads each back with voxLoad and counts the voxels that differ (0 or it says so).
void exportTree(const VoxModel &m, const std::string &species) {
    static const char *dir = std::getenv("V2_EXPORT_TREES");
    if (!dir || m.sx <= 0) return;
    static std::map<std::string, int> seen;
    std::string name = species;
    for (char &c : name) c = (c == ' ' || c == '\'') ? '-' : char(std::tolower(static_cast<unsigned char>(c)));
    char file[256];
    std::snprintf(file, sizeof file, "%s_%02dm_%02d.vox", name.c_str(), int(std::lround(double(m.sz) * VOXEL_M)), seen[name]++);
    const std::string path = std::string(dir) + "/" + file;
    if (!voxSave(path, m)) {
        std::printf("  export   %s -- could not be written\n", path.c_str());
        return;
    }
    VoxModel back;
    std::string err;
    long diff = 0;
    if (!voxLoad(path, &back, &err)) diff = -1;
    else if (back.sx != m.sx || back.sy != m.sy || back.sz != m.sz) diff = -2;
    else
        for (size_t k = 0; k < m.m.size(); ++k)
            if ((m.m[k] != 0) != (back.m[k] != 0) || (m.m[k] && m.pal[size_t(m.m[k] - 1)] != back.pal[size_t(back.m[k] - 1)])) ++diff;
    std::printf("  export   %-40s %d x %d x %d%s\n", file, m.sx, m.sy, m.sz,
                diff == 0 ? "" : diff == -1 ? (" -- READ BACK FAILED: " + err).c_str() : diff == -2 ? " -- READ BACK A DIFFERENT SIZE" : " -- VOXELS DIFFER");
}
}   // namespace

// THE MAP'S OWN LIDAR STONES (tools/rock2boulders --shapes: <name>.vbbshapes beside its .vbboulders, user 2026-10-29) --
// set by loadRocks before generateModels runs; none: the grown library
std::vector<stonegen::LidarShape> gTsRockShapes;   // (external -- see gTsCrabWalk's note)

// A DECK TREE'S VOXELS, grown again (V2_DECK_ALL's species the map has no model for): slot < 1000 a pinegen slot, as
// generatePines grows it; 1000 + i the birchgen aspen slot i, as generateModels does
// THE SCANNED DOUGLAS-FIRS (user 2026-11-28: "do the real step data for the douglas firs" -> "make sure to only build these
// new trees in asset.bat, not earth"): tools/dfir_scan.py's real trees -- Weiser et al. 2022's ground laser scans (CC-BY-SA
// 4.0), voxelized at 10 cm in the game's own Douglas-fir colours -- C:/voxelbit/library/trees_scan/douglas-fir/*.vox.
// ASSET.BAT'S DECK ONLY: nothing in the wood draws them (deckTrees / deckVoxels are the deck's). Sorted by name: deck
// slot kScanSlot0 + i is file i
static constexpr int kScanSlot0 = 3000;
// ...SHOWN BY [L]'S SWITCH (user 2026-11-28: "I dont see a toggle to toggle the new with the old"): V2_DECK_SCANS=1 (set by
// ForestApp::setDeckScans -- the process's environment lives through a live reload) puts the scans in the line-up IN
// PLACE OF the game's Douglas-firs; off, the game's and no scans
bool TreeStream::deckScans() {
    const char *e = std::getenv("V2_DECK_SCANS");
    return e && std::atoi(e) != 0;
}
static const std::vector<std::string> &scanDfirFiles() {
    static std::vector<std::string> files = [] {
        std::vector<std::string> v;
        std::error_code ec;
        for (const auto &e : std::filesystem::directory_iterator("C:/voxelbit/library/trees_scan/douglas-fir", ec))
            if (e.path().extension() == ".vox") v.push_back(e.path().string());
        std::sort(v.begin(), v.end());
        return v;
    }();
    return files;
}
// THE SCANNED FERNS (user 2026-12-01: "find me some high quality ferns and voxelize them on asset.bat"): tools/fern_scan.py's
// four ferns of Poly Haven's "Fern 02" (Rob Tuytel's scan, CC0), voxelized at 10 cm -- at their real size and grown 2.5x
// (more 10 cm voxels, a mature sword fern's size) -- C:/voxelbit/library/ferns/*.vox. ASSET.BAT'S DECK ONLY, right after
// the saplings; nothing in the wood draws them. Deck slot kFernSlot0 + i is file i (sorted by name)
static constexpr int kFernSlot0 = 3500;
static const std::vector<std::string> &scanFernFiles() {
    static std::vector<std::string> files = [] {
        std::vector<std::string> v;
        std::error_code ec;
        for (const auto &e : std::filesystem::directory_iterator("C:/voxelbit/library/ferns", ec))
            if (e.path().extension() == ".vox") v.push_back(e.path().string());
        std::sort(v.begin(), v.end());
        return v;
    }();
    return files;
}
// ALL THE SAPLINGS ON ONE SCENE (user 2026-11-29: "on asset.bat can you put all the saplings on one scene"): deck slot
// kSaplingSceneSlot is one model -- every sapling / seedling pinegen grows on earth.bat's map (the deck's own filter, picked
// by deckTrees into gTsSaplingSlots) and the crafting bench's sapling (decoration/sapling.vox), stood in two rows on one
// floor, the shorter in front, each a little apart; their colours put in one table (the first 255; past that the nearest)
static constexpr int kSaplingSceneSlot = 9000;
std::vector<int> gTsSaplingSlots;   // (external -- see gTsCrabWalk's note)
static VoxModel saplingScene() {
    std::vector<VoxModel> ms;
    std::vector<std::string> names;   // (each one's name, for the log -- "which sapling is this")
    for (int s : gTsSaplingSlots) {
        VoxModel m = pinegen::pgTree(pinegen::pgHash(0x9A1E5EEDu * 31u + 0x5100u + uint32_t(s)), s);
        if (m.sx > 0) ms.push_back(std::move(m)), names.push_back(std::string(pinegen::kPgSlotSpecs[size_t(s)].arch) + " (slot " + std::to_string(s) + ")");
    }
    {
        VoxModel m;
        std::string err;
        if (voxLoad("C:/voxelbit/game/assets/decoration/sapling.vox", &m, &err) && m.sx > 0)
            ms.push_back(std::move(m)), names.push_back("the crafting bench's sapling (decoration/sapling.vox)");
    }
    VoxModel out;
    if (ms.empty()) return out;
    {   // (shortest first -- the names with them)
        std::vector<size_t> ord(ms.size());
        for (size_t i = 0; i < ord.size(); ++i) ord[i] = i;
        std::stable_sort(ord.begin(), ord.end(), [&](size_t a, size_t b) { return ms[a].sz < ms[b].sz; });
        std::vector<VoxModel> m2;
        std::vector<std::string> n2;
        for (size_t i : ord) m2.push_back(std::move(ms[i])), n2.push_back(names[i]);
        ms.swap(m2), names.swap(n2);
    }
    constexpr int kGap = 8;   // (80 cm between)
    const size_t half = (ms.size() + 1) / 2;   // (the shorter half in front)
    int rowW[2] = {0, 0}, rowD[2] = {0, 0}, H = 0;
    for (size_t i = 0; i < ms.size(); ++i) {
        const int r = i < half ? 0 : 1;
        rowW[r] += ms[i].sx + kGap, rowD[r] = std::max(rowD[r], ms[i].sy), H = std::max(H, ms[i].sz);
    }
    out.sx = std::max(rowW[0], rowW[1]), out.sy = rowD[0] + kGap + rowD[1], out.sz = H;
    out.m.assign(size_t(out.sx) * size_t(out.sy) * size_t(out.sz), 0);
    int used = 0;
    auto colour = [&](const std::array<uint8_t, 4> &c) -> uint8_t {
        int best = 0, bestD = 1 << 30;
        for (int k = 0; k < used; ++k) {
            const auto &q = out.pal[size_t(k)];
            const int d = (q[0] - c[0]) * (q[0] - c[0]) + (q[1] - c[1]) * (q[1] - c[1]) + (q[2] - c[2]) * (q[2] - c[2]);
            if (d == 0) return uint8_t(k + 1);
            if (d < bestD) bestD = d, best = k;
        }
        if (used < 255) {
            out.pal[size_t(used)] = c;
            return uint8_t(++used);
        }
        return uint8_t(best + 1);
    };
    int cur[2] = {(out.sx - rowW[0]) / 2, (out.sx - rowW[1]) / 2};
    for (size_t i = 0; i < ms.size(); ++i) {
        const VoxModel &m = ms[i];
        const int r = i < half ? 0 : 1;
        const int ox = cur[r] + kGap / 2, oy = r == 0 ? (rowD[0] - m.sy) / 2 : rowD[0] + kGap + (rowD[1] - m.sy) / 2;
        cur[r] += m.sx + kGap;
        std::printf("  sapling  %s row, #%zu from the -x end: %s, %.1f m\n", r == 0 ? "front" : "back ", r == 0 ? i + 1 : i + 1 - half,
                    names[i].c_str(), double(m.sz) * 0.1);
        uint8_t map[256] = {};
        for (int z = 0; z < m.sz; ++z)
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x) {
                    const uint8_t v = m.m[size_t(x) + size_t(y) * size_t(m.sx) + size_t(z) * size_t(m.sx) * size_t(m.sy)];
                    if (!v) continue;
                    if (!map[v]) map[v] = colour(m.pal[size_t(v - 1)]);
                    out.m[size_t(ox + x) + size_t(oy + y) * size_t(out.sx) + size_t(z) * size_t(out.sx) * size_t(out.sy)] = map[v];
                }
    }
    std::printf("v2: deck -- all the saplings: %zu on one scene (%d x %d x %d voxels, %d colours)\n", ms.size(), out.sx, out.sy, out.sz,
                used);
    std::fflush(stdout);
    return out;
}
// A LINE-UP ON ONE MODEL (the decor shelf's entries -- the mushrooms, the ferns): the models smallest to biggest (height,
// then footprint), perRow to a row, gap voxels apart, the SMALL ROWS NEAREST THE DECK'S EYE (the corner it looks from is
// the model's high y -- the first cut had the tall row in front, hiding the rest); their colours in one table
// (saplingScene's: the first 255, the nearest past that)
static VoxModel lineUpScene(std::vector<VoxModel> ms, int perRow, int gap) {
    VoxModel out;
    if (ms.empty()) return out;
    std::stable_sort(ms.begin(), ms.end(), [](const VoxModel &a, const VoxModel &b) {
        return a.sz != b.sz ? a.sz < b.sz : a.sx * a.sy < b.sx * b.sy;
    });
    const int rows = int((ms.size() + size_t(perRow) - 1) / size_t(perRow));
    std::vector<int> rowW(size_t(rows), 0), rowD(size_t(rows), 0);
    int H = 0;
    for (size_t i = 0; i < ms.size(); ++i) {
        const size_t r = i / size_t(perRow);
        rowW[r] += ms[i].sx + gap, rowD[r] = std::max(rowD[r], ms[i].sy), H = std::max(H, ms[i].sz);
    }
    out.sx = *std::max_element(rowW.begin(), rowW.end());
    out.sy = 0;
    for (int r = 0; r < rows; ++r) out.sy += rowD[size_t(r)] + (r ? gap : 0);
    out.sz = H;
    out.m.assign(size_t(out.sx) * size_t(out.sy) * size_t(out.sz), 0);
    int used = 0;
    auto colour = [&](const std::array<uint8_t, 4> &c) -> uint8_t {
        int best = 0, bestD = 1 << 30;
        for (int k = 0; k < used; ++k) {
            const auto &q = out.pal[size_t(k)];
            const int d = (q[0] - c[0]) * (q[0] - c[0]) + (q[1] - c[1]) * (q[1] - c[1]) + (q[2] - c[2]) * (q[2] - c[2]);
            if (d == 0) return uint8_t(k + 1);
            if (d < bestD) bestD = d, best = k;
        }
        if (used < 255) {
            out.pal[size_t(used)] = c;
            return uint8_t(++used);
        }
        return uint8_t(best + 1);
    };
    int rowY = 0, curX = 0;
    for (size_t i = 0; i < ms.size(); ++i) {
        const VoxModel &m = ms[i];
        const size_t r = i / size_t(perRow);
        if (i % size_t(perRow) == 0) {
            if (r) rowY += rowD[r - 1] + gap;
            curX = (out.sx - rowW[r]) / 2;
        }
        const int ox = curX + gap / 2, oy = out.sy - (rowY + (rowD[r] - m.sy) / 2) - m.sy;   // (row 0, the smallest, at high y)
        curX += m.sx + gap;
        uint8_t map[256] = {};
        for (int z = 0; z < m.sz; ++z)
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x) {
                    const uint8_t v = m.m[size_t(x) + size_t(y) * size_t(m.sx) + size_t(z) * size_t(m.sx) * size_t(m.sy)];
                    if (!v) continue;
                    if (!map[v]) map[v] = colour(m.pal[size_t(v - 1)]);
                    out.m[size_t(ox + x) + size_t(oy + y) * size_t(out.sx) + size_t(z) * size_t(out.sx) * size_t(out.sy)] = map[v];
                }
    }
    std::printf("v2: deck -- a line-up of %zu, %.1f to %.1f m tall (%d x %d x %d voxels, %d colours)\n", ms.size(),
                double(std::min_element(ms.begin(), ms.end(), [](const VoxModel &a, const VoxModel &b) { return a.sz < b.sz; })->sz) * 0.1,
                double(H) * 0.1, out.sx, out.sy, out.sz, used);
    std::fflush(stdout);
    return out;
}
// THE GAME'S MUSHROOMS ON THE DECOR SHELF (user 2026-12-03: "put the games mushrooms in decor"): one deck entry a species --
// every variant the wood grows of it (mushModel, the wood's own seeds: plantgen's four, 58 models), lined up (lineUpScene).
// Deck slot kMushDeckSlot0 + species, inside the decor shelf's range (kFernSlot0 .. +500 -- ForestApp::deckShelfTrees),
// so deckVoxels takes it before the ferns' check
static constexpr int kMushDeckSlot0 = 3900;
static VoxModel mushScene(int sp) {
    if (sp < 0 || sp >= plantgen::kShKinds) return VoxModel{};
    std::vector<VoxModel> ms;
    for (int i = 0; i < plantgen::kShVariants[sp]; ++i) {
        VoxModel m = mushModel(sp, i);
        if (m.sx > 0) ms.push_back(std::move(m));
    }
    std::printf("v2: deck -- the %s\n", plantgen::plShroomName(sp));
    return lineUpScene(std::move(ms), 6, 3);   // (six to a row, 30 cm between)
}
// ...AND THE SCANNED FERNS IN ONE SLOT THE SAME WAY (user 2026-12-03: "put the ferns in one slot like the other ones" / "in
// decor"): every scanFernFiles file, real size and grown 2.5x, on one model -- deck slot kFernSlot0
static VoxModel fernScene() {
    std::vector<VoxModel> ms;
    for (const std::string &f : scanFernFiles()) {
        VoxModel m;
        std::string err;
        if (voxLoad(f, &m, &err) && m.sx > 0) ms.push_back(std::move(m));
        else std::printf("v2: deck fern %s: %s\n", f.c_str(), err.c_str());
    }
    std::printf("v2: deck -- the ferns\n");
    return lineUpScene(std::move(ms), 4, 4);   // (four to a row, 40 cm between)
}
static void addDeckMushrooms(std::vector<TreeStream::DeckTree> &out) {
    static const char *const kNames[plantgen::kShKinds] = {"mushrooms: fly agaric", "mushrooms: spring king",
                                                           "mushrooms: slippery jack", "mushrooms: honey tuft"};
    static const float kTallM[plantgen::kShKinds] = {2.2f, 1.7f, 0.9f, 1.4f};   // (the tallest of each, 12-03 -- the grow sets the true one)
    for (int sp = 0; sp < plantgen::kShKinds; ++sp) {
        TreeStream::DeckTree d;
        d.name = kNames[sp], d.slot = kMushDeckSlot0 + sp, d.hM = kTallM[sp], d.sways = false;
        out.push_back(d);
    }
}
VoxModel TreeStream::deckVoxels(int slot) {
    if (slot == kSaplingSceneSlot) return saplingScene();
    if (slot >= kMushDeckSlot0 && slot < kMushDeckSlot0 + plantgen::kShKinds) return mushScene(slot - kMushDeckSlot0);
    if (slot == kFernSlot0) return fernScene();   // (all the ferns, one slot -- fernScene)
    if (slot >= kFernSlot0 && slot < kFernSlot0 + 500) {   // (the scanned ferns -- scanFernFiles)
        VoxModel m;
        const auto &f = scanFernFiles();
        std::string err;
        if (size_t(slot - kFernSlot0) < f.size() && !voxLoad(f[size_t(slot - kFernSlot0)], &m, &err))
            std::printf("v2: deck fern %s: %s\n", f[size_t(slot - kFernSlot0)].c_str(), err.c_str());
        return m;
    }
    if (slot >= kScanSlot0) {
        VoxModel m;
        const auto &f = scanDfirFiles();
        std::string err;
        if (size_t(slot - kScanSlot0) < f.size() && !voxLoad(f[size_t(slot - kScanSlot0)], &m, &err))
            std::printf("v2: deck scan tree %s: %s\n", f[size_t(slot - kScanSlot0)].c_str(), err.c_str());
        return m;
    }
    if (slot >= 1000) return birchgen::growBirch(0xA5BE17u, slot - 1000);
    return pinegen::pgTree(pinegen::pgHash(0x9A1E5EEDu * 31u + 0x5100u + uint32_t(slot)), slot);
}

std::vector<TreeStream::DeckTree> TreeStream::deckTrees() const {
    std::vector<DeckTree> out;
    // V2_DECK_ALL=1 (run.bat, user 2026-10-29: "put all the trees in the asset editor ... I can cycle through them using
    // , and ."): EVERY species' every slot, in pinegen's order, then the aspens -- the map's own model where it grew one,
    // the rest grown on the deck when stepped to (ForestApp::publishDeckTree) and let go when stepped off
    static const bool all = std::getenv("V2_DECK_ALL") && std::atoi(std::getenv("V2_DECK_ALL")) != 0;
    // a map's tree on the deck wears the kit the wood's near trees open (see DeckTree::kit)
    auto takeKit = [](DeckTree &d, const Kind &k) {
        if (k.kitBase < 0 || k.pieces.empty()) return;
        d.kitBase = k.kitBase;
        for (const Kind::Piece &pc : k.pieces) d.kit.push_back({pc.model, pc.ox, pc.oh, pc.oz, pc.f, pc.ph});
    };
    if (all) {
        auto have = [&](int genKind, int slot) -> const Kind * {
            for (const Kind &k : kinds_)
                if (k.model >= 0 && k.genKind == genKind && k.genSlot == slot && layerOfGroup(k.group) == kTreeL) return &k;
            return nullptr;
        };
        // THE SCANNED DOUGLAS-FIRS (scanDfirFiles -- the deck's alone), named by their plot and tree
        bool scansIn = false;
        auto addScans = [&] {
            static std::vector<std::string> scanNames;   // (not "names": a live reload matches statics by name)
            const auto &f = scanDfirFiles();
            scanNames.resize(f.size());
            for (size_t k = 0; k < f.size(); ++k) {
                const std::string stem = std::filesystem::path(f[k]).stem().string();   // dfir_scan_BR04_01_50m
                std::string id = stem.size() > 10 ? stem.substr(10) : stem;            // BR04_01_50m
                const size_t us = id.rfind('_');
                const float hM = us != std::string::npos ? float(std::atof(id.substr(us + 1).c_str())) : 0.0f;
                if (us != std::string::npos) id = id.substr(0, us);
                scanNames[k] = "Douglas-fir (scan " + id + ")";
                DeckTree d;
                d.name = scanNames[k].c_str(), d.slot = kScanSlot0 + int(k), d.hM = hM;
                out.push_back(d);
            }
        };
        {   // ALL THE SAPLINGS, ONE SCENE, FIRST ON THE DECK (see saplingScene)
            static const bool everyS = std::getenv("V2_DECK_EVERY") && std::atoi(std::getenv("V2_DECK_EVERY")) != 0;
            gTsSaplingSlots.clear();
            for (int i = 0; i < pinegen::kPgLiveCount; ++i) {
                const int kind = pinegen::kPgSlotSpecs[size_t(i)].kind;
                if (kind == pinegen::kPgSierraJuniper || kind == pinegen::kPgSequoia || pinegen::pgIsRemovedSlot(i)) continue;
                if (!everyS && !pgSlotOnMap(size_t(i), true, false, false, false, false, false, true)) continue;
                const std::string a = pinegen::kPgSlotSpecs[size_t(i)].arch;
                if (a.find("sapling") != std::string::npos || a.find("seedling") != std::string::npos) gTsSaplingSlots.push_back(i);
            }
            DeckTree d;
            d.name = "all the saplings", d.slot = kSaplingSceneSlot, d.hM = 3.0f;
            out.push_back(d);
        }
        {   // THE SCANNED FERNS, NEXT (see scanFernFiles) -- fern_scan_<a..d>[_x2.5]_<w>m.vox
            static std::vector<std::string> fernNames;   // (not "names": a live reload matches statics by name)
            const auto &f = scanFernFiles();
            fernNames.resize(f.size());
            for (size_t k = 0; k < f.size(); ++k) {
                const std::string stem = std::filesystem::path(f[k]).stem().string();   // fern_scan_b_x2.5_2.5m
                const std::string id = stem.size() > 10 ? stem.substr(10, 1) : "?";
                const bool big = stem.find("_x") != std::string::npos;
                const size_t us = stem.rfind('_');
                const float wM = us != std::string::npos ? float(std::atof(stem.substr(us + 1).c_str())) : 1.0f;
                fernNames[k] = "fern (scan " + id + (big ? ", grown 2.5x)" : ", real size)");
                DeckTree d;
                d.name = "ferns: every scan", d.slot = kFernSlot0, d.hM = std::max(1.1f, wM * 0.45f), d.sways = false;
                if (k == 0) out.push_back(d);   // (ONE slot, every fern on it -- fernScene, 2026-12-03)
            }
        }
        addDeckMushrooms(out);   // (the game's mushrooms, the decor shelf's too -- see mushScene)
        for (int i = 0; i < pinegen::kPgLiveCount; ++i) {
            const int kind = pinegen::kPgSlotSpecs[size_t(i)].kind;
            if (kind == pinegen::kPgSierraJuniper) continue;   // (gone from the game -- generatePines)
            if (kind == pinegen::kPgSequoia) continue;         // (off the deck -- user 2026-10-29: "remove the giant sequoia trees from the asset editor")
            if (pinegen::pgIsRemovedSlot(i)) continue;          // (out of the game -- pgIsRemovedSlot)
            // ONLY EARTH.BAT'S TREES (user 2026-11-28: "remove all the trees in the asset.bat that is not being actively used
            // in earth.bat"): the slots the North Cascades grows -- pgSlotOnMap with the flags its LANDFIRE map sets
            // (TreeStream::loadEvt: pnw, and with it the Rockies' east-slope kinds) -- and no other place's.
            // V2_DECK_EVERY=1 brings every place's back
            static const bool every = std::getenv("V2_DECK_EVERY") && std::atoi(std::getenv("V2_DECK_EVERY")) != 0;
            if (!every && !pgSlotOnMap(size_t(i), true, false, false, false, false, false, true)) continue;
            // ONLY FULL ADULTS ON THE DECK (user 2026-11-28: "the baby trees are still on asset.bat, remove them"): the young
            // slots and every seedling / sapling / young / pole model under 20 m are left off it -- still in the game, where a
            // short lidar crown takes them, but not shown on asset.bat's shelf
            {
                const pinegen::PgSlotSpec &sp = pinegen::kPgSlotSpecs[size_t(i)];
                const std::string a = sp.arch;
                if (pinegen::pgIsYouthSlot(i)) continue;   // (earth.bat's 25% growing trees -- kPgYouth0..: the game's, not the deck's)
                const bool juvenile = i < pinegen::kPgYoungCount || a.find("seedling") != std::string::npos ||
                                      a.find("sapling") != std::string::npos || a.find("young ") == 0 ||
                                      a.find(" pole") != std::string::npos;
                if (juvenile && sp.hM < 20.0f) continue;
            }
            // (the game's Douglas-firs, or in their place the scanned ones -- deckScans)
            if ((kind == pinegen::kPgDouglasFirW || kind == pinegen::kPgDougFir) && deckScans()) {
                if (!scansIn) scansIn = true, addScans();
                continue;
            }
            DeckTree d;
            d.name = pinegen::pgKindName(kind), d.hM = pinegen::kPgSlotSpecs[size_t(i)].hM, d.slot = i;
            if (pinegen::pgIsYosemiteSlot(i)) {   // (labelled -- user 2026-10-29: "make sure to label them yosemite")
                static std::array<std::string, size_t(pinegen::kPgLiveCount)> names;   // (both ranges -- the foothills' 205..222 too)
                std::string &nm = names[size_t(i)];
                if (nm.empty()) nm = std::string(pinegen::pgKindName(kind)) + " (Yosemite)";
                d.name = nm.c_str();
            } else if (pinegen::pgIsSmokies(kind)) {   // (labelled -- the Great Smoky Mountains' own, 2026-11-13)
                static std::array<std::string, size_t(pinegen::kPgLiveCount)> names;
                std::string &nm = names[size_t(i)];
                if (nm.empty()) nm = std::string(pinegen::pgKindName(kind)) + " (Smokies)";
                d.name = nm.c_str();
            } else if (pinegen::pgIsCity(kind)) {   // (labelled -- New York's own, 2026-11-04)
                static std::array<std::string, size_t(pinegen::kPgLiveCount)> names;
                std::string &nm = names[size_t(i)];
                if (nm.empty()) nm = std::string(pinegen::pgKindName(kind)) + " (New York)";
                d.name = nm.c_str();
            } else if (pinegen::pgIsCoast(kind)) {   // (labelled -- Big Sur's own, 2026-11-04)
                static std::array<std::string, size_t(pinegen::kPgLiveCount)> names;
                std::string &nm = names[size_t(i)];
                if (nm.empty()) nm = std::string(pinegen::pgKindName(kind)) + " (Big Sur)";
                d.name = nm.c_str();
            } else if (pinegen::pgIsPnw(kind)) {   // (labelled -- the North Cascades' own, 2026-11-27)
                static std::array<std::string, size_t(pinegen::kPgLiveCount)> names;
                std::string &nm = names[size_t(i)];
                if (nm.empty()) nm = std::string(pinegen::pgKindName(kind)) + " (North Cascades)";
                d.name = nm.c_str();
            } else if (kind == pinegen::kPgWhiteFir || kind == pinegen::kPgIncenseCedar || kind == pinegen::kPgDouglasFirW ||
                       kind == pinegen::kPgPonderosa || kind == pinegen::kPgCalBlackOak || kind == pinegen::kPgCanyonOak ||
                       kind == pinegen::kPgWhiteAlder || kind == pinegen::kPgCottonwood) {
                // (labelled -- user 2026-10-29, Calaveras: "put the new trees in the asset editor and make sure to label
                //  them nevada": the Sierra Nevada's west-slope pine belt, the trees Calaveras draws that Tahoe does not)
                static std::array<std::string, size_t(pinegen::kPgLiveCount)> names;
                std::string &nm = names[size_t(i)];
                if (nm.empty()) nm = std::string(pinegen::pgKindName(kind)) + " (Sierra Nevada)";
                d.name = nm.c_str();
            }
            if (const Kind *k = have(0, i)) d.model = k->model, d.sx = k->sx, d.sy = k->sy, d.sz = k->sz, d.hM = k->hM, d.slot = -1, takeKit(d, *k);
            out.push_back(d);
        }
        for (int i = 0; i < birchgen::kCount; ++i) {
            if (birchgen::kSlots[size_t(i)].kind != birchgen::kAspen) continue;
            DeckTree d;
            d.name = "quaking aspen", d.slot = 1000 + i;
            if (const Kind *k = have(1, i)) d.model = k->model, d.sx = k->sx, d.sy = k->sy, d.sz = k->sz, d.hM = k->hM, d.slot = -1, takeKit(d, *k);
            out.push_back(d);
        }
        {   // (kept for the live reload -- the scans' list stood here as a static "names" in the build asset.bat runs; blink
            //  matches a function's statics by name, so it stays, unused, until the next restart can drop it)
            static std::vector<std::string> names;
            (void)names;
        }
        if (deckScans() && !scansIn) addScans();   // (no Douglas-fir on this deck's list: the scans at its end)
        return out;
    }
    // V2_DECK_SHRUBS=1: the shrubs after the trees (a look at the shrub models, one at a time)
    static const bool shrubs = std::getenv("V2_DECK_SHRUBS") && std::atoi(std::getenv("V2_DECK_SHRUBS")) != 0;
    // V2_DECK_ROCKS=1: the boulders after them (2026-10-29: the lidar-shaped granite stones, a look at one at a time)
    static const bool rocks = std::getenv("V2_DECK_ROCKS") && std::atoi(std::getenv("V2_DECK_ROCKS")) != 0;
    for (const Kind &k : kinds_) {
        const int layer = layerOfGroup(k.group);
        if (k.model < 0 || (layer != kTreeL && !(shrubs && layer == kShrubL) && !(rocks && layer == kRockL))) continue;
        if (layer == kRockL) {
            DeckTree d;
            d.model = k.model, d.sx = k.sx, d.sy = k.sy, d.sz = k.sz, d.hM = k.hM, d.groundVox = k.groundVox;
            d.sways = false;
            d.name = gTsRockShapes.empty() ? "granite boulder" : "granite boulder (lidar shape)";
            out.push_back(d);
            continue;
        }
        DeckTree d;
        d.model = k.model, d.sx = k.sx, d.sy = k.sy, d.sz = k.sz, d.hM = k.hM;
        d.name = k.species >= kDesertSp ? desertName(k.species)
                 : layer == kShrubL ? (coSpeciesOfGroup(k.group) >= 0 ? shrubgen::coSpeciesName(coSpeciesOfGroup(k.group))
                                                                     : shrubgen::sgSpeciesName(k.group - kSierraGroup))
                 : k.group == kAspen ? "quaking aspen" : k.species >= 0 ? pinegen::pgKindName(k.species) : "conifer";
        if (layer == kTreeL) takeKit(d, k);
        out.push_back(d);
    }
    return out;
}

namespace {
// A TREE MODEL'S BARK (Kind::bark): each height row's reach from the model's middle out to the first air along the
// model's +x, -x, +z and -z (the .vox's x, x, y, y -- its z is up), metres (a trunk off the middle reads less than
// nothing on its far side); -1e9 when no wood is within 2 voxels of the middle.
// A run from the middle out, so a bough reaching that way reads as far as it goes (fill picks the bare side).
std::vector<std::array<float, 4>> barkOf(const VoxModel &vm) {
    std::vector<std::array<float, 4>> b(size_t(std::max(0, vm.sz)), std::array<float, 4>{-1e9f, -1e9f, -1e9f, -1e9f});
    const int mcx = vm.sx / 2, mcy = vm.sy / 2;          // the middle cell (on an even side, the one past the middle)
    const float mx = 0.5f * float(vm.sx), my = 0.5f * float(vm.sy);
    for (int h = 0; h < vm.sz; ++h) {
        // the trunk's cell: the middle, or the nearest wood within 2 of it (a trunk a voxel off the middle, a lean)
        int cx = -1, cy = -1, best = 1 << 30;
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx) {
                const int x = mcx + dx, y = mcy + dy;
                if (x < 0 || y < 0 || x >= vm.sx || y >= vm.sy || !vm.at(x, y, h)) continue;
                if (dx * dx + dy * dy < best) best = dx * dx + dy * dy, cx = x, cy = y;
            }
        if (cx < 0) continue;
        int i = cx;
        while (i < vm.sx && vm.at(i, cy, h)) ++i;
        b[size_t(h)][0] = (float(i) - mx) * VOXEL_M;
        i = cx;
        while (i >= 0 && vm.at(i, cy, h)) --i;
        b[size_t(h)][1] = (mx - float(i + 1)) * VOXEL_M;
        i = cy;
        while (i < vm.sy && vm.at(cx, i, h)) ++i;
        b[size_t(h)][2] = (float(i) - my) * VOXEL_M;
        i = cy;
        while (i >= 0 && vm.at(cx, i, h)) --i;
        b[size_t(h)][3] = (my - float(i + 1)) * VOXEL_M;
    }
    return b;
}
}   // namespace

void TreeStream::enableMushrooms(const std::string &dir) {
    if (!ok || std::getenv("V2_NO_MUSHROOMS")) return;
    Layer &L = lay_[kMushL];
    L.base = int(slots_.size()), L.slots = kMushSlots;   // after everything else: the band's end
    L.free.assign(1, {L.base, kMushSlots});
    L.radius = kMushRadiusM;
    if (const char *e = std::getenv("V2_MUSHROOM_RADIUS")) L.radius = float(std::atof(e));
    L.on = true;
    mushDir_ = dir;
    slots_.resize(size_t(L.base + kMushSlots), World::TreeSlot{});
    trunks_.resize(slots_.size(), Trunk{});
}

// A REGION'S MUSHROOMS. All four (plantgen's plShroomRaw) live off the conifers: the fly agaric,
// the spring king and the slippery jack are MYCORRHIZAL -- they fruit from a living tree's roots, so
// a troop comes up in an arc round a trunk, out under the crown's drip line, never in open meadow --
// and the honey mushroom fruits in a tuft AT the trunk's foot. The lidar cannot see a mushroom, but
// it does see the trees: one conifer of 6 m or more in kMushTroopP hosts a troop of ONE species,
// fruiting together -- its members near one age (the troop's stage, each +-0.25) -- on the woods'
// and the aspens' floor only. Fly agaric 45 %, slippery jack 25 % (gregarious: 2-6, closer set),
// spring king 20 % (1-3), honey tuft 10 % (one tuft, sometimes two).
void TreeStream::genMushrooms(ClipGround &ground, int64_t k) {
    std::vector<Rec> &out = lay_[kMushL].regions[k];
    out.clear();
    // THE BEACHES' SEASHELLS FIRST (kShellGroup, shellModel -- user 2026-10-31): a beach holds no trees, so these do not
    // wait on the region having any. One try a kShellCellM cell, jittered, kShellP of them a shell, on the beach class
    // (9) only; the cell's own hash picks its shape and colour, so a beach is the same each time it streams in
    if (shells_) {
        const int rx = int(k >> 32), rz = int(int32_t(uint32_t(k)));
        const double bx0 = double(rx) * kRegionM, bz0 = double(rz) * kRegionM;
        const DemTiles::View sv = ground.viewWorld(bx0, bz0, bx0 + kRegionM, bz0 + kRegionM);
        if (sv.w > 0) {
            const int n = int(kRegionM / kShellCellM);
            // (HALF AS MANY ON water.bat -- user 2026-12-03: "reduce the seashells in half on water.bat": V2_SHELL_P, the share
            //  of cells that hold one, there 0.15; read per region, no static -- blink-safe)
            const char *shellEnv = std::getenv("V2_SHELL_P");
            const float shellP = shellEnv ? std::clamp(float(std::atof(shellEnv)), 0.0f, 1.0f) : kShellP;
            for (int cj = 0; cj < n; ++cj)
                for (int ci = 0; ci < n; ++ci) {
                    const uint32_t h = flHash(rx * n + ci, rz * n + cj, 0x5E11u);
                    if (float(h & 4095u) / 4095.0f >= shellP) continue;
                    const double x = bx0 + (double(ci) + 0.15 + 0.7 * double((h >> 12) & 255u) / 255.0) * kShellCellM;
                    const double z = bz0 + (double(cj) + 0.15 + 0.7 * double((h >> 20) & 255u) / 255.0) * kShellCellM;
                    if ((sv.cover(x, z) >> 4) != 9) continue;
                    Rec r;
                    r.x = float(x), r.z = float(z), r.h = 0.0f, r.r = 0.0f;
                    r.group = kShellGroup;
                    r.sp = uint8_t(flHash(ci, cj, h) % uint32_t(kShellKinds));
                    out.push_back(r);
                }
        }
    }
    // ...AND ANTARCTICA'S ICE SPIKES (kIceGroup): one try a kIceCellM cell, kIceP of them a spike, deep in its square
    // (the seam's band thins them out), never on water
    if (ice_) {
        const int rx = int(k >> 32), rz = int(int32_t(uint32_t(k)));
        const double bx0 = double(rx) * kRegionM, bz0 = double(rz) * kRegionM;
        if (arcticWeight(bx0 + 0.5 * kRegionM, bz0 + 0.5 * kRegionM) > 0.0f || arcticWeight(bx0, bz0) > 0.0f ||
            arcticWeight(bx0 + kRegionM, bz0 + kRegionM) > 0.0f) {
            const DemTiles::View iv = ground.viewWorld(bx0, bz0, bx0 + kRegionM, bz0 + kRegionM);
            const int n = int(kRegionM / kIceCellM);
            for (int cj = 0; cj < n && iv.w > 0; ++cj)
                for (int ci = 0; ci < n; ++ci) {
                    const uint32_t h = flHash(rx * n + ci, rz * n + cj, 0x1CE2u);
                    const double x = bx0 + (double(ci) + 0.1 + 0.8 * double((h >> 12) & 255u) / 255.0) * kIceCellM;
                    const double z = bz0 + (double(cj) + 0.1 + 0.8 * double((h >> 20) & 255u) / 255.0) * kIceCellM;
                    if (float(h & 4095u) / 4095.0f >= kIceP * arcticWeight(x, z)) continue;
                    if ((iv.cover(x, z) >> 4) == 5) continue;
                    Rec r;
                    r.x = float(x), r.z = float(z), r.h = 0.0f, r.r = 0.0f;
                    r.group = kIceGroup;
                    r.sp = uint8_t(flHash(ci, cj, h) % uint32_t(kIceKinds));
                    out.push_back(r);
                }
        }
    }
    const auto it = lay_[kTreeL].regions.find(k);
    if (it == lay_[kTreeL].regions.end() || it->second.empty()) return;
    const std::vector<Rec> &trees = it->second;
    double x0 = 1e30, z0 = 1e30, x1 = -1e30, z1 = -1e30;
    for (const Rec &t : trees) x0 = std::min(x0, double(t.x)), z0 = std::min(z0, double(t.z)), x1 = std::max(x1, double(t.x)), z1 = std::max(z1, double(t.z));
    const DemTiles::View v = ground.viewWorld(x0 - 27.0, z0 - 27.0, x1 + 27.0, z1 + 27.0);   // (+20 m: the peaks' snow)
    if (v.w <= 0) return;
    constexpr float kMushTroopP = 0.10f;
    for (const Rec &t : trees) {
        if (t.group != kConifer || t.h < 6.0f) continue;
        const uint32_t h = flHash(int(std::lround(t.x * 10.0f)), int(std::lround(t.z * 10.0f)), 0xA3A1u);
        if (float(h & 4095u) / 4095.0f >= kMushTroopP) continue;
        const uint32_t pick = (h >> 12) % 20u;
        const int sp = pick < 9u ? plantgen::kShFlyAgaric : pick < 14u ? plantgen::kShSlipperyJack : pick < 18u ? plantgen::kShKingBolete
                                                                                                   : plantgen::kShHoneyTuft;
        if (mushCount_[sp] <= 0) continue;
        const uint32_t hn = flHash(int(h >> 3), sp, 0x7A0Bu);
        const int n = sp == plantgen::kShFlyAgaric ? 1 + int(hn % 5u) : sp == plantgen::kShSlipperyJack ? 2 + int(hn % 5u)
                    : sp == plantgen::kShKingBolete ? 1 + int(hn % 3u) : 1 + int(hn % 4u == 0u);
        const float stage = float((hn >> 8) & 1023u) / 1023.0f;
        // where: the drip line's arc, or the honey mushroom's trunk foot
        const float trunkR = std::clamp(0.012f * t.h, 0.08f, 0.6f);
        const float R = sp == plantgen::kShHoneyTuft ? trunkR + 0.7f : std::clamp(0.7f * t.r, 2.0f, 6.0f);
        const float step0 = sp == plantgen::kShSlipperyJack ? 1.4f : sp == plantgen::kShHoneyTuft ? 1.6f : 2.4f;
        float ang = 6.2831853f * float((h >> 16) & 1023u) / 1023.0f;
        for (int m = 0; m < n; ++m) {
            const uint32_t hm = flHash(int(h & 0xFFFFu), m, 0x5B0Fu);
            const float rr = R * (sp == plantgen::kShHoneyTuft ? 1.0f : 0.85f + 0.3f * float(hm & 255u) / 255.0f);
            const double x = double(t.x) + rr * std::cos(ang), z = double(t.z) + rr * std::sin(ang);
            ang += (step0 + 1.0f * float((hm >> 8) & 255u) / 255.0f) / rr;
            const int cls = v.cover(x, z) >> 4;
            if (cls != 1 && cls != 8) continue;
            if (ground.peakSnowAt(v, x, z) >= 0.05f) continue;   // none in the peaks' snow
            if (ground.onRoad(x, z, 0.5)) continue;   // none on a road (user 2026-11-12: "dont grow wheat on the roads")
            const float age = std::clamp(stage + 0.5f * (float((hm >> 16) & 255u) / 255.0f - 0.5f), 0.0f, 0.999f);
            Rec r;
            r.x = float(x), r.z = float(z), r.h = 0.0f, r.r = 0.0f;
            r.group = uint8_t(kMushGroup + sp);
            r.sp = uint8_t(std::min(mushCount_[sp] - 1, int(age * float(mushCount_[sp]))));
            out.push_back(r);
        }
    }
    // ...AND THE SPIDER WEBS (see enableWebs) -- ON ANY TREE OR BUSH (user 2026-10-21: "these web can go on any tree and
    // bush. keep them at the same rarity as they are now"): one tree in kWebTreeN, one bush in kWebBushN -- tuned so as
    // many stand as when only one 12 m+ conifer or aspen in 80 held one (V2_WEB_COUNT prints both counts). The host's
    // index in r.r, its layer in r.h (0 a tree, 1 a bush): fill hangs it on that plant, and hides it while it is not
    // there. Never on the lake, never in the peaks' snow.
    if (webKind_ >= 0) {
        static const bool kCount = std::getenv("V2_WEB_COUNT") != nullptr;
        static long nOld = 0, nNew = 0, nRegions = 0;
        auto host = [&](const Rec &t, int n, uint32_t salt, float layer, size_t ti) {
            if (layer == 0.0f && forestThinned(t.x, t.z)) return;   // (no web on a thinned tree -- see forestThinned)
            const uint32_t h = flHash(int(std::lround(t.x * 10.0f)), int(std::lround(t.z * 10.0f)), salt);
            if (h % uint32_t(n) != 0u) return;
            if ((v.cover(t.x, t.z) >> 4) == 5 || ground.peakSnowAt(v, t.x, t.z) >= 0.05f) return;
            Rec r;
            r.x = t.x, r.z = t.z, r.h = layer;
            r.r = float(ti);
            r.group = kWebGroup;
            r.sp = uint8_t(h >> 24);   // its own pick of height and side (fill)
            out.push_back(r);
            ++nNew;
        };
        for (size_t ti = 0; ti < trees.size(); ++ti) {
            const Rec &t = trees[ti];
            if (kCount && (t.group == kConifer || t.group == kAspen) && t.h >= 12.0f &&
                flHash(int(std::lround(t.x * 10.0f)), int(std::lround(t.z * 10.0f)), 0x5B1Du) % 80u == 0u)
                ++nOld;   // (the old rule's pick, for the count only)
            if (t.h < kWebMinTreeH) continue;
            host(t, kWebTreeN, 0x5B1Du, 0.0f, ti);
        }
        // (NO BUSHES -- user 2026-10-21, the same day: "only have the spider webs in the larger trees. avoid bushes and tiny
        //  trees": fill still knows how to hang one on a bush, r.h 1, should they come back)
        if (kCount && (++nRegions % 20) == 0)
            std::printf("  webs     %ld regions: %ld webs by the old rule, %ld now%c", nRegions, nOld, nNew, 10);
    }
    // ...AND v1.6's BEEHIVES (see enableHives): on the trunk's side, under the crown -- its height
    // in r.h (fill hangs it there), its tree's index in the region in r.r (hidden when that tree falls)
    int hiveKind = -1;
    for (size_t q = 0; q < kinds_.size() && hiveKind < 0; ++q)
        if (kinds_[q].group == kHiveGroup) hiveKind = int(q);
    if (hiveKind < 0) return;
    for (size_t ti = 0; ti < trees.size(); ++ti) {
        const Rec &t = trees[ti];
        if (forestThinned(t.x, t.z)) continue;   // (no hive on a thinned tree -- see forestThinned)
        const uint32_t h = flHash(int(std::lround(t.x * 10.0f)), int(std::lround(t.z * 10.0f)), 0xB33Eu);
        const bool aspen = t.group == kAspen;
        if (aspen ? (t.h < kHiveMinAspenM || float(h & 4095u) / 4095.0f >= kHiveAspenP)
                  : (t.group != kConifer || t.h < kHiveMinTreeM || (h % uint32_t(kHiveConiferN)) != 0u))
            continue;
        if ((v.cover(t.x, t.z) >> 4) == 5) continue;   // (no tree stands on the lake -- see fill)
        const float trunkR = std::clamp(0.012f * t.h, 0.08f, 0.6f);
        const float ang = 6.2831853f * float((h >> 12) & 1023u) / 1023.0f;
        const float off = trunkR + 0.18f;   // pressed to the bark
        Rec r;
        r.x = float(double(t.x) + off * std::cos(ang)), r.z = float(double(t.z) + off * std::sin(ang));
        r.h = std::clamp((aspen ? 0.40f : 0.30f) * t.h, 2.4f, 7.0f) * (0.85f + 0.3f * float((h >> 22) & 255u) / 255.0f);
        r.r = float(ti);
        r.group = kHiveGroup;
        out.push_back(r);
    }
}

// THE INDEX FILES' RECORDS OVER EVERY CORE (the loading screen pass, user 2026-10-25: "optimize the loading screen to
// make the loading screen faster"): 17 million shrubs and 30 million crowns each asked the LANDFIRE map for their plant
// on the load thread -- 2 s of the boot. fn(i0, i1) runs on contiguous slices; it must only read the stream and write
// its own slice of the caller's arrays.
template <class Fn>
static void parallelRange(int n, Fn &&fn) {
    const int nt = int(std::max(1u, std::min(32u, std::thread::hardware_concurrency())));
    if (n < 65536 || nt == 1) {
        fn(0, n);
        return;
    }
    const int per = (n + nt - 1) / nt;
    std::vector<std::thread> ts;
    for (int t = 0; t < nt; ++t) {
        const int a = t * per, b = std::min(n, a + per);
        if (a < b) ts.emplace_back([&fn, a, b] { fn(a, b); });
    }
    for (auto &t : ts) t.join();
}

// ...AND INTO THEIR REGIONS IN FILE ORDER (as one loop did it -- the regions' contents are identical), the last region
// kept in hand: the lidar comes window by window, so most records land where the one before did and skip the hash
// lookup (an unordered_map's elements stay put when it grows). (Bucketing on every core as well was measured
// 2026-10-25 and gained nothing -- the time left here is memory, not the lookups.)
template <class Map, class Rec, class KeyFn>
static void bucketInOrder(Map &regions, std::vector<Rec> &recs, KeyFn &&keyOf) {
    int64_t lastK = 0;
    std::vector<Rec> *lastV = nullptr;
    for (const Rec &r : recs) {
        const int64_t k = keyOf(r);
        if (!lastV || k != lastK) lastV = &regions[k], lastK = k;
        lastV->push_back(r);
    }
    std::vector<Rec>().swap(recs);
}

bool TreeStream::loadShrubs(const std::string &path, double offX, double offZ, std::string *err) {
    std::vector<float> rec;
    if (!(std::filesystem::exists(path) ? readRecs(path, &rec, err) : readSectioned(0, path, offX, offZ, &rec, err))) return false;
    v2::loadMark("    index: shrubs read");
    if (evt_.empty()) {   // the species map: <name>.vbevt beside it
        std::string ep = path;
        const size_t dot = ep.rfind('.');
        if (dot != std::string::npos) ep = ep.substr(0, dot) + ".vbevt";
        loadSpecies(ep);
    }
    Layer &L = lay_[kShrubL];
    const int n = int(rec.size() / 4);
    std::vector<Rec> recs(static_cast<size_t>(n));
    parallelRange(n, [&](int i0, int i1) {   // (each shrub's plant, from the map -- see parallelRange)
        for (int i = i0; i < i1; ++i) {
            Rec &r = recs[size_t(i)];
            r.x = float(double(rec[size_t(i) * 4 + 0]) + offX);
            r.z = float(double(rec[size_t(i) * 4 + 1]) + offZ);
            r.h = rec[size_t(i) * 4 + 2];
            r.r = rec[size_t(i) * 4 + 3];
            r.group = shrubAt(r.x, r.z, uint32_t(i) * 2654435761u);
            if (r.group == kDesertShrubGroup)
                r.sp = oasisAt(r.x, r.z) ? oasisShrubSpecies(r.h, uint32_t(i) * 2246822519u + 0x9E3779B9u)
                                         : desertShrubSpecies(uint32_t(i) * 2246822519u + 0x9E3779B9u);
        }
    });
    std::vector<float>().swap(rec);
    for (const Rec &r : recs) desertShrubs_ += r.group == kDesertShrubGroup, oasisShrubs_ += r.group == kDesertShrubGroup && r.sp >= kOasisSp;
    if (std::getenv("V2_SPECIES_CENSUS")) speciesCensus(recs, true);
    bucketInOrder(L.regions, recs, [](const Rec &r) { return key(int(std::floor(r.x / kRegionM)), int(std::floor(r.z / kRegionM))); });
    double densest = 0.0;
    for (const auto &kv : L.regions) densest = std::max(densest, double(kv.second.size()));
    if (sec_[0].on) densest = std::max(densest, double(sec_[0].densest));   // (the squares not in yet: their densest too)
    const double perM2 = densest / double(kRegionM * kRegionM);
    L.radius = kShrubRadiusM;
    if (perM2 > 0.0) L.radius = float(std::min(double(kShrubRadiusM), std::sqrt(0.8 * shrubSlots() / (perM2 * 3.14159265))));
    if (const char *e = std::getenv("V2_SHRUB_RADIUS")) L.radius = float(std::atof(e));
    L.base = kFrontSlots + (lay_[kFlowerL].on ? kFlowerSlots : 0), L.slots = shrubSlots();
    L.free.assign(1, {L.base, shrubSlots()});
    L.on = true;
    std::printf("  shrubs   %s: %d lidar shrubs in %zu regions, drawn to %.0f m (densest %.0f a hectare, %d slots)\n", path.c_str(), n,
                L.regions.size(), double(L.radius), perM2 * 1e4, kShrubSlots);
    return true;
}

// LANDFIRE EVT -> THE CONIFER THERE (the Lake Tahoe build, 2026-10-10, user: "can we
// correct the tree species"). Before, every lidar crown took pinegen's nearest model by
// height and crown, whatever it was -- a red fir forest drew Jeffrey pines and sugar
// pines as readily as firs. Now each crown draws its species from what LANDFIRE says
// grows there (LF2025_EVT.csv, by name), weighted as those forests are made, then the
// nearest model OF THAT SPECIES. pinegen has the Sierra's seven: Jeffrey, lodgepole,
// western white pine, red fir, sugar pine, whitebark, mountain hemlock. What it lacks
// borrows the nearest form: WHITE FIR -> red fir (one genus, one shape), INCENSE CEDAR
// -> sugar pine's share, PONDEROSA -> Jeffrey (its twin), the Rockies' ENGELMANN SPRUCE
// and SUBALPINE FIR -> red fir and hemlock spires, DOUGLAS-FIR -> red fir, LIMBER and
// BRISTLECONE -> whitebark and white pine. THE GREAT BASIN (2026-10-23, the 60 km block's desert side): SINGLELEAF
// PINYON and UTAH JUNIPER are pinegen's own now -- the pinyon-juniper woodland, and the odd tree out in the sagebrush,
// on the cliffs and in the mahogany are those two (and a Jeffrey), not the Sierra's firs.
uint8_t TreeStream::speciesAt(float x, float z, uint32_t hash, float hM) const {
    using namespace pinegen;
    int c = 0;
    if (!evt_.empty()) {
        const int i = int(std::floor((x - evtX0_) / evtCell_)), j = int(std::floor((z - evtZ0_) / evtCell_));
        if (i >= 0 && j >= 0 && i < evtW_ && j < evtH_) c = evt_[size_t(j) * size_t(evtW_) + size_t(i)];
    }
    c = naturalCode(c, x, z);   // (a town's cell: the woods round it)
    struct W { int sp; int w; };
    auto pick = [&](std::initializer_list<W> ws) -> uint8_t {
        int total = 0;
        for (const W &w : ws) total += w.w;
        int u = int((hash >> 8) % uint32_t(std::max(total, 1)));
        for (const W &w : ws) {
            if (u < w.w) return uint8_t(w.sp);
            u -= w.w;
        }
        return uint8_t(ws.begin()->sp);
    };
    // THE ROCKIES' OWN (user 2026-10-24, the Elk Mountains: "make sure to get new data on the trees in colorado"):
    // on a Rockies map (rockies_: LANDFIRE's Rocky Mountain spruce-fir on it, no Sierra types) every Rocky Mountain
    // type draws pinegen's Rockies species, weighted from the USFS's own descriptions -- FEIS Picea engelmannii: in the
    // central and southern Rockies "Engelmann spruce commonly makes up about 70 percent of overstory trees, while
    // subalpine fir dominates the understory" (the lidar's crowns are mostly the overstory: spruce 60 / fir 35); the
    // LANDFIRE BpS 10550 dry-mesic spruce-fir: lodgepole on its drier sites; 7057: the Elk Mountains' limber pine
    // ridges (their bristlecone is the Mosquito and Sangre ranges'), spruce krummholz above them; 7051 the montane
    // mixed conifer: Douglas-fir with spruce, fir and blue spruce; 9022 the riparian woodland's conifer: blue spruce;
    // the alpine and meadow types' odd crowns: the timberline's spruce, fir and limber pine.
    // BIG SUR'S OWN (user 2026-11-04: "make sure to get new data for the trees, foilage, and rocks"; the redwood canyons
    // of the Santa Lucia Range): on a coast map (coast_) every type the block holds draws the Central Coast's trees, from
    // LANDFIRE's BpS descriptions, FEIS and the Jepson eFlora -- 7015 the redwood forest: its tallest crowns are the
    // redwoods (they stand over the Douglas-fir, tanoak, bay and madrone of its lower storey); 7113 the coast live oak
    // woodland, 7014 the mixed evergreen woodland (live oak with bay, madrone, canyon live oak); the scrub, chaparral and
    // grass types' odd crowns the live oak and bay; the creeks white alder, bay and redwood; the bluffs and dunes the
    // wind-pruned live oak. NO STAND-INS: each is its own model.
    // NEW YORK'S (user 2026-11-04): on a CITY place every lidar crown is one of the city's four commonest -- by the 2015
    // street tree census's shares (London plane, honey locust, pin oak) and the parks' American elms; the tallest
    // crowns the planes and elms (a 20 m+ locust or pin oak is rare)
    if (city_) {
        if (hM >= 24.0f) return pick({{kPgLondonPlane, 50}, {kPgAmElm, 40}, {kPgPinOak, 10}});
        return pick({{kPgLondonPlane, 32}, {kPgHoneyLocust, 26}, {kPgPinOak, 22}, {kPgAmElm, 20}});
    }
    // TREEMAP FIRST (2026-11-12): the cell's own FIA plot's trees of about this crown's height -- tmapPick; LANDFIRE's
    // weights below only where TreeMap has no plot or no such tree there
    if (const int k = tmapPick(x, z, hash, hM); k >= 0) return uint8_t(k);
    // THE GREAT SMOKY MOUNTAINS' (user 2026-11-13: "build the new tree models for the smokies") where TreeMap has no plot:
    // LANDFIRE's Appalachian types, weighted from their BpS descriptions and Whittaker 1956 -- the coves (7318) tulip
    // poplar over hemlock, buckeye, basswood (as buckeye) and the maples; the oak forests (7315 / 7320 / 7316) chestnut oak
    // on the ridges, red, white and scarlet oak, hickory, red maple, blackgum and sourwood; the northern hardwoods (7309)
    // beech, yellow birch, buckeye; the hemlock forest (7370); the spruce-fir (7350 / 7374 / 7389) red spruce (Engelmann's
    // model) and Fraser fir (subalpine fir's) with yellow birch; the pine woodlands (7352 / 7353 / 7340) table mountain and
    // pitch pine (lodgepole's model) among the chestnut and scarlet oaks; any other type the oak forest's mix
    if (east_) switch (c) {
        case 7318:
            if (hM >= 34.0f) return pick({{kPgTulip, 60}, {kPgEHemlock, 18}, {kPgBuckeye, 12}, {kPgRedOak, 10}});
            return pick({{kPgTulip, 30}, {kPgEHemlock, 18}, {kPgBuckeye, 14}, {kPgHardwood, 18}, {kPgBeech, 8}, {kPgYellowBirch, 6}, {kPgRedOak, 6}});
        case 7309: return pick({{kPgBeech, 32}, {kPgYellowBirch, 30}, {kPgBuckeye, 22}, {kPgHardwood, 10}, {kPgRedOak, 6}});
        case 7370: return pick({{kPgEHemlock, 62}, {kPgTulip, 12}, {kPgYellowBirch, 10}, {kPgHardwood, 10}, {kPgBeech, 6}});
        case 7350: case 7374: case 7389:
            return pick({{kPgEngSpruce, 50}, {kPgSubFir, 30}, {kPgYellowBirch, 14}, {kPgBeech, 6}});
        case 7352: case 7353: case 7340: case 7368: case 7369: case 7377:
            return pick({{kPgLodgepole, 45}, {kPgBurOak, 25}, {kPgBlackOak, 15}, {kPgHardwood, 15}});
        case 7320: return pick({{kPgRedOak, 50}, {kPgBurOak, 15}, {kPgWhiteOak, 10}, {kPgHardwood, 15}, {kPgYellowBirch, 5}, {kPgBeech, 5}});
        case 7316: return pick({{kPgWhiteOak, 30}, {kPgBeech, 22}, {kPgTulip, 18}, {kPgHardwood, 18}, {kPgHickory, 12}});
        default:   // 7315 Southern Appalachian oak and anything else
            if (hM >= 32.0f) return pick({{kPgTulip, 40}, {kPgRedOak, 25}, {kPgWhiteOak, 20}, {kPgEHemlock, 15}});
            return pick({{kPgBurOak, 20}, {kPgRedOak, 16}, {kPgWhiteOak, 13}, {kPgBlackOak, 9}, {kPgHickory, 10}, {kPgHardwood, 18},
                         {kPgTulip, 8}, {kPgEHemlock, 6}});
    }
    if (coast_) switch (c) {
        case 7015:
            if (hM >= 38.0f) return pick({{kPgCoastRedwood, 88}, {kPgDouglasFirW, 12}});
            if (hM >= 22.0f) return pick({{kPgCoastRedwood, 60}, {kPgDouglasFirW, 10}, {kPgTanoak, 14}, {kPgBayLaurel, 12}, {kPgMadrone, 4}});
            return pick({{kPgCoastRedwood, 30}, {kPgTanoak, 26}, {kPgBayLaurel, 30}, {kPgMadrone, 8}, {kPgCoastLiveOak, 6}});
        case 7113: return pick({{kPgCoastLiveOak, 78}, {kPgBayLaurel, 14}, {kPgMadrone, 8}});
        case 7014: return pick({{kPgCoastLiveOak, 48}, {kPgBayLaurel, 20}, {kPgMadrone, 14}, {kPgCanyonOak, 12}, {kPgTanoak, 6}});
        case 7043: return pick({{kPgDouglasFirW, 30}, {kPgTanoak, 22}, {kPgMadrone, 16}, {kPgBayLaurel, 14}, {kPgCoastRedwood, 10}, {kPgCanyonOak, 8}});
        case 7029: return pick({{kPgCoastLiveOak, 50}, {kPgCanyonOak, 20}, {kPgCalBlackOak, 15}, {kPgBayLaurel, 15}});
        case 9129: case 9629: case 9829:
            return pick({{kPgWhiteAlder, 34}, {kPgBayLaurel, 30}, {kPgCoastRedwood, 22}, {kPgCoastLiveOak, 14}});
        case 7128: case 7105: case 7096: case 9337: return pick({{kPgCoastLiveOak, 72}, {kPgBayLaurel, 18}, {kPgMadrone, 10}});
        case 9301: case 7131: case 7129: return pick({{kPgCoastLiveOak, 85}, {kPgBayLaurel, 15}});
        case 9130: case 9062: return uint8_t(kPgCoastLiveOak);
        default:
            if (hM >= 38.0f) return uint8_t(kPgCoastRedwood);
            return pick({{kPgCoastLiveOak, 50}, {kPgBayLaurel, 25}, {kPgTanoak, 15}, {kPgMadrone, 10}});
    }
    // THE NORTH CASCADES' OWN (user 2026-11-27: "id the 100kmx100km diablo correct in terms of vegetation" -> "do
    // everything in one go"): dia100's LANDFIRE types, weighted from their BpS descriptions and Silvics -- the west slope's
    // western hemlock, Pacific silver fir, Douglas-fir and western redcedar (Douglas-fir and redcedar the emergents over
    // 50 m); the mountain hemlock belt and the maritime parkland above it; the east slope's spruce-fir, interior Douglas-fir,
    // western larch and ponderosa; subalpine larch, whitebark and subalpine fir at treeline and on the rock; red alder,
    // bigleaf maple and black cottonwood on the lowland, landslide and riparian ground. NO STAND-INS: each its own model.
    if (pnw_) switch (c) {
        case 7042:   // mesic western hemlock-silver fir (26%)
            if (hM >= 50.0f) return pick({{kPgDouglasFirW, 40}, {kPgWRedcedar, 30}, {kPgWHemlock, 20}, {kPgSilverFir, 10}});
            return pick({{kPgWHemlock, 38}, {kPgSilverFir, 30}, {kPgDouglasFirW, 14}, {kPgWRedcedar, 12}, {kPgHemlock, 6}});
        case 7174:   // dry-mesic silver fir-western hemlock-Douglas-fir (10%)
            if (hM >= 50.0f) return pick({{kPgDouglasFirW, 60}, {kPgWRedcedar, 20}, {kPgWHemlock, 20}});
            return pick({{kPgDouglasFirW, 35}, {kPgWHemlock, 25}, {kPgSilverFir, 20}, {kPgWRedcedar, 10}, {kPgWhitePine, 5}, {kPgSubFir, 5}});
        case 7178:   // hypermaritime western redcedar-western hemlock
            return pick({{kPgWRedcedar, 50}, {kPgWHemlock, 40}, {kPgSilverFir, 10}});
        case 7037: case 7039:   // maritime Douglas-fir-western hemlock
            return pick({{kPgDouglasFirW, 50}, {kPgWHemlock, 25}, {kPgWRedcedar, 15}, {kPgBigleafMaple, 5}, {kPgRedAlder, 5}});
        case 7036:   // seasonal Sitka spruce (no Sitka model: the spruce's nearest, the Engelmann)
            return pick({{kPgWHemlock, 40}, {kPgWRedcedar, 30}, {kPgEngSpruce, 20}, {kPgDouglasFirW, 10}});
        case 7041:   // mountain hemlock forest (8%)
            return pick({{kPgHemlock, 55}, {kPgSilverFir, 22}, {kPgSubFir, 15}, {kPgWHemlock, 8}});
        case 7038:   // maritime mesic subalpine parkland
            return pick({{kPgHemlock, 45}, {kPgSubFir, 35}, {kPgSilverFir, 10}, {kPgWhitebark, 10}});
        case 7046:   // the east side's subalpine woodland and parkland: the larch basins
            return pick({{kPgSubLarch, 35}, {kPgWhitebark, 30}, {kPgSubFir, 25}, {kPgEngSpruce, 10}});
        case 7056:   // mesic-wet spruce-fir (8%)
            return pick({{kPgSubFir, 45}, {kPgEngSpruce, 40}, {kPgLodgepole, 8}, {kPgSubLarch, 7}});
        case 7055:   // dry-mesic spruce-fir
            return pick({{kPgEngSpruce, 40}, {kPgSubFir, 35}, {kPgLodgepole, 15}, {kPgWLarch, 5}, {kPgWhitebark, 5}});
        case 7045:   // the east slope's dry-mesic montane mixed conifer
            return pick({{kPgDougFir, 45}, {kPgWLarch, 20}, {kPgPonderosa, 15}, {kPgLodgepole, 12}, {kPgEngSpruce, 8}});
        case 7018:   // East Cascades mesic montane mixed conifer
            return pick({{kPgDougFir, 35}, {kPgWLarch, 20}, {kPgWRedcedar, 10}, {kPgWHemlock, 10}, {kPgPonderosa, 10},
                         {kPgEngSpruce, 10}, {kPgWhitePine, 5}});
        case 7050: return pick({{kPgLodgepole, 80}, {kPgSubFir, 10}, {kPgEngSpruce, 10}});       // lodgepole forest
        case 7053: return pick({{kPgPonderosa, 70}, {kPgDougFir, 30}});                         // ponderosa woodland
        case 7010: return pick({{kPgWLarch, 70}, {kPgDougFir, 20}, {kPgPonderosa, 10}});        // western larch savanna
        case 9170:   // lowland mixed hardwood-conifer
            return pick({{kPgRedAlder, 30}, {kPgDouglasFirW, 25}, {kPgBigleafMaple, 20}, {kPgWRedcedar, 15}, {kPgWHemlock, 10}});
        case 7156:   // lowland riparian forest
            return pick({{kPgCottonwood, 35}, {kPgRedAlder, 35}, {kPgBigleafMaple, 15}, {kPgWRedcedar, 15}});
        case 7158: case 7159: case 7157: case 9165:   // montane riparian, the swamps
            return pick({{kPgRedAlder, 35}, {kPgCottonwood, 25}, {kPgWRedcedar, 20}, {kPgBigleafMaple, 10}, {kPgEngSpruce, 10}});
        case 9022: return pick({{kPgEngSpruce, 40}, {kPgSubFir, 25}, {kPgCottonwood, 20}, {kPgRedAlder, 15}});   // subalpine riparian
        case 7063: return pick({{kPgRedAlder, 60}, {kPgBigleafMaple, 30}, {kPgDouglasFirW, 10}});            // broadleaf landslide forest
        case 7083: return pick({{kPgRedAlder, 50}, {kPgSubFir, 30}, {kPgSilverFir, 20}});                    // avalanche chutes
        case 7734: case 7735: case 7069:   // alpine bedrock, scree, ice, fell-field: the odd crown
            return pick({{kPgSubFir, 35}, {kPgHemlock, 25}, {kPgWhitebark, 15}, {kPgSubLarch, 15}, {kPgEngSpruce, 10}});
        case 7733:   // montane cliff and talus
            return pick({{kPgSubFir, 30}, {kPgDouglasFirW, 20}, {kPgHemlock, 20}, {kPgWhitebark, 15}, {kPgWHemlock, 15}});
        case 7171: case 7084: case 7068: case 7106: case 9272:   // grass, shrub and meadow edges
            return pick({{kPgSubFir, 40}, {kPgHemlock, 25}, {kPgWhitebark, 15}, {kPgSubLarch, 10}, {kPgEngSpruce, 10}});
        case 7139: case 7126: case 7125: case 7165:   // the east's foothill grass and sagebrush: scattered ponderosa
            return pick({{kPgPonderosa, 60}, {kPgDougFir, 40}});
        default:     // the towns, roads, pasture and ruderal ground (and anything else): the lowland's mix
            if (hM >= 45.0f) return pick({{kPgDouglasFirW, 50}, {kPgWRedcedar, 25}, {kPgWHemlock, 25}});
            return pick({{kPgDouglasFirW, 30}, {kPgRedAlder, 25}, {kPgBigleafMaple, 15}, {kPgWRedcedar, 15}, {kPgWHemlock, 15}});
    }
    if (rockies_) switch (c) {
        case 7055: return pick({{kPgEngSpruce, 58}, {kPgSubFir, 35}, {kPgLodgepole, 7}});        // dry-mesic spruce-fir
        case 7056: return pick({{kPgEngSpruce, 62}, {kPgSubFir, 38}});                          // mesic-wet spruce-fir
        case 7057: return pick({{kPgLimber, 75}, {kPgEngSpruce, 25}});                          // limber-bristlecone
        case 7050: return pick({{kPgLodgepole, 80}, {kPgSubFir, 12}, {kPgEngSpruce, 8}});       // lodgepole forest
        case 7051: case 7052:
            return pick({{kPgDougFir, 50}, {kPgEngSpruce, 20}, {kPgSubFir, 15}, {kPgBlueSpruce, 10}, {kPgLodgepole, 5}});
        case 7061: case 7011: return pick({{kPgEngSpruce, 45}, {kPgSubFir, 45}, {kPgDougFir, 10}});   // aspen's conifers
        case 9019: case 9022: case 9021: case 9017: return pick({{kPgBlueSpruce, 60}, {kPgEngSpruce, 40}});   // streamside
        case 7054: return pick({{kPgDougFir, 60}, {kPgJeffrey, 40}});                           // ponderosa (rare here)
        case 9016: case 9018: case 7143: case 7144: case 7070: case 7735:
            return pick({{kPgEngSpruce, 50}, {kPgSubFir, 30}, {kPgLimber, 20}});                // above treeline, on rock
        case 7145: case 7146: case 7107: case 7126: case 7299: case 7296:
            return pick({{kPgEngSpruce, 45}, {kPgSubFir, 35}, {kPgDougFir, 10}, {kPgLodgepole, 10}});   // meadows' edges
        // -- THE NORTH CASCADES' EAST SLOPE (Washington Pass, wap5 -- user 2026-11-11): its own LF2023 types (none of
        //    them on the Colorado maps, checked), from LANDFIRE's names and FEIS. NOT HERE: subalpine larch (7046's
        //    gold), western hemlock and Pacific silver fir (7042 / 7174's) -- pinegen has no model of them, so those
        //    types draw what of their canopy it has (mountain hemlock, the west's Douglas-fir, subalpine fir)
        case 7046: return pick({{kPgWhitebark, 40}, {kPgSubFir, 30}, {kPgEngSpruce, 20}, {kPgHemlock, 10}});   // subalpine woodland and parkland
        case 7041: return pick({{kPgHemlock, 60}, {kPgSubFir, 25}, {kPgEngSpruce, 15}});        // mountain hemlock forest
        case 7042: return pick({{kPgHemlock, 45}, {kPgSubFir, 30}, {kPgDouglasFirW, 25}});      // western hemlock-silver fir
        case 7174: return pick({{kPgDouglasFirW, 55}, {kPgHemlock, 25}, {kPgSubFir, 20}});      // dry-mesic silver fir-hemlock-Douglas-fir
        case 7045: return pick({{kPgDouglasFirW, 50}, {kPgEngSpruce, 20}, {kPgSubFir, 15}, {kPgLodgepole, 15}});   // dry-mesic mixed conifer
        case 7733: case 7734:   // bedrock, cliff, talus and scree: the odd crown on a ledge
            return pick({{kPgSubFir, 40}, {kPgWhitebark, 30}, {kPgEngSpruce, 20}, {kPgHemlock, 10}});
        case 7068: case 7171: case 7084:   // alpine dwarf-shrub, subalpine grassland, montane shrubland: their edges' trees
            return pick({{kPgSubFir, 45}, {kPgWhitebark, 25}, {kPgEngSpruce, 20}, {kPgHemlock, 10}});
        default: return pick({{kPgEngSpruce, 55}, {kPgSubFir, 35}, {kPgLodgepole, 10}});
    }
    // YOSEMITE'S FOOTHILLS AND THE VALLEY'S UNDERSTOREY (user 2026-11-17: "make sure to generate new tree models for the
    // yosemite national park if needed") where TreeMap has no plot: the Merced canyon's oak woodland, chaparral and blue
    // oak-foothill pine (NPS Yosemite's foothill zone, LANDFIRE's BpS descriptions) and the mixed conifer's small trees
    // -- the dogwood and bigleaf maple under the Valley's pines and cedars; the creeks' maples. Only on the Yosemite map
    // (its models: pgIsYosemiteSlot); any other type, and the tall crowns, the Sierra's picks below
    if (yos_) {
        const uint32_t u = (hash >> 12) % 100u;
        switch (c) {
            case 7029:   // mixed oak woodland
                if (hM >= 20.0f) return pick({{kPgCalBlackOak, 35}, {kPgPonderosa, 25}, {kPgCanyonOak, 20}, {kPgGrayPine, 20}});
                return pick({{kPgCanyonOak, 30}, {kPgInteriorLiveOak, 25}, {kPgCalBlackOak, 18}, {kPgGrayPine, 12}, {kPgCalBuckeye, 8}, {kPgPonderosa, 7}});
            case 7105: case 7097:   // chaparral's scattered trees
                if (hM >= 16.0f) return pick({{kPgGrayPine, 55}, {kPgPonderosa, 25}, {kPgCanyonOak, 20}});
                return pick({{kPgGrayPine, 30}, {kPgInteriorLiveOak, 30}, {kPgCanyonOak, 25}, {kPgCalBuckeye, 10}, {kPgCalBlackOak, 5}});
            case 7114:   // blue oak-foothill pine woodland and savanna
                if (hM >= 16.0f) return pick({{kPgGrayPine, 70}, {kPgBlueOak, 30}});
                return pick({{kPgBlueOak, 50}, {kPgGrayPine, 22}, {kPgInteriorLiveOak, 16}, {kPgCalBuckeye, 12}});
            case 9129: case 9629:   // riparian
                return pick({{kPgWhiteAlder, 26}, {kPgBigleafMaple, 18}, {kPgCottonwood, 16}, {kPgLodgepole, 14}, {kPgWhiteFir, 10},
                             {kPgIncenseCedar, 8}, {kPgPacDogwood, 8}});
            case 7027: case 7028: case 7030: case 7261:   // the mixed conifer's small trees: a share are its dogwoods and maples
                if (hM < 14.0f && u < 30u) return u < 20u ? uint8_t(kPgPacDogwood) : uint8_t(kPgBigleafMaple);
                break;
            default: break;
        }
    }
    switch (c) {
    // -- A GIANT SEQUOIA GROVE (tools/burn_groves.py, EVT 9990 -- the 2023 grove outlines, user 2026-10-29): the tallest
    //    crowns in a grove are the sequoias (they stand 20-30 m over the white fir and sugar pine round them -- FEIS, the
    //    Giant Forest's stand tables), a share of the mid-storey are young ones, and the rest the grove's mixed conifer
    case 9990: {
        const uint32_t u = (hash >> 4) % 100u;
        const uint32_t seqPct = hM >= 55.0f ? 90u : (hM >= 42.0f ? 45u : (hM >= 20.0f ? 12u : 6u));
        if (u < seqPct) return uint8_t(kPgSequoia);
        return pick({{kPgWhiteFir, 38}, {kPgSugarPine, 22}, {kPgIncenseCedar, 18}, {kPgRedFir, 10}, {kPgPonderosa, 6}, {kPgCalBlackOak, 6}});
    }
    // -- the Sierra
    // NO STAND-INS (user 2026-10-25: "I want you to use real trees for the right places" / "make sure that there are no
    // stand ins for the trees"): each type's real canopy, from LANDFIRE's BpS descriptions and FEIS -- the mixed conifer
    // is WHITE FIR's (it drew red fir), with incense cedar, sugar pine and Jeffrey; on the WEST SLOPE (westSlope: west
    // of the basin's crest, lower) ponderosa, the west's Douglas-fir and California black oak join it -- in the Tahoe
    // basin those three are rare to absent.
    case 7031:   // Jeffrey-(ponderosa) woodland
        return westSlope(x, hash) ? pick({{kPgJeffrey, 45}, {kPgPonderosa, 25}, {kPgWhiteFir, 12}, {kPgIncenseCedar, 10}, {kPgCalBlackOak, 5}, {kPgSugarPine, 3}})
                                  : pick({{kPgJeffrey, 72}, {kPgWhiteFir, 14}, {kPgIncenseCedar, 5}, {kPgRedFir, 5}, {kPgLodgepole, 4}});
    case 7027:   // dry-mesic mixed conifer
        return westSlope(x, hash) ? pick({{kPgPonderosa, 25}, {kPgWhiteFir, 20}, {kPgIncenseCedar, 18}, {kPgSugarPine, 12}, {kPgDouglasFirW, 10}, {kPgCalBlackOak, 10}, {kPgJeffrey, 5}})
                                  : pick({{kPgJeffrey, 38}, {kPgWhiteFir, 30}, {kPgIncenseCedar, 14}, {kPgSugarPine, 10}, {kPgRedFir, 5}, {kPgLodgepole, 3}});
    case 7028:   // mesic mixed conifer
        return westSlope(x, hash) ? pick({{kPgWhiteFir, 36}, {kPgDouglasFirW, 16}, {kPgSugarPine, 14}, {kPgIncenseCedar, 14}, {kPgRedFir, 8}, {kPgPonderosa, 6}, {kPgCalBlackOak, 6}})
                                  : pick({{kPgWhiteFir, 45}, {kPgRedFir, 18}, {kPgSugarPine, 13}, {kPgJeffrey, 12}, {kPgIncenseCedar, 8}, {kPgWhitePine, 4}});
    // (THE WEST SLOPE'S OWN TYPES -- the basin's odd cell of them draws the basin's trees, user 2026-10-25: "are they
    //  actual trees in the lake taho forest?": the ponderosa, Douglas-fir, black oak and canyon live oak are not)
    case 7030:   // lower montane conifer
        if (!westSlope(x, hash)) return pick({{kPgJeffrey, 50}, {kPgWhiteFir, 30}, {kPgIncenseCedar, 20}});
        return pick({{kPgPonderosa, 32}, {kPgDouglasFirW, 20}, {kPgIncenseCedar, 20}, {kPgCalBlackOak, 14}, {kPgCanyonOak, 8}, {kPgSugarPine, 6}});
    case 7261:   // lower montane black oak-conifer
        if (!westSlope(x, hash)) return pick({{kPgJeffrey, 50}, {kPgWhiteFir, 30}, {kPgIncenseCedar, 20}});
        return pick({{kPgCalBlackOak, 42}, {kPgPonderosa, 20}, {kPgIncenseCedar, 15}, {kPgDouglasFirW, 12}, {kPgWhiteFir, 11}});
    case 7029:   // mixed oak woodland
        if (!westSlope(x, hash)) return pick({{kPgJeffrey, 50}, {kPgWhiteFir, 30}, {kPgIncenseCedar, 20}});
        return pick({{kPgCalBlackOak, 45}, {kPgCanyonOak, 35}, {kPgPonderosa, 10}, {kPgIncenseCedar, 10}});
    case 7098:   // montane woodland and chaparral: its scattered trees -- the basin's Jeffrey and white fir (its oak is the
                 //  shrubby huckleberry oak), the west slope's canyon live oak and black oak
        if (!westSlope(x, hash)) return pick({{kPgJeffrey, 45}, {kPgWhiteFir, 25}, {kPgIncenseCedar, 10}, {kPgRedFir, 10}, {kPgLodgepole, 10}});
        return pick({{kPgJeffrey, 35}, {kPgWhiteFir, 20}, {kPgCanyonOak, 15}, {kPgIncenseCedar, 12}, {kPgRedFir, 10}, {kPgCalBlackOak, 8}});   // (no Sierra juniper -- user 2026-10-25: "remove all of the sierra juniper trees from the map. they look bad")
    case 7105: case 7097:   // chaparral
        if (!westSlope(x, hash)) return pick({{kPgJeffrey, 60}, {kPgWhiteFir, 25}, {kPgIncenseCedar, 15}});
        return pick({{kPgCanyonOak, 45}, {kPgCalBlackOak, 20}, {kPgPonderosa, 20}, {kPgIncenseCedar, 15}});
    // -- the Klamath (Trinity Lake, 2026-10-28; LANDFIRE's BpS descriptions and FEIS)
    case 7043:   // Mediterranean California mixed evergreen: Douglas-fir over tanoak and madrone, canyon live oak
        return pick({{kPgDouglasFirW, 40}, {kPgTanoak, 22}, {kPgMadrone, 16}, {kPgCanyonOak, 10}, {kPgPonderosa, 5}, {kPgSugarPine, 4}, {kPgIncenseCedar, 3}});
    case 7021: case 7022: case 7023:   // Klamath-Siskiyou serpentine mixed conifer: Jeffrey, incense cedar, Douglas-fir
        return pick({{kPgJeffrey, 40}, {kPgIncenseCedar, 25}, {kPgDouglasFirW, 15}, {kPgSugarPine, 12}, {kPgPonderosa, 8}});
    case 7170:   // Klamath-Siskiyou serpentine savanna: scattered Jeffrey and incense cedar
        return pick({{kPgJeffrey, 70}, {kPgIncenseCedar, 30}});
    case 7260:   // lower montane black oak forest
        return pick({{kPgCalBlackOak, 60}, {kPgPonderosa, 15}, {kPgDouglasFirW, 15}, {kPgCanyonOak, 10}});
    case 9110:   // Klamath-Siskiyou cliff and outcrop: the rock's few -- canyon live oak, Jeffrey, Douglas-fir
        return pick({{kPgCanyonOak, 45}, {kPgJeffrey, 30}, {kPgDouglasFirW, 25}});
    case 7032: return pick({{kPgRedFir, 70}, {kPgWhiteFir, 12}, {kPgWhitePine, 8}, {kPgLodgepole, 7}, {kPgJeffrey, 3}});   // red fir forest
    case 7058: return pick({{kPgLodgepole, 85}, {kPgRedFir, 10}, {kPgWhitePine, 5}});                         // Sierra subalpine lodgepole
    case 7044: return pick({{kPgHemlock, 50}, {kPgRedFir, 20}, {kPgWhitePine, 20}, {kPgLodgepole, 10}});      // mesic subalpine woodland
    case 7033:   // subalpine woodland: the Sierra juniper on its granite with the whitebark and hemlock
        return pick({{kPgWhitebark, 35}, {kPgHemlock, 20}, {kPgWhitePine, 15}, {kPgLodgepole, 20}, {kPgRedFir, 10}});   // (no Sierra juniper -- above)
    case 7019: return pick({{kPgPinyon, 50}, {kPgJuniper, 40}, {kPgJeffrey, 10}});                             // Great Basin pinyon-juniper
    case 7062: return pick({{kPgJuniper, 60}, {kPgPinyon, 40}});                                              // curl-leaf mountain mahogany woodland
    case 7079: case 7080: case 7124: case 7125: case 7126: case 7127: case 7081: case 7135: case 9336: case 9328:
    case 9308: case 9309: case 9307: case 7103:
        return pick({{kPgJuniper, 45}, {kPgPinyon, 30}, {kPgJeffrey, 25}});                                  // sagebrush, desert scrub and steppe
    case 9006: return pick({{kPgPinyon, 40}, {kPgJuniper, 40}, {kPgJeffrey, 20}});                           // Great Basin cliff and canyon
    case 9125: case 9213: return pick({{kPgJeffrey, 40}, {kPgWhitebark, 30}, {kPgLodgepole, 30}});   // scree and cliff (no Sierra juniper -- above)
    // the riparian woodland's trees: white alder and black cottonwood on the creeks, with the lodgepole, white fir and
    // incense cedar of the banks (it drew lodgepole and red fir)
    // (the alpine dwarf-shrubland's few trees are timberline krummholz -- it drew the lake shore's Jeffrey and white fir)
    case 7071: return pick({{kPgWhitebark, 50}, {kPgLodgepole, 25}, {kPgHemlock, 15}, {kPgWhitePine, 10}});
    // (white alder is the lower west slope's -- the basin's creeks have the shrub-sized mountain alder and the cottonwood;
    //  the riparian SHRUBLAND's trees are the woodland's)
    case 9129: case 9629:
        if (!westSlope(x, hash)) return pick({{kPgCottonwood, 30}, {kPgLodgepole, 35}, {kPgWhiteFir, 15}, {kPgJeffrey, 10}, {kPgIncenseCedar, 10}});
        return pick({{kPgWhiteAlder, 30}, {kPgCottonwood, 22}, {kPgLodgepole, 22}, {kPgWhiteFir, 13}, {kPgIncenseCedar, 8}, {kPgJeffrey, 5}});
    case 9003: return pick({{kPgCottonwood, 85}, {kPgJeffrey, 15}});                   // Great Basin riparian woodland
    case 9272: case 7137: return pick({{kPgLodgepole, 85}, {kPgRedFir, 8}, {kPgWhitePine, 7}});             // wet and subalpine meadows' edges
    // -- the Rockies (Kebler)
    case 7050: return pick({{kPgLodgepole, 85}, {kPgRedFir, 15}});                                            // lodgepole forest
    case 7054: return pick({{kPgJeffrey, 85}, {kPgRedFir, 15}});                                              // ponderosa woodland
    case 7051: case 7052: return pick({{kPgRedFir, 55}, {kPgJeffrey, 25}, {kPgLodgepole, 20}});              // dry-mesic / mesic mixed conifer
    case 7055: case 7056: return pick({{kPgRedFir, 55}, {kPgHemlock, 35}, {kPgLodgepole, 10}});              // spruce-fir
    case 7057: return pick({{kPgWhitebark, 65}, {kPgWhitePine, 35}});                                         // limber-bristlecone
    case 7061: return pick({{kPgRedFir, 60}, {kPgLodgepole, 40}});                                            // aspen-mixed conifer (its conifers)
    default: break;
    }
    // developed, unmapped: the lake's commonest -- Jeffrey and WHITE fir round the shore (it drew red fir)
    if (sierra_) return pick({{kPgJeffrey, 45}, {kPgWhiteFir, 30}, {kPgLodgepole, 15}, {kPgIncenseCedar, 10}});
    return 255;   // anything else: any pine, by size, as before
}

// THE DESERT, NO LIFE (user 2026-10-24: "take all of the life out of the current desert shrubs land"): LANDFIRE's
// sagebrush, desert scrub and the cheatgrass and grassland that replaced them, and the farm land and towns of the Great
// Basin side (east of tahoe40's square, world x > 20 km: Carson City, Minden, the valleys tools/naturalize.py laid as
// sagebrush). Every animal that asks for a wood gets the DESERT here: the forest's kinds do not spawn or walk in,
// v1.5's desert kinds (user, same day: the camel, cobra, scorpion, gecko) live only here. The pinyon-juniper woodland is
// a wood, not shrub land: it keeps the forest's life.
bool TreeStream::desertAt(float x, float z) const {
    if (evt_.empty()) return false;
    const int i = int(std::floor((x - evtX0_) / evtCell_)), j = int(std::floor((z - evtZ0_) / evtCell_));
    if (i < 0 || j < 0 || i >= evtW_ || j >= evtH_) return false;
    return ClipGround::isDesertEvt(evt_[size_t(j) * size_t(evtW_) + size_t(i)], double(x));
}

// ...AND THE WOODS' POCKETS OUT IN IT (user 2026-10-25: "take the life out of these small pockets of pine forest biome
// within the desert"): a stand of pines the ecotone left on a north slope or a gully far into the desert is no forest for
// life -- where 13 of 16 points 250 m and 500 m round are desert, it is the desert's. (The ecotone's own ragged edge,
// about half desert round, keeps the forest's life.)
bool TreeStream::oasisAt(float x, float z) const {
    if (evt_.empty()) return false;
    const int i = int(std::floor((x - evtX0_) / evtCell_)), j = int(std::floor((z - evtZ0_) / evtCell_));
    if (i < 0 || j < 0 || i >= evtW_ || j >= evtH_) return false;
    // (...ANY MAP'S, not only a desert's -- user 2026-10-31: "can you put palm trees and other tropical brush/bushes on the
    //  outsides of the map. put it on the beach": tools/island_palms.py writes this code over the island's beach)
    return evt_[size_t(j) * size_t(evtW_) + size_t(i)] == ClipGround::kOasisEvt;
}

bool TreeStream::desertLifeAt(float x, float z) const {
    if (desertAt(x, z)) return true;
    if (evt_.empty()) return false;
    static const float kDir[8][2] = {{1, 0}, {0.7071f, 0.7071f}, {0, 1}, {-0.7071f, 0.7071f},
                                     {-1, 0}, {-0.7071f, -0.7071f}, {0, -1}, {0.7071f, -0.7071f}};
    int n = 0;
    for (float r : {250.0f, 500.0f})
        for (const auto &d : kDir) n += desertAt(x + r * d[0], z + r * d[1]) ? 1 : 0;
    return n >= 13;
}

// LANDFIRE EVT -> the shrub there. BY NAME, from LANDFIRE's own table (LF2025_EVT.csv,
// 2026-10-10 -- the number ranges guessed before had 9016 / 9018, alpine BEDROCK and
// cliff, as "riparian": willows on bare rock at Kebler). Two sets:
//   COLORADO (shrubgen::CoSpecies, group kShrubGroup + s): 7107 Gambel oak shrubland;
//     7011 aspen / 7061 aspen-mixed conifer: snowberry and serviceberry; the Rocky
//     Mountain conifer woods (7050-7057, 7055 spruce-fir): common juniper; 9022 the
//     riparian woodland: willow; 7144-7146 the alpine turf, mesic meadow and grassland:
//     sagebrush, snowberry, willow; 9016 / 9018 bedrock and cliff: juniper.
//   THE SIERRA (v1.6's shrubgen::SgSpecies, group kSierraGroup + s): 7098 California
//     montane woodland and CHAPARRAL: greenleaf manzanita, huckleberry oak, whitethorn,
//     chinquapin; the mixed conifer, Jeffrey pine and red fir woods (7027 7028 7031 7032):
//     their understory of the same; the subalpine and lodgepole woods (7033 7044 7058):
//     pinemat manzanita, red heather, huckleberry oak; 9125 / 9213 scree and cliff:
//     pinemat and huckleberry oak; 7137 subalpine meadow, 9272 wet meadow and 9129
//     riparian woodland: willow (Colorado's model: the same genus).
//   And the Great Basin side both share: 7079 7080 7124-7126 sagebrush, 7019 pinyon-
//     juniper (sagebrush and juniper).
// Anything else: what the block's region would grow (Sierra when the map has its
// codes), sagebrush and snowberry otherwise.
int TreeStream::naturalCode(int c, float x, float z) const {
    if (!devCode(c) || evt_.empty()) return c;
    const int i0 = int(std::floor((x - evtX0_) / evtCell_)), j0 = int(std::floor((z - evtZ0_) / evtCell_));
    for (int rr = 1; rr <= 10; ++rr)   // (10 cells: 300 m)
        for (int dj = -rr; dj <= rr; ++dj)
            for (int di = -rr; di <= rr; ++di) {
                if (std::max(std::abs(di), std::abs(dj)) != rr) continue;   // (the ring only)
                const int i = i0 + di, j = j0 + dj;
                if (i < 0 || j < 0 || i >= evtW_ || j >= evtH_) continue;
                const int q = evt_[size_t(j) * size_t(evtW_) + size_t(i)];
                if (!devCode(q) && q > 0) return q;
            }
    return c;
}

// THE CENSUS (see speciesCensus in treestream.h). The zone a plant is in is decided with the SAME hash its species
// was (the trees' species hash, the shrubs' group hash), so westSlope's dither agrees with the pick it made.
template <class R> void TreeStream::speciesCensus(const std::vector<R> &recs, bool shrubs) const {
    enum { kDes = 0, kWest = 1, kRest = 2 };
    static const char *kZone[3] = {"desert", "west slope", "basin + high country"};
    auto nameOf = [&](const R &r) -> std::string {
        if (shrubs) {
            if (r.group == kDesertShrubGroup) return "desert shrub";
            const int co = coSpeciesOfGroup(r.group);
            if (co >= 0) return shrubgen::coSpeciesName(co);
            if (r.group >= kSierraGroup && r.group < kSierraGroup + 8) return shrubgen::sgSpeciesName(r.group - kSierraGroup);
            return "group " + std::to_string(r.group);
        }
        if (r.group == kAspen) return "quaking aspen";
        if (r.group == kDesertTree) return "desert tree";
        // (every pinegen kind -- this said < 48, so the Smokies', Yosemite's and the North Cascades' read "conifer (any)")
        return r.sp <= pinegen::kPgRedAlder ? pinegen::pgKindName(r.sp) : "conifer (any)";
    };
    // what grows only on the west slope (the basin's crowns of these would be wrong)
    auto westOnly = [&](const std::string &n) {
        static const char *k[] = {"Douglas-fir", "ponderosa pine", "California black oak", "canyon live oak", "white alder",
                                  "mountain misery", "deer brush", "whiteleaf manzanita", "chamise"};
        for (const char *w : k) if (n == w) return true;
        return false;
    };
    std::map<std::string, long long> by[3];
    std::map<int, std::map<std::string, long long>> byCode;
    long long tot[3] = {};
    for (size_t i = 0; i < recs.size(); ++i) {
        const R &r = recs[i];
        const uint32_t h = shrubs ? uint32_t(i) * 2654435761u : uint32_t(i) * 2246822519u + 0x9E3779B9u;
        const int z = desertAt(r.x, r.z) ? kDes : westSlope(r.x, h) ? kWest : kRest;
        const std::string n = nameOf(r);
        ++by[z][n], ++tot[z];
        int c = 0;
        const int ei = int(std::floor((r.x - evtX0_) / evtCell_)), ej = int(std::floor((r.z - evtZ0_) / evtCell_));
        if (!evt_.empty() && ei >= 0 && ej >= 0 && ei < evtW_ && ej < evtH_) c = evt_[size_t(ej) * size_t(evtW_) + size_t(ei)];
        if (z != kDes) ++byCode[c][n];
    }
    std::printf("\n  == CENSUS: %s by zone (%zu) ==\n", shrubs ? "SHRUBS" : "TREES", recs.size());
    for (int z = 0; z < 3; ++z) {
        std::vector<std::pair<long long, std::string>> v;
        for (const auto &kv : by[z]) v.push_back({kv.second, kv.first});
        std::sort(v.rbegin(), v.rend());
        std::printf("  -- %s: %lld\n", kZone[z], tot[z]);
        for (const auto &e : v)
            std::printf("     %-30s %10lld  %5.1f%%%s\n", e.second.c_str(), e.first, 100.0 * double(e.first) / double(std::max(1LL, tot[z])),
                        z == kRest && westOnly(e.second) ? "   <-- WEST-SLOPE SPECIES OUTSIDE THE WEST SLOPE" : "");
    }
    std::vector<std::pair<long long, int>> codes;
    for (const auto &kv : byCode) {
        long long n = 0;
        for (const auto &s : kv.second) n += s.second;
        codes.push_back({n, kv.first});
    }
    std::sort(codes.rbegin(), codes.rend());
    std::printf("  -- the 25 commonest LANDFIRE types outside the desert, and what they draw:\n");
    for (size_t k = 0; k < codes.size() && k < 25; ++k) {
        std::printf("     %5d %9lld :", codes[k].second, codes[k].first);
        std::vector<std::pair<long long, std::string>> v;
        for (const auto &s : byCode[codes[k].second]) v.push_back({s.second, s.first});
        std::sort(v.rbegin(), v.rend());
        for (size_t q = 0; q < v.size() && q < 7; ++q)
            std::printf(" %s %.0f%%", v[q].second.c_str(), 100.0 * double(v[q].first) / double(codes[k].first));
        std::printf("\n");
    }
    std::fflush(stdout);
}

uint8_t TreeStream::shrubAt(float x, float z, uint32_t hash) const {
    using namespace shrubgen;
    // (the North Cascades' shrubs' groups -- coGroup keeps its own copy so its header needs no shrubgen.h)
    static_assert(TreeStream::kCoFirstPnw == shrubgen::kCoFirstPnw, "TreeStream::kCoFirstPnw out of step with shrubgen");
    static_assert(kPnwShrubGroup + (kCoSpeciesCount - shrubgen::kCoFirstPnw) <= kDesertShrubGroup,
                  "the North Cascades' shrub groups run into the desert's");
    int c = 0;
    if (!evt_.empty()) {
        const int i = int(std::floor((x - evtX0_) / evtCell_)), j = int(std::floor((z - evtZ0_) / evtCell_));
        if (i >= 0 && j >= 0 && i < evtW_ && j < evtH_) c = evt_[size_t(j) * size_t(evtW_) + size_t(i)];
    }
    c = naturalCode(c, x, z);   // (a town's cell: the woods round it)
    if (desertAt(x, z) || oasisAt(x, z)) return kDesertShrubGroup;   // (the makeshift desert -- desertShrubSpecies picks the plant;
                                                                     //  the oasis's / the beach's tropics, oasisShrubSpecies)
    const float u = float(hash >> 8) * (1.0f / 16777216.0f);
    auto co = [](int s) { return coGroup(s); };
    auto sg = [](int s) { return uint8_t(kSierraGroup + s); };
    // BIG SUR'S (2026-11-04): the coastal scrub is coyote brush's; the chaparral chamise and manzanita with it; the
    // creeks willow and creek dogwood; the redwood and oak floors coyote brush at their edges, dogwood and willow
    // down the canyons
    // ...and NEW YORK'S shrubs: the region's own natives in its parks' beds and edges -- red-osier dogwood, snowberry,
    // willow (no stand-ins: each native to New York)
    if (city_) return u < 0.4f ? co(kCoDogwood) : u < 0.75f ? co(kCoSnowberry) : co(kCoWillow);
    if (coast_) switch (c) {
        case 7128: case 9337: case 9301: case 7131: case 7129: case 9130: case 9062: return co(kCoCoyoteBrush);
        case 7105: case 7096: return u < 0.5f ? co(kCoChamise) : u < 0.8f ? co(kCoWhiteleafMz) : co(kCoCoyoteBrush);
        case 9129: case 9629: case 9829: case 7668: case 7662:
            return u < 0.6f ? co(kCoWillow) : u < 0.85f ? co(kCoDogwood) : co(kCoCoyoteBrush);
        case 7015: return u < 0.45f ? co(kCoDogwood) : u < 0.7f ? co(kCoWillow) : co(kCoCoyoteBrush);
        default: return u < 0.8f ? co(kCoCoyoteBrush) : co(kCoChamise);
    }
    // THE NORTH CASCADES' (user 2026-11-27: "do everything in one go" -- its forests drew SAGEBRUSH and snowberry, this
    // switch having no row for them): LANDFIRE's BpS descriptions -- the west slope's floor vine maple and salal, devil's
    // club in the wet; the creeks willow, red-osier dogwood and devil's club; the avalanche chutes and the subalpine slide
    // alder; the treeline and rock common juniper and slide alder; the east slope's snowberry, bitter cherry and
    // bitterbrush, its sagebrush steppe sagebrush (the huckleberries and the heathers are the understory's)
    if (pnw_) switch (c) {
        case 7042: case 7174: case 7178: case 7037: case 7039: case 7036:
            return u < 0.40f ? co(kCoVineMaple) : u < 0.75f ? co(kCoSalal) : u < 0.90f ? co(kCoDevilsClub) : co(kCoSnowberry);
        case 9170: case 7156: case 7158: case 7159: case 7157: case 9165:
            return u < 0.35f ? co(kCoWillow) : u < 0.60f ? co(kCoDevilsClub) : u < 0.80f ? co(kCoVineMaple) : co(kCoDogwood);
        case 7083: return u < 0.70f ? co(kCoSitkaAlder) : u < 0.90f ? co(kCoVineMaple) : co(kCoWillow);   // avalanche chutes
        case 7063: return u < 0.40f ? co(kCoVineMaple) : u < 0.70f ? co(kCoSitkaAlder) : co(kCoSalal);    // landslide forest
        case 7041: case 7038:   // mountain hemlock, maritime parkland
            return u < 0.45f ? co(kCoSitkaAlder) : u < 0.70f ? co(kCoJuniper) : co(kCoVineMaple);
        case 7056: case 7055: case 7046:   // the east's spruce-fir and larch parkland
            return u < 0.30f ? co(kCoSitkaAlder) : u < 0.60f ? co(kCoJuniper) : co(kCoSnowberry);
        case 7045: case 7018: case 7050: case 7053: case 7010:   // the east's dry mixed conifer, lodgepole, ponderosa, larch
            return u < 0.45f ? co(kCoSnowberry) : u < 0.65f ? co(kCoBitterCherry) : u < 0.85f ? co(kCoBitterbrush) : co(kCoVineMaple);
        case 7084: return u < 0.30f ? co(kCoVineMaple) : u < 0.60f ? co(kCoSitkaAlder) : u < 0.80f ? co(kCoBitterCherry) : co(kCoSnowberry);
        case 7068: case 7069: case 7171: case 7734: case 7733: case 7735:   // alpine, rock and ice
            return u < 0.50f ? co(kCoJuniper) : u < 0.85f ? co(kCoSitkaAlder) : co(kCoWillow);
        case 7139: case 7126: case 7125: case 7165: case 7106:   // the east's foothill grass and sagebrush steppe
            return u < 0.50f ? co(kCoSagebrush) : u < 0.80f ? co(kCoBitterbrush) : co(kCoSnowberry);
        case 9022: case 9272: case 7662: return u < 0.60f ? co(kCoWillow) : u < 0.80f ? co(kCoSitkaAlder) : co(kCoDogwood);
        default: return u < 0.35f ? co(kCoVineMaple) : u < 0.65f ? co(kCoSalal) : u < 0.85f ? co(kCoSnowberry) : co(kCoWillow);
    }
    switch (c) {
    // -- the Great Basin, either side of the country
    // (bitterbrush, sagebrush's partner on the dry slopes, and curl-leaf mountain mahogany, 2026-10-23)
    case 7079: case 7080: case 7124: case 7125: case 7126: case 7127: case 7135: case 9336: case 9328: case 9308: case 9309:
    case 9307:
        return u < 0.7f ? co(kCoSagebrush) : co(kCoBitterbrush);
    case 7081: return co(kCoSagebrush);                                                   // salt desert scrub
    case 7019: return u < 0.45f ? co(kCoSagebrush) : u < 0.7f ? co(kCoBitterbrush) : u < 0.85f ? co(kCoMahogany) : co(kCoJuniper);
    case 7062: return u < 0.7f ? co(kCoMahogany) : co(kCoBitterbrush);
    case 7103: return u < 0.5f ? co(kCoMahogany) : u < 0.8f ? co(kCoBitterbrush) : co(kCoSagebrush);   // semi-desert chaparral
    case 9006: return u < 0.4f ? co(kCoSagebrush) : u < 0.7f ? co(kCoBitterbrush) : co(kCoMahogany);  // cliff and canyon
    case 9629: return u < 0.5f ? co(kCoWillow) : u < 0.75f ? co(kCoMtnAlder) : u < 0.92f ? co(kCoDogwood) : co(kCoSnowberry);   // the Sierra's riparian shrubland
    case 9011: case 9005: case 9503: case 9003: case 9829: return u < 0.85f ? co(kCoWillow) : co(kCoSnowberry);   // marsh, riparian
    // -- Colorado
    case 7107: return co(kCoGambelOak);
    // (the aspens' understory: Gambel oak is the Rockies' -- it does not grow in the Sierra, where the aspen groves hold
    //  snowberry, willow and bitter cherry, 2026-10-25)
    case 7011: case 7061:
        if (!rockies_) return u < 0.6f ? co(kCoSnowberry) : u < 0.85f ? co(kCoWillow) : co(kCoBitterCherry);
        return u < 0.85f ? co(kCoSnowberry) : co(kCoGambelOak);
    case 7050: case 7051: case 7052: case 7054: case 7055: case 7056: case 7057:
        return u < 0.6f ? co(kCoJuniper) : co(kCoSnowberry);
    case 9019: case 9022: return u < 0.8f ? co(kCoWillow) : co(kCoSnowberry);
    // (the ALPINE types, 2026-10-24 -- the Elk Mountains' tundra at 3,500-4,300 m: its shrubs are the dwarf willows
    //  and common juniper, not the sagebrush the first cut put there; the montane grassland keeps its sagebrush)
    case 7144: case 7143: case 7070: return u < 0.65f ? co(kCoWillow) : co(kCoJuniper);
    case 7145: return u < 0.45f ? co(kCoWillow) : u < 0.8f ? co(kCoSnowberry) : co(kCoSagebrush);
    case 7146: return u < 0.45f ? co(kCoSagebrush) : u < 0.8f ? co(kCoSnowberry) : co(kCoWillow);
    case 9017: case 9021: return u < 0.85f ? co(kCoWillow) : co(kCoSnowberry);   // alpine wet meadow, riparian shrubland
    case 9016: case 9018: return co(kCoJuniper);
    // -- the Sierra, NO STAND-INS (user 2026-10-25: "check the shrubs too, no stand in shrubs either"): the montane
    //    chaparral's tobacco brush and bitter cherry beside its manzanita, huckleberry oak, whitethorn and chinquapin; the
    //    conifer floor of the west slope (westSlope: below the crest, west of the basin) its mountain misery carpets and
    //    deer brush; the creeks and wet meadows willow, mountain alder and creek dogwood (red heather is the rocky
    //    subalpine's, not a creek's); the dry chaparral at the west end whiteleaf manzanita, chamise and deer brush; the
    //    alpine dwarf-shrubland pinemat, heather and the dwarf willows. (CalVeg / LANDFIRE BpS descriptions.)
    case 7098:
        return u < 0.30f ? sg(kSgGreenleafManzanita) : u < 0.55f ? co(kCoTobaccoBrush) : u < 0.75f ? sg(kSgHuckleberryOak)
               : u < 0.87f ? sg(kSgWhitethorn) : u < 0.95f ? sg(kSgBushChinquapin) : co(kCoBitterCherry);
    // (THE RED FIR FOREST'S FLOOR, 2026-10-25 census: its own, sparse -- whitethorn, chinquapin, pinemat and greenleaf
    //  manzanita; the mountain misery the west-slope set gave it grows below ~2000 m, the red fir above)
    case 7032:
        return u < 0.30f ? sg(kSgWhitethorn) : u < 0.55f ? sg(kSgBushChinquapin) : u < 0.75f ? sg(kSgPinematManzanita)
               : u < 0.90f ? sg(kSgGreenleafManzanita) : co(kCoTobaccoBrush);
    case 7027: case 7028: case 7031: case 7030: case 7261:
        if (westSlope(x, hash))
            return u < 0.30f ? co(kCoMisery) : u < 0.50f ? co(kCoDeerBrush) : u < 0.65f ? sg(kSgGreenleafManzanita)
                   : u < 0.75f ? co(kCoWhiteleafMz) : u < 0.85f ? sg(kSgWhitethorn) : u < 0.95f ? sg(kSgBushChinquapin)
                                                                  : co(kCoTobaccoBrush);
        return u < 0.25f ? sg(kSgGreenleafManzanita) : u < 0.45f ? sg(kSgWhitethorn) : u < 0.60f ? co(kCoTobaccoBrush)
               : u < 0.75f ? sg(kSgBushChinquapin) : u < 0.90f ? sg(kSgHuckleberryOak) : co(kCoBitterCherry);
    // (the oak woodland's and the low chaparral's west-slope shrubs on the west slope only -- 2026-10-25 census: 18,500 of
    //  them stood in the basin; there its odd cell draws the basin's chaparral)
    case 7029: case 7105: case 7097:
        if (!westSlope(x, hash))
            return u < 0.35f ? sg(kSgGreenleafManzanita) : u < 0.6f ? co(kCoTobaccoBrush) : u < 0.8f ? sg(kSgHuckleberryOak)
                   : u < 0.92f ? sg(kSgWhitethorn) : co(kCoBitterCherry);
        if (c == 7029) return u < 0.35f ? co(kCoWhiteleafMz) : u < 0.6f ? co(kCoDeerBrush) : u < 0.8f ? co(kCoMisery) : co(kCoBitterCherry);
        return u < 0.35f ? co(kCoWhiteleafMz) : u < 0.6f ? co(kCoChamise) : u < 0.8f ? co(kCoDeerBrush)
               : u < 0.9f ? sg(kSgGreenleafManzanita) : sg(kSgHuckleberryOak);
    case 7033: case 7044: case 7058:
        return u < 0.4f ? sg(kSgPinematManzanita) : u < 0.7f ? sg(kSgRedHeather) : sg(kSgHuckleberryOak);
    case 7071: return u < 0.4f ? sg(kSgPinematManzanita) : u < 0.75f ? sg(kSgRedHeather) : co(kCoWillow);
    case 9125: case 9213: return u < 0.6f ? sg(kSgPinematManzanita) : sg(kSgHuckleberryOak);
    case 7137: case 9272: return u < 0.75f ? co(kCoWillow) : co(kCoMtnAlder);
    case 9129: return u < 0.45f ? co(kCoWillow) : u < 0.7f ? co(kCoMtnAlder) : u < 0.9f ? co(kCoDogwood) : co(kCoSnowberry);
    default: break;
    }
    if (sierra_)
        return u < 0.4f ? sg(kSgGreenleafManzanita) : u < 0.65f ? sg(kSgWhitethorn) : u < 0.85f ? co(kCoTobaccoBrush)
                                                                                     : sg(kSgHuckleberryOak);
    return u < 0.5f ? co(kCoSagebrush) : co(kCoSnowberry);
}

bool TreeStream::load(const std::string &path, double offX, double offZ, std::string *err) {
    ok = false;
    std::vector<float> rec;
    v2::loadMark("    index: shrubs sorted");
    if (!(std::filesystem::exists(path) ? readRecs(path, &rec, err) : readSectioned(1, path, offX, offZ, &rec, err))) return false;
    v2::loadMark("    index: trees read");
    const int32_t n = int32_t(rec.size() / 4);
    {   // the species map, beside the trees
        std::string ep = path;
        if (ep.size() > 8 && ep.compare(ep.size() - 8, 8, ".vbtrees") == 0) ep.replace(ep.size() - 8, 8, ".vbevt");
        if (loadSpecies(ep)) std::printf("  trees    species from %s (%d x %d at %.0f m)\n", ep.c_str(), evtW_, evtH_, double(evtCell_));
        std::string tp = ep;   // (TreeMap's tree lists, beside them -- after loadSpecies: the map's kinds need its flags)
        if (tp.size() > 6 && tp.compare(tp.size() - 6, 6, ".vbevt") == 0) tp.replace(tp.size() - 6, 6, ".vbtmap");
        if (!std::getenv("V2_NO_TREEMAP") && loadTreeMap(tp))
            std::printf("  trees    TreeMap 2023 plots from %s (%d x %d at %.0f m, %zu plots, %zu trees)\n", tp.c_str(), tmW_, tmH_,
                        double(tmCell_), tmFirst_.empty() ? size_t(0) : tmFirst_.size() - 1, tmTrees_.size());
    }
    std::vector<Rec> recs(static_cast<size_t>(n));
    parallelRange(int(n), [&](int i0, int i1) {   // (each crown's group and species, from the map -- see parallelRange)
        for (int i = i0; i < i1; ++i) {
            Rec &r = recs[size_t(i)];
            r.x = float(double(rec[size_t(i) * 4 + 0]) + offX);
            r.z = float(double(rec[size_t(i) * 4 + 1]) + offZ);
            r.h = rec[size_t(i) * 4 + 2];
            r.r = rec[size_t(i) * 4 + 3];
            r.group = groupAt(r.x, r.z, uint32_t(i) * 2654435761u);
            if (r.group == kDesertTree)
                r.sp = oasisAt(r.x, r.z) ? oasisTreeSpecies(r.h, r.r, uint32_t(i) * 2246822519u + 0x9E3779B9u)
                                         : desertTreeSpecies(r.h, r.r, uint32_t(i) * 2246822519u + 0x9E3779B9u);
            if (r.group == kConifer) r.sp = speciesAt(r.x, r.z, uint32_t(i) * 2246822519u + 0x9E3779B9u, r.h);
        }
    });
    std::vector<float>().swap(rec);
    // THE THICKEST WOOD THINNED, THE REST LEFT ALONE (user 2026-12-01, a shot from the air over earth.bat: "could you thin the
    // very dense areas, and leave the other areas alone"): the crowns counted in 16 m cells (a region is 16 of them a side);
    // in a cell holding more than V2_DENSE_CAP trees a hectare, each crown stays by a fixed hash of where it stands with
    // the chance cap / that cell's density -- so the cell comes down to about the cap and a cell under it keeps every tree.
    // Measured on dia100 (20 m cells): half the forest under 125 a hectare, the thickest 5% over 475; 400 leaves ~6-7% of
    // the crowns out, all in the packed stands. A left-out crown keeps its RECORD, as forestThinned's do (its index is its
    // TreeId): fill gives it an empty slot. V2_DENSE_CAP=0: every crown, as before
    {
        static const double kDenseCap = std::getenv("V2_DENSE_CAP") ? std::atof(std::getenv("V2_DENSE_CAP")) : 400.0;
        if (kDenseCap > 0.0 && n > 0) {
            constexpr double kCellM = 16.0;
            float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
            for (const Rec &r : recs) x0 = std::min(x0, r.x), x1 = std::max(x1, r.x), z0 = std::min(z0, r.z), z1 = std::max(z1, r.z);
            const double gx0 = std::floor(double(x0) / kCellM) * kCellM, gz0 = std::floor(double(z0) / kCellM) * kCellM;
            const int64_t gw = int64_t((double(x1) - gx0) / kCellM) + 1, gh = int64_t((double(z1) - gz0) / kCellM) + 1;
            if (gw > 0 && gh > 0 && gw * gh <= (int64_t(1) << 29)) {
                std::vector<uint16_t> cnt(size_t(gw * gh), 0);
                auto cellOf = [&](const Rec &r) {
                    return size_t(int64_t((double(r.z) - gz0) / kCellM) * gw + int64_t((double(r.x) - gx0) / kCellM));
                };
                for (const Rec &r : recs) {
                    uint16_t &c = cnt[cellOf(r)];
                    if (c < 65535) ++c;
                }
                const double keepN = kDenseCap * kCellM * kCellM / 10000.0;   // (the cap, as trees in one cell)
                std::atomic<int64_t> out{0};
                parallelRange(int(n), [&](int i0, int i1) {
                    int64_t k = 0;
                    for (int i = i0; i < i1; ++i) {
                        Rec &r = recs[size_t(i)];
                        const double c = double(cnt[cellOf(r)]);
                        if (c <= keepN) continue;
                        const uint32_t hsh = flHash(int(std::lround(r.x * 10.0f)), int(std::lround(r.z * 10.0f)), 0xDE45u) % 1000u;
                        if (double(hsh) >= 1000.0 * keepN / c) r.dense = 1, ++k;
                    }
                    out += k;
                });
                std::printf("  trees    the thickest wood thinned: %lld of %d crowns left out (cells over %.0f a hectare, V2_DENSE_CAP)%c",
                            (long long)out.load(), int(n), kDenseCap, 10);
            }
        }
    }
    int overPlots = 0, conifers = 0;
    for (const Rec &r : recs) {   // (the counts, as the one loop kept them)
        if (r.group == kConifer) ++conifers, overPlots += !tmGrid_.empty() && tmPlotAt(r.x, r.z) > 0;
        aspens_ += r.group == kAspen;
        desertTrees_ += r.group == kDesertTree;
        oasisTrees_ += r.group == kDesertTree && r.sp >= kOasisSp;
        if (r.group == kConifer && r.sp < 64) ++speciesCount_[r.sp];
    }
    if (!tmGrid_.empty())
        std::printf("  trees    TreeMap: %d of %d conifer-group crowns stand on an imputed plot (the rest: LANDFIRE)\n", overPlots,
                    conifers);
    if (std::getenv("V2_SPECIES_CENSUS")) speciesCensus(recs, false);
    // THE FOREST'S COVER, FOR THE FAR GROUND (2026-11-12 night -- user: "increase the tree distance more: I still see patches
    // of grass", and every tree as a model was 13 fps): how much of each kCoverCellM square the crowns cover (their discs'
    // area over the square's, 0..255), from every crown on the map. Past the drawn trees the ground wears the canopy's
    // colour by it (TraceGround's gTreeCover) -- a meadow-class slope under a real wood reads as wood, at no instance.
    // Not for a map streamed in sections (its crowns are not all here).
    coverMap_.clear();
    coverW_ = coverH_ = 0;
    if (!sec_[1].on && !recs.empty()) {
        float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
        for (const Rec &r : recs) x0 = std::min(x0, r.x), x1 = std::max(x1, r.x), z0 = std::min(z0, r.z), z1 = std::max(z1, r.z);
        coverX0_ = std::floor(double(x0) / kCoverCellM) * kCoverCellM, coverZ0_ = std::floor(double(z0) / kCoverCellM) * kCoverCellM;
        const int w = int((double(x1) - coverX0_) / kCoverCellM) + 1, hgt = int((double(z1) - coverZ0_) / kCoverCellM) + 1;
        if (w > 0 && hgt > 0 && w <= 4096 && hgt <= 4096) {
            std::vector<float> area(size_t(w) * size_t(hgt), 0.0f);
            for (const Rec &r : recs) {
                if (forestThinned(r.x, r.z) || r.dense || r.aux == 1) continue;   // (a thinned crown, a sapling under the canopy: no tint)
                const int i = int((double(r.x) - coverX0_) / kCoverCellM), j = int((double(r.z) - coverZ0_) / kCoverCellM);
                const float cr = std::clamp(r.r, 1.0f, 8.0f);
                area[size_t(j) * size_t(w) + size_t(i)] += 3.14159265f * cr * cr;
            }
            coverMap_.resize(area.size());
            const float full = 0.6f * float(kCoverCellM * kCoverCellM);   // (a closed canopy: crowns over ~60% of the ground)
            for (size_t q = 0; q < area.size(); ++q) coverMap_[q] = uint8_t(std::min(255.0f, 255.0f * area[q] / full));
            coverW_ = w, coverH_ = hgt;
            std::printf("  trees    the forest's cover for the far ground: %d x %d cells of %.0f m\n", w, hgt, kCoverCellM);
        }
    }
    wideIx_.valid = false;
    trunkGrid_.reserve(size_t(1) << 18);   // (room for the whole trees' cells from the start: never re-hashed in play -- see fill)
    bucketInOrder(lay_[kTreeL].regions, recs,
                  [](const Rec &r) { return key(int(std::floor(r.x / kRegionM)), int(std::floor(r.z / kRegionM))); });
    // THE RADIUS THE BAND CAN HOLD: the densest 3 x 3 regions' crowns a square
    // metre, and the disc that many would fill to 80% of the slots
    {
        double densest = 0.0;
        for (const auto &kv : lay_[kTreeL].regions) densest = std::max(densest, double(kv.second.size()));
        if (sec_[1].on) densest = std::max(densest, double(sec_[1].densest));   // (the squares not in yet: their densest too)
        const double perM2 = densest / double(kRegionM * kRegionM);
        radius_ = kRadiusM;
        if (perM2 > 0.0) radius_ = float(std::min(double(kRadiusM), std::sqrt(0.8 * kSlots / (perM2 * 3.14159265))));
        // EVERY TREE WHEN THEY ALL FIT (user 2026-11-12, Diablo's far slopes reading as grass: "increase the tree distance
        // more"): the disc above is sized for the DENSEST region everywhere, but a small map's whole forest may be fewer
        // crowns than the band holds -- Diablo 20 km: 3.9 M in 5.8 M slots. Then nothing need be left out: the radius is
        // the whole map, every tree drawn at any distance, at no more slots
        // ...OFF AGAIN BUT BY V2_TREE_ALL=1 (2026-11-12 night, user: "THE GAME IS running terrible"): measured on Diablo,
        // the 4.6 M instances made the TLAS's per-frame update 57 ms of GPU (2 ms at the 5 km disc's 0.98 M), 13 fps once
        // filled, and +1.8 GB of VRAM (9.7 of 10.2 GB). The far slopes read as forest by the ground's own tint instead
        // (TraceGround's far-forest cover, gTreeCover)
        // ...AND ON AGAIN (the same night, user: "you seemed to have painted the distance mountains green. I should see
        // trees in the distance. not just painted mountains"): the trees are in a structure of their own now, built once
        // and never updated (World's split, world.h at treePacked_) -- measured on Diablo with all 4.58 M: 47 fps standing
        // (47 at the 5 km disc), 42 flying (44), +0.8 GB of VRAM. V2_TREE_ALL=0: the disc.
        static const bool kTreeAll = !(std::getenv("V2_TREE_ALL") && std::atoi(std::getenv("V2_TREE_ALL")) == 0);
        allCrowns_ = 0;
        if (kTreeAll && !sec_[1].on && n > 0 && double(n) <= 0.9 * double(kSlots)) {
            allCrowns_ = uint32_t(n);
            radius_ = 40000.0f;
            std::printf("  trees    all %d crowns fit the %d slots: every one drawn, at any distance\n", int(n), kSlots);
        }
        // ...AND WHEN THEY DO NOT ALL FIT, THINNED WITH DISTANCE (user 2026-11-13, dia50's 23.5 M: "the distant mountains
        // are still painted green instead of having actual trees"): every region drawn, a far one with every step-th of its
        // trees (treeStepAt). thinR_ from the budget: the regions' trees counted that way from the map's middle come to at
        // most kThinShare of the slots -- the far trees' structure is ~190 bytes of VRAM an instance. A streamed map
        // (squares coming in) keeps the disc. V2_TREE_THIN=0: the disc; =1: on even then.
        thinR_ = 0.0f;
        {
            static const int kThin = std::getenv("V2_TREE_THIN") ? std::atoi(std::getenv("V2_TREE_THIN")) : -1;
            const bool on = kThin == 1 || (kThin != 0 && !sec_[1].on);
            if (on && allCrowns_ == 0 && n > 0 && !std::getenv("V2_TREE_RADIUS")) {
                // (0.55 put dia50's VRAM at 9.75 of 10.1 GB -- 2026-11-13). V2_THIN_SHARE=<f>: a MEASURING switch
                // (user 2026-11-22, "can you double the distance of the tree detail"): the share, so a run can draw farther
                static const double kThinShare = std::getenv("V2_THIN_SHARE") ? std::atof(std::getenv("V2_THIN_SHARE")) : 0.30;
                double cxs = 0.0, czs = 0.0, cn = 0.0;
                for (const auto &kv : lay_[kTreeL].regions) {
                    const double w = double(kv.second.size());
                    cxs += w * ((double(int(kv.first >> 32)) + 0.5) * kRegionM);
                    czs += w * ((double(int32_t(uint32_t(kv.first))) + 0.5) * kRegionM);
                    cn += w;
                }
                const double mx = cn > 0 ? cxs / cn : 0.0, mz = cn > 0 ? czs / cn : 0.0;
                // THE REGIONS' MIDDLES AND COUNTS, once (the sums below run them many times over)
                struct RegN { double x, z; double n; };
                std::vector<RegN> regs;
                regs.reserve(lay_[kTreeL].regions.size());
                double bx0 = 1e30, bz0 = 1e30, bx1 = -1e30, bz1 = -1e30;
                for (const auto &kv : lay_[kTreeL].regions) {
                    const double x = (double(int(kv.first >> 32)) + 0.5) * kRegionM, z = (double(int32_t(uint32_t(kv.first))) + 0.5) * kRegionM;
                    regs.push_back({x, z, double(kv.second.size())});
                    bx0 = std::min(bx0, x), bx1 = std::max(bx1, x), bz0 = std::min(bz0, z), bz1 = std::max(bz1, z);
                }
                // what an eye at (ex, ez) draws with the trees whole to rT (treeStepAt's rule for a region not drawn yet --
                // here, not through it: the views below are summed on every core, and it reads thinR_)
                auto totalAt = [&](float rT, double ex, double ez) {
                    double t = 0.0;
                    for (const RegN &r : regs) {
                        const double d = std::sqrt((r.x - ex) * (r.x - ex) + (r.z - ez) * (r.z - ez));
                        const double c = d <= double(rT) ? 0.0 : double(kThinP) * std::log2(d / double(rT));
                        const int st = 1 << std::clamp(int(std::floor(c + 0.5)), 0, kThinMaxB);
                        t += std::floor((r.n + double(st) - 1.0) / double(st));
                    }
                    return t;
                };
                // ...FROM THE DENSEST VIEW, NOT THE MIDDLE (user 2026-11-15, a jet over the Rockies: "the tree patches are not
                // loading in correctly" -- bare 256 m squares in the forest): the budget held for an eye at the map's
                // tree-weighted middle (1.73 M on rmn50), but the spawn and the flights drew ~2.5 M there, past what the far
                // structure is built for -- and a build past it keeps the first that many and leaves the rest out, whole
                // regions (their blocks) at a time. The radius is now the one whose WORST view of a 5 x 5 grid over the map
                // (and the middle) fits the same budget: the same video memory, the trees thinning a little nearer
                std::vector<std::pair<double, double>> eyes{{mx, mz}};
                for (int gz = 0; gz < 5; ++gz)
                    for (int gx = 0; gx < 5; ++gx)
                        eyes.push_back({bx0 + (bx1 - bx0) * (0.1 + 0.2 * gx), bz0 + (bz1 - bz0) * (0.1 + 0.2 * gz)});
                static const bool kMiddleOnly = std::getenv("V2_THIN_MIDDLE") != nullptr;   // (the old sizing, from the middle)
                if (kMiddleOnly) eyes.resize(1);
                int worstEye = 0;
                auto total = [&](float rT) {
                    std::vector<double> t(eyes.size());
                    std::vector<size_t> idx(eyes.size());
                    for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
                    std::for_each(std::execution::par, idx.begin(), idx.end(),
                                  [&](size_t i) { t[i] = totalAt(rT, eyes[i].first, eyes[i].second); });
                    worstEye = int(std::max_element(t.begin(), t.end()) - t.begin());
                    return t[size_t(worstEye)];
                };
                float lo = 300.0f, hi = 40000.0f;
                const double budget = kThinShare * double(kSlots);
                if (total(lo) <= budget) {
                    for (int it = 0; it < 24; ++it) {
                        const float mid = 0.5f * (lo + hi);
                        if (total(mid) <= budget) lo = mid;
                        else hi = mid;
                    }
                    thinR_ = lo;
                    // ...TIMES THE DETAIL DISTANCE (Options::treeDist -> V2_TREE_DIST_X, user 2026-11-22: "can you double the
                    // distance of the tree detail"): the whole-tree radius x it, while the densest view still fits 88% of
                    // the band's slots
                    {
                        const char *dx = std::getenv("V2_TREE_DIST_X");
                        const double x = dx ? std::clamp(std::atof(dx), 1.0, 3.0) : 1.0;
                        if (x > 1.001) {
                            float r = float(double(lo) * x);
                            while (r > lo && total(r) > 0.88 * double(kSlots)) r = std::max(lo, r * 0.95f);
                            thinR_ = r;
                        }
                    }
                    radius_ = 40000.0f;
                    // ...AND THE FAR STRUCTURE SIZED FOR IT ONCE (2026-11-13, the frame-budget pass: with no reserve its
                    // buffers grew 15 times in a flight -- result buffers of 149-351 MB made at 26-44 ms each, mid-flight):
                    // what the thinning draws from the densest view, and a sixth more for the drawn-from-elsewhere and the
                    // ghosts a change leaves standing until the next build (World::farGhost_)
                    const double worst = total(thinR_);
                    farReserve_ = uint32_t(1.15 * worst);   // (+10% more in setFarTreeReserve)
                    std::printf("  trees    every region drawn: whole to %.0f m, then every 2^b-th tree (b = %.1f log2(d / %.0f)) -- "
                                "%.0f of %d crowns from the densest view (%.0f, %.0f; the middle %.0f)\n", double(thinR_), double(kThinP),
                                double(thinR_), worst, int(n), eyes[size_t(worstEye)].first, eyes[size_t(worstEye)].second,
                                totalAt(thinR_, mx, mz));
                    // (what farther would cost: the densest view's trees with the whole-tree radius x1.5 and x2 --
                    //  the far structure is ~300 B of VRAM a tree, its scratch counted)
                    const double w15 = total(thinR_ * 1.5f), w2 = total(thinR_ * 2.0f);
                    std::printf("  trees    farther: whole to %.0f m = %.0f trees (share %.2f), to %.0f m = %.0f trees (share %.2f)\n",
                                double(thinR_) * 1.5, w15, w15 / double(kSlots), double(thinR_) * 2.0, w2, w2 / double(kSlots));
                }
            }
        }
        if (const char *e = std::getenv("V2_TREE_RADIUS")) radius_ = float(std::atof(e));
        // ...IN SLABS when as many of the densest region's blocks fit as there can be regions in the disc (their
        // middles within it: under pi (r/R + 0.71)^2) -- else each region's own length, as before
        const double most = 3.14159265 * std::pow(double(radius_) / kRegionM + 0.71, 2.0);
        lay_[kTreeL].slab = thinR_ <= 0.0f && densest > 0.0 && double(kSlots) / densest >= most ? int(densest) : 0;   // (thinned: blocks of every length)
        std::printf("  trees    drawn to %.0f m (densest region %.0f crowns a hectare, %d slots%s)\n", double(radius_),
                    perM2 * 1e4, kSlots, lay_[kTreeL].slab ? ", one slab a region" : "");
    }
    // THE BAND: the shrubs' slots (if any) first, then the trees'
    Layer &T = lay_[kTreeL];
    T.base = kFrontSlots + (lay_[kFlowerL].on ? kFlowerSlots : 0) + (lay_[kShrubL].on ? shrubSlots() : 0);
    pieceFree_.assign(1, {0, kPieceSlots});   // the sway kits' pool: the band's first slots
    T.slots = kSlots;
    T.radius = radius_;
    T.free.assign(1, {T.base, kSlots});
    limbo_.clear();
    T.on = true;
    slots_.assign(size_t(T.base + kSlots), World::TreeSlot{});
    trunks_.assign(slots_.size(), Trunk{});
    std::printf("  trees    %s: %d lidar crowns in %zu regions of %.0f m\n", path.c_str(), n, T.regions.size(),
                double(kRegionM));
    ok = true;
    return true;
}

// -- TREEMAP (tools/treemap_species.py, USFS TreeMap 2023 -- 2026-11-12) ----------------------------------------------
bool TreeStream::loadTreeMap(const std::string &path) {
    tmGrid_.clear(), tmFirst_.clear(), tmTrees_.clear();
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8] = {};
    int32_t wh[2] = {}, cnt[2] = {};
    float g[3] = {};
    bool good = std::fread(magic, 8, 1, f) == 1 && std::memcmp(magic, "VBTMAP1", 7) == 0 && std::fread(wh, 4, 2, f) == 2 &&
                std::fread(g, 4, 3, f) == 3 && std::fread(cnt, 4, 2, f) == 2 && wh[0] > 0 && wh[1] > 0 && cnt[0] >= 0 &&
                cnt[0] < 65535 && cnt[1] >= 0;
    if (good) {
        tmGrid_.resize(size_t(wh[0]) * size_t(wh[1]));
        tmFirst_.resize(size_t(cnt[0]) + 1);
        tmTrees_.resize(size_t(cnt[1]));
        good = std::fread(tmGrid_.data(), 2, tmGrid_.size(), f) == tmGrid_.size() &&
               std::fread(tmFirst_.data(), 4, tmFirst_.size(), f) == tmFirst_.size() &&
               (tmTrees_.empty() || std::fread(tmTrees_.data(), sizeof(TmTree), tmTrees_.size(), f) == tmTrees_.size());
        static_assert(sizeof(TmTree) == 8, "VBTMAP1 tree record is 8 bytes");
    }
    std::fclose(f);
    if (good)   // (every index in range, or none of it is trusted)
        for (size_t k = 1; k < tmFirst_.size() && good; ++k) good = tmFirst_[k - 1] <= tmFirst_[k] && tmFirst_[k] <= tmTrees_.size();
    if (!good) {
        tmGrid_.clear(), tmFirst_.clear(), tmTrees_.clear();
        std::printf("  trees    %s: not a VBTMAP1 -- LANDFIRE's species only\n", path.c_str());
        return false;
    }
    tmW_ = wh[0], tmH_ = wh[1], tmX0_ = g[0], tmZ0_ = g[1], tmCell_ = g[2];
    // THE KINDS THIS MAP BUILDS: generatePines' own filters (pinegen.h), so a pick never names a model that is not there
    using namespace pinegen;
    const bool yos = place().name == "yosemite";
    tmKindOnMap_ = 0;
    // (pgSlotOnMap: the one rule generatePines grows by -- the North Cascades' kinds since 2026-11-27)
    for (size_t i = 0; i < kPgSlots.size(); ++i) {
        const int k = kPgSlots[i].kind;
        if (!pgSlotOnMap(i, rockies_ || east_, sequoias_, yos, coast_, city_, east_, pnw_)) continue;
        if (k >= 0 && k < 64) tmKindOnMap_ |= uint64_t(1) << k;
    }
    return true;
}

int TreeStream::tmPlotAt(float x, float z) const {
    if (tmGrid_.empty()) return 0;
    const int i = int(std::floor((x - tmX0_) / tmCell_)), j = int(std::floor((z - tmZ0_) / tmCell_));
    if (i < 0 || j < 0 || i >= tmW_ || j >= tmH_) return 0;
    return tmGrid_[size_t(j) * size_t(tmW_) + size_t(i)];
}

// FIA's species codes (REF_SPECIES) -> pinegen's kinds, each with the stand-ins a map without it draws (the first kind
// this map builds wins). The forms follow the LANDFIRE notes in speciesAt: one genus, one shape where pinegen has no
// model of its own (grand / noble / Pacific silver fir -> the firs; western redcedar and the cypresses -> incense
// cedar; western hemlock -> mountain hemlock; spruces -> Engelmann). NOT DRAWN (-1): western larch (a deciduous
// conifer -- pinegen has none), and the shrub-trees the lidar calls shrubs anyway (mountain-mahogany, mesquite).
int TreeStream::tmapSpecies(int spcd) const {
    using namespace pinegen;
    auto first = [&](std::initializer_list<int> ks) -> int {
        for (int k : ks)
            if (k >= 0 && k < 64 && (tmKindOnMap_ >> k & 1u)) return k;
        return -1;
    };
    // THE NORTH CASCADES' OWN (2026-11-27, pnw_): each FIA species its own model, no stand-in where one is grown --
    // Pacific silver fir and noble fir the silver fir (noble the nearest shape), grand fir too (the low east slope's: a
    // true fir of the same sprays); western redcedar its own, Alaska yellow-cedar on it (the same drooping sprays); the two
    // hemlocks each their own; the larches; red alder; Sitka spruce the Engelmann's (one valley's, 0.5% of the map)
    if (pnw_) switch (spcd) {
        case 11: case 22: case 17: return first({kPgSilverFir, kPgSubFir});          // Pacific silver, noble, grand fir
        case 242: case 42: return first({kPgWRedcedar, kPgWHemlock});                 // western redcedar, Alaska yellow-cedar
        case 263: return first({kPgWHemlock, kPgHemlock});                           // western hemlock
        case 264: return first({kPgHemlock, kPgWHemlock});                           // mountain hemlock
        case 73: return first({kPgWLarch});                                          // western larch
        case 72: return first({kPgSubLarch, kPgWLarch});                             // subalpine larch
        case 351: return first({kPgRedAlder});                                       // red alder
        case 352: return first({kPgRedAlder});                                       // (white alder: not here -- the red's)
        case 201: case 202: return first({kPgDouglasFirW, kPgDougFir});              // Douglas-fir (tmapPick: the east slope's interior)
        case 96: case 113: case 102: case 142: return -1;                            // blue spruce, limber, bristlecones: not here
        // (California's, which TreeMap's imputed plots now and then carry this far north -- first run 2026-11-27: 36k red
        //  fir, 3.6k Jeffrey, 3k sugar pine on dia100): the North Cascades' nearest of each
        case 20: case 21: return first({kPgSilverFir, kPgSubFir});                   // California / Shasta red fir
        case 116: return first({kPgPonderosa});                                      // Jeffrey pine
        case 117: return first({kPgWhitePine});                                      // sugar pine
        case 15: return first({kPgSilverFir, kPgSubFir});                            // white fir
        case 81: return first({kPgWRedcedar});                                       // incense cedar
        default: break;
    }
    switch (spcd) {
        case 15: return first({kPgWhiteFir, kPgRedFir, kPgSubFir});                  // white fir
        case 17: return first({kPgWhiteFir, kPgRedFir, kPgSubFir});                  // grand fir
        case 11: case 22: return first({kPgRedFir, kPgWhiteFir, kPgSubFir});         // Pacific silver fir, noble fir
        case 20: case 21: return first({kPgRedFir, kPgWhiteFir, kPgSubFir});         // California / Shasta red fir
        case 18: case 19: case 16: return first({kPgSubFir, kPgRedFir});             // corkbark / subalpine fir, Fraser fir
        // THE GREAT SMOKY MOUNTAINS' (2026-11-13): their own kinds (pinegen east), the rest of the cove and oak forests' on
        // the nearest shape -- basswood and the magnolias as buckeye / tulip poplar, the ashes as hickory (compound leaves),
        // black cherry, silverbell, sweetgum, sycamore as the maples' kind; the pines (table mountain, pitch, Virginia,
        // shortleaf) as lodgepole; eastern white pine as western white pine
        case 261: return first({kPgEHemlock, kPgHemlock});                           // eastern hemlock
        case 531: return first({kPgBeech});                                          // American beech
        case 330: case 331: case 332: return first({kPgBuckeye});                    // the buckeyes
        case 371: case 372: case 370: return first({kPgYellowBirch, kPgBirch});      // yellow, sweet birch
        case 951: case 952: case 953: return first({kPgBuckeye, kPgHardwood});       // basswood
        case 651: case 652: case 653: case 654: case 655: return first({kPgTulip, kPgHardwood});   // the magnolias
        case 541: case 543: case 544: return first({kPgHickory, kPgHardwood});       // the ashes
        case 762: case 580: case 611: case 731: case 315: case 317: case 391: case 701: case 491: case 901: case 602:
            return first({kPgHardwood});                                             // cherry, silverbell, sweetgum, sycamore...
        case 806: return first({kPgBlackOak});                                       // scarlet oak
        case 812: return first({kPgRedOak});                                         // southern red oak
        case 835: return first({kPgWhiteOak});                                       // post oak
        case 129: return first({kPgWhitePine});                                      // eastern white pine
        case 97: return first({kPgEngSpruce, kPgRedFir});                            // red spruce
        case 123: case 126: case 132: case 110: case 131: return first({kPgLodgepole, kPgJeffrey});   // the eastern hard pines
        case 41: case 42: case 81: case 242: case 51: case 52: case 54: case 55: case 56:   // the cedars and cypresses
            return first({kPgIncenseCedar, kPgHemlock, kPgRedFir});
        case 63: case 65: case 66: case 69: case 59: case 62:                        // the junipers (alligator, Utah, RM, oneseed)
            return first({kPgJuniper});
        case 64: return -1;   // western juniper = the Sierra juniper, which the map no longer draws (user 2026-10-25: "remove
                              // all of the sierra juniper trees ... they look bad") -- NOT the Great Basin's Utah juniper model
        case 93: case 94: case 95: case 98: return first({kPgEngSpruce, kPgRedFir}); // Engelmann, white, black, Sitka spruce
        case 96: return first({kPgBlueSpruce, kPgEngSpruce});                        // blue spruce
        case 101: case 104: return first({kPgWhitebark, kPgLimber});                 // whitebark, foxtail pine
        case 102: case 142: case 113: return first({kPgLimber, kPgWhitebark});       // bristlecones, limber pine
        case 106: case 133: case 134: case 140: case 143: return first({kPgPinyon}); // the pinyons
        case 108: case 103: return first({kPgLodgepole});                            // lodgepole, knobcone
        case 116: return first({kPgJeffrey, kPgPonderosa});                          // Jeffrey pine
        case 117: return first({kPgSugarPine, kPgWhitePine});                        // sugar pine
        case 119: return first({kPgWhitePine, kPgSugarPine});                        // western white pine
        case 122: return first({kPgPonderosa, kPgJeffrey});                          // ponderosa
        // YOSEMITE'S FOOTHILLS AND VALLEY UNDERSTOREY (2026-11-17): their own models on the Yosemite map; elsewhere the
        // gray pine stays the ponderosa's model as before, and the rest draw nothing (no stand-ins)
        case 127: return first({kPgGrayPine, kPgPonderosa, kPgJeffrey});             // gray pine
        case 807: return first({kPgBlueOak});                                        // blue oak
        case 839: return first({kPgInteriorLiveOak});                                // interior live oak
        case 333: return first({kPgCalBuckeye});                                     // California buckeye
        case 312: return first({kPgBigleafMaple});                                   // bigleaf maple
        case 492: return first({kPgPacDogwood});                                     // Pacific dogwood
        case 201: case 202:   // Douglas-fir: the Pacific slope's on a western map, the Rockies' (var. glauca) on theirs
            return rockies_ ? first({kPgDougFir, kPgDouglasFirW}) : first({kPgDouglasFirW, kPgDougFir});
        case 211: return first({kPgCoastRedwood});
        case 212: return first({kPgSequoia, kPgWhiteFir, kPgRedFir});                // giant sequoia (only where a grove)
        case 263: case 264: return first({kPgHemlock});                              // western / mountain hemlock
        case 746: case 743: return first({kPgQAspen});                               // quaking / bigtooth aspen
        case 747: case 741: case 742: case 745: return first({kPgCottonwood, kPgQAspen});   // the cottonwoods
        case 351: case 352: return first({kPgWhiteAlder});                          // red / white alder
        case 361: return first({kPgMadrone});
        case 631: return first({kPgTanoak});
        case 981: return first({kPgBayLaurel});
        case 801: return first({kPgCoastLiveOak, kPgCanyonOak});
        case 805: return first({kPgCanyonOak, kPgCoastLiveOak});
        case 818: return first({kPgCalBlackOak});
        case 375: return first({kPgBirch});
        case 802: return first({kPgWhiteOak});
        case 832: return first({kPgBurOak});
        case 833: return first({kPgRedOak});
        case 837: return first({kPgBlackOak});
        case 830: return first({kPgPinOak});
        case 400: case 401: case 402: case 403: case 404: case 405: case 407: case 409: return first({kPgHickory});
        case 621: return first({kPgTulip});
        case 316: case 318: case 693: case 711: return first({kPgHardwood});         // red / sugar maple, blackgum, sourwood
        case 972: return first({kPgAmElm});
        case 552: return first({kPgHoneyLocust});
        default: return -1;
    }
}

int TreeStream::tmapPick(float x, float z, uint32_t hash, float hM) const {
    const int p = tmPlotAt(x, z);
    if (p <= 0 || size_t(p) >= tmFirst_.size()) return -1;
    const uint32_t a = tmFirst_[size_t(p) - 1], b = tmFirst_[size_t(p)];
    if (a >= b) return -1;
    // a tree of the plot about the crown's height: TPA x a Gaussian in height (sigma 20% of it, at least 2.5 m) -- the
    // lidar sees the overstory, the plot's saplings stand for many trees per acre but never top out at 30 m
    const float s = std::max(2.5f, 0.2f * std::max(hM, 1.0f));
    auto weight = [&](uint32_t t, int *kind) -> double {   // (two passes over the plot: no cap on its tree count)
        *kind = tmapSpecies(tmTrees_[t].spcd);
        if (*kind < 0) return 0.0;
        const float d = (float(tmTrees_[t].hdm) * 0.1f - hM) / s;
        const double w = double(tmTrees_[t].w) * std::exp(-0.5 * double(d * d));
        return w > 1e-6 ? w : 0.0;
    };
    double total = 0.0;
    int k = -1, last = -1;
    for (uint32_t t = a; t < b; ++t) total += weight(t, &k);
    if (total <= 0.0) return -1;
    double u = double((hash >> 8) & 0xFFFFFFu) / double(0x1000000u) * total;
    // (the North Cascades' Douglas-fir: the coast's west of the crest, the interior's on the dry east slope -- pnwEastAt)
    auto side = [&](int kk) { return pnw_ && kk == pinegen::kPgDouglasFirW && pnwEastAt(x, z) ? int(pinegen::kPgDougFir) : kk; };
    for (uint32_t t = a; t < b; ++t) {
        const double w = weight(t, &k);
        if (w <= 0.0) continue;
        last = k;
        if (u < w) return side(k);
        u -= w;
    }
    return side(last);
}

bool TreeStream::loadSpecies(const std::string &path) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8] = {};
    int32_t wh[2] = {};
    float g[3] = {};
    bool good = std::fread(magic, 8, 1, f) == 1 && std::memcmp(magic, "VBEVT1", 6) == 0 && std::fread(wh, 4, 2, f) == 2 &&
                std::fread(g, 4, 3, f) == 3 && wh[0] > 0 && wh[1] > 0;
    if (good) {
        evt_.resize(size_t(wh[0]) * size_t(wh[1]));
        good = std::fread(evt_.data(), 2, evt_.size(), f) == evt_.size();
    }
    std::fclose(f);
    if (!good) { evt_.clear(); return false; }
    evtW_ = wh[0], evtH_ = wh[1], evtX0_ = g[0], evtZ0_ = g[1], evtCell_ = g[2];
    // THE SIERRA when its own types are on the map (chaparral, red fir, Sierra lodgepole, mixed conifer)
    bool spruceFir = false;
    for (int16_t c : evt_) sequoias_ |= c == 9990;   // (a giant sequoia grove: tools/burn_groves.py)
    for (int16_t c : evt_) coast_ |= c == 7015 || c == 7113 || c == 7014 || c == 7128;   // (BIG SUR'S, 2026-11-04)
    city_ = place().city;   // (NEW YORK'S, 2026-11-04 -- place.h city)
    // THE GREAT SMOKY MOUNTAINS' (user 2026-11-13: "build the new tree models for the smokies"): tulip poplar, the oaks,
    // hickory, the maples, beech, buckeye, yellow birch, eastern hemlock -- and the Rockies' spruce/fir drawn as red spruce
    // and Fraser fir on the peaks. A city place's street trees would replace them, so the place's city flag (kept for the
    // developed ground: Gatlinburg, Cherokee) does NOT make this a city's trees
    east_ = place().name == "smokies";
    yos_ = place().name == "yosemite";   // (its foothill + Valley kinds' LANDFIRE picks -- speciesAt, 2026-11-17)
    if (east_) city_ = false, coast_ = false, sierra_ = false;
    if (east_) std::printf("  trees    the Great Smoky Mountains' species (tulip poplar, oaks, hickory, maples, beech, buckeye, yellow birch, eastern hemlock, red spruce, Fraser fir)\n");
    if (city_) coast_ = false, sierra_ = false;
    if (city_) std::printf("  trees    a city's (London plane, honey locust, pin oak, American elm)\n");
    if (coast_) std::printf("  trees    the Central Coast's species (coast redwood, coast live oak, bay laurel, coyote brush)\n");
    if (const char *e = std::getenv("V2_SEQUOIAS")) sequoias_ = std::atoi(e) != 0;   // (a test's: the asset editor's deck anywhere)
    for (int16_t c : evt_) {
        if (c == 7098 || c == 7032 || c == 7058 || c == 7028) { sierra_ = true; break; }
        spruceFir |= c == 7055 || c == 7056;
    }
    // ...THE ROCKIES when theirs are and the Sierra's are not (the Elk Mountains, 2026-10-24)
    rockies_ = spruceFir && !sierra_;
    // ...AND THE NORTH CASCADES when LANDFIRE's North Pacific forests are (2026-11-27: dia100 is 26% mesic western
    // hemlock-silver fir 7042, 10% dry-mesic silver fir-hemlock-Douglas-fir 7174, 2% redcedar-hemlock 7178 -- it was
    // drawn as the Rockies: limber pine and blue spruce, California red fir for its silver fir, incense cedar for its
    // redcedar). V2_NO_PNW=1 turns it off (the A/B)
    pnw_ = false;
    if (!sierra_ && !coast_ && !city_ && !east_ && !std::getenv("V2_NO_PNW"))
        for (int16_t c : evt_)
            if (c == 7042 || c == 7174 || c == 7178) { pnw_ = true; break; }
    if (pnw_) {
        rockies_ = true;   // (the east slope's spruce, fir and interior Douglas-fir are the Rockies' models)
        std::printf("  trees    the North Cascades' species (western redcedar, western hemlock, Pacific silver fir, mountain hemlock, "
                    "Douglas-fir, subalpine fir, Engelmann spruce, western and subalpine larch, red alder, bigleaf maple)\n");
    } else if (rockies_) {
        std::printf("  trees    the Rockies' species (Engelmann spruce, subalpine fir, Douglas-fir, limber pine, blue spruce)\n");
    }
    return true;
}

// THE DRY EAST SLOPE'S CELLS (2026-11-27): LANDFIRE's Rocky Mountain and East Cascades types on a pnw map -- the
// interior Douglas-fir (var. glauca, the Rockies' model) grows there, the coast's (var. menziesii) west of the crest
bool TreeStream::pnwEastAt(float x, float z) const {
    if (evt_.empty()) return false;
    const int i = int(std::floor((x - evtX0_) / evtCell_)), j = int(std::floor((z - evtZ0_) / evtCell_));
    if (i < 0 || j < 0 || i >= evtW_ || j >= evtH_) return false;
    switch (evt_[size_t(j) * size_t(evtW_) + size_t(i)]) {
        case 7045: case 7055: case 7056: case 7046: case 7018: case 7050: case 7053: case 7010: case 7165: case 7139:
        case 7126: case 7125: case 7106: case 9022: case 7011:
            return true;
        default: return false;
    }
}

// LANDFIRE EVT codes (LF2024): 7011 Rocky Mountain aspen forest; 7061 aspen-mixed
// conifer (half and half, by the tree's own hash); 9019 / 9022 riparian woodland
// and 7107 Gambel oak shrubland -- broadleaf, drawn as aspen. Everything else that
// carries a lidar crown is conifer: spruce-fir, lodgepole, mixed conifer, ponderosa.
// THE DESERT'S PLANT FOR A LIDAR CROWN (v1.5's desertLidarPlant, its rule kept): a SLENDER crown (its radius under a
// fifth of its height) is a column cactus -- saguaro mostly, organ pipe, ocotillo, now and then a dead saguaro's ribs;
// a broad one a desert tree (palo verde, mesquite, ironwood) or, a third of the time, still a saguaro, the bajada's
// landmark. desertgen's species, + kDesertSp.
uint8_t TreeStream::desertTreeSpecies(float h, float r, uint32_t hash) {
    using namespace desertgen;
    const float u = float(hash >> 8) * (1.0f / 16777216.0f);
    int s;
    if (r < 0.2f * h)
        s = u < 0.66f ? kDgSaguaro : u < 0.82f ? kDgOrganPipe : u < 0.94f ? kDgOcotillo : kDgSaguaroRibs;
    else if (h < 2.6f)
        s = u < 0.55f ? kDgChainCholla : kDgPaloVerde;
    else
        s = u < 0.32f ? kDgSaguaro : u < 0.56f ? kDgPaloVerde : u < 0.78f ? kDgMesquite : u < 0.92f ? kDgIronwood : kDgOcotillo;
    return uint8_t(kDesertSp + s);
}

// ...AND FOR A LIDAR SHRUB: the bajada's mix (Organ Pipe's own lists), creosote and bursage most, the small cacti
// through them -- the shrub then takes the model of that species nearest its size
// ...NO GALLETA (user 2026-10-25: "remove wheat from the desert"): its straw-coloured tussocks read as wheat
uint8_t TreeStream::desertShrubSpecies(uint32_t hash) {
    using namespace desertgen;
    struct Wt { int s, w; };
    static const Wt kMix[] = {{kDgCreosote, 26}, {kDgBursage, 22}, {kDgBrittlebush, 12}, {kDgJojoba, 6},
                              {kDgTeddyCholla, 9}, {kDgChainCholla, 4}, {kDgPricklyPear, 7}, {kDgBarrel, 4}, {kDgSaguaro, 2}};
    int total = 0;
    for (const Wt &w : kMix) total += w.w;
    int u = int((hash >> 8) % uint32_t(total));
    for (const Wt &w : kMix) {
        if (u < w.w) return uint8_t(kDesertSp + w.s);
        u -= w.w;
    }
    return uint8_t(kDesertSp + kDgCreosote);
}

// THE OASIS'S PLANT FOR A LIDAR CROWN (Kualoa's own crowns, tools/tahoe_oasis.py): by the crown's shape, as the
// desert's are -- a SLENDER one (radius under 0.28 of its height) a coconut mostly, now and then a royal palm or an
// ironwood; a short middling one hala, hau, loulu or kukui; a BROAD one monkeypod, hau or kukui; a tall middling one
// half coconut, the rest ironwood, kukui and monkeypod. The palms first: it is the oasis's look.
uint8_t TreeStream::oasisTreeSpecies(float h, float r, uint32_t hash) {
    enum { kCoco = 0, kLoulu, kRoyal, kHala, kKukui, kHau, kMonkey, kIron, kOhia };
    const float u = float(hash >> 8) * (1.0f / 16777216.0f);
    int s;
    if (r < 0.28f * h && h >= 6.0f)
        s = u < 0.78f ? kCoco : u < 0.88f && h >= 12.0f ? kRoyal : kIron;
    else if (h < 9.0f && r < 0.5f * h)
        s = u < 0.35f ? kHala : u < 0.6f ? kCoco : u < 0.75f ? kHau : u < 0.88f ? kLoulu : kKukui;
    else if (r >= 0.5f * h)
        s = u < 0.4f ? kMonkey : u < 0.7f ? kHau : u < 0.85f ? kKukui : kCoco;
    else
        s = u < 0.5f ? kCoco : u < 0.68f ? kIron : u < 0.84f ? kKukui : kMonkey;
    return uint8_t(kOasisSp + s);
}

// ...AND FOR A SHRUB: the understorey's young hala, hau thicket, sprouted coconuts, loulu and 'ohi'a -- each a species
// with models small enough for the shrub layer (loadModels' oasis items)
uint8_t TreeStream::oasisShrubSpecies(float h, uint32_t hash) {
    (void)h;
    const uint32_t u = (hash >> 8) % 100u;
    return uint8_t(kOasisSp + (u < 30u ? 3 : u < 58u ? 5 : u < 82u ? 0 : u < 92u ? 1 : 8));
}

const char *TreeStream::desertName(int species) {
    if (species >= kOasisSp) {
        static const char *kOasis[] = {"coconut palm", "loulu", "royal palm", "hala", "kukui", "hau", "monkeypod",
                                       "ironwood", "'ohi'a"};
        const int s = species - kOasisSp;
        return s < int(sizeof(kOasis) / sizeof(kOasis[0])) ? kOasis[s] : "oasis plant";
    }
    static const char *kNames[] = {"saguaro", "saguaro ribs", "organ pipe", "teddy-bear cholla", "chain-fruit cholla",
                                   "prickly pear", "barrel cactus", "ocotillo", "creosote", "bursage", "brittlebush", "jojoba",
                                   "galleta", "palo verde", "ironwood", "mesquite"};
    const int s = species - kDesertSp;
    return s >= 0 && s < int(sizeof(kNames) / sizeof(kNames[0])) ? kNames[s] : "desert plant";
}

uint8_t TreeStream::groupAt(float x, float z, uint32_t hash) const {
    if (evt_.empty()) return kConifer;
    if (desertAt(x, z) || oasisAt(x, z)) return kDesertTree;   // (the makeshift desert -- see ClipGround::isDesertEvt; the
                                                               //  tropics' palms wherever kOasisEvt is -- oasisTreeSpecies)
    const int i = int(std::floor((x - evtX0_) / evtCell_)), j = int(std::floor((z - evtZ0_) / evtCell_));
    if (i < 0 || j < 0 || i >= evtW_ || j >= evtH_) return kConifer;
    const int c = naturalCode(evt_[size_t(j) * size_t(evtW_) + size_t(i)], x, z);   // (a town's cell: the woods round it)
    // (THE NORTH CASCADES' streamside woods are pinegen's own -- red alder, black cottonwood, redcedar, spruce: speciesAt;
    //  only a real aspen stand, 7011, is the aspens', 2026-11-27)
    if (pnw_) return c == 7011 ? kAspen : kConifer;
    // (on a Rockies map the streamside woods are half BLUE SPRUCE, half the broadleaves -- narrowleaf cottonwood,
    //  drawn as aspen like the rest)
    if (rockies_ && (c == 9019 || c == 9022)) return (hash >> 31) ? kAspen : kConifer;
    if (c == 7011 || c == 9019 || c == 9022 || c == 7107) return kAspen;
    // (9003, the Great Basin riparian woodland: its cottonwoods are pinegen's own now -- speciesAt; drew aspen)
    if (c == 7061) return (hash >> 31) ? kAspen : kConifer;
    return kConifer;
}

// EVERY MODEL'S VOXELS, GROWN -- any thread (see TreeStream::ModelGen): what loadModels used to grow between its
// world.addFlyerModel calls, in the same order with the same seeds, so the models are byte for byte what they were
TreeStream::ModelGen TreeStream::generateModels() const {
    const auto t0 = std::chrono::steady_clock::now();
    ModelGen g;
    g.pines = generatePines(0x9A1E5EEDu, rockies_ || east_, sequoias_, false, place().name == "yosemite", coast_, city_, east_, pnw_);   // (the Smokies' own + the Rockies' spruce/fir on the Smokies, 2026-11-13; the North Cascades' own, 2026-11-27)
    // (Big Sur's on a coast map, New York's on a city)   // (Yosemite's own trees on its map)   // (the Rockies' trees only on a Rockies map, the giant sequoias where there is a grove -- loadSpecies)
    // ...AND EACH PINE SNOW-DRESSED (see snowModel_), meshed beside the bare ones
    // -- every stage of it (kSnowStages: the snow growing in, column by column -- snowDress)
    if (!(std::getenv("V2_TREE_SNOW") && std::atoi(std::getenv("V2_TREE_SNOW")) == 0))
        for (int i = 0; i < pinegen::kPgLiveCount && i < int(g.pines.size()); ++i)
        {
            if (g.pines[size_t(i)].sx <= 0) {   // (a slot this map does not grow: empty copies keep the indices)
                g.snowy.push_back(VoxModel{}), g.peak.push_back(VoxModel{});
                continue;
            }
            g.snowy.push_back(snowDress(g.pines[size_t(i)], 0x5A0B0000u + uint32_t(i), 3));
            g.peak.push_back(noPeakSnow ? VoxModel{} : pgSnowDressed(g.pines[size_t(i)], 0x5A0B0000u + uint32_t(i)));   // (the peaks' own)
        }
    if ((desertTrees_ > 0 || desertShrubs_ > 0) && !std::getenv("V2_NO_DESERT")) {   // v1.5's Sonoran plants, where the map has a desert
        g.desertTrees = desertgen::generateDesertTrees(0xDE5E7u);
        g.desertCacti = desertgen::generateDesertCacti(0xDE5E7u);
        g.desertShrubs = desertgen::generateDesertShrubs(0xDE5E7u);
        std::printf("  desert   v1.5's Sonoran plants (%zu trees, %zu cacti, %zu shrubs) for %d lidar crowns and %d shrubs\n",
                    g.desertTrees.size(), g.desertCacti.size(), g.desertShrubs.size(), desertTrees_, desertShrubs_);
    }
    // THE OASIS'S (v1.7's Kualoa, 2026-10-25): every live palm slot and every broadleaf slot, where the map has one
    if ((oasisTrees_ > 0 || oasisShrubs_ > 0) && !std::getenv("V2_NO_DESERT")) {
        g.oasisPalms.resize(size_t(palmgen::kLive)), g.oasisBroad.resize(size_t(islandgen::kCount));
        std::atomic<int> next{0};
        const int n = palmgen::kLive + islandgen::kCount;
        std::vector<std::thread> ts;
        for (int t = 0; t < std::max(1, std::min(8, int(std::thread::hardware_concurrency()))); ++t)
            ts.emplace_back([&] {
                for (int i; (i = next.fetch_add(1)) < n;) {
                    if (i < palmgen::kLive) g.oasisPalms[size_t(i)] = palmgen::grow(0x0A515u, i);
                    else g.oasisBroad[size_t(i - palmgen::kLive)] = islandgen::grow(0x0A515u, i - palmgen::kLive);
                }
            });
        for (auto &t : ts) t.join();
        std::printf("  oasis    Kualoa's plants (%zu palms, %zu broadleaves) for %d lidar crowns and %d shrubs\n",
                    g.oasisPalms.size(), g.oasisBroad.size(), oasisTrees_, oasisShrubs_);
    }
    if (aspens_ > 0)
        for (int i = 0; i < birchgen::kCount; ++i)
            if (birchgen::kSlots[size_t(i)].kind == birchgen::kAspen) {
                g.aspens.push_back(birchgen::growBirch(0xA5BE17u, i));
                g.aspenSlot.push_back(i);
            }
    {   // ...AND EACH ONE'S GROWTH STAGES, every core (see growStages)
        std::vector<const VoxModel *> src;
        for (const VoxModel &m : g.pines) src.push_back(&m);
        for (const VoxModel &m : g.aspens) src.push_back(&m);
        std::vector<std::vector<VoxModel>> out(src.size());
        std::atomic<size_t> next{0};
        std::vector<std::thread> ts;
        const unsigned nt = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
        for (unsigned t = 0; t < nt; ++t)
            ts.emplace_back([&] {
                for (size_t i; (i = next.fetch_add(1)) < src.size();) out[i] = growStages(*src[i]);
            });
        for (auto &t : ts) t.join();
        for (size_t i = 0; i < out.size(); ++i)
            (i < g.pines.size() ? g.pineGrow : g.aspenGrow).push_back(std::move(out[i]));
    }
    if (lay_[kShrubL].on) {
        g.coShrubs = generateColoradoShrubs(0xC0105EEDu);
        if (sierra_) g.sgShrubs = generateSierraShrubs(0x5EE0A5u);
    }
    // (the map's OWN lidar stones when it ships them -- <name>.vbbshapes, loadRocks; else the grown library)
    if (lay_[kRockL].on)
        for (stonegen::Boulder &b : gTsRockShapes.empty() ? stonegen::generateBoulderLibrary(0xB01D5EEDu)
                                                        : stonegen::boulderLibraryFromLidar(gTsRockShapes, 0xB01D5EEDu)) {
            GenBoulder gb;
            gb.model = std::move(b.model);
            // RED-BED STONES ON A RED-BED MAP (user 2026-10-29, the Maroon Bells: "what about the rocks" -- grey granite
            // boulders under the Maroon Formation's cliffs): the granite's stone entries take the cliffs' mauve-maroon
            // (TraceGround's red beds, a shade lighter), light to dark as they were; lichen, moss and soil keep theirs
            // (...AND BRYCE'S, user 2026-11-20 with a photograph of the amphitheater: the Claron's orange, a cream stone now
            //  and then -- TraceGround's hoodoos)
            if (place().rock == 4) {
                static const uint8_t kOrange[][4] = {{1, 214, 120, 72}, {2, 192, 100, 58}, {3, 168, 84, 48}, {4, 222, 140, 92},
                                                     {5, 198, 112, 66}, {6, 160, 80, 46}, {12, 226, 196, 160}, {19, 230, 170, 120},
                                                     {20, 216, 150, 104}};
                for (const auto &c : kOrange)
                    if (size_t(c[0] - 1) < gb.model.pal.size()) gb.model.pal[size_t(c[0] - 1)] = {c[1], c[2], c[3], 255};
            }
            if (place().rock == 1) {
                static const uint8_t kRed[][4] = {{1, 150, 112, 104}, {2, 128, 92, 86},  {3, 104, 72, 68},  {4, 158, 124, 116},
                                                  {5, 126, 96, 90},   {6, 94, 70, 66},   {12, 150, 90, 72}, {19, 164, 130, 120},
                                                  {20, 156, 120, 110}};
                for (const auto &c : kRed)
                    if (size_t(c[0] - 1) < gb.model.pal.size()) gb.model.pal[size_t(c[0] - 1)] = {c[1], c[2], c[3], 255};
            }
            gb.len = b.len, gb.wid = b.wid, gb.high = b.high, gb.ground = b.ground, gb.alongY = b.alongY;
            g.boulders.push_back(std::move(gb));
        }
    // THE DESERT'S OWN STONES (user 2026-10-25: "the desert seems to be missing rocks? add rocks to the desert. but the
    // rocks are different then the pine forest ... we already did this once in v1.5"): v1.5's desertstone.h -- the Ajo
    // Range's volcanic rock, rhyolite, andesite and tuff, as jointed angular blocks, talus, tuff ledges with tafoni,
    // columns and pavement plates, under desert varnish, a rubified underside and a caliche rind -- every one of its 26
    // slots, two seeds, measured as the granite library is (its ground line, then up to its shoulders; what stands over
    // it). A lidar boulder where desertAt picks the nearest of THESE by size (fill), the forest's the granite.
    // (a stone's ground line, then up to its shoulders; its length, width and height over it -- measured as the
    //  granite library's are)
    auto measure = [](GenBoulder &B, int sink) {
        const VoxModel &m = B.model;
        if (m.sx <= 0) return;
        B.ground = std::min(sink, m.sz - 1);
        std::vector<int> row(size_t(m.sz), 0);
        int widest = 1, top = B.ground;
        for (int z = B.ground; z < m.sz; ++z) {
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x) row[size_t(z)] += m.at(x, y, z) ? 1 : 0;
            widest = std::max(widest, row[size_t(z)]);
            if (row[size_t(z)] > 0) top = z;
        }
        const int cap = B.ground + int(0.4f * float(top - B.ground));
        while (B.ground < cap && float(row[size_t(B.ground)]) < 0.6f * float(widest)) ++B.ground;
        int x0 = m.sx, x1 = -1, y0 = m.sy, y1 = -1, z1 = -1;
        for (int z = B.ground; z < m.sz; ++z)
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x)
                    if (m.at(x, y, z)) {
                        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
                        z1 = std::max(z1, z);
                    }
        const float ex = float(std::max(0, x1 - x0 + 1)) * 0.1f, ey = float(std::max(0, y1 - y0 + 1)) * 0.1f;
        B.alongY = ey > ex;
        B.len = std::max(ex, ey), B.wid = std::min(ex, ey);
        B.high = float(std::max(0, z1 - B.ground + 1)) * 0.1f;
    };
    if (lay_[kRockL].on && place().desert) {
        std::vector<GenBoulder> ds(size_t(stonegen::kSgSlots) * 2);
        for (int i = 0; i < int(ds.size()); ++i) {   // (one at a time: dsGenerateOne is on every core itself)
            const int k = i % stonegen::kSgSlots;
            GenBoulder &B = ds[size_t(i)];
            B.model = desertstone::dsGenerateOne(k, 0xD5E57u + uint32_t(i / stonegen::kSgSlots) * 0x9E37u);
            B.desert = true;
            measure(B, stonegen::sgSink(k));
        }
        for (GenBoulder &b : ds) g.boulders.push_back(std::move(b));
    }
    // ...AND THE OASIS'S LAVA ROCK (v1.7's Kualoa shore, world/basaltgen.h): its 18 slots, three seeds each, where the
    // map has an oasis -- a lidar boulder where oasisAt picks the nearest of THESE
    if (lay_[kRockL].on && place().desert && (oasisTrees_ > 0 || oasisShrubs_ > 0)) {
        for (int i = 0; i < basaltgen::kCount * 3; ++i) {
            GenBoulder B;
            B.model = basaltgen::grow(i % basaltgen::kCount, 0xBA5A17u + uint32_t(i / basaltgen::kCount) * 0x9E37u);
            B.basalt = true;
            measure(B, 1);   // (its z = 0 row is the ground: a voxel of it under, so no seam shows)
            g.boulders.push_back(std::move(B));
        }
    }
    if (lay_[kFlowerL].on) {
        if (!std::getenv("V2_NO_UNDERSTORY"))   // (the A/B)
            for (int i = 0; i < understorygen::kCount; ++i) g.under.push_back(understorygen::model(i));
        g.flowers = generateFlowers(0xF10E5u);
        VoxModel cm;
        for (int veg = 0; veg < kVegKinds; ++veg)   // (in order: a kind's slot is kCarrotFlower + veg)
            if (g.flowers.size() == size_t(kCarrotFlower + veg) && vegPlanted(veg, &cm)) g.flowers.push_back(std::move(cm));
    }
    if (lay_[kMushL].on) {
        g.mush.resize(size_t(plantgen::kShKinds));
        for (int sp = 0; sp < plantgen::kShKinds; ++sp) {
            std::vector<VoxModel> &mu = g.mush[size_t(sp)];
            if (sp == plantgen::kShFlyAgaric && std::getenv("V2_MUSHROOM_SCAN")) {
                for (int i = 0; i < 3; ++i) {
                    VoxModel vm;
                    std::string err;
                    if (voxLoad(mushDir_ + "/amanita_" + std::to_string(i) + ".vox", &vm, &err)) mu.push_back(std::move(vm));
                    else g.mushErr.push_back(err);
                }
            }
            if (mu.empty())
                for (int i = 0; i < plantgen::kShVariants[sp]; ++i)
                    mu.push_back(mushModel(sp, i));
        }
        if (!gHivePath.empty()) g.hiveOk = voxLoad(gHivePath, &g.hive, &g.hiveErr);
        if (!gSpiderPath.empty()) {
            g.spiderOk = voxLoadAll(gSpiderPath, &g.spider, &g.spiderErr) && g.spider.size() >= 2;
            g.webOn = true;
            g.web = webModel(&g.webSilk, &g.webHubU, &g.webHubV);
        }
    }
    g.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return g;
}

void TreeStream::loadModels(World &world) { loadModels(world, generateModels()); }

// THE MODELS GOING IN, A STEP AT A TIME (the boot's 3D loading screen, user 2026-10-14: "do the 3d finish"): what
// loadModels did in one go, in the same order -- every loop a cursor that stepModels resumes, so a frame can be drawn
// between any two models. loadModels(world, gen) is beginModels + stepModels with no budget: byte for byte the old.
struct TreeStream::Reg {
    ModelGen gen;
    std::vector<VoxModel> kitSrc;   // the trees' voxels, for their sway kits (buildKitsStep)
    std::vector<int> kitKind;
    int phase = 0;
    size_t i = 0, j = 0;
    bool entered = false;
    int nAspen = 0, nShrub = 0, nRock = 0, nFlower = 0, nMush = 0;
    size_t d = 0;   // the desert's plants put in (case 1)
    bool hive = false;
    int done = 0, total = 1;
    std::chrono::steady_clock::time_point t0;
};

void TreeStream::loadModels(World &world, ModelGen gen) {
    beginModels(world, std::move(gen));
    v2::loadMark("    trees: colours claimed");
    while (!stepModels(world, 1.0e30)) {}
}

void TreeStream::beginModels(World &world, ModelGen gen) {
    reg_ = std::make_shared<Reg>();
    Reg &r = *reg_;
    r.t0 = std::chrono::steady_clock::now();
    r.gen = std::move(gen);
    // EVERY COLOUR NOW, IN THE ORDER THE MODELS GO IN (World::premintFlyerColours): the meshes and the structures
    // follow a few milliseconds a frame, but the palette is the one the life and the held kit always saw after the
    // trees (the kits are cut from these, so their colours are among them)
    {
        const ModelGen &g = r.gen;
        const int tol = World::kLifeMatch;
        for (size_t i = 0; i < std::min(g.pines.size(), size_t(pinegen::kPgLiveCount)); ++i) {
            world.premintFlyerColours(g.pines[i], tol, false);
            if (i < g.snowy.size()) world.premintFlyerColours(g.snowy[i], tol, false);
        }
        for (const VoxModel &m : g.aspens) world.premintFlyerColours(m, tol, false);
        for (const auto *set : {&g.desertTrees, &g.desertCacti, &g.desertShrubs, &g.oasisPalms, &g.oasisBroad})
            for (const VoxModel &m : *set) world.premintFlyerColours(m, tol, false);
        if (lay_[kShrubL].on) {
            for (size_t i = 0; i < g.coShrubs.size() && i < shrubgen::kCoSlots.size(); ++i) world.premintFlyerColours(g.coShrubs[i], tol, false);
            if (sierra_)
                for (size_t i = 0; i < g.sgShrubs.size() && i < shrubgen::kSgSlots.size(); ++i) world.premintFlyerColours(g.sgShrubs[i], tol, false);
        }
        if (lay_[kRockL].on)
            for (const GenBoulder &b : g.boulders)
                if (b.len > 0.0f && b.high > 0.0f) world.premintFlyerColours(b.model, tol, false);
        if (lay_[kFlowerL].on)
            for (size_t i = 0; i < g.flowers.size() && i < size_t(kCarrotFlower + kVegKinds); ++i) world.premintFlyerColours(g.flowers[i], tol, false);
        if (lay_[kFlowerL].on)
            for (const VoxModel &m : g.under) world.premintFlyerColours(m, tol, false);
        if (lay_[kMushL].on) {
            for (const auto &mu : g.mush)
                for (const VoxModel &m : mu) world.premintFlyerColours(m, tol, false);
            if (!gHivePath.empty() && g.hiveOk) world.premintFlyerColours(g.hive, tol, false);
            if (!gSpiderPath.empty()) {
                if (g.spiderOk) {
                    world.premintFlyerColours(spiderPart(g.spider[0]), tol, false);
                    world.premintFlyerColours(spiderPart(g.spider[1]), tol, false);
                }
                world.premintFlyerColours(g.web, tol, false);
            }
        }
    }
    // the progress bar's units: every model, and every sway kit (one a tree, shrub or mushroom)
    size_t mush = 0;
    for (const auto &m : r.gen.mush) mush += m.size();
    const size_t kits = std::min(r.gen.pines.size(), size_t(pinegen::kPgLiveCount)) + r.gen.aspens.size() +
                        r.gen.coShrubs.size() + r.gen.sgShrubs.size() + mush;
    r.total = int(std::min(r.gen.pines.size(), size_t(pinegen::kPgLiveCount)) + r.gen.aspens.size() + r.gen.coShrubs.size() +
                  r.gen.sgShrubs.size() + r.gen.boulders.size() + r.gen.flowers.size() + mush + 2 + kits) + 4 +
              int(r.gen.desertTrees.size() + r.gen.desertCacti.size() + r.gen.desertShrubs.size()) +
              int(2 * (r.gen.oasisPalms.size() + r.gen.oasisBroad.size()));
}

float TreeStream::modelsProgress() const {
    if (!reg_) return 1.0f;
    return std::clamp(float(reg_->done) / float(std::max(reg_->total, 1)), 0.0f, 1.0f);
}

bool TreeStream::stepModels(World &world, double budgetMs) {
    if (!reg_) return true;
    Reg &r = *reg_;
    const auto s0 = std::chrono::steady_clock::now();
    const auto out = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s0).count() >= budgetMs; };
    const auto t0 = r.t0;
    ModelGen &gen = r.gen;
    const std::vector<VoxModel> &pines = gen.pines;
    const std::vector<VoxModel> &snowy = gen.snowy;
    std::vector<VoxModel> &kitSrc = r.kitSrc;
    std::vector<int> &kitKind = r.kitKind;
    int &nAspen = r.nAspen, &nShrub = r.nShrub, &nRock = r.nRock, &nFlower = r.nFlower, &nMush = r.nMush;
    bool &hive = r.hive;
    switch (r.phase) {
    case 0: {   // the pines (and each one's snowy copy)
    // ONE GPU WAIT FOR EVERY MODEL (2026-10-11, the boot pass): addFlyerModel outside a batch builds,
    // submits, WAITS and compacts each structure -- ~150 round trips; the batch compacts them in one drain.
    // OPENED HERE, AT THE FIRST STEP, NOT IN beginModels: the flyer batch is ONE flag, so the life's own batch later
    // in the boot closed it from inside and left the material batch counted open for good -- no material upload ever
    // again (black trees, white ground)
    if (!r.entered) {
        r.entered = true;
        world.beginFlyerBatch();
        {   // ...AND THEIR VOXELS AND MESHES ON EVERY CORE (World::beginFlyerDefer)
            std::vector<const VoxModel *> pre;
            for (const VoxModel &m : r.gen.pines) if (m.sx > 0) pre.push_back(&m);
            for (const VoxModel &m : r.gen.snowy) if (m.sx > 0) pre.push_back(&m);
            for (const VoxModel &m : r.gen.peak) if (m.sx > 0) pre.push_back(&m);
            for (const auto &st : r.gen.pineGrow)
                for (const VoxModel &m : st) pre.push_back(&m);
            for (const auto &st : r.gen.aspenGrow)
                for (const VoxModel &m : st) pre.push_back(&m);
            world.beginFlyerDefer(pre);
        }
    }
    for (; r.i < std::min(size_t(pinegen::kPgLiveCount), pines.size()); ++r.i) {
        if (out()) return false;
        ++r.done;
        const int i = int(r.i);
        if (pines[size_t(i)].sx <= 0) continue;   // (not grown for this map -- generatePines)
        Kind k;
        k.model = world.addFlyerModel(pines[size_t(i)], "pine " + std::to_string(i) + " " + pinegen::pgKindName(pinegen::kPgSlots[size_t(i)].kind), &k.sx, &k.sy, &k.sz,
                                      /*keepVoxels=*/false, World::kLifeMatch, /*avoidFoliage=*/false);
        if (k.model < 0) continue;
        k.hM = float(k.sy) * VOXEL_M;
        k.rM = 0.25f * float(k.sx + k.sz) * VOXEL_M;
        k.species = pinegen::kPgSlotSpecs[size_t(i)].kind;
        k.genKind = 0, k.genSlot = i;   // regenVoxels: pinegen::pgTree, slot i
        exportTree(pines[size_t(i)], pinegen::pgKindName(k.species));
        k.bark = barkOf(pines[size_t(i)]);   // (a beehive's bark -- fill)
        {   // the column tops, for the perched birds (crownsNear) -- the .vox is z-up and
            // toWorldWhole puts its y on the world's z: world column (x, z) is vox (x, y)
            const VoxModel &vm = pines[size_t(i)];
            if (vm.sx == k.sx && vm.sy == k.sz && vm.sz == k.sy) {
                k.colTop.assign(size_t(k.sx) * size_t(k.sz), 0);
                for (int y = 0; y < vm.sy; ++y)
                    for (int x = 0; x < vm.sx; ++x)
                        for (int h = vm.sz - 1; h >= 0; --h)
                            if (vm.at(x, y, h)) { k.colTop[size_t(x) + size_t(y) * size_t(k.sx)] = int16_t(h + 1); break; }
            }
        }
        kindOfModel_[k.model] = int(kinds_.size());
        kitSrc.push_back(pines[size_t(i)]), kitKind.push_back(int(kinds_.size()));
        treeVox_[int(kinds_.size())] = pines[size_t(i)];   // (kept: regenVoxels, the swing's voxels)
        // ...and its snow's stages, standing where the bare one does (the snow grows it upward only)
        addSnowStages(world, pines[size_t(i)], k, int(kinds_.size()), "pine " + std::to_string(i),
                      size_t(i + 1) * kSnowStages <= snowy.size() ? &snowy[size_t(i) * kSnowStages] : nullptr);
        {   // ...and the peaks' always-white copy
            int psx = 0, psy = 0, psz = 0;
            const int pm = size_t(i) < gen.peak.size() && gen.peak[size_t(i)].sx > 0
                               ? world.addFlyerModel(gen.peak[size_t(i)], "pine peak snow " + std::to_string(i), &psx, &psy, &psz,
                                                     /*keepVoxels=*/false, World::kLifeMatch, /*avoidFoliage=*/false)
                               : -1;
            const size_t ix = kinds_.size();
            if (peakModel_.size() < ix + 1) peakModel_.resize(ix + 1, -1);
            if (pm >= 0 && psx == k.sx && psz == k.sz) {
                peakModel_[ix] = pm;
                kindOfSnow_[pm] = int(ix), stageOfSnow_[pm] = kPeakStage;
            }
        }
        kinds_.push_back(k);
        if (size_t(i) < gen.pineGrow.size()) addGrowStages(world, int(kinds_.size()) - 1, gen.pineGrow[size_t(i)]);
    }
    {
        std::printf("  trees    species by LANDFIRE:");
        for (int s = 0; s < 64; ++s)
            if (speciesCount_[s]) std::printf(" %s %d", pinegen::pgKindName(s), speciesCount_[s]);
        std::printf("\n");
    }
    r.phase = 1, r.i = 0, r.entered = false;
    v2::loadMark("    trees: pines in");
    }
        [[fallthrough]];
    case 1: {   // THE ASPENS, only where the map has any
    for (; r.i < gen.aspens.size(); ++r.i) {
        if (out()) return false;
        ++r.done;
        const size_t ai = r.i;
        {
            const int i = gen.aspenSlot[ai];
            Kind k;
            k.group = kAspen;
            k.genKind = 1, k.genSlot = i;   // regenVoxels: birchgen::growBirch, slot i
            VoxModel am = std::move(gen.aspens[ai]);
            exportTree(am, "quaking aspen");
            k.model = world.addFlyerModel(am, "aspen " + std::to_string(i), &k.sx, &k.sy, &k.sz,
                                          /*keepVoxels=*/false, World::kLifeMatch, /*avoidFoliage=*/false);
            if (k.model < 0) continue;
            k.hM = float(k.sy) * VOXEL_M;
            k.rM = 0.25f * float(k.sx + k.sz) * VOXEL_M;
            k.bark = barkOf(am);   // (a beehive's bark -- fill)
            addSnowStages(world, am, k, int(kinds_.size()), "aspen " + std::to_string(i));
            treeVox_[int(kinds_.size())] = am;   // (kept: regenVoxels, the swing's voxels)
            kitSrc.push_back(std::move(am)), kitKind.push_back(int(kinds_.size()));
            kinds_.push_back(k);
            if (ai < gen.aspenGrow.size()) addGrowStages(world, int(kinds_.size()) - 1, gen.aspenGrow[ai]);
            ++nAspen;
        }
    }
    // THE DESERT'S PLANTS (v1.5's, world/desertgen.h): the trees and the column cacti on the tree layer (a desert tree
    // can be felled -- its voxels kept in treeVox_), the shrubs and the small cacti on the shrub layer (kept in
    // shrubVox_ to be bitten). No snow stages and no sway kits: the desert has neither.
    {
        struct DItem { const VoxModel *m; int species; bool tall; };
        std::vector<DItem> items;
        for (size_t q = 0; q < gen.desertTrees.size(); ++q)
            items.push_back({&gen.desertTrees[q], desertgen::treeSpeciesOf(int(q)), true});
        for (size_t q = 0; q < gen.desertCacti.size(); ++q)
            items.push_back({&gen.desertCacti[q], desertgen::cactusSpeciesOf(int(q)), desertgen::kCactusSlots[q].heightM >= 2.0f});
        for (size_t q = 0; q < gen.desertShrubs.size(); ++q)
            items.push_back({&gen.desertShrubs[q], desertgen::shrubSpeciesOf(int(q)), false});
        // THE OASIS'S (kOasisSp - kDesertSp + its species: desertName's oasis names): every palm and broadleaf on the
        // tree layer, the ones 4.5 m and under on the shrub layer as well (the understorey's young hala, hau, sprouted
        // nuts -- oasisShrubSpecies)
        for (size_t q = 0; q < gen.oasisPalms.size(); ++q) {
            const int sp = kOasisSp - kDesertSp + palmgen::kSlots[q].species;
            items.push_back({&gen.oasisPalms[q], sp, true});
            if (palmgen::kSlots[q].hM <= 4.5f) items.push_back({&gen.oasisPalms[q], sp, false});
        }
        for (size_t q = 0; q < gen.oasisBroad.size(); ++q) {
            const int sp = kOasisSp - kDesertSp + 4 + islandgen::kindOf(int(q));
            items.push_back({&gen.oasisBroad[q], sp, true});
            if (islandgen::heightM(int(q)) <= 4.5f) items.push_back({&gen.oasisBroad[q], sp, false});
        }
        for (; r.d < items.size(); ++r.d) {
            if (out()) return false;
            ++r.done;
            const DItem &it = items[r.d];
            if (!it.tall && !lay_[kShrubL].on) continue;
            Kind k;
            k.group = it.tall ? kDesertTree : kDesertShrubGroup;
            k.species = kDesertSp + it.species;
            if (it.tall) exportTree(*it.m, desertName(k.species));
            k.model = world.addFlyerModel(*it.m, std::string(desertName(k.species)) + " " + std::to_string(r.d), &k.sx, &k.sy, &k.sz,
                                          /*keepVoxels=*/false, World::kLifeMatch, /*avoidFoliage=*/false);
            if (k.model < 0) continue;
            k.hM = float(k.sy) * VOXEL_M;
            k.rM = 0.25f * float(k.sx + k.sz) * VOXEL_M;
            k.bark = barkOf(*it.m);
            if (it.tall) {
                k.genKind = 1, k.genSlot = -1;   // regenVoxels: treeVox_ (kept here)
                treeVox_[int(kinds_.size())] = *it.m;
            } else {
                k.genKind = 3, k.genSlot = int(shrubVox_.size());   // regenVoxels: kept (shrubsNear)
                shrubVox_.push_back(*it.m);
            }
            kinds_.push_back(k);
        }
    }
    hookWorld(world);   // the worked trees -- see handleForSlot
    r.phase = 2, r.i = 0, r.j = 0;
    }
        [[fallthrough]];
    case 2: {   // THE COLORADO SHRUBS, when there are lidar shrubs to draw
    if (lay_[kShrubL].on) {
        const std::vector<VoxModel> &sh = gen.coShrubs;
        for (; r.i < sh.size() && r.i < shrubgen::kCoSlots.size(); ++r.i) {
            if (out()) return false;
            ++r.done;
            const size_t i = r.i;
            Kind k;
            k.group = coGroup(shrubgen::kCoSlots[i].species);
            k.model = world.addFlyerModel(sh[i], std::string("shrub ") + shrubgen::coSpeciesName(shrubgen::kCoSlots[i].species), &k.sx,
                                          &k.sy, &k.sz, /*keepVoxels=*/false, World::kLifeMatch, /*avoidFoliage=*/false);
            if (k.model < 0) continue;
            k.hM = float(k.sy) * VOXEL_M;
            k.rM = 0.25f * float(k.sx + k.sz) * VOXEL_M;
            // ...AND THE SAME v1.6 PLANT KIT the chaparral wears (user 2026-10-11: "some bushes are not
            // moving with motion sway" -- the willows, sagebrush and juniper the Sierra map also draws
            // from this set had none, so they never moved)
            kitSrc.push_back(sh[i]);
            kitKind.push_back(int(kinds_.size()));
            k.genKind = 3, k.genSlot = int(shrubVox_.size());   // regenVoxels: kept (a bush is bitten -- shrubsNear)
            k.bark = barkOf(sh[i]);   // (a spider web's -- fill hangs one on a bush too, user 2026-10-21)
            addSnowStages(world, sh[i], k, int(kinds_.size()), "shrub " + std::to_string(i));
            shrubVox_.push_back(sh[i]);
            kinds_.push_back(k);
            ++nShrub;
        }
        // ...AND v1.6's SIERRA CHAPARRAL, where the map is the Sierra's
        if (sierra_) {
            const std::vector<VoxModel> &ss = gen.sgShrubs;
            for (; r.j < ss.size() && r.j < shrubgen::kSgSlots.size(); ++r.j) {
                if (out()) return false;
                ++r.done;
                const size_t i = r.j;
                Kind k;
                k.group = kSierraGroup + shrubgen::kSgSlots[i].species;
                k.model = world.addFlyerModel(ss[i], std::string("shrub ") + shrubgen::sgSpeciesName(shrubgen::kSgSlots[i].species),
                                              &k.sx, &k.sy, &k.sz, /*keepVoxels=*/false, World::kLifeMatch, /*avoidFoliage=*/false);
                if (k.model < 0) continue;
                k.hM = float(k.sy) * VOXEL_M;
                k.rM = 0.25f * float(k.sx + k.sz) * VOXEL_M;
                // ...AND ITS v1.6 SWAY KIT (user 2026-10-11: "can you just port the bush swaying
                // mechanics from v1.6. they looked fine over there") -- see buildKits / shrubPieces
                kitSrc.push_back(ss[i]);
                kitKind.push_back(int(kinds_.size()));
                k.genKind = 3, k.genSlot = int(shrubVox_.size());   // regenVoxels: kept (shrubsNear)
                k.bark = barkOf(ss[i]);   // (a spider web's -- see the chaparral's, above)
                addSnowStages(world, ss[i], k, int(kinds_.size()), "sierra shrub " + std::to_string(i));
                shrubVox_.push_back(ss[i]);
                kinds_.push_back(k);
                ++nShrub;
            }
        }
    }
    r.phase = 3, r.i = 0, r.entered = false;
    }
        [[fallthrough]];
    case 3: {   // THE BOULDERS (see kRockSlots): stonegen's library, grown to the lidar's spread of sizes
    if (lay_[kRockL].on) {
        const std::vector<GenBoulder> &lib = gen.boulders;
        // V2_BOULDER_PROBE=1: each stone's footprint AT its ground line over its widest row above it -- a stone on a
        // stalk reads low (user 2026-10-13: "there are still rocks that are balancing on tiny rocks")
        if (!r.entered && std::getenv("V2_BOULDER_PROBE")) {
            int stalks = 0;
            float worst = 1.0f;
            for (const GenBoulder &b : lib) {
                const VoxModel &m = b.model;
                int atGround = 0, widest = 1;
                for (int z = b.ground; z < m.sz; ++z) {
                    int n = 0;
                    for (int y = 0; y < m.sy; ++y)
                        for (int x = 0; x < m.sx; ++x) n += m.at(x, y, z) ? 1 : 0;
                    if (z == b.ground) atGround = n;
                    widest = std::max(widest, n);
                }
                const float f = float(atGround) / float(widest);
                worst = std::min(worst, f);
                if (f < 0.35f) {
                    ++stalks;   // (index i: length i/12, width (i/6)%2, build (i/2)%3, seed i%2 -- generateBoulderLibrary's order)
                    const int i = int(&b - lib.data());
                    std::printf("[boulders]   stone %d (len step %d, build %d, seed %d): %.0f%% at the ground, %.1f x %.1f m, %.1f m tall%c",
                                i, i / 12, (i / 2) % 3, i % 2, double(f * 100.0f), double(b.len), double(b.wid), double(b.high), 10);
                    std::printf("[boulders]     rows from 3 under the ground line up (voxels each):");
                    for (int z = std::max(0, b.ground - 3); z < m.sz; ++z) {
                        int n = 0;
                        for (int y = 0; y < m.sy; ++y)
                            for (int x = 0; x < m.sx; ++x) n += m.at(x, y, z) ? 1 : 0;
                        std::printf(" %s%d", z == b.ground ? "|" : "", n);
                    }
                    std::printf("%c", 10);
                }
            }
            std::printf("[boulders] %zu stones: %d stand on less than 35%% of their widest row, the worst on %.0f%%\n", lib.size(),
                        stalks, double(worst * 100.0f));
        }
        if (!r.entered) boulderVox_.assign(lib.size(), VoxModel{});
        r.entered = true;
        for (; r.i < lib.size(); ++r.i) {
            if (out()) return false;
            ++r.done;
            const size_t i = r.i;
            const GenBoulder &b = lib[i];
            if (b.len <= 0.0f || b.high <= 0.0f) continue;
            Kind k;
            k.group = kRockGroup;
            k.model = world.addFlyerModel(b.model, "boulder " + std::to_string(i), &k.sx, &k.sy, &k.sz,
                                          /*keepVoxels=*/false, World::kLifeMatch, /*avoidFoliage=*/false);
            if (k.model < 0) continue;
            k.hM = b.high, k.rM = 0.5f * b.len;
            k.lenM = b.len, k.widM = b.wid, k.groundVox = b.ground, k.alongZ = b.alongY;
            k.desertStone = b.desert;
            k.basaltStone = b.basalt;
            k.genKind = 2, k.genSlot = int(i);   // regenVoxels: the boulder library's i'th (a shot carves its copy)
            // ...AND ITS SNOW (user 2026-10-19: "also let snow accumulate ontop of rocks"), as the plants'
            addSnowStages(world, b.model, k, int(kinds_.size()), "boulder " + std::to_string(i));
            boulderVox_[i] = b.model;
            // its column tops (the walk stands on them -- rockTopVox): world column (x, z) is vox (x, y)
            const VoxModel &vm = b.model;
            if (vm.sx == k.sx && vm.sy == k.sz && vm.sz == k.sy) {
                k.colTop.assign(size_t(k.sx) * size_t(k.sz), 0);
                for (int y = 0; y < vm.sy; ++y)
                    for (int x = 0; x < vm.sx; ++x)
                        for (int h = vm.sz - 1; h >= 0; --h)
                            if (vm.at(x, y, h)) { k.colTop[size_t(x) + size_t(y) * size_t(k.sx)] = int16_t(h + 1); break; }
            }
            kinds_.push_back(k);
            ++nRock;
        }
    }
    r.phase = 4, r.i = 0, r.j = 0;
    }
        [[fallthrough]];
    case 4: {   // v1.6's FLOWERS
    if (lay_[kFlowerL].on) {
        const std::vector<VoxModel> &fl = gen.flowers;
        for (; r.i < fl.size() && r.i < size_t(kCarrotFlower + kVegKinds); ++r.i) {
            if (out()) return false;
            ++r.done;
            const size_t i = r.i;
            Kind k;
            k.group = kFlowerGroup + int(i);
            k.model = world.addFlyerModel(fl[i], i == size_t(kCarrotFlower) ? std::string("carrot")
                                                 : i == size_t(kCarrotFlower + kVegOnion) ? std::string("onion")
                                                                            : std::string("flower ") + plantgen::plFlowerName(int(i)),
                                          &k.sx, &k.sy, &k.sz,
                                          /*keepVoxels=*/false, World::kLifeMatch,
                                          // (THE CARROT AND THE ONION KEEP OFF THE LEAVES' ENTRIES -- user 2026-11-20: "it
                                          //  looks like the carrots and apples are glowing?": shared at kLifeMatch, the
                                          //  orange root and the tops landed on foliage ids -- the autumn crowns' oranges,
                                          //  the leaves' greens -- whose see-through, lit-from-behind shading made them
                                          //  glow. The flowers' petals keep sharing as before)
                                          /*avoidFoliage=*/i >= size_t(kCarrotFlower));
            if (k.model < 0) continue;
            k.hM = float(k.sy) * VOXEL_M;
            k.rM = 0.25f * float(k.sx + k.sz) * VOXEL_M;
            // (a flower bites as a bush -- plantAlong; a vegetable is pulled, not cut)
            if (i < size_t(kCarrotFlower)) k.genKind = 3, k.genSlot = int(shrubVox_.size()), shrubVox_.push_back(fl[i]);
            kinds_.push_back(k);
            ++nFlower;
        }
        // ...AND THE UNDERSTORY'S (kUnderGroup): one kind a model, its species the model's index
        for (; r.i >= fl.size() || r.i >= size_t(kCarrotFlower + kVegKinds); ) {
            if (r.j >= gen.under.size()) break;
            if (out()) return false;
            ++r.done;
            const size_t i = r.j++;
            Kind k;
            k.group = kUnderGroup;
            k.species = int(i);
            // (THE APPLES, THE CONES AND THE STICKS KEEP OFF THE LEAVES' ENTRIES -- user 2026-11-20: "it looks like the carrots
            //  and apples are glowing?": the apple's reds shared an autumn crown's foliage id and wore its see-through,
            //  lit-from-behind shading. The ferns, berries and flowers are leaves and keep sharing them)
            const int plant = understorygen::plantOf(int(i));
            const bool solid = plant == understorygen::kApples || plant == understorygen::kCones || plant == understorygen::kSticks;
            k.model = world.addFlyerModel(gen.under[i], std::string(understorygen::name(plant)), &k.sx,
                                          &k.sy, &k.sz, /*keepVoxels=*/false, World::kLifeMatch, /*avoidFoliage=*/solid);
            if (k.model < 0) continue;
            k.hM = float(k.sy) * VOXEL_M;
            k.rM = 0.25f * float(k.sx + k.sz) * VOXEL_M;
            // (the ferns, berries, beargrass and the rest bite as bushes -- plantAlong; the apples, cones and sticks are picked)
            if (!solid) k.genKind = 3, k.genSlot = int(shrubVox_.size()), shrubVox_.push_back(gen.under[i]);
            kinds_.push_back(k);
        }
    }
    // THE FOREST FLOOR'S MUSHROOMS (plantgen's plShroomRaw, 2026-10-11): every variant of the four
    // species, each a kind of its own (group kMushGroup + species, `species` = the variant, by age).
    // V2_MUSHROOM_SCAN=1: the fly agarics are the Salt Point scan's three instead (enableMushrooms).
    r.phase = 5, r.i = 0, r.j = 0, r.entered = false;
    }
        [[fallthrough]];
    case 5: {   // the mushrooms
    if (lay_[kMushL].on) {
        if (!r.entered)
            for (const std::string &err : gen.mushErr) std::printf("  mushrooms %s\n", err.c_str());
        r.entered = true;
        for (; r.i < std::min(size_t(plantgen::kShKinds), gen.mush.size()); ++r.i, r.j = 0) {
            const int sp = int(r.i);
            const std::vector<VoxModel> &mu = gen.mush[size_t(sp)];
            if (r.j == 0) mushCount_[sp] = 0;
            for (; r.j < mu.size(); ++r.j) {
                if (out()) return false;
                ++r.done;
                const int i = int(r.j);
                Kind k;
                k.group = kMushGroup + sp;
                k.species = i;
                k.model = world.addFlyerModel(mu[size_t(i)], std::string(plantgen::plShroomName(sp)) + " " + std::to_string(i), &k.sx,
                                              &k.sy, &k.sz, /*keepVoxels=*/false, World::kLifeMatch, /*avoidFoliage=*/false);
                if (k.model < 0) continue;
                k.hM = float(k.sy) * VOXEL_M;
                k.rM = 0.25f * float(k.sx + k.sz) * VOXEL_M;
                k.colTop = colTopOf(mu[size_t(i)], k.sx, k.sy, k.sz);   // the walk lands on them (mushroomsNear)
                k.genKind = 5, k.genSlot = int(mushVox_.size());           // regenVoxels: kept (a cap is bitten -- shrubsNear)
                addSnowStages(world, mu[size_t(i)], k, int(kinds_.size()), "mushroom " + std::to_string(sp) + " " + std::to_string(i));
                mushVox_.push_back(mu[size_t(i)]);
                // ...AND THE BUSHES' SWAY KIT (user 2026-10-11: "are the mushrooms on the same sway pattern
                // as the bushes? if not make it so"): v1.6's plant cut -- a still base, up to kPlantPieces
                // pieces -- opened within kPlantM by shrubOpenClose, exactly as a shrub's
                kitSrc.push_back(mu[size_t(i)]);
                kitKind.push_back(int(kinds_.size()));
                kinds_.push_back(k);
                mushCount_[sp] = std::max(mushCount_[sp], i + 1);
                ++nMush;
            }
        }
    }
    r.phase = 6;
    }
        [[fallthrough]];
    case 6: {   // v1.6's BEEHIVE (see enableHives): one model, still -- no kit, no column tops
    if (out()) return false;
    ++r.done;
    if (lay_[kMushL].on && !gHivePath.empty()) {
        VoxModel &vm = gen.hive;
        const std::string &err = gen.hiveErr;
        if (gen.hiveOk) {
            Kind k;
            k.group = kHiveGroup;
            k.model = world.addFlyerModel(vm, "beehive", &k.sx, &k.sy, &k.sz, /*keepVoxels=*/false, World::kLifeMatch,
                                          /*avoidFoliage=*/false);
            if (k.model >= 0) {
                k.hM = float(k.sy) * VOXEL_M;
                k.rM = 0.25f * float(k.sx + k.sz) * VOXEL_M;
                hiveVox_ = vm;   // (toppleHive: its body)
                hiveKind_ = int(kinds_.size());
                kinds_.push_back(k);
                hive = true;
            }
        } else {
            std::printf("  beehives OFF: %s\n", err.c_str());
        }
    }
    // ...AND THE BEACHES' SEASHELLS (kShellGroup -- shellModel): nine still models, no kit, no tops
    if (lay_[kMushL].on && !std::getenv("V2_NO_SHELLS")) {
        int n = 0;
        for (int s = 0; s < kShellKinds; ++s) {
            const VoxModel vm = shellModel(s / 3, s % 3);
            Kind k;
            k.group = kShellGroup;
            k.species = s;
            // EXACT COLOURS, NOT THE LIFE BAND'S SHARING (user 2026-11-29: "theres 2 shadows of the person" -- "I think its a
            // seashell"): at kLifeMatch the purple shell took the nearest entry within the band's tolerance -- an EMITTER's
            // -- and lay on the beach glowing, a lamp at your feet throwing a second shadow of you across the sand. At 0
            // each colour is its own (the model's private table where the wood is full), never a light's; no leaf's either
            k.model = world.addFlyerModel(vm, "seashell " + std::to_string(s), &k.sx, &k.sy, &k.sz, /*keepVoxels=*/false,
                                          /*matchTol=*/0, /*avoidFoliage=*/true);
            if (k.model < 0) continue;
            k.hM = float(k.sy) * VOXEL_M;
            k.rM = 0.25f * float(k.sx + k.sz) * VOXEL_M;
            kinds_.push_back(k);
            ++n;
        }
        shells_ = n > 0;
        std::printf("  seashells %d models (scallop, clam, conch x orange, purple, cyan)%c", n, 10);
    }
    // ...AND ANTARCTICA'S ICE SPIKES (kIceGroup -- iceSpikeModel), only where the place has an Antarctica
    if (lay_[kMushL].on && place().arctic) {
        int n = 0;
        for (int s = 0; s < kIceKinds; ++s) {
            const VoxModel vm = iceSpikeModel(s);
            Kind k;
            k.group = kIceGroup;
            k.species = s;
            k.model = world.addFlyerModel(vm, "ice spike " + std::to_string(s), &k.sx, &k.sy, &k.sz, /*keepVoxels=*/false,
                                          World::kLifeMatch, /*avoidFoliage=*/false);
            if (k.model < 0) continue;
            k.hM = float(k.sy) * VOXEL_M;
            k.rM = 0.25f * float(k.sx + k.sz) * VOXEL_M;
            k.colTop = colTopOf(vm, k.sx, k.sy, k.sz);   // (the walk meets them -- mushroomsNear)
            kinds_.push_back(k);
            ++n;
        }
        ice_ = n > 0;
        std::printf("  ice      %d spike models (1-5 spires, 3-9 m)%c", n, 10);
    }
    r.phase = 7;
    }
        [[fallthrough]];
    case 7: {   // THE SPIDER WEB (see enableWebs): one grown model -- its kit cut as a plant's, no tops -- and the user's spider's two parts
    if (out()) return false;
    ++r.done;
    if (lay_[kMushL].on && !gSpiderPath.empty()) {
        const std::vector<VoxModel> &sp = gen.spider;
        const std::string &err = gen.spiderErr;
        if (gen.spiderOk) {   // model 0 the leg, model 1 the body (the clip's)
            int sx = 0, sy = 0, sz = 0;
            spiderLegModel = world.addFlyerModel(spiderPart(sp[0]), "spider leg", &sx, &sy, &sz, false, World::kLifeMatch, false);
            spiderBodyModel = world.addFlyerModel(spiderPart(sp[1]), "spider body", &sx, &sy, &sz, false, World::kLifeMatch, false);
        } else {
            std::printf("  webs: no spider (%s) -- the webs hang empty\n", err.empty() ? "not its two parts" : err.c_str());
        }
        const VoxModel &vm = gen.web;
        webSilk_ = gen.webSilk, webHubU = gen.webHubU, webHubV = gen.webHubV;
        webMaskW = vm.sx, webMaskH = vm.sz;
        webMask.assign(vm.m.size(), 0);
        for (size_t q = 0; q < vm.m.size(); ++q) webMask[q] = vm.m[q] != 0;
        for (int dz = -1; dz <= 1; ++dz)   // (the hub's free zone too: the spider rests there)
            for (int dx = -1; dx <= 1; ++dx) {
                const int u = webHubU + dx, v = webHubV + dz;
                if (u >= 0 && v >= 0 && u < webMaskW && v < webMaskH) webMask[size_t(u) + size_t(v) * size_t(webMaskW)] = 1;
            }
        Kind k;
        k.group = kWebGroup;
        k.genKind = 4, k.genSlot = 0;   // carvable: its voxels kept (webVox_, regenVoxels)
        k.model = world.addFlyerModel(vm, "spider web", &k.sx, &k.sy, &k.sz, /*keepVoxels=*/false, World::kLifeMatch,
                                      /*avoidFoliage=*/false);
        if (k.model >= 0) {
            webVox_ = vm;
            world.setWebSilkModel(k.model);   // every piece of it the voxel memory takes is string
            k.hM = float(k.sy) * VOXEL_M;
            k.rM = 0.25f * float(k.sx + k.sz) * VOXEL_M;
            webKind_ = int(kinds_.size());
            kitSrc.push_back(vm), kitKind.push_back(webKind_);   // ITS KIT: the frame still, the silk in pieces (cutKit's web)
            kinds_.push_back(k);
            std::printf("  webs     orbs %d voxels across, on one tree in %d (>= %.0f m) and one bush in %d, %d silk voxels each, the spider %s\n",
                        kWebD, kWebTreeN, double(kWebMinTreeH), kWebBushN, webSilk_, spiderBodyModel >= 0 ? "walking its threads" : "missing");
        }
    }
    r.phase = 8;
    }
        [[fallthrough]];
    case 8: {   // the batch's meshes and structures, in one drain
    if (out()) return false;
    v2::loadMark("    trees: every model in");
    world.endFlyerDefer();
    v2::loadMark("    trees: meshed (every core) + structures recorded");
    world.endFlyerBatch();
    r.done += 2;
    v2::loadMark("    trees: meshes + structures drained");
    r.phase = 9;
    }
        [[fallthrough]];
    case 9: {   // the sway kits (each one counted by buildKitsStep)
    if (!buildKitsStep(world, kitSrc, kitKind, out)) return false;
    r.phase = 10;
    }
        [[fallthrough]];
    default: break;
    }
    for (size_t i = 0; i < kinds_.size(); ++i) {   // every kind (sway, crownsNear) -- and a kit's base wears its tree's
        kindOfModel_[kinds_[i].model] = int(i);
        if (kinds_[i].kitBase >= 0) kindOfModel_[kinds_[i].kitBase] = int(i);
        if (i < snowModel_.size() && snowModel_[i] >= 0) kindOfSnow_[snowModel_[i]] = int(i);   // (and its snowy copy)
    }
    {   // EVERY PLANT WEARS SNOW (user 2026-10-19: "100% of trees/bushes and mushrooms"): say so, or name the ones that don't
        int dressed = 0, bare = 0;
        for (size_t i = 0; i < kinds_.size(); ++i) {
            const int li = layerOfGroup(kinds_[i].group);
            const bool plant = li == kTreeL || li == kShrubL || li == kRockL || (li == kMushL && kinds_[i].genKind == 5);
            if (!plant) continue;
            if (i < snowable_.size() && snowable_[i]) ++dressed;   // (dressed when it snows -- buildSnow)
            else ++bare, std::printf("  snow     kind %zu (layer %d, group %d) has NO snow-dressed copy%c", i, li, kinds_[i].group, 10);
        }
        std::printf("  snow     %d of %d tree/bush/mushroom/rock kinds wear %d snow stages%c", dressed, dressed + bare, kSnowStages, 10);
    }
    if (nFlower) std::printf("  flowers  %d of v1.6's flower models, grown from the cover to %.0f m\n", nFlower, double(lay_[kFlowerL].radius));
    {
        int nUnder = 0;
        for (const Kind &kk : kinds_) nUnder += kk.group == kUnderGroup;
        if (nUnder) std::printf("  under    %d understory models (ferns, huckleberry, beargrass, kinnikinnick, sedge, pinecones, meadow flowers, sticks, apples)\n", nUnder);
    }
    if (nMush) setMushBuiltRev(kMushGenRev);   // grown by this revision (see kMushGenRev)
    if (nMush) std::printf("  mushrooms %d models (fly agaric %d, spring king %d, slippery jack %d, honey tuft %d), under the lidar conifers to %.0f m\n",
                           nMush, mushCount_[0], mushCount_[1], mushCount_[2], mushCount_[3], double(lay_[kMushL].radius));
    if (hive) std::printf("  beehives v1.6's hive on one aspen in %d and one conifer in %d\n", int(std::lround(1.0f / kHiveAspenP)),
                          kHiveConiferN);
    if (nRock) std::printf("  rocks    %d boulders grown (stonegen's library) for the lidar's rocks\n", nRock);
    if (nAspen) std::printf("  trees    %d aspen models for %d lidar crowns in aspen stands\n", nAspen, aspens_);
    if (nShrub) std::printf("  shrubs   %d shrub models (the western set%s%s)\n", nShrub, sierra_ ? " + the Sierra's chaparral" : "",
                            pnw_ ? " -- the North Cascades' vine maple, salal, devil's club and Sitka alder in it" : "");
    float lo = 1e30f, hi = 0.0f;
    for (const Kind &k : kinds_)
        if (k.group < kShrubGroup) lo = std::min(lo, k.hM), hi = std::max(hi, k.hM);
    std::printf("  trees    %zu pine models (%.0f-%.0f m) in %.0f ms (grown in %.0f ms beforehand)\n", kinds_.size(), lo, hi,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), gen.ms);
    reg_.reset();
    return true;
}

// A FAR TREE REGION'S STEP (thinR_): 1 within thinR_; past it 2^b, b = round(kThinP log2(d / thinR_)) -- kept while the
// region is within 0.75 of a band of the one it has (cur), so a region on a band's edge is not filled again and again
int TreeStream::treeStepAt(double d, int cur) const {
    if (thinR_ <= 0.0f) return 1;
    // (in quarter steps -- see kThinLevels; held within 0.75 of one, as the halvings were held within 0.75 of theirs)
    const double c = d <= double(thinR_) ? 0.0 : double(kThinP) * std::log2(d / double(thinR_)) * double(kThinLevels);
    if (cur > 0 && std::fabs(c - double(thinLevel(cur))) < 0.75) return cur;
    const int L = std::clamp(int(std::floor(c + 0.5)), 0, kThinMaxB * kThinLevels);
    return L == 0 ? 1 : kThinCode0 + L;
}

// A SLAB LAYER (L.slab > 0) hands every region a block of the same length, so a freed block fits whichever region
// comes next. Blocks of each region's own length fragmented the band (user 2026-10-27: bald patches in the 80 km's
// forest): flown about, the free space was there but cut in pieces shorter than a dense region, and it waited.
int TreeStream::allocBlock(Layer &L, int n) {
    auto &fr = L.free;
    if (L.slab > 0 && n > 0) n = std::max(n, L.slab);
    for (size_t q = 0; q < fr.size(); ++q)
        if (fr[q].second >= n) {
            const int s = fr[q].first;
            fr[q].first += n;
            fr[q].second -= n;
            if (fr[q].second == 0) fr.erase(fr.begin() + ptrdiff_t(q));
            return s;
        }
    // (the band has run out with blocks still waiting in limbo_: they come back now -- a ghost written over blinks, a
    //  region with no block is a bald patch)
    if (&L == &lay_[kTreeL] && !limbo_.empty()) {
        std::vector<std::pair<int, int>> back;
        back.reserve(limbo_.size());
        for (const Limbo &b : limbo_) back.push_back({b.start, b.n});
        giveBackMany(L, back);
        limbo_.clear();
        return allocBlock(L, n);
    }
    return -1;
}

void TreeStream::freeBlock(Layer &L, int start, int n) {
    auto &fr = L.free;
    for (int s = start; s < start + n; ++s) {
        slots_[size_t(s)] = World::TreeSlot{};
        // a worked tree streaming out keeps what was done to it, drawn nowhere (see handleForSlot)
        if (size_t(s) < slotTree_.size() && slotTree_[size_t(s)].i >= 0) {
            const auto w = workedOf_.find(slotTree_[size_t(s)]);
            if (w != workedOf_.end() && worked_[size_t(w->second)].slot == s) worked_[size_t(w->second)].slot = -1;
            slotTree_[size_t(s)] = TreeId{};
        }
    }
    const int len = L.slab > 0 && n > 0 ? std::max(n, L.slab) : n;
    if (len <= 0) return;
    if (&L == &lay_[kTreeL] && limboOn_) {   // (held until the far structure's next build -- see limbo_)
        limbo_.push_back({start, len, farBuildsSeen_, regionTick_});
        return;
    }
    giveBack(L, start, len);
}

void TreeStream::giveBackMany(Layer &L, std::vector<std::pair<int, int>> &blocks) {
    if (blocks.empty()) return;
    if (blocks.size() < 8) {
        for (const auto &b : blocks) giveBack(L, b.first, b.second);
        return;
    }
    auto &fr = L.free;
    fr.insert(fr.end(), blocks.begin(), blocks.end());
    std::sort(fr.begin(), fr.end());
    size_t w = 0;   // (merged in place: a block touching the one before joins it)
    for (size_t q = 0; q < fr.size(); ++q) {
        if (fr[q].second <= 0) continue;
        if (w > 0 && fr[w - 1].first + fr[w - 1].second == fr[q].first) fr[w - 1].second += fr[q].second;
        else fr[w++] = fr[q];
    }
    fr.resize(w);
}

void TreeStream::giveBack(Layer &L, int start, int len) {
    auto &fr = L.free;
    auto it = std::lower_bound(fr.begin(), fr.end(), std::make_pair(start, 0));
    it = fr.insert(it, {start, len});
    // merge with the neighbours
    const size_t q = size_t(it - fr.begin());
    if (q + 1 < fr.size() && fr[q].first + fr[q].second == fr[q + 1].first) {
        fr[q].second += fr[q + 1].second;
        fr.erase(fr.begin() + ptrdiff_t(q + 1));
    }
    if (q > 0 && fr[q - 1].first + fr[q - 1].second == fr[q].first) {
        fr[q - 1].second += fr[q].second;
        fr.erase(fr.begin() + ptrdiff_t(q));
    }
}

// A REGION'S TREES INTO ITS BLOCK: each the nearest pine by height and crown,
// its trunk on the streamed ground (the lowest of four samples round it, so no
// root hangs over a slope), positions LOCAL to the ground's origin.
int TreeStream::kindFor(const Rec &r, int layer) const {
    int best = 0;
    float bestErr = 1e30f;
    auto youth = [&](const Kind &kk) { return kk.genKind == 0 && pinegen::pgIsYouthSlot(kk.genSlot); };
    // within the tree's own species group (any, if the group has no models)
    bool groupHas = false, speciesHas = false;
    for (const Kind &kk : kinds_) {
        groupHas |= kk.group == r.group;
        speciesHas |= kk.group == r.group && r.sp != 255 && kk.species == int(r.sp);
    }
    // ONE IN FOUR STILL GROWING (user 2026-11-27 night: "75% of trees are full grown adults, while 25% of trees are in the
    // growing stage ... anywhere from sapling size to teenager, different sizes"): a conifer's position decides, once and the
    // same every launch (every caller -- the fill, the hive, the web -- agrees), whether it is one of the growing; if so it is
    // drawn as its own species' young model nearest a height between 5% and 50% of its measured one (1.5..17 m) -- a sapling,
    // a pole or an adolescent. Only where its species has young models (the North Cascades', pinegen kPgYouth0..); the rest
    // and every full-grown crown pick as before and never a young model. V2_YOUNG_PCT=<pct> (default 25; 0 off).
    // (25 again 2026-11-28 -- off for an hour by mistake; the user meant asset.bat's deck only: "I only meant remove the baby
    //  trees from the asset.bat not earth.bat" -- deckTrees leaves the young off the deck)
    static const int kYoungPct = std::getenv("V2_YOUNG_PCT") ? std::clamp(std::atoi(std::getenv("V2_YOUNG_PCT")), 0, 100) : 25;
    // (...EVERY TREE, NOT ONLY THE CONIFERS WITH YOUNG MODELS -- user 2026-12-02: "I want all trees to be 25% non adults,
    //  anywhere from sapling to teenagers": every species of the map has its young now (pinegen kPgYouthB0..); a tree of a
    //  group or species with none -- the aspens -- takes its own group's / species' model nearest the young height)
    if (kYoungPct > 0 && layer == kTreeL) {
        const uint32_t hh = flHash(int(std::lround(r.x * 10.0f)), int(std::lround(r.z * 10.0f)), 0x9047u);
        if (hh % 100u < uint32_t(kYoungPct)) {
            const float f = 0.05f + 0.45f * float((hh >> 8) & 1023u) / 1023.0f;
            const float want = std::clamp(r.h * f, 1.5f, 17.0f);
            int yb = -1;
            float ye = 1e30f;
            if (r.group == kConifer && r.sp != 255 && speciesHas)
                for (int q = 0; q < int(kinds_.size()); ++q) {
                    const Kind &kk = kinds_[size_t(q)];
                    if (!youth(kk) || kk.species != int(r.sp) || kk.model < 0) continue;
                    const float e = std::fabs(kk.hM - want);
                    if (e < ye) ye = e, yb = q;
                }
            if (yb < 0)   // (no young model of its own: the nearest-sized grown one of its species, else its group)
                for (int q = 0; q < int(kinds_.size()); ++q) {
                    const Kind &kk = kinds_[size_t(q)];
                    if (youth(kk) || kk.model < 0 || layerOfGroup(kk.group) != layer) continue;
                    if (groupHas && kk.group != r.group) continue;
                    if (speciesHas && kk.species != int(r.sp)) continue;
                    const float e = std::fabs(kk.hM - want);
                    if (e < ye) ye = e, yb = q;
                }
            if (yb >= 0 && kinds_[size_t(yb)].hM < r.h) return yb;   // (never a "young" one taller than the tree it stands for)
        }
    }
    for (int q = 0; q < int(kinds_.size()); ++q) {
        if (youth(kinds_[size_t(q)])) continue;   // (a full-grown crown never takes a young model -- above)
        if (groupHas && kinds_[size_t(q)].group != r.group) continue;
        if (speciesHas && kinds_[size_t(q)].species != int(r.sp)) continue;   // ITS species (speciesAt)
        if (layerOfGroup(kinds_[size_t(q)].group) != layer) continue;   // a shrub is never a tree, a flower never a shrub
        const float e = std::fabs(kinds_[size_t(q)].hM - r.h) / std::max(r.h, 1.0f) +
                        0.5f * std::fabs(kinds_[size_t(q)].rM - r.r) / std::max(r.r, 0.5f);
        if (e < bestErr) bestErr = e, best = q;
    }
    return best;
}

void TreeStream::addNoPlace(int64_t i0, int64_t j0, int w, int d, std::vector<uint8_t> &&mask) {
    if (w <= 0 || d <= 0 || mask.size() != size_t(w) * size_t(d)) return;
    NoPlace np;
    np.i0 = i0, np.j0 = j0, np.w = w, np.d = d;
    np.m = std::move(mask);
    noPlace_.push_back(std::move(np));
    noPlaceDirty_ = true;
}

void TreeStream::removeNoPlace(int64_t i0, int64_t j0) {
    for (size_t k = 0; k < noPlace_.size();) {
        if (noPlace_[k].i0 != i0 || noPlace_[k].j0 != j0) { ++k; continue; }
        NoPlace gone;
        gone.i0 = noPlace_[k].i0, gone.j0 = noPlace_[k].j0, gone.w = noPlace_[k].w, gone.d = noPlace_[k].d;
        noPlaceGone_.push_back(std::move(gone));
        noPlace_.erase(noPlace_.begin() + ptrdiff_t(k));
        noPlaceDirty_ = true;
    }
}

bool TreeStream::noPlaceAt(double wx, double wz, float rM) const {
    // (ONLY THE MASKS ROUND IT -- every bridge has one since 2026-11-14, 29 on dia50: a box test first, so a fill's record
    //  is not sampled 17 times against every mask on the map)
    const double r = double(rM) + 0.2;
    const int64_t bi0 = int64_t(std::floor((wx - r) / ClipGround::kCell0)), bi1 = int64_t(std::floor((wx + r) / ClipGround::kCell0));
    const int64_t bj0 = int64_t(std::floor((wz - r) / ClipGround::kCell0)), bj1 = int64_t(std::floor((wz + r) / ClipGround::kCell0));
    for (const NoPlace &np : noPlace_) {
        if (bi1 < np.i0 || bj1 < np.j0 || bi0 >= np.i0 + np.w || bj0 >= np.j0 + np.d) continue;
        // the middle, and two rings (half way and the edge) of eight
        for (int q = 0; q < 17; ++q) {
            const float rr = q == 0 ? 0.0f : q <= 8 ? 0.5f * rM : rM;
            const float ang = float(q % 8) * 0.78539816f;
            const int64_t ci = int64_t(std::floor((wx + double(rr * std::cos(ang))) / ClipGround::kCell0));
            const int64_t cj = int64_t(std::floor((wz + double(rr * std::sin(ang))) / ClipGround::kCell0));
            const int64_t x = ci - np.i0, z = cj - np.j0;
            if (x >= 0 && z >= 0 && x < np.w && z < np.d && np.m[size_t(x) + size_t(z) * size_t(np.w)]) return true;
        }
    }
    return false;
}

static double gFillViewMs[5] = {};   // (V2_FILL_PROF: what of a fill was making its ground view -- update's report)
std::mutex gTsFillViewMu;   // (external -- see gTsCrabWalk's note)       // (...summed from update's parallel fills)

// A TREE OR SHRUB REGION THAT FILLS ON ITS OWN (the 10-30 optimisation pass): none of its trees worked or saved, so its
// fill writes only its own block's slots (and hands its trunks back) -- the rest (fillSaved, a worked one's handle) stay
// on update's thread
bool TreeStream::fillsAlone(int layer, int64_t k) const {
    if (layer != kTreeL && layer != kShrubL) return false;
    const int64_t key = idKey(k, layer == kShrubL ? kShrubIdBit : 0);
    const TreeId lo{key, INT32_MIN};
    const auto w = workedOf_.lower_bound(lo);
    if (w != workedOf_.end() && w->first.k == key) return false;
    const auto p = pendingWork_.lower_bound(lo);
    return p == pendingWork_.end() || p->first.k != key;
}

void TreeStream::fill(ClipGround &ground, int layer, int64_t k, const Active &a, std::vector<std::pair<int64_t, int>> *trunkOut) {
    struct RockLog { int q; float l, w, h; bool desert, basalt; };
    std::vector<RockLog> rockLogs;   // (the boulder kinds' size logs, built on the first rock of this fill)
    const auto rit = lay_[layer].regions.find(k);
    if (rit == lay_[layer].regions.end()) return;
    const std::vector<Rec> &rs = rit->second;
    if (rs.empty() || kinds_.empty()) return;
    // (A FLOWER REGION WITH A BITTEN PLANT -- worked or saved -- fills its rows here, one at a time, and looks each one up;
    //  every other gives its plants their ids alone -- plantAlong)
    bool flowerWorked = false;
    if (layer == kFlowerL) {
        const int64_t key = idKey(k, kFlowerIdBit);
        const TreeId lo{key, INT32_MIN};
        const auto w = workedOf_.lower_bound(lo);
        const auto p = pendingWork_.lower_bound(lo);
        flowerWorked = (w != workedOf_.end() && w->first.k == key) || (p != pendingWork_.end() && p->first.k == key);
        if (slotTree_.size() < slots_.size()) slotTree_.resize(slots_.size());
    }
    double x0 = 1e30, z0 = 1e30, x1 = -1e30, z1 = -1e30;
    for (const Rec &r : rs) x0 = std::min(x0, double(r.x)), z0 = std::min(z0, double(r.z)), x1 = std::max(x1, double(r.x)), z1 = std::max(z1, double(r.z));
    // (a rock's footprint reaches a few metres out; a tree's foot asks the peaks' snow, which reads the
    //  slope 20 m round it -- ClipGround::peakSnowAt)
    // (a hive asks its tree's foot, a metre or two off; a web its anchor, ~3.5 m off its tree)
    const double pad = layer == kRockL || layer == kMushL ? 6.0 : layer == kTreeL ? 21.0 : 3.0;
    const auto tv0 = std::chrono::steady_clock::now();
    // (A FAR THINNED REGION -- a.step > 1, every step-th tree, 3.4 km and more off -- reads the DEM a level coarser a
    //  halving of its trees, to 8 m: its view was most of a far fill's time, ~9 ms an update for a few dozen trees)
    int viewD = 0;
    while (double(2 << viewD) <= thinFactor(a.step) && viewD < 3) ++viewD;
    const DemTiles::View v = viewD > 0 ? ground.viewWorldAt(viewD, x0 - pad, z0 - pad, x1 + pad, z1 + pad)
                                       : ground.viewWorld(x0 - pad, z0 - pad, x1 + pad, z1 + pad);
    {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tv0).count();
        std::lock_guard<std::mutex> l(gTsFillViewMu);
        gFillViewMs[layer] += ms;   // (V2_FILL_PROF)
    }
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    if (layer == kRockL) rockNearDirty_ = true;
    int hivesOnBark = 0, hivesGuessed = 0;   // (V2_HIVE_PROBE=1 prints them)
    const int stepA = std::max(1, a.step);
    const uint64_t thinS = thinStride(int(rs.size()));   // (a thinned region's records in their fixed shuffled order)
    // A FLOWER REGION'S RECORDS ON EVERY CORE (2026-11-15, the streaming core): a meadow's 256 m square is 3-4,000 flowers,
    // each asking the ground for nine columns' grass (strandAt -- the whole texel, ~10 us a flower): 13-42 ms a region on
    // update's thread, four of them in the first frame after the loading screen (95 ms) and a row of them every 256 m
    // walked. A flower's slot is its own -- no trunk, no id, none of the trees' worked state -- so the rows below run in
    // chunks on the pool (see the call after them). Every other layer, and V2_FILL_SERIAL=1: one after another, as before.
    auto rows = [&](int j0, int j1) {
    for (int j = j0; j < j1; ++j) {
        // (a thinned region's slot j holds the j-th record of its shuffled order -- the same record for every K, so a
        //  change of step only adds or drops slots at the end; the record's own index stays its TreeId)
        const int i = stepA > 1 ? thinRecord(j, int(rs.size()), thinS) : j;
        if (size_t(i) >= rs.size()) {
            slots_[size_t(a.start + j)] = World::TreeSlot{};
            continue;
        }
        const Rec &r = rs[size_t(i)];
        int hiveTurn = -1;   // a hive hung on its tree's bark takes the tree's turn (see the beehive below)
        // OVER A CAVE'S DUG MOUTH: nothing (see addNoPlace) -- a boulder by its whole footprint
        if (!noPlace_.empty() &&
            noPlaceAt(r.x, r.z, layer == kRockL ? 0.75f * std::max(0.3f, 2.0f * r.r) : layer == kTreeL ? 0.6f : 0.3f)) {
            slots_[size_t(a.start + j)] = World::TreeSlot{};
            continue;
        }
        // THINNED OUT (V2_FOREST_THIN -- see forestThinned): nothing in its slot, the record kept
        // ...and THE UNDERSTOREY'S SAPLINGS (Rec::aux 1 -- see load) only near: a far region drawn every step-th tree
        // would spend its few slots on 3 m saplings standing under a canopy no one sees into from there
        if (layer == kTreeL && (forestThinned(r.x, r.z) || r.dense || (r.aux == 1 && stepA > 1))) {
            slots_[size_t(a.start + j)] = World::TreeSlot{};
            continue;
        }
        // -- A BOULDER (see kRockSlots): the library's nearest three by long side, short side and
        //    height (a ratio each way), one of them by the rock's own hash; turned so the model's
        //    long side runs the way the rock's does (a quarter turn, the 10 cm grid kept), either
        //    end first by the hash; its ground line on the LOWEST ground under the footprint, so it
        //    never stands on air (the buried part tapers into the slope)
        if (layer == kRockL) {
            const float len = std::max(0.3f, 2.0f * r.r), wid = std::max(0.2f, len * float(r.aux) / 255.0f);
            float high = std::max(0.1f, r.h);
            // NONE BESIDE A ROAD (user 2026-11-18, pale stone spikes standing at a cliff's top by the highway: "keep blending
            // in the cliff side with the terrain"): the lidar's "boulders" along a road are its guard rails, barriers, signs and
            // the blasted faces of its cuts -- the ground's own rock and relief were cleared there (roadRockKeep), the stones
            // were not. None within the road's half width + kRoadRockClearM + 2 m
            if (ground.onRoad(r.x, r.z, double(ClipGround::kRoadRockClearM) + 2.0)) {
                slots_[size_t(a.start + j)] = World::TreeSlot{};
                continue;
            }
            // ...AND NO NEEDLES (same day; tools/boulder_spikes.py did this to one Tahoe map's file only, 10-31): a "boulder"
            // much taller than it is wide is a dead snag or a trunk the rock finder read as stone, and grown to that it is a
            // spike. Under 1 m2 of footprint and over a metre tall: none; otherwise no taller than 1.2 x its width
            if (high > 1.0f && high > 1.5f * wid) {
                if (len * wid < 1.0f) {
                    slots_[size_t(a.start + j)] = World::TreeSlot{};
                    continue;
                }
                high = 1.2f * wid;
            }
            // ON BUILT LAND (user 2026-10-12: "remove [the housing neighborhoods] and make it look natural"): the lidar's
            // "boulders" there are roofs, walls and cars -- none
            if (!evt_.empty()) {
                const int ei = int(std::floor((r.x - evtX0_) / evtCell_)), ej = int(std::floor((r.z - evtZ0_) / evtCell_));
                if (ei >= 0 && ej >= 0 && ei < evtW_ && ej < evtH_) {
                    const int ec = evt_[size_t(ej) * size_t(evtW_) + size_t(ei)];
                    if ((ec >= 7295 && ec <= 7300) || (ec >= 7900 && ec <= 7939)) {
                        slots_[size_t(a.start + j)] = World::TreeSlot{};
                        continue;
                    }
                }
            }
            // A TREE STANDS IN IT (user 2026-10-12: "sometimes trees are within rocks/boulders"): the lidar's rock
            // finder took a tree's foot -- its stem, or the bush under it -- for a boulder, and both were drawn, the
            // tree growing out of the stone. The crown is the surer find: no boulder whose footprint holds a trunk.
            {
                const float reachR = 0.5f * std::max(len, wid);
                bool treeIn = false;
                const int g0 = int(std::floor((r.x - reachR - 2.0f) / kTrunkCellM)), g1 = int(std::floor((r.x + reachR + 2.0f) / kTrunkCellM));
                const int h0 = int(std::floor((r.z - reachR - 2.0f) / kTrunkCellM)), h1 = int(std::floor((r.z + reachR + 2.0f) / kTrunkCellM));
                for (int gz = h0; gz <= h1 && !treeIn; ++gz)
                    for (int gx = g0; gx <= g1 && !treeIn; ++gx) {
                        const auto tg = trunkGrid_.find(cellKey(gx, gz));
                        if (tg == trunkGrid_.end()) continue;
                        for (int s : tg->second) {
                            const Trunk &tk = trunks_[size_t(s)];
                            const float ddx = tk.x - r.x, ddz = tk.z - r.z, rr = reachR + tk.r;
                            if (tk.r > 0.0f && ddx * ddx + ddz * ddz < rr * rr) {
                                treeIn = true;
                                break;
                            }
                        }
                    }
                if (treeIn) {
                    slots_[size_t(a.start + j)] = World::TreeSlot{};
                    continue;
                }
            }
            int top[3] = {-1, -1, -1};
            float err[3] = {1e30f, 1e30f, 1e30f};
            // (the boulder kinds' logs once a fill, the rock's own three once -- not three logs a KIND a rock: a 5,000-
            //  boulder region was ~8 ms of one frame, the hitch trace 2026-10-12)
            if (rockLogs.empty())
                for (int q = 0; q < int(kinds_.size()); ++q) {
                    const Kind &kk = kinds_[size_t(q)];
                    if (kk.group != kRockGroup || kk.lenM <= 0.0f) continue;
                    rockLogs.push_back({q, std::log(kk.lenM), std::log(std::max(kk.widM, 0.1f)), std::log(std::max(kk.hM, 0.1f)),
                                        kk.desertStone, kk.basaltStone});
                }
            const float lL = std::log(len), lW = std::log(wid), lH = std::log(high);
            // (the desert's stones where the desert is, the granite elsewhere -- GenBoulder::desert; the oasis's lava
            //  where the oasis is -- GenBoulder::basalt)
            bool desertStones = false, basaltStones = false;
            if (oasisAt(r.x, r.z))
                for (const RockLog &rl : rockLogs) basaltStones = basaltStones || rl.basalt;
            if (!basaltStones && desertAt(r.x, r.z))
                for (const RockLog &rl : rockLogs) desertStones = desertStones || rl.desert;
            for (const RockLog &rl : rockLogs) {
                if (rl.desert != desertStones || rl.basalt != basaltStones) continue;
                const int q = rl.q;
                const float e = std::fabs(rl.l - lL) + 0.7f * std::fabs(rl.w - lW) + std::fabs(rl.h - lH);
                for (int m = 0; m < 3; ++m)
                    if (e < err[m]) {
                        for (int n2 = 2; n2 > m; --n2) err[n2] = err[n2 - 1], top[n2] = top[n2 - 1];
                        err[m] = e, top[m] = q;
                        break;
                    }
            }
            if (top[0] < 0 || (v.cover(r.x, r.z) >> 4) == 5) {
                slots_[size_t(a.start + j)] = World::TreeSlot{};
                continue;
            }
            const uint32_t h = uint32_t(std::lround(r.x * 10.0f)) * 2654435761u ^ uint32_t(std::lround(r.z * 10.0f)) * 40503u;
            int pick = top[0];
            if (top[1] >= 0 && err[1] < err[0] + 0.25f && (h & 3u) == 1u) pick = top[1];
            if (top[2] >= 0 && err[2] < err[0] + 0.25f && (h & 3u) == 2u) pick = top[2];
            const Kind &kd = kinds_[size_t(pick)];
            const float yaw = float(r.sp) * (3.14159265f / 255.0f);
            const bool rockAlongX = std::fabs(std::cos(yaw)) >= std::fabs(std::sin(yaw));
            // turns 0 / 2 keep the model's axes, 1 / 3 swap x and z
            const bool swap = rockAlongX == kd.alongZ;
            World::TreeSlot &t = slots_[size_t(a.start + j)];
            t.model = kd.model;
            t.turn = uint8_t((swap ? 1 : 0) + ((h >> 8) & 1u) * 2);
            float y = 1e30f;
            const float ux = std::cos(yaw), uz = std::sin(yaw);
            for (int c4 = 0; c4 < 5; ++c4) {
                const float a2 = c4 == 4 ? 0.0f : ((c4 & 1) ? 0.4f : -0.4f) * len, b2 = c4 == 4 ? 0.0f : ((c4 & 2) ? 0.4f : -0.4f) * wid;
                y = std::min(y, float(v.heightM(r.x + ux * a2 - uz * b2, r.z + uz * a2 + ux * b2)));
            }
            // ...AND THE GROUND ROUND IT, not only under it (user 2026-10-12: "you have rocks sitting on baby rocks"):
            // the bare-earth DEM often keeps a lump where a big rock really stands, every sample under the footprint
            // landed on it, and the boulder sat on top -- the lump showing under it as a small rock. A ring just past
            // the footprint finds the real ground; the boulder goes down to it and swallows the lump.
            for (int c8 = 0; c8 < 8; ++c8) {
                const float ang = float(c8) * (3.14159265f / 4.0f);
                const float a2 = 0.75f * len * std::cos(ang), b2 = 0.75f * wid * std::sin(ang);
                y = std::min(y, float(v.heightM(r.x + ux * a2 - uz * b2, r.z + uz * a2 + ux * b2)));
            }
            // (...AND ON A BANK CUT DOWN TO THE WATER'S CURVE -- ClipGround::easedGroundM, water.bat's V2_BANK_CONE; user
            //  2026-11-30: "you smoothed the sand but not rocks" -- a boulder stood on the lidar over the cut)
            // (at the footprint's five points, as the lidar above -- its middle on a wet column, say, answers nothing)
            for (int c4 = 0; c4 < 5; ++c4) {
                const float a2 = c4 == 4 ? 0.0f : ((c4 & 1) ? 0.4f : -0.4f) * len, b2 = c4 == 4 ? 0.0f : ((c4 & 2) ? 0.4f : -0.4f) * wid;
                y = std::min(y, ClipGround::easedGroundM(r.x + ux * a2 - uz * b2, r.z + uz * a2 + ux * b2));
            }
            y = std::floor(y / ClipGround::kCell0) * ClipGround::kCell0 - float(kd.groundVox) * ClipGround::kCell0;
            const float hx = 0.5f * float(kd.sx) * VOXEL_M, hz = 0.5f * float(kd.sz) * VOXEL_M;
            const float c = kC[t.turn], s = kS[t.turn];
            // ON THE GROUND'S OWN GRID (user 2026-10-21, a close-up: "it looks like these voxels between the rock and
            // terrain are unaligned which is odd"): the corner was the lidar middle less half the model, anywhere --
            // its voxels sat at a fraction of a voxel to the columns round them. Snapped to the 10 cm columns (the
            // origin is on them, so local is too), as its height already is; a quarter turn keeps it on them. Where a
            // face now meets a column's face exactly, the model wins the tie (kGroundTieM, TraceRadiance.slang)
            const float cell = ClipGround::kCell0;
            t.x = std::round((float(double(r.x) - ground.originX) - (c * hx + s * hz)) / cell) * cell;
            t.z = std::round((float(double(r.z) - ground.originZ) - (-s * hx + c * hz)) / cell) * cell;
            t.y = ground.datumY + y;
            // ...ITS WORKED STATE: a boulder shot or struck before draws its own carved copy, or nothing once it
            // broke up (World::carveStreamTree / fellStreamTree, as the trees')
            {
                const int ts = a.start + j;
                if (slotTree_.size() < slots_.size()) slotTree_.resize(slots_.size());
                slotTree_[size_t(ts)] = TreeId{idKey(k, kRockIdBit), int32_t(i)};
                if (slotDesert_.size() < slots_.size()) slotDesert_.resize(slots_.size(), 0);
                slotDesert_[size_t(ts)] = desertAt(r.x, r.z) ? 1 : 0;
                const auto w = workedOf_.find(slotTree_[size_t(ts)]);
                if (w != workedOf_.end()) {
                    Worked &wk = worked_[size_t(w->second)];
                    wk.slot = ts;
                    if (wk.felled) t = World::TreeSlot{};
                    else if (wk.model >= 0) t.model = wk.model;
                } else if (fillSaved(ts, slotTree_[size_t(ts)], pick)) {
                    t = World::TreeSlot{};   // (broken up last time: the save keeps it gone)
                } else if (const int st = snowStageFor(worldSnow_, idKey(k, kRockIdBit), int32_t(i));
                           st >= 0 && snowModelAt(pick, st) >= 0 && !slotDesert_[size_t(ts)]) {
                    t.model = snowModelAt(pick, st);   // (the snow on it, as far as it has grown -- setWorldSnow)
                }
            }
            continue;
        }
        const int best = kindFor(r, layer);
        const Kind &kd = kinds_[size_t(best)];
        // EVERY TREE PLANTED AT LEAST 5 VOXELS DEEP (user 2026-10-11: "make sure all the trees are
        // atleast 5 voxels planted in the ground"): the lowest ground under its WHOLE trunk -- its
        // own radius (trunksNear's), not a fixed 30 cm, which a big trunk overhangs on a slope --
        // then the model sinks kPlantVox below that, so even its downhill side is in the ground.
        // The trunk's collider keeps the real ground (tk.y below). Shrubs and flowers unchanged.
        const float trunkR = std::clamp(0.012f * kd.hM, 0.08f, 0.6f);
        const float sampleR = layer == kTreeL ? std::max(0.3f, trunkR) : 0.3f;
        float y = 1e30f;
        for (int s = 0; s < 8; ++s) {
            // the four corners and the four sides of the trunk's square
            const float ox = s < 4 ? ((s & 1) ? sampleR : -sampleR) : (s == 4 ? sampleR : s == 5 ? -sampleR : 0.0f);
            const float oz = s < 4 ? ((s & 2) ? sampleR : -sampleR) : (s == 6 ? sampleR : s == 7 ? -sampleR : 0.0f);
            y = std::min(y, std::round(v.heightM(r.x + ox, r.z + oz) / ClipGround::kCell0) * ClipGround::kCell0);
        }
        // (...AND ON A BANK CUT DOWN TO THE WATER'S CURVE -- ClipGround::easedGroundM, water.bat's V2_BANK_CONE: a tree there
        //  stood on the lidar over the cut, floating. The lower of the two -- at its middle, and for all but a tree at the
        //  four corners of its square too: a stick or a log by the water has its middle on a wet column, which answers nothing)
        y = std::min(y, ClipGround::easedGroundM(r.x, r.z));
        if (layer != kTreeL)
            for (int s = 0; s < 4; ++s)
                y = std::min(y, ClipGround::easedGroundM(r.x + ((s & 1) ? sampleR : -sampleR), r.z + ((s & 2) ? sampleR : -sampleR)));
        const float groundY = y;
        static constexpr int kPlantVox = 5;
        if (layer == kTreeL) y -= float(kPlantVox) * VOXEL_M;
        // a FLY AGARIC's foot one voxel in the ground (the scan's stem ends at its ground line), so
        // no rounding of the ground leaves daylight under it
        if (layer == kMushL) y -= VOXEL_M;
        // a VEGETABLE's buried rows in the ground -- see vegPlanted -- under the ground AT ITS MIDDLE, not the
        // footprint's lowest corner (user 2026-10-20: "you have the entire carrot in the ground. let the carrot pop out
        // of the ground and show one layer or orange. same for the onion": on a slope the low corner sank it whole)
        if (layer == kFlowerL && r.group >= kFlowerGroup + kCarrotFlower && r.group < kFlowerGroup + kCarrotFlower + kVegKinds)
            y = std::round(v.heightM(r.x, r.z) / ClipGround::kCell0) * ClipGround::kCell0 -
                float(kVegBuryRows[r.group - (kFlowerGroup + kCarrotFlower)]) * VOXEL_M;
        // THE APPLES, CONES AND STICKS SIT ON THE GROUND AT THEIR MIDDLE (user 2026-11-21: "the apples ... are too far into
        // the ground"): the lowest of eight samples 30 cm round -- right for a shrub's spread -- buried a 30 cm apple on
        // any slope; these are small and solid, so the ground under their own middle
        if (r.group == kUnderGroup && stickOneOnFloor(int(r.sp))) {   // (stick_1 off the terrain -- user 2026-12-04)
            slots_[size_t(a.start + j)] = World::TreeSlot{};
            continue;
        }
        if (r.group == kUnderGroup) {
            const int pl = understorygen::plantOf(int(r.sp));
            if (pl == understorygen::kApples || pl == understorygen::kCones || pl == understorygen::kSticks)
                y = std::round(std::min(float(v.heightM(r.x, r.z)), ClipGround::easedGroundM(r.x, r.z)) / ClipGround::kCell0) *
                    ClipGround::kCell0;   // (...on the bank curve's cut too -- user 2026-11-30, "notice the floating branches")
        }
        // A BEEHIVE hangs on its tree's trunk (genMushrooms) -- and is not there while its tree is not:
        // the trees switched off, or that one felled (fellStreamed hides it as it falls)
        if (layer == kMushL && r.group == kHiveGroup) {
            if (!shown_[kTreeL] || hiveGone(TreeId{idKey(k, 0), int32_t(r.r)})) {
                slots_[size_t(a.start + j)] = World::TreeSlot{};
                continue;
            }
            y += r.h;
            // ...AGAINST ITS TREE'S BARK (user 2026-10-13: "the beehives are not connected to the trees. connect them"):
            // genMushrooms guessed the trunk's girth off the lidar height; the tree fill draws is known -- its kind
            // (kindFor), its turn and its planted foot, as the tree layer sets them -- so the hive's middle goes out
            // from the trunk's middle along the side that is bare wood at the hive's rows (Kind::bark), its own half
            // width past the bark, at its height over the tree's ground
            const auto tr = lay_[kTreeL].regions.find(k);
            bool onBark = false;
            if (tr != lay_[kTreeL].regions.end() && int(r.r) >= 0 && size_t(r.r) < tr->second.size()) {
                const Rec &tre = tr->second[size_t(r.r)];
                const Kind &tk = kinds_[size_t(kindFor(tre, kTreeL))];
                // NO HIVE ON A LITTLE TREE (user 2026-10-14: "try to avoid putting beehives on little baby trees"): the
                // lidar's height chose the tree, but the MODEL drawn for it (kindFor: nearest in height and crown) can be a
                // young one -- a hive on a tree drawn under kHiveMinTreeM (an aspen's under kHiveMinAspenM) is not hung
                if (tk.hM < (tk.group == kAspen ? kHiveMinAspenM : kHiveMinTreeM)) {
                    slots_[size_t(a.start + j)] = World::TreeSlot{};
                    continue;
                }
                const Kind &hk = kd;
                float tg = 1e30f;   // the tree's ground, as the tree layer finds it (its trunk's square, rounded)
                const float tR = std::max(0.3f, std::clamp(0.012f * tk.hM, 0.08f, 0.6f));
                for (int s8 = 0; s8 < 8; ++s8) {
                    const float ox = s8 < 4 ? ((s8 & 1) ? tR : -tR) : (s8 == 4 ? tR : s8 == 5 ? -tR : 0.0f);
                    const float oz = s8 < 4 ? ((s8 & 2) ? tR : -tR) : (s8 == 6 ? tR : s8 == 7 ? -tR : 0.0f);
                    tg = std::min(tg, std::round(v.heightM(tre.x + ox, tre.z + oz) / ClipGround::kCell0) * ClipGround::kCell0);
                }
                tg = std::min(tg, ClipGround::easedGroundM(tre.x, tre.z));   // (its plant on the bank curve's cut, as the plant's layer)
                const float foot = tg - 5.0f * VOXEL_M;   // (kPlantVox: the tree is planted 5 voxels deep)
                const float hy = tg + r.h;                // the hive's bottom
                const int row0 = int(std::floor((hy - foot) / VOXEL_M)), row1 = row0 + std::max(1, hk.sy) - 1;
                int side = -1, drop = 0;
                float reach = 1e30f;
                // the side whose bark reaches least over the hive's rows (no bough there); none -> the hive a row lower,
                // down its tree to bare wood (up to 3 m: a hive under the crown never hangs from air)
                for (; drop <= 30 && side < 0; ++drop) {
                    for (int d = 0; d < 4; ++d) {
                        float m = -1e9f;
                        bool wood = !tk.bark.empty();
                        for (int row = row0 - drop; row <= row1 - drop && wood; ++row) {
                            if (row < 0 || size_t(row) >= tk.bark.size() || tk.bark[size_t(row)][d] < -1e8f) wood = false;
                            else m = std::max(m, tk.bark[size_t(row)][d]);
                        }
                        if (wood && m < reach) reach = m, side = d;
                    }
                }
                if (side >= 0) --drop;   // (the loop stepped past the row it found)
                if (side >= 0) {
                    const int tt = int((uint32_t(std::lround(tre.x * 10.0f)) * 2654435761u ^ uint32_t(std::lround(tre.z * 10.0f))) >> 30);
                    const float mdx = side == 0 ? 1.0f : side == 1 ? -1.0f : 0.0f, mdz = side == 2 ? 1.0f : side == 3 ? -1.0f : 0.0f;
                    const float wdx = kC[tt] * mdx + kS[tt] * mdz, wdz = -kS[tt] * mdx + kC[tt] * mdz;   // (fill's corner turn)
                    hiveTurn = tt;   // the hive turned with its tree: its half widths along the world's axes are known
                    const float c2 = std::fabs(kC[tt]), s2 = std::fabs(kS[tt]);
                    const float halfX = 0.5f * VOXEL_M * (c2 * float(hk.sx) + s2 * float(hk.sz));
                    const float halfZ = 0.5f * VOXEL_M * (s2 * float(hk.sx) + c2 * float(hk.sz));
                    const float out = reach + (std::fabs(wdx) > 0.5f ? halfX : halfZ);
                    Rec &hr = lay_[kMushL].regions[k][size_t(i)];   // (r: the bees fly to it -- hivesNear)
                    hr.x = float(double(tre.x) + double(wdx * out));
                    hr.z = float(double(tre.z) + double(wdz * out));
                    y = hy - float(drop) * VOXEL_M;
                    ++hivesOnBark;
                    onBark = true;
                } else {
                    ++hivesGuessed;
                }
            }
            // ...AND NONE IN THE AIR (user 2026-11-02, a screenshot: "beehives not connected to the tree"): a hive that
            // found no bare wood on its tree (or no tree) used to stay where genMushrooms guessed -- off the lidar point by
            // a girth worked out from the height, which on a tree whose trunk the model does not stand where the guess
            // put it is a hive hanging in mid-air. Not hung at all now (the bees go only to hives that are drawn --
            // hivesNear skips an empty slot)
            if (!onBark) {
                slots_[size_t(a.start + j)] = World::TreeSlot{};
                continue;
            }
        }
        // A SPIDER WEB hangs ON ITS TREE OR BUSH (see enableWebs), and is gone while its plant is (the layer off, that
        // one felled); a web carved to nothing is gone by its own worked state (below). ANYWHERE ON IT (user 2026-10-21:
        // "put the web ON the tree in various locations. its not locked to one location like it is currently"): its own
        // hash picks a height -- from 30 cm off the ground to 60% of a tree (6 m at most), anywhere up a bush -- and a
        // side; the ring's edge goes one voxel into that side of the plant (Kind::bark) at the orb's middle row, its
        // +x out from there. A side that is a bough there (a tree's reach past kWebBarkMaxM), or air, is passed over for
        // the hash's next pick; none of a dozen fits, no web.
        if (layer == kMushL && r.group == kWebGroup) {
            bool placed = false;
            const bool onBush = r.h > 0.5f;
            const int hostL = onBush ? kShrubL : kTreeL;
            const auto tr = lay_[hostL].regions.find(k);
            if (shown_[hostL] && !treeGone(TreeId{idKey(k, onBush ? kShrubIdBit : 0), int32_t(r.r)}) &&
                tr != lay_[hostL].regions.end() && int(r.r) >= 0 && size_t(r.r) < tr->second.size()) {
                const Rec &tre = tr->second[size_t(r.r)];
                const Kind &tk = kinds_[size_t(kindFor(tre, hostL))];
                float tg = 1e30f;   // the plant's ground, as its layer finds it (as the hive's, above)
                const float tR = onBush ? 0.3f : std::max(0.3f, std::clamp(0.012f * tk.hM, 0.08f, 0.6f));
                for (int s8 = 0; s8 < 8; ++s8) {
                    const float ox = s8 < 4 ? ((s8 & 1) ? tR : -tR) : (s8 == 4 ? tR : s8 == 5 ? -tR : 0.0f);
                    const float oz = s8 < 4 ? ((s8 & 2) ? tR : -tR) : (s8 == 6 ? tR : s8 == 7 ? -tR : 0.0f);
                    tg = std::min(tg, std::round(v.heightM(tre.x + ox, tre.z + oz) / ClipGround::kCell0) * ClipGround::kCell0);
                }
                tg = std::min(tg, ClipGround::easedGroundM(tre.x, tre.z));   // (its plant on the bank curve's cut, as the plant's layer)
                const float foot = tg - 5.0f * VOXEL_M;   // (the plant is planted 5 voxels deep: row 5 is its ground)
                const int half = kd.sy / 2;               // the orb's middle row, over its bottom
                // IN THE FOLIAGE, NOT ON THE TRUNK (user 2026-10-21: "avoid having the spider webs on the trunks of trees. I
                // want them more in the leaves/foilage of the trees"): a tree's web hangs off the end of a BOUGH -- a row
                // whose wood reaches kWebLeafMinM..kWebLeafMaxM out (a bare trunk reads under kWebBarkMaxM), from 2 m up
                // to 70% of the tree (9 m at most) -- its ring's edge a voxel into the needles there
                // (...ON THE MAIN TRUNK AFTER ALL -- user 2026-11-30, a web hung off a thin limb beside a birch: "the cobweb is
                //  attached to a limb when it should be attached to the main trunk of the tree": a tree's web now goes on the
                //  bare trunk -- a row whose wood reaches kWebBarkMinM..kWebBarkMaxM out -- from 1 m to 3 m up, its ring's edge a
                //  voxel into the bark, as a beehive's)
                const int rowLo = onBush ? 5 + 3 + half : 5 + int(1.0f / VOXEL_M) + half;
                const int rowHi = onBush ? int(tk.bark.size()) - 2
                                         : std::min(int(tk.bark.size()) - 2, 5 + int(3.0f / VOXEL_M));
                // EVERY (row, side) IN RANGE THAT IS A BOUGH, and the web's own hash picks one of them (picking rows at
                // random missed: a conifer's boughs come in whorls, and most rows between them read bare trunk)
                std::vector<std::pair<int, int>> fits;
                const bool tallEnough = onBush || tk.hM >= kWebMinTreeH;   // (a little tree drawn for a tall lidar crown: none)
                for (int row = rowLo; tallEnough && row <= rowHi; ++row)
                    for (int side = 0; side < 4; ++side) {
                        if (size_t(row) >= tk.bark.size()) continue;
                        const float reach = tk.bark[size_t(row)][side];
                        if (reach < -1e8f) continue;   // (no wood at the middle there)
                        if (onBush ? (reach < 0.0f || reach > 2.5f) : (reach < kWebBarkMinM || reach > kWebBarkMaxM)) continue;
                        fits.push_back({row, side});
                    }
                if (!fits.empty()) {
                    const uint32_t hh = flHash(int(std::lround(tre.x * 10.0f)), int(std::lround(tre.z * 10.0f)), 0x0B1Bu + r.sp);
                    const int row = fits[size_t(hh % uint32_t(fits.size()))].first, side = fits[size_t(hh % uint32_t(fits.size()))].second;
                    const float reach = tk.bark[size_t(row)][side];
                    const int tt = int((uint32_t(std::lround(tre.x * 10.0f)) * 2654435761u ^ uint32_t(std::lround(tre.z * 10.0f))) >> 30);
                    const float mdx = side == 0 ? 1.0f : side == 1 ? -1.0f : 0.0f, mdz = side == 2 ? 1.0f : side == 3 ? -1.0f : 0.0f;
                    const float wdx = kC[tt] * mdx + kS[tt] * mdz, wdz = -kS[tt] * mdx + kC[tt] * mdz;   // (fill's corner turn)
                    int turn = -1;   // the web's turn: its model +x, (c, -s), out from the plant
                    for (int q = 0; q < 4; ++q)
                        if (std::fabs(kC[q] - wdx) < 0.5f && std::fabs(-kS[q] - wdz) < 0.5f) turn = q;
                    if (turn >= 0) {
                        const float out = std::max(0.0f, reach - VOXEL_M);   // the ring's edge, a voxel into the plant
                        const float across = float(kd.sx) * VOXEL_M;
                        Rec &wr = lay_[kMushL].regions[k][size_t(i)];   // (r: websNear reads its middle)
                        wr.x = float(double(tre.x) + double(wdx * (out + 0.5f * across)));
                        wr.z = float(double(tre.z) + double(wdz * (out + 0.5f * across)));
                        y = foot + float(row - half) * VOXEL_M;
                        hiveTurn = turn;
                        placed = true;
                    }
                }
            }
            {   // V2_WEB_COUNT: how many of the picks hang, and why the rest do not
                static const bool kCount = std::getenv("V2_WEB_COUNT") != nullptr;
                static long tried = 0, hung = 0;
                ++tried, hung += placed ? 1 : 0;
                if (kCount && (tried % 10) == 0) std::printf("  webs     fill: %ld of %ld picks hung%c", hung, tried, 10);
            }
            if (!placed) {
                slots_[size_t(a.start + j)] = World::TreeSlot{};
                continue;
            }
        }
        // A FLOWER ABOVE THE GRASS (2026-10-10: v1.6's flowers stood buried to the head in
        // the 20-50 cm strands): it stands on the blades round it -- the tallest of the 3 x 3
        // columns at its root, less one, so its stem's foot is among them. Where there are
        // no blades (dirt, duff) it stands on the ground as before.
        if (layer == kFlowerL) {
            const int64_t ci = int64_t(std::floor(r.x / ClipGround::kCell0)), cj = int64_t(std::floor(r.z / ClipGround::kCell0));
            uint32_t tall = 0;
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di) tall = std::max(tall, ground.strandAt(ci + di, cj + dj, v));
            if (tall > 1) y += float(tall - 1) * ClipGround::kCell0;
        }
        // NOTHING STANDS ON THE LAKE (2026-10-11, user: "Im seeing trees floating in the water:
        // remove them"): the DEM is hydro-flattened, so a lidar return over the water (a boat, a
        // buoy, spray) planted a tree on the lake's surface. Where the cover is water, the slot
        // stays empty -- trees, shrubs and flowers alike, and no trunk is kept.
        if ((v.cover(r.x, r.z) >> 4) == 5) {
            slots_[size_t(a.start + j)] = World::TreeSlot{};
            continue;
        }
        // ...NOR ON WATER THE BANK CURVE BROUGHT IN (V2_BANK_CONE -- user 2026-11-30, a stick floating off a shore: the water's
        //  smoothed edge is wet where the cover was land; what stands there, its middle in the water now, is not drawn)
        static const bool kConeOn = std::getenv("V2_BANK_CONE") && std::atoi(std::getenv("V2_BANK_CONE")) != 0;
        // (...ONLY A NEAR, WHOLE REGION'S, AND ONLY WITH WATER IN REACH IN ITS OWN VIEW -- user 2026-12-01's hitch watch: with
        //  the curve on, every crown of every region, 30 km off too, asked lakeTopVox, which reads the 1 m ground off the
        //  packed map where no near window holds it -- 50-635 ms a far region of 1-40 kept trees. The curve's water reaches
        //  ~10 m past the cover's: no water within 12 m in the view, no question)
        const auto coneWaterNear = [&]() {
            for (int dz = -12; dz <= 12; dz += 4)
                for (int dx = -12; dx <= 12; dx += 4)
                    if ((v.cover(r.x + double(dx), r.z + double(dz)) >> 4) == 5) return true;
            return false;
        };
        if (kConeOn && layer != kRockL && stepA <= 1 && coneWaterNear() &&
            ground.lakeTopVox(int(std::floor((double(r.x) - ground.originX) / ClipGround::kCell0)),
                              int(std::floor((double(r.z) - ground.originZ) / ClipGround::kCell0))) != ClipGround::kNoLake) {
            slots_[size_t(a.start + j)] = World::TreeSlot{};
            continue;
        }
        World::TreeSlot &t = slots_[size_t(a.start + j)];
        t.model = kd.model;
        // A PINE IN THE PEAKS' SNOW wears its snow-dressed copy (snowModel_), as v1.6's did -- ...AND ONE THE FALLING
        // SNOW HAS REACHED (setWorldSnow), by the same threshold
        // -- EVERY PLANT THAT HAS A COPY (a bush, a mushroom too -- user 2026-10-19: "100% of trees/bushes and mushrooms"),
        // by the id setWorldSnow reads back (slotTree_, below)
        {
            const bool dressed = size_t(best) < snowable_.size() && snowable_[size_t(best)];   // (made when it snows)
            const bool peak = layer == kTreeL && dressed && ground.peakSnowAt(v, r.x, r.z) >= 0.05f;
            if (slotPeakSnow_.size() < slots_.size()) slotPeakSnow_.resize(slots_.size(), 0);
            slotPeakSnow_[size_t(a.start + j)] = peak ? 1 : 0;
            const int64_t idBit = layer == kShrubL ? kShrubIdBit : layer == kMushL ? kWebIdBit : 0;
            const int st = snowStageFor(worldSnow_, idKey(k, idBit), int32_t(i));
            // (not on the desert's shrub land -- user 2026-10-24: "dont let it snow in the shrubland"; remembered for
            //  the slot, so setWorldSnow keeps it bare as the cover grows)
            if (slotDesert_.size() < slots_.size()) slotDesert_.resize(slots_.size(), 0);
            const bool desert = desertAt(r.x, r.z);
            slotDesert_[size_t(a.start + j)] = desert ? 1 : 0;
            if (peak && size_t(best) < peakModel_.size() && peakModel_[size_t(best)] >= 0) t.model = peakModel_[size_t(best)];
            else if (dressed && st >= 0 && snowModelAt(best, st) >= 0 && !desert) t.model = snowModelAt(best, st);
        }
        t.turn = uint8_t((uint32_t(std::lround(r.x * 10.0f)) * 2654435761u ^ uint32_t(std::lround(r.z * 10.0f))) >> 30);
        if (hiveTurn >= 0) t.turn = uint8_t(hiveTurn);   // (a hive on its bark: turned as its tree, see above)
        // the model's corner, so its middle stands on the trunk point after the turn
        // (...a far thinned tree as WIDE as the ones it stands for -- World::TreeSlot::wide: its middle still on the trunk)
        // (...and NOT wide everywhere else: the slot is a block another region had -- a far thinned one left its `wide`
        //  in it, and a near region's trees stood 8x wide and 1.6x tall, squares of giant red-brown trunks from the air --
        //  user 2026-11-13: "theres patches of red here")
        t.wide = 0;
        if (layer == kTreeL && stepA > 1) t.wide = uint8_t(std::min(255, thinLevel(stepA)));   // (in quarter steps)
        const float sw = World::TreeSlot::wideXZ(t.wide);
        const float hx = 0.5f * float(kd.sx) * VOXEL_M * sw, hz = 0.5f * float(kd.sz) * VOXEL_M * sw;
        const float c = kC[t.turn], s = kS[t.turn];
        t.x = float(double(r.x) - ground.originX) - (c * hx + s * hz);
        t.z = float(double(r.z) - ground.originZ) - (-s * hx + c * hz);
        t.y = ground.datumY + y;
        // ...AND IF IT HAS BEEN WORKED, as it was left: its own carved model, or gone (handleForSlot) -- a tree, or a
        // shrub bitten as a bush (kShrubIdBit, shrubsNear)
        const bool isWeb = layer == kMushL && r.group == kWebGroup;
        // ...A MUSHROOM TOO (shrubsNear): its id shares the web's bit -- one layer, so its index is its own
        const bool isShroom = layer == kMushL && r.group >= kMushGroup && r.group < kMushGroup + plantgen::kShKinds;
        // ...AND A FLOWER-LAYER PLANT THAT BITES (plantAlong): its id always; its worked state only where the region has
        // one (flowerWorked -- the rows may run on the pool, and the worked table is this thread's)
        const bool isBitFlower = layer == kFlowerL && kd.genKind == 3;
        if (isBitFlower && !flowerWorked) {
            slotTree_[size_t(a.start + j)] = TreeId{idKey(k, kFlowerIdBit), int32_t(i)};
        }
        bool growing = false;   // a felled tree's sapling stands here (see Worked::plantS): drawn, no trunk
        Worked *grower = nullptr;
        if (layer == kTreeL || layer == kShrubL || isWeb || isShroom || (isBitFlower && flowerWorked)) {
            const int ts = a.start + j;
            if (slotTree_.size() < slots_.size()) slotTree_.resize(slots_.size());
            slotTree_[size_t(ts)] = TreeId{idKey(k, layer == kShrubL ? kShrubIdBit : (isWeb || isShroom) ? kWebIdBit
                                                    : isBitFlower ? kFlowerIdBit : 0), int32_t(i)};
            auto w = workedOf_.find(slotTree_[size_t(ts)]);
            // (felled last time: the save keeps it gone, its trunk too -- or its sapling growing; a worked one now)
            if (w == workedOf_.end() && fillSaved(ts, slotTree_[size_t(ts)], best)) w = workedOf_.find(slotTree_[size_t(ts)]);
            if (w != workedOf_.end()) {
                Worked &wk = worked_[size_t(w->second)];
                wk.slot = ts;
                // ...GROWN WHILE IT WAS AWAY: the tree again, untouched (growTick lets the handle go)
                if (wk.felled && wk.plantS >= 0.0 && clockS() - wk.plantS >= regrowS()) {
                    workedOf_.erase(wk.id);   // (regrowTree's, with this fill drawing the tree and its trunk)
                    wk.id.i = -1;
                    wk.felled = false, wk.plantS = -1.0, wk.stage = -1, wk.slot = -1;
                } else if (wk.felled && wk.plantS >= 0.0) {
                    wk.was = t;   // (the tree as fill draws it: its corner, turn and foot, for the stage and the regrowth)
                    wk.stage = growStageAt(wk, clockS());
                    t = growSlot(wk, wk.stage);
                    growing = true, grower = &wk;
                } else if (wk.felled) {
                    t = World::TreeSlot{};
                    continue;   // no trunk either
                } else {
                    if (wk.model >= 0) t.model = wk.model;
                    // ...AND ONE COMING DOWN STAYS HIDDEN (-2: the stump's mesh on its way -- setTreeModel): a refill drew the
                    // whole tree back over the falling one
                    if (wk.model == -2) t.model = -1;
                }
            }
        }
        // ...AND ITS TRUNK, solid (see trunksNear) -- a tree's only: a shrub is pushed through
        if (layer != kTreeL) continue;
        Trunk &tk = trunks_[size_t(a.start + j)];
        tk.x = r.x, tk.z = r.z, tk.y = groundY;   // the trunk stands from the ground, not the planted foot
        // (at least a swing's height: half a sapling's height was under the chest, and the axe went over it -- user
        //  2026-10-12, "the axe is not working consistently on every tree"; /axetest found every miss a young pine)
        tk.top = groundY + std::max(0.5f * kd.hM, std::min(kd.hM, 2.2f));
        tk.r = trunkR;
        if (growing) {   // (a sapling: walked through, never cut -- its tree's trunk comes back with the tree)
            grower->trunkR = trunkR;
            tk.r = 0.0f;
            continue;
        }
        // A FAR THINNED REGION'S TRUNKS ARE NOT IN THE GRID (the streaming core, 2026-11-15: "slow fill (hand-over): 79
        // regions, pool 0.4 ms | trunks in 70.0 ms"). The grid is asked only round something near -- the player, an animal,
        // a bullet, a boulder being placed, the sway's 150 m -- and a region drawn every 2nd tree or coarser is past the
        // whole trees' radius (1.6 km on the Rockies' 50 km). But every far tree drawn had a cell of its own in it: a
        // million and a half nodes, hundreds of MB, and the table re-hashed whole each time it doubled -- the 70-110 ms
        // "tree fill" frames nothing in the fills explained, one as the loading screen lifts. Coming near, the region is
        // filled again whole and its trunks go in then. V2_CORE_OLD=1: every trunk, as before
        if (stepA > 1 && !farTrunksInGrid()) continue;
        const int64_t ck = cellKey(int(std::floor(r.x / kTrunkCellM)), int(std::floor(r.z / kTrunkCellM)));
        if (trunkOut) trunkOut->push_back({ck, a.start + j});
        else trunkGrid_[ck].push_back(a.start + j);
    }
    };
    static const bool kRowsSerial = std::getenv("V2_FILL_SERIAL") != nullptr || std::getenv("V2_CORE_OLD") != nullptr;
    if (layer == kFlowerL && a.n >= 512 && !kRowsSerial && !flowerWorked) {
        // (the side tables sized here, not inside a chunk)
        if (slotTree_.size() < slots_.size()) slotTree_.resize(slots_.size());
        if (slotPeakSnow_.size() < slots_.size()) slotPeakSnow_.resize(slots_.size(), 0);
        if (slotDesert_.size() < slots_.size()) slotDesert_.resize(slots_.size(), 0);
        constexpr int kChunk = 128;
        std::vector<int> chunks(size_t((a.n + kChunk - 1) / kChunk));
        for (size_t c = 0; c < chunks.size(); ++c) chunks[c] = int(c) * kChunk;
        std::for_each(std::execution::par, chunks.begin(), chunks.end(), [&](int j0) { rows(j0, std::min(a.n, j0 + kChunk)); });
    } else {
        rows(0, a.n);
    }
    static const bool kHiveProbe = std::getenv("V2_HIVE_PROBE") != nullptr;
    if (kHiveProbe && hivesOnBark + hivesGuessed > 0)
        std::printf("[hive] region fill: %d on their tree's bark, %d left where guessed (no bare wood at their rows)\n", hivesOnBark,
                    hivesGuessed), std::fflush(stdout);
}

// THE SNOW ON ANY PLANT OR STONE (snowDressKind): pgSnowDressed's rule for how deep it lies -- on every surface the sky
// sees, less under a thin shelter, none under a thick one -- held to `cap` voxels (a mushroom 1, a bush 2, a tree or a
// stone 3), and THE GROUND'S RULE FOR HOW IT COMES IN (snowPileRows -- user 2026-10-19: "it needs to accumulate the snow
// like the terrain does. same system"): at `cover` 0..1 a column's first voxel has come once cover passes its own
// moment (0..0.7), the rest of its depth row by row after -- the first voxels one column at a time. cover 1 is the
// whole depth. Only empty cells are put; nothing already there changes. Every stage is the same size (sz + cap), so it
// stands exactly where the bare one does. An empty model when its palette has no room for the white.
static VoxModel snowDress(const VoxModel &m, uint32_t seed, int cap) {
    VoxModel s;
    int row[3] = {0, 0, 0}, got = 0;   // three free palette entries: the rows' colours (kTreeSnowRgb)
    for (int i = 0; i < 255 && got < 3; ++i)
        if (!m.pal[size_t(i)][3]) row[got++] = i + 1;
    if (got < 3 || m.sx <= 0 || m.sy <= 0 || m.sz <= 0) return s;
    s.sx = m.sx, s.sy = m.sy, s.sz = m.sz + cap;
    s.pal = m.pal;
    for (int r = 0; r < 3; ++r) s.pal[size_t(row[r] - 1)] = {kTreeSnowRgb[r][0], kTreeSnowRgb[r][1], kTreeSnowRgb[r][2], 255};
    s.m.assign(size_t(s.sx) * s.sy * s.sz, 0);
    const size_t layer = size_t(m.sx) * m.sy;
    std::copy(m.m.begin(), m.m.begin() + ptrdiff_t(layer * size_t(m.sz)), s.m.begin());
    for (int y = 0; y < m.sy; ++y)
        for (int x = 0; x < m.sx; ++x) {
            int above = 0;
            for (int z = m.sz - 1; z >= 0; --z) {
                if (!m.at(x, y, z)) continue;
                if (z + 1 >= m.sz || !m.at(x, y, z + 1)) {
                    const float h = pinegen::pgHashF(pinegen::pgHash3(x, y, z, seed));
                    int depth = above == 0 ? (h < 0.35f ? 3 : h < 0.85f ? 2 : 1) : above <= 3 ? (h < 0.7f ? 1 : 0) : 0;
                    depth = std::min(depth, cap);
                    for (int k = 1; k <= depth; ++k) {
                        uint8_t &c = s.m[size_t(x) + size_t(y) * s.sx + size_t(z + k) * layer];
                        if (!c) c = uint8_t(row[k - 1]);
                    }
                }
                ++above;
            }
        }
    return s;
}

// A DRESSED COPY'S SNOW, ONLY AS FAR AS IT HAS COME at this cover: every voxel of the forced snow colours (kTreeSnowRgb,
// its row by which) whose moment (treeSnowMoment -- the tracer's own test, treeSnowHidden) the cover has not passed goes.
// The model's x, y are the mesh's x, z (toWorldWhole), so the same voxels the tracer hides are the ones taken.
static void stripSnowNotCome(VoxModel &m, float cover) {
    int rowOf[256];
    for (int e = 0; e < 256; ++e) rowOf[e] = -1;
    for (int e = 1; e <= 255; ++e)
        for (int r = 0; r < 3; ++r)
            if (m.pal[size_t(e - 1)][3] && m.pal[size_t(e - 1)][0] == kTreeSnowRgb[r][0] &&
                m.pal[size_t(e - 1)][1] == kTreeSnowRgb[r][1] && m.pal[size_t(e - 1)][2] == kTreeSnowRgb[r][2])
                rowOf[e] = r;
    const float at = cover * 196608.0f;
    const size_t layer = size_t(m.sx) * size_t(m.sy);
    for (int z = 0; z < m.sz; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x) {
                uint8_t &v = m.m[size_t(x) + size_t(y) * size_t(m.sx) + size_t(z) * layer];
                if (v && rowOf[v] >= 0 && !(at > float(treeSnowMoment(x, y, rowOf[v])))) v = 0;
            }
}

VoxModel treeSnowDressed(const VoxModel &m, uint32_t seed, int cap) { return snowDress(m, seed, cap); }
void forceTreeSnowColours(World &world) {
    for (int r = 0; r < 3; ++r)
        world.forceModelColour(kTreeSnowRgb[r][0], kTreeSnowRgb[r][1], kTreeSnowRgb[r][2], uint8_t(mat::SNOW_0 + r));
}

VoxModel TreeStream::snowDressKind(const Kind &k, int kindIx, const VoxModel &bare, int stage) const {
    (void)stage;   // (one copy: the whole depth -- the tracer shows it a voxel at a time)
    if (k.genKind == 0) return snowDress(bare, 0x5A0B0000u + uint32_t(k.genSlot), 3);   // (a pine: as generateModels)
    const int li = layerOfGroup(k.group);
    const int cap = li == kMushL ? 1 : li == kShrubL ? 2 : 3;
    return snowDress(bare, 0x5A0C0000u + uint32_t(kindIx), cap);
}

void TreeStream::addSnowStages(World &world, const VoxModel &bare, const Kind &k, int kindIx, const std::string &name,
                               const VoxModel *pre) {
    if (snowModel_.size() < size_t(kindIx) + 1) snowModel_.resize(size_t(kindIx) + 1, -1);
    if (snowStage_.size() < size_t(kindIx) + 1) {
        std::array<int, kSnowStages> none;
        none.fill(-1);
        snowStage_.resize(size_t(kindIx) + 1, none);
    }
    snowModel_[size_t(kindIx)] = -1;
    snowStage_[size_t(kindIx)].fill(-1);
    if (std::getenv("V2_TREE_SNOW") && std::atoi(std::getenv("V2_TREE_SNOW")) == 0) return;
    if (kindIx > kSnowKindMask) return;   // (past what a snowy kind's code can carry: it stays bare)
    // ...NOT MADE NOW: REMEMBERED, AND MADE WHEN THE SNOW COMES (2026-11-01 profile, user: "pursue all 4 bullet points"):
    // the snowy copies of every kind held 1.7 GB of the card's memory all session (9.23 -> 7.54 GB without them, measured
    // at the cabin) -- for the 5 minutes in 30 it snows. buildSnow makes them as it starts, releaseSnow gives them back
    // when the last of it has melted. A kind with no copy yet stays bare (setWorldSnow skips it) until its copy is made
    if (snowable_.size() < size_t(kindIx) + 1) snowable_.resize(size_t(kindIx) + 1, 0);
    snowable_[size_t(kindIx)] = 1;
    SnowRecipe &r = snowRecipe_[kindIx];
    r.bare = bare;
    r.name = name;
    r.pre.clear();
    if (pre) r.pre.assign(pre, pre + kSnowStages);
    (void)world, (void)k;
}

// ONE KIND'S SNOWY COPIES MADE (see addSnowStages: what it remembered) -- false: none could be
bool TreeStream::makeSnowKind(World &world, int kindIx, const VoxModel *dressed) {
    const auto it = snowRecipe_.find(kindIx);
    if (it == snowRecipe_.end() || kindIx < 0 || size_t(kindIx) >= kinds_.size()) return false;
    const SnowRecipe &r = it->second;
    const Kind &k = kinds_[size_t(kindIx)];
    if (!snowForced_) {   // its colours are the place's snow, and nothing else's (see kTreeSnowRgb)
        for (int c = 0; c < 3; ++c)
            world.forceModelColour(kTreeSnowRgb[c][0], kTreeSnowRgb[c][1], kTreeSnowRgb[c][2], uint8_t(mat::SNOW_0 + c));
        snowForced_ = true;
    }
    std::array<int, kSnowStages> got;
    got.fill(-1);
    for (int st = 0; st < kSnowStages; ++st) {
        VoxModel own;
        if (r.pre.empty() && !dressed) own = snowDressKind(k, kindIx, r.bare, st);
        const VoxModel &sm = !r.pre.empty() ? r.pre[size_t(st)] : dressed ? *dressed : own;
        int sx = 0, sy = 0, sz = 0;
        const int m = sm.sx > 0 ? world.addFlyerModel(sm, r.name + " snow " + std::to_string(st + 1), &sx, &sy, &sz,
                                                      /*keepVoxels=*/false, World::kLifeMatch, /*avoidFoliage=*/false)
                                : -1;
        if (m < 0 || sx != k.sx || sz != k.sz) {   // a footprint that moved would shift it: none at all
            for (int q = 0; q < st; ++q) world.releaseFlyerModel(got[size_t(q)]);
            if (m >= 0) world.releaseFlyerModel(m);
            snowable_[size_t(kindIx)] = 0;   // (never again)
            return false;
        }
        got[size_t(st)] = m;
    }
    snowStage_[size_t(kindIx)] = got;
    snowModel_[size_t(kindIx)] = got[kSnowStages - 1];
    for (int st = 0; st < kSnowStages; ++st) kindOfSnow_[got[size_t(st)]] = kindIx, stageOfSnow_[got[size_t(st)]] = st;
    return true;
}

// THE SNOWY COPY OF EVERY KIND STILL WITHOUT ONE, MADE ON WORKER THREADS (snowDressJob_): its voxels (snowDressKind -- or
// the pines' own, made with them) and its MESH, with the bare model's colour table and the snow's three rows pointed at
// mat::SNOW_0..2 (kTreeSnowRgb). Both read only what does not change while it snows; each lands in snowMesh_[kind]
void TreeStream::startSnowDress() {
    snowDressStarted_ = true;
    snowDressN_ = snowable_.size();
    snowMesh_.assign(snowDressN_, VoxMesh{});
    snowOverMesh_.assign(snowDressN_, VoxMesh{});
    snowDims_.assign(snowDressN_, {0, 0, 0});
    snowOverDims_.assign(snowDressN_, {0, 0, 0});
    snowFullTris_.assign(snowDressN_, 0), snowOverTris_.assign(snowDressN_, 0);
    snowMeasured_ = false;
    snowDressReady_.reset(new std::atomic<bool>[snowDressN_]);
    // NEAREST FIRST (see snowOrder_): each kind's nearest plant among the regions within kNearM of the eye (a region by its
    // middle -- the walk is the near regions' slots only, not the band's millions); the rest after, as they were
    {
        constexpr double kNearM = 2000.0;
        std::vector<float> nearD(snowDressN_, 1.0e30f);
        for (const int li : {kTreeL, kShrubL, kMushL, kRockL})
            for (const auto &kv : lay_[li].active) {
                const int rx = int(int32_t(kv.first >> 32)), rz = int(int32_t(uint32_t(kv.first)));
                const double d = std::hypot((rx + 0.5) * kRegionM - eyeX_, (rz + 0.5) * kRegionM - eyeZ_);
                if (d > kNearM) continue;
                for (int s = kv.second.start; s < kv.second.start + kv.second.n; ++s) {
                    if (s < 0 || size_t(s) >= slots_.size() || slots_[size_t(s)].model < 0) continue;
                    const int kind = kindOfDrawn(slots_[size_t(s)].model);
                    if (kind >= 0 && size_t(kind) < snowDressN_) nearD[size_t(kind)] = std::min(nearD[size_t(kind)], float(d));
                }
            }
        snowNearD_ = nearD;
        snowOrder_.resize(snowDressN_);
        for (size_t q = 0; q < snowDressN_; ++q) snowOrder_[q] = int(q);
        std::stable_sort(snowOrder_.begin(), snowOrder_.end(), [&](int a, int b) { return nearD[size_t(a)] < nearD[size_t(b)]; });
        int nearKinds = 0;
        for (size_t q = 0; q < snowDressN_; ++q) nearKinds += nearD[q] < 1.0e29f && snowable_[q];
        snowNearKinds_ = 0;
        while (size_t(snowNearKinds_) < snowOrder_.size() && nearD[size_t(snowOrder_[size_t(snowNearKinds_)])] < 1.0e29f) ++snowNearKinds_;
        std::printf("  snow     %d of %zu snowy kinds have plants within %.0f m -- dressed first%c", nearKinds, snowDressN_, kNearM, 10);
    }
    struct Todo { int q; std::vector<uint8_t> ids; };
    auto todo = std::make_shared<std::vector<Todo>>();
    for (size_t q = 0; q < snowDressN_; ++q) snowDressReady_[q].store(false, std::memory_order_relaxed);
    for (const int qi : snowOrder_) {
        const size_t q = size_t(qi);
        if (!snowable_[q] || (q < snowModel_.size() && snowModel_[q] >= 0)) continue;
        if (snowRecipe_.find(int(q)) == snowRecipe_.end() || q >= kinds_.size()) continue;
        const std::vector<uint8_t> *ids = (*worldForSnow_).flyerEntryIds(kinds_[q].model);
        if (!ids) continue;
        todo->push_back({int(q), *ids});   // (COPIED: flyers_ grows as the clones go in)
    }
    snowDressJob_ = std::async(std::launch::async, [this, todo]() {
        std::atomic<size_t> next{0};
        // (THREE, not every core but two -- measured 2026-11-20: twelve at full tilt starved the game's own threads)
        const unsigned nt = std::max(1u, std::min(3u, std::thread::hardware_concurrency() / 4u));
        std::vector<std::thread> ts;
        for (unsigned t = 0; t < nt; ++t)
            ts.emplace_back([&]() {
                for (size_t i; (i = next.fetch_add(1)) < todo->size();) {
                    Todo &td = (*todo)[i];
                    const int q = td.q;
                    const SnowRecipe &r = snowRecipe_.at(q);
                    VoxModel own;
                    if (r.pre.empty()) own = snowDressKind(kinds_[size_t(q)], q, r.bare, kSnowStages - 1);
                    const VoxModel &sm = r.pre.empty() ? own : r.pre[0];
                    if (sm.sx > 0) {
                        // the snow's rows: whichever entries hold its colours, to its materials
                        for (int e = 1; e <= 255; ++e)
                            for (int c = 0; c < 3; ++c)
                                if (sm.pal[size_t(e - 1)][3] && sm.pal[size_t(e - 1)][0] == kTreeSnowRgb[c][0] &&
                                    sm.pal[size_t(e - 1)][1] == kTreeSnowRgb[c][1] && sm.pal[size_t(e - 1)][2] == kTreeSnowRgb[c][2] &&
                                    size_t(e) < td.ids.size())
                                    td.ids[size_t(e)] = uint8_t(mat::SNOW_0 + c);
                        const VoxAsset a = toWorldWhole(sm);
                        snowDims_[size_t(q)] = {a.sx, a.sy, a.sz};
                        if (a.sx > 0) snowMesh_[size_t(q)] = meshAsset(a, td.ids, VOXEL_M);
                        snowFullTris_[size_t(q)] = snowMesh_[size_t(q)].triCount();
                        // ...AND ITS SNOW ALONE (the overlay -- see snowOverMesh_): the dressed copy less every voxel the bare
                        // model has (snowDress only ADDS, in empty cells above, so the rest is the bare tree exactly)
                        const VoxModel &b = r.bare;
                        if (b.sx == sm.sx && b.sy == sm.sy && b.sz <= sm.sz && b.m.size() == size_t(b.sx) * b.sy * b.sz) {
                            VoxModel ov = sm;
                            for (size_t c = 0; c < b.m.size(); ++c)
                                if (b.m[c]) ov.m[c] = 0;
                            const VoxAsset ao = toWorldWhole(ov);
                            snowOverDims_[size_t(q)] = {ao.sx, ao.sy, ao.sz};
                            // ...ITS FACES CUT FROM THE WHOLE COPY'S MESH, the snow's alone (user 2026-12-08, a boulder in the
                            //  snow: "theres black artifacting on top of this rock"): meshed by itself, every snow voxel kept
                            //  its face against the stone under it -- the same plane as the stone's own top -- and where the
                            //  snow had not come yet the tracer's skip past it (treeSnowHidden, 1e-4 m) took the stone's face
                            //  with it, the ray going on inside the rock: black. In the whole mesh a snow face against stone
                            //  or wood is never made (meshAsset: "the wood, the stone: always there")
                            if (ao.sx > 0) {
                                const VoxMesh &whole = snowMesh_[size_t(q)];
                                VoxMesh &om = snowOverMesh_[size_t(q)];
                                const size_t nq = whole.tri.size() / 2;
                                bool quads = whole.index.size() == nq * 6 && whole.position.size() == nq * 4;
                                for (size_t qi = 0; quads && qi < nq; ++qi)
                                    quads = whole.index[6 * qi] == 4 * qi && whole.index[6 * qi + 4] == 4 * qi + 2 &&
                                            whole.tri[2 * qi] == whole.tri[2 * qi + 1];
                                if (quads) {
                                    for (size_t qi = 0; qi < nq; ++qi) {
                                        const uint16_t pk = whole.tri[2 * qi];
                                        if (!isSnow(triMaterial(pk))) continue;
                                        const uint32_t b0 = uint32_t(om.position.size());
                                        om.position.insert(om.position.end(), whole.position.begin() + ptrdiff_t(4 * qi),
                                                           whole.position.begin() + ptrdiff_t(4 * qi + 4));
                                        for (int j = 0; j < 6; ++j) om.index.push_back(b0 + (whole.index[6 * qi + size_t(j)] - uint32_t(4 * qi)));
                                        om.tri.push_back(pk), om.tri.push_back(pk);
                                    }
                                } else
                                    om = meshAsset(ao, td.ids, VOXEL_M);   // (not quads as expected: as before)
                            }
                            snowOverTris_[size_t(q)] = snowOverMesh_[size_t(q)].triCount();
                        }
                    }
                    snowDressReady_[size_t(q)].store(true, std::memory_order_release);
                }
            });
        for (auto &t : ts) t.join();
    });
}

// THE TRIANGLE POOL'S ROOM FOR THE SNOWY COPIES, MADE AT LOAD (user 2026-11-22: "theres an initial hitch when turning on
// snow" -- the copies grew the pool mid-game: 168 ms in one frame). Every dressable kind's bare triangles, a third more
// for the snow's own voxels, on top of the streaming's room
void TreeStream::reserveSnowRoom(World &world) {
    if (!ok) return;
    size_t tris = 0;
    for (size_t q = 0; q < snowable_.size() && q < kinds_.size(); ++q)
        if (snowable_[q]) tris += world.flyerTris(kinds_[q].model);
    if (tris == 0) return;
    const size_t want = tris + tris / 3;
    const double mbBefore = double(world.poolBytes()) / (1024.0 * 1024.0);
    world.reserveTriHeadroom(want);
    world.holdTriRoom(kSnowHoldUnits);   // (the snow layers' own run -- World::holdTriRoom)
    std::printf("  snow     room for the snowy copies kept in the triangle pool: %.0f MB (%zu tris; pool %.0f -> %.0f MB)%c",
                double(want * sizeof(uint16_t)) / (1024.0 * 1024.0), tris, mbBefore,
                double(world.poolBytes()) / (1024.0 * 1024.0), 10);
}

int TreeStream::buildSnow(World &world, double budgetMs, double roomMB, double *usedMB) {
    if (usedMB) *usedMB = 0.0;
    if (!ok) return 0;
    worldForSnow_ = &world;
    if (!snowDressStarted_) startSnowDress();
    // MEASURED ONCE ALL ARE DRESSED (V2_SNOW_LOG): what the whole copies and the snow-alone overlays would take, by how
    // near each kind's nearest plant stands -- MB at kSnowBytesPerTri
    if (!snowMeasured_ && std::getenv("V2_SNOW_LOG") && snowDressJob_.valid() &&
        snowDressJob_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        snowMeasured_ = true;
        const double bands[5] = {150.0, 300.0, 600.0, 1000.0, 2000.0};
        for (const double R : bands) {
            int n = 0;
            double full = 0.0, over = 0.0;
            for (size_t q = 0; q < snowDressN_ && q < snowNearD_.size(); ++q)
                if (snowNearD_[q] <= R) ++n, full += double(snowFullTris_[q]), over += double(snowOverTris_[q]);
            std::printf("  snow     within %4.0f m: %3d kinds -- whole copies %6.0f MB, snow alone %6.0f MB%c", R, n,
                        full * kSnowBytesPerTri / 1048576.0, over * kSnowBytesPerTri / 1048576.0, 10);
        }
        double full = 0.0, over = 0.0;
        for (size_t q = 0; q < snowDressN_; ++q) full += double(snowFullTris_[q]), over += double(snowOverTris_[q]);
        std::printf("  snow     every kind: whole copies %.0f MB, snow alone %.0f MB%c", full * kSnowBytesPerTri / 1048576.0,
                    over * kSnowBytesPerTri / 1048576.0, 10);
    }
    // THE READY ONES AS CLONES OF THEIR BARE MODELS -- at most World::kLooseBuildsPerFrame a frame (the loose ring's)
    int made = 0;
    double cloneMs = 0.0;
    const auto c0 = std::chrono::steady_clock::now();
    // SHORT OF ROOM (roomMB >= 0 -- app_frame, under kSnowRoomGB free): no whole copies -- THE SNOW ALONE instead (user
    // 2026-11-25: 229 kinds near the cabin, room for 19 whole copies; "go ahead" with drawing the snow as a layer of its
    // own): one kind's snow-alone model a frame, the ones a plant within reach waits for first (overWant_), then the
    // ones near when it began; each only if its estimate fits what is left of roomMB. snowOverlayUpdate puts them on
    if (roomMB >= 0.0) {
        world.freeHeldTriRoom();   // (the run kept for them since the load: theirs now -- no growth as they go in)
        if (snowOver_.size() < snowDressN_) snowOver_.resize(snowDressN_, -1);
        if (overWant_.size() < snowDressN_) overWant_.resize(snowDressN_, 0);
        int madeO = 0;
        for (int pass = 0; pass < 2 && madeO == 0; ++pass)
            for (size_t oi = 0; oi < snowOrder_.size() && world.looseBuildsLeft() > 0 && madeO == 0; ++oi) {
                const size_t q = size_t(snowOrder_[oi]);
                if (q >= snowDressN_) continue;
                if (pass == 0 ? !overWant_[q] : !(q < snowNearD_.size() && snowNearD_[q] <= kOverOutM + 182.0)) continue;
                if (snowOver_[q] >= 0 || (q < snowModel_.size() && snowModel_[q] >= 0)) continue;
                if (!snowDressReady_[q].load(std::memory_order_acquire)) continue;
                if (snowOverMesh_[q].triCount() == 0) continue;
                const double estMB = double(snowOverMesh_[q].triCount()) * kSnowBytesPerTri / (1024.0 * 1024.0);
                if ((usedMB ? *usedMB : 0.0) + estMB > roomMB) continue;   // (a smaller one may still fit)
                // ...AND IN THE TRIANGLE POOL AS IT IS (never grown for it: a growth on a full card was a 243 ms frame),
                // kPoolKeepUnits left over for the streaming
                constexpr size_t kPoolKeepUnits = size_t(1) << 20;   // (2 MB)
                if (snowOverMesh_[q].tri.size() + kPoolKeepUnits > world.triPoolLargestFree()) {
                    if (!overPoolSaid_) {
                        overPoolSaid_ = true;
                        std::printf("  snow     the triangle pool has no room for more snow layers -- %zu kinds made, the rest stay bare%c",
                                    size_t(snowOverGen_), 10);
                    }
                    continue;
                }
                const Kind &k = kinds_[q];
                const std::array<int, 3> d = snowOverDims_[q];
                if (d[0] != k.sx || d[2] != k.sz) {   // (a footprint that moved would shift it: none)
                    snowOverMesh_[q] = VoxMesh{};
                    continue;
                }
                const int m = world.cloneFlyerMesh(k.model, snowOverMesh_[q], d[0], d[1], d[2]);
                if (m < 0) continue;
                snowOverMesh_[q] = VoxMesh{};
                snowOver_[q] = m;
                overWant_[q] = 0;
                ++snowOverGen_;
                if (usedMB) *usedMB += estMB;
                ++madeO;
            }
        if (madeO) {
            world.requestTlasRebuild();
            snowNext_ = std::max<size_t>(snowNext_, 1);
        }
        return 0;   // (no whole copy: nothing for setWorldSnow to turn)
    }
    for (size_t oi = 0; oi < snowOrder_.size() && world.looseBuildsLeft() > 0; ++oi) {
        const size_t q = size_t(snowOrder_[oi]);   // (nearest first -- see snowOrder_)
        if (q >= snowable_.size() || q >= snowDressN_) continue;
        // (AND ~5 ms A FRAME: a big tree's clone -- its triangles up, its structure recorded -- is up to ~16 ms; 24 of
        //  them were a 170-380 ms frame)
        // (budgetMs 0: ONE a frame -- the card is short of room, 2026-11-22; see app_frame's kSnowSlowGB)
        if (made > 0 && (budgetMs <= 0.0 ||
                         std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - c0).count() > 5.0))
            break;
        if (!snowable_[q] || (q < snowModel_.size() && snowModel_[q] >= 0)) continue;
        if (!snowDressReady_[q].load(std::memory_order_acquire)) continue;
        const double estMB = double(snowMesh_[q].triCount()) * kSnowBytesPerTri / (1024.0 * 1024.0);
        const Kind &k = kinds_[q];
        const std::array<int, 3> d = snowDims_[q];
        int m = -1;
        if (snowMesh_[q].triCount() > 0 && d[0] == k.sx && d[2] == k.sz)   // (a footprint that moved would shift it: none)
            m = world.cloneFlyerMesh(k.model, snowMesh_[q], d[0], d[1], d[2]);
        snowMesh_[q] = VoxMesh{};
        if (m < 0) {
            snowable_[q] = 0;   // (never again)
            continue;
        }
        std::array<int, kSnowStages> got;
        got.fill(m);
        snowStage_[q] = got;
        snowModel_[q] = m;
        kindOfSnow_[m] = int(q), stageOfSnow_[m] = kSnowStages - 1;
        if (usedMB) *usedMB += estMB;
        ++made;
    }
    cloneMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - c0).count();
    if (made) {
        world.requestTlasRebuild();
        snowNext_ = std::max<size_t>(snowNext_, 1);
        if (std::getenv("V2_SNOW_LOG"))
            std::printf("  snow     %d snowy cop%s put in as clones, %.1f ms%c", made, made == 1 ? "y" : "ies", cloneMs, 10);
    }
    return made;
}

// THE SNOW ALONE, PUT ON AND TAKEN OFF (see snowOver_). By region: a region of the tree, shrub, mushroom or stone layer
// whose middle comes within kOverInM gets a layer on each plant showing its bare model (an open kit closed first: a snowy
// plant stands still), from the piece pool; it comes off when the region goes, is refilled, or passes kOverOutM. A plant
// whose model changes (cut, bitten, felled, regrown, worn as a whole copy) loses its layer the next frame. lain 0: all off
int TreeStream::snowOverlayUpdate(World &world, float lain) {
    if (!ok) return 0;
    std::vector<std::pair<int, int>> dirty;
    auto takeOff = [&](const std::array<int, 3> &p) {
        freePieces(p[1], 1);
        dirty.push_back({p[1], p[1] + 1});
        overSrc_.erase(p[0]);
    };
    auto flush = [&]() {
        if (dirty.empty()) return;
        std::sort(dirty.begin(), dirty.end());
        std::vector<std::pair<int, int>> merged;
        for (const auto &r : dirty)
            if (!merged.empty() && r.first <= merged.back().second) merged.back().second = std::max(merged.back().second, r.second);
            else merged.push_back(r);
        world.setTreeBand(slots_, merged, false, /*soft=*/true);
    };
    if (lain <= 0.0f || snowOver_.empty()) {
        // (a few thousand a frame, as they went on -- the 11-25 test: all 8,190 off in one frame was a 63 ms frame)
        int off = 0;
        for (auto it = overRuns_.begin(); it != overRuns_.end() && off < kOverAddPerFrame;) {
            auto &ps = it->second.pairs;
            while (!ps.empty() && off < kOverAddPerFrame) takeOff(ps.back()), ps.pop_back(), ++off;
            if (ps.empty()) it = overRuns_.erase(it);
            else ++it;
        }
        flush();
        return int(overSrc_.size());
    }
    const double kInM = kOverInM, kOutM = kOverOutM;
    auto regionD = [&](int64_t k) {
        const int rx = int(int32_t(k >> 32)), rz = int(int32_t(uint32_t(k)));
        return std::hypot((rx + 0.5) * kRegionM - eyeX_, (rz + 0.5) * kRegionM - eyeZ_);
    };
    ++overTick_;
    bool runGone = false;
    // 1. RUNS THAT GO: the region gone, refilled (its run moved) or out of reach
    for (auto it = overRuns_.begin(); it != overRuns_.end();) {
        const Layer &L = lay_[it->first.first];
        const auto a = L.active.find(it->first.second);
        const bool keep = a != L.active.end() && a->second.start == it->second.start && a->second.n == it->second.n &&
                          regionD(it->first.second) <= kOutM;
        if (keep) { ++it; continue; }
        for (const auto &p : it->second.pairs) takeOff(p);
        it = overRuns_.erase(it);
        runGone = true;
    }
    // 2. PLANTS THAT CHANGED: its slot no longer shows the model it had (cut, regrown, a whole copy, a kit opened by hand)
    //    -- one run in four a frame, in turn (a cut tree's snow goes within a few frames)
    size_t ri = 0;
    for (auto &kv : overRuns_) {
        if ((ri++ + overCheckAt_) % 4 != 0) continue;
        auto &ps = kv.second.pairs;
        for (size_t i = 0; i < ps.size();) {
            const int s = ps[i][0];
            if (slots_[size_t(s)].model == ps[i][2] && findHandle(s) < 0) { ++i; continue; }
            takeOff(ps[i]);
            ps[i] = ps.back(), ps.pop_back();
            kv.second.partial = true;   // (walk it again: the plant may want one back -- a bare model regrown)
            kv.second.gen = -2;         // (...at the next walk)
        }
    }
    ++overCheckAt_;
    // 3. RUNS THAT COME (nearest first) and runs a newer model may cover more of -- a few thousand layers a frame. Only
    //    when something may have changed: the eye moved kOverScanM, a model came, a run went, the last walk stopped short,
    //    or every 8th frame
    const bool scan = runGone || snowOverGen_ != overScanGen_ || bandGen_ != overScanBand_ || overTick_ % 120 == 0 ||
                      std::hypot(eyeX_ - overScanX_, eyeZ_ - overScanZ_) > kOverScanM;
    if (!scan) {
        flush();
        return int(overSrc_.size());
    }
    overScanGen_ = snowOverGen_, overScanBand_ = bandGen_, overScanX_ = eyeX_, overScanZ_ = eyeZ_;
    struct Want { double d; int li; int64_t k; };
    std::vector<Want> want;
    for (const int li : {kTreeL, kShrubL, kMushL, kRockL}) {
        if (!lay_[li].on || !shown_[li]) continue;
        for (const auto &kv : lay_[li].active) {
            const double d = regionD(kv.first);
            if (d > kInM) continue;
            const auto r = overRuns_.find({li, kv.first});
            if (r != overRuns_.end() && !(r->second.partial && r->second.gen != snowOverGen_)) continue;
            want.push_back({d, li, kv.first});
        }
    }
    std::sort(want.begin(), want.end(), [](const Want &a, const Want &b) { return a.d < b.d; });
    if (overWant_.size() < snowOver_.size()) overWant_.resize(snowOver_.size(), 0);
    int added = 0;
    bool poolFull = false;
    for (const Want &w : want) {
        if (added >= kOverAddPerFrame || poolFull) {
            if (!poolFull) overScanGen_ = -1;   // (stopped short: walk again next frame -- not when the pool is full)
            break;
        }
        const Active &a = lay_[w.li].active.at(w.k);
        OverRun &run = overRuns_[{w.li, w.k}];
        if (run.gen < 0) run.start = a.start, run.n = a.n;
        run.gen = snowOverGen_;
        run.partial = false;
        for (int s = a.start; s < a.start + a.n; ++s) {
            if (s < 0 || size_t(s) >= slots_.size() || overSrc_.count(s)) continue;
            if (size_t(s) >= slotTree_.size() || slotTree_[size_t(s)].i < 0) continue;
            if (size_t(s) < slotPeakSnow_.size() && slotPeakSnow_[size_t(s)]) continue;   // (the peaks' own: always snowy)
            if (size_t(s) < slotDesert_.size() && slotDesert_[size_t(s)]) continue;       // (the desert's shrub land: bare)
            if (findHandle(s) >= 0) continue;                                              // (worked: as it was left)
            World::TreeSlot &sl = slots_[size_t(s)];
            // its kit closed: the whole model back in its slot (a snowy plant stands still)
            if (const auto op = open_.find(s); op != open_.end()) {
                freePieces(op->second.start, op->second.n);
                dirty.push_back({op->second.start, op->second.start + op->second.n});
                sl.model = op->second.full;
                dirty.push_back({s, s + 1});
                open_.erase(op);
            }
            if (const auto so = shrubOpen_.find(s); so != shrubOpen_.end()) {
                freePieces(so->second.start, so->second.n);
                dirty.push_back({so->second.start, so->second.start + so->second.n});
                sl.model = so->second.full;
                dirty.push_back({s, s + 1});
                shrubOpen_.erase(so);
            }
            if (sl.model < 0) continue;
            const auto km = kindOfModel_.find(sl.model);
            if (km == kindOfModel_.end() || km->second < 0 || sl.model != kinds_[size_t(km->second)].model) continue;   // (bare only)
            const size_t kind = size_t(km->second);
            if (kind >= snowOver_.size() || snowOver_[kind] < 0) {
                if (kind < overWant_.size() && kind < snowable_.size() && snowable_[kind]) overWant_[kind] = 1, run.partial = true;
                continue;
            }
            const int p = allocPieces(1);
            if (p < 0) {
                poolFull = true;
                run.partial = true;
                break;
            }
            World::TreeSlot o = sl;
            o.model = snowOver_[kind];
            slots_[size_t(p)] = o;
            dirty.push_back({p, p + 1});
            run.pairs.push_back({s, p, sl.model});
            overSrc_.insert(s);
            ++added;
        }
    }
    if (poolFull && !overPoolFullSaid_) {
        overPoolFullSaid_ = true;
        std::printf("  snow     the piece pool is full: %zu plants wear a snow layer, the rest past them stay bare%c", overSrc_.size(), 10);
    }
    flush();
    return int(overSrc_.size());
}

// WHEN THE LAST OF IT HAS MELTED: every snowy copy given back (World::releaseFlyerModel -- frames later, nothing draws it
// by then). Not while any slot still wears one (a pass still to come, a worked plant left as it was): false, ask again
bool TreeStream::releaseSnow(World &world) {
    if (!ok) return false;
    if (!overRuns_.empty()) return false;   // (snowOverlayUpdate takes the snow layers off first, with lain 0)
    {   // the snow-alone models (snowOver_): nothing wears one now -- given back kReleasePerCall a call (the 11-25 test:
        // 194 at once, with the meshes freed, was an 80 ms frame); false until the last has gone
        constexpr int kReleasePerCall = 24;
        int freedO = 0;
        for (int &m : snowOver_)
            if (m >= 0 && freedO < kReleasePerCall) world.releaseFlyerModel(m), m = -1, ++freedO;
        overReleased_ += freedO;
        bool left = false;
        for (const int m : snowOver_) left = left || m >= 0;
        if (left) return false;
        if (overReleased_) std::printf("  snow     melted: %d snow-alone model%s given back%c", overReleased_, overReleased_ == 1 ? "" : "s", 10);
        overReleased_ = 0;
        snowOver_.clear(), overWant_.clear(), overSrc_.clear(), overPoolFullSaid_ = false, overPoolSaid_ = false;
        world.holdTriRoom(kSnowHoldUnits);   // (kept for the next snowfall, if a run that long is free)
    }
    if (snowDressJob_.valid()) {   // (the workers finish first -- they write into snowDressed_)
        if (snowDressJob_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        snowDressJob_.get();
    }
    if (snowDressStarted_) {
        snowDressStarted_ = false;
        // (the meshes left -- hundreds of MB of the PC's memory -- freed on a thread of their own, not in the frame)
        std::thread([a = std::move(snowMesh_), b = std::move(snowOverMesh_)]() mutable { a.clear(), b.clear(); }).detach();
        snowMesh_ = {}, snowOverMesh_ = {};
        snowDims_.clear(), snowOverDims_.clear();
        snowDressReady_.reset(), snowDressN_ = 0, snowOrder_.clear();
    }
    if (snowNext_ == 0) return false;
    for (const World::TreeSlot &sl : slots_)
        if (sl.model >= 0) {
            const auto ss = stageOfSnow_.find(sl.model);
            if (ss != stageOfSnow_.end() && ss->second != kPeakStage) return false;
        }
    int freed = 0;
    for (size_t q = 0; q < snowStage_.size(); ++q)
        for (int st = 0; st < kSnowStages; ++st) {
            const int m = snowStage_[q][size_t(st)];
            if (m < 0) continue;
            world.releaseFlyerModel(m);
            kindOfSnow_.erase(m), stageOfSnow_.erase(m);
            snowStage_[q][size_t(st)] = -1;
            ++freed;
        }
    for (int &m : snowModel_) m = -1;
    snowNext_ = 0;
    snowSharePrev_ = -1.0f;   // (the next snowfall walks every slot once)
    snowWalkOn_ = false, snowWalk_.clear(), snowWalkDirty_.clear();
    std::printf("  snow     melted: %d snowy cop%s given back%c", freed, freed == 1 ? "y" : "ies", 10);
    std::fflush(stdout);
    return true;
}

int TreeStream::snowModelAt(int kind, int stage) const {
    if (stage == kPeakStage) return kind >= 0 && size_t(kind) < peakModel_.size() ? peakModel_[size_t(kind)] : -1;
    if (kind < 0 || size_t(kind) >= snowStage_.size() || stage < 0 || stage >= kSnowStages) return -1;
    return snowStage_[size_t(kind)][size_t(stage)];
}

// THE COPY A PLANT OR STONE WEARS AT THIS MUCH SNOW: its dressed one as soon as any snow lies -- every voxel of that
// snow hidden until the cover reaches it (treeSnowHidden in TraceRadiance.slang), so it comes in one voxel at a time
// ...EACH PLANT AT ITS OWN SHARE OF THE LYING SNOW (user 2026-11-01: "when the game snows, the game crashes" -- the game
// died on a GPU fault: every dressable plant took its snowy copy the moment ANY snow lay, and gave it back the moment the
// last melted, ~1.5 M slots re-published in one frame with the video memory near full; "the trees are turning black" came
// with it). Now a plant's turn is a hash of its id between kSnowTurnLo and kSnowTurnHi of the lain share -- the wood
// dresses as the snow comes and undresses as it goes, a few percent of it each step (setWorldSnow, also capped a call)
static constexpr float kSnowTurnLo = 0.02f, kSnowTurnHi = 0.30f;
static float snowTurnOf(int64_t idK, int32_t idI) {
    uint64_t h = uint64_t(idK) * 0x9E3779B97F4A7C15ull ^ uint64_t(uint32_t(idI)) * 0xC2B2AE3D27D4EB4Full;
    h ^= h >> 31, h *= 0xBF58476D1CE4E5B9ull, h ^= h >> 29;
    return kSnowTurnLo + (kSnowTurnHi - kSnowTurnLo) * float(h >> 40) / float(1ull << 24);
}
int TreeStream::snowStageFor(float share, int64_t idK, int32_t idI) const {
    return share > snowTurnOf(idK, idI) ? 0 : -1;
}

int TreeStream::kindOfDrawn(int model, bool *snowy, int *stage) const {
    if (snowy) *snowy = false;
    if (stage) *stage = -1;
    if (const auto km = kindOfModel_.find(model); km != kindOfModel_.end()) return km->second;
    if (const auto ks = kindOfSnow_.find(model); ks != kindOfSnow_.end()) {
        if (snowy) *snowy = true;
        if (stage) {
            const auto ss = stageOfSnow_.find(model);
            *stage = ss != stageOfSnow_.end() ? ss->second : kSnowStages - 1;
        }
        return ks->second;
    }
    return -1;
}

// THE AXE ON A SNOWY TREE (kindOfDrawn, kindOfSnow_): a snow stage is kept out of kindOfModel_
// (no flutter kit, no perch), and without this its trunk carried no tree and the axe did nothing to it
// (user 2026-10-12: "the axe isnt working any more on trees"). The carve regrows it SNOW-DRESSED (kSnowKindBit), so
// the first blow no longer knocks its snow off (user 2026-10-13).

void TreeStream::trunksNear(double wx, double wz, float radiusM, double originX, double originZ, float datumY,
                            std::vector<Solid> *out) const {
    if (!ok || trunkGrid_.empty()) return;
    const int c0 = int(std::floor((wx - radiusM) / kTrunkCellM)), c1 = int(std::floor((wx + radiusM) / kTrunkCellM));
    const int d0 = int(std::floor((wz - radiusM) / kTrunkCellM)), d1 = int(std::floor((wz + radiusM) / kTrunkCellM));
    for (int cz = d0; cz <= d1; ++cz)
        for (int cx = c0; cx <= c1; ++cx) {
            const auto it = trunkGrid_.find(cellKey(cx, cz));
            if (it == trunkGrid_.end()) continue;
            for (int s : it->second) {
                const Trunk &t = trunks_[size_t(s)];
                const double dx = double(t.x) - wx, dz = double(t.z) - wz;
                if (dx * dx + dz * dz > double(radiusM + t.r) * double(radiusM + t.r)) continue;
                Solid so;
                so.cx = float(double(t.x) - originX);
                so.cz = float(double(t.z) - originZ);
                so.hx = so.hz = t.r;
                so.top = datumY + t.top;
                so.standable = false;
                // WHICH TREE, for the axe (handleForSlot): its slot, and the model's placement -- the
                // slot's corner and quarter turn ARE solidWorldSpace's (see crownsNear). modelKind
                // stays -1: these are not chunk decor, and nothing may look them up as such.
                const World::TreeSlot &sl = slots_[size_t(s)];
                // ON JOLT A TREE WITH NOTHING LEFT OF IT IS NO TRUNK (user 2026-11-26, pictures of chunks hanging in the air
                // beside the trees): its stump cut through (fellStreamed -- "nothing left standing"), its trunk entry still
                // stood until the region was filled again, half the tree's height, invisible -- and pieces lay on it. A
                // sapling growing in its place is drawn, and keeps its trunk. (Plain static: blink takes it; earth.bat as was.)
                static int joltOn = -1;
                if (joltOn < 0) {
                    const char *e = std::getenv("V2_JOLT");
                    joltOn = (e && std::atoi(e) != 0) ? 1 : 0;
                }
                if (joltOn == 1 && sl.model < 0) {
                    const int hg = findHandle(s);
                    if (hg >= 0 && worked_[size_t(hg)].felled) continue;
                }
                int kind = -1;
                bool snowy = false;   // (its snow-dressed copy drawn -- kSnowKindBit, at its stage)
                int snowStageOut = -1;
                {
                    int stage = -1;
                    kind = kindOfDrawn(sl.model, &snowy, &stage);
                    if (kind >= 0 && snowy) snowStageOut = stage;
                    else if (const int h = findHandle(s); kind < 0 && h >= 0)
                        kind = worked_[size_t(h)].kind, snowy = worked_[size_t(h)].snow, snowStageOut = worked_[size_t(h)].snowStage;
                }
                if (kind >= 0 && kinds_[size_t(kind)].genKind >= 0) {
                    const Kind &kd = kinds_[size_t(kind)];
                    so.ownerChunk = World::kStreamTreeOwner;
                    so.decorSlot = int32_t(s);
                    so.modelIndex = int16_t(snowCode(kind, snowy ? std::max(snowStageOut, 0) : -1));
                    so.tx = sl.x, so.tz = sl.z;
                    so.yaw = uint8_t(sl.turn & 3u);
                    so.baseY = sl.y;
                    so.msx = int16_t(kd.sx), so.msz = int16_t(kd.sz), so.vsy = int16_t(kd.sy);
                }
                out->push_back(so);
            }
        }
}

void TreeStream::setWorldSnow(World &world, float share, bool full) {
    worldSnow_ = share;
    if (!ok) return;
    // A NEW WALK (or a full one asked): the active ranges now, and -- not `full` -- only the slots whose turn lies between
    // the share last applied and this one (a slot's stage is share > its turn: every other is skipped on its hash alone).
    // A walk under way keeps ITS share until it ends (the lay creeps on every frame -- restarted each time it never would)
    if (!snowWalkOn_ || full) {
        snowWalkInc_ = !full && snowSharePrev_ >= 0.0f;
        snowWalkLo_ = std::min(snowSharePrev_, share), snowWalkHi_ = std::max(snowSharePrev_, share);
        snowWalkShare_ = share;
        snowWalk_.clear();
        for (const int li : {kTreeL, kShrubL, kMushL, kRockL})
            for (const auto &kv : lay_[li].active) snowWalk_.push_back({kv.second.start, kv.second.start + kv.second.n});
        snowWalkAt_ = 0;
        snowWalkS_ = snowWalk_.empty() ? 0 : snowWalk_[0].first;
        snowWalkOn_ = true;
    }
    const float walkShare = snowWalkShare_;
    std::vector<std::pair<int, int>> &dirty = snowWalkDirty_;
    int turned = 0, seen = 0, worked = 0;
    const auto body = [&](int s) {
        if (s < 0 || size_t(s) >= slots_.size() || size_t(s) >= slotTree_.size() || slotTree_[size_t(s)].i < 0) return;
        if (snowWalkInc_) {
            const float turn = snowTurnOf(slotTree_[size_t(s)].k, slotTree_[size_t(s)].i);
            if (turn < snowWalkLo_ || turn >= snowWalkHi_) return;
        }
        if (size_t(s) < slotPeakSnow_.size() && slotPeakSnow_[size_t(s)]) return;   // (the peaks' own: always)
        if (findHandle(s) >= 0) { ++worked; return; }                              // (worked: as it was left)
        World::TreeSlot &sl = slots_[size_t(s)];
        // its plant: drawn whole, drawn snowy, or open as a kit (the kit's base in its slot -- open_, shrubOpen_)
        const auto op = open_.find(s);
        const auto so = shrubOpen_.find(s);
        const int drawn = op != open_.end() ? op->second.full : so != shrubOpen_.end() ? so->second.full : sl.model;
        if (drawn < 0) return;
        int stage = -1;
        const int kind = kindOfDrawn(drawn, nullptr, &stage);
        if (kind < 0 || snowModelAt(kind, kSnowStages - 1) < 0) return;
        ++seen;
        // (the desert's shrub land stays bare -- slotDesert_, fill)
        const bool bare = size_t(s) < slotDesert_.size() && slotDesert_[size_t(s)];
        const int want = bare ? -1 : snowStageFor(walkShare, slotTree_[size_t(s)].k, slotTree_[size_t(s)].i);
        if (want == stage) return;
        // the kit closes: a snowy plant stands still (flutterOpenClose / shrubOpenClose never open one)
        if (op != open_.end()) {
            freePieces(op->second.start, op->second.n);
            dirty.push_back({op->second.start, op->second.start + op->second.n});
            open_.erase(op);
        }
        if (so != shrubOpen_.end()) {
            freePieces(so->second.start, so->second.n);
            dirty.push_back({so->second.start, so->second.start + so->second.n});
            shrubOpen_.erase(so);
        }
        sl.model = want >= 0 ? snowModelAt(kind, want) : kinds_[size_t(kind)].model;
        dirty.push_back({s, s + 1});
        ++turned;
    };
    // ~kWalkMs A FRAME, then where it stopped is kept (snowPending_: the app calls again next frame)
    constexpr double kWalkMs = 4.0;
    const auto t0 = std::chrono::steady_clock::now();
    bool out = false;
    int k = 0;
    while (snowWalkAt_ < snowWalk_.size() && !out) {
        const std::pair<int, int> r = snowWalk_[snowWalkAt_];
        if (snowWalkS_ < r.first) snowWalkS_ = r.first;
        for (; snowWalkS_ < r.second; ++snowWalkS_) {
            body(snowWalkS_);
            if ((++k & 1023) == 0 && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() > kWalkMs) {
                ++snowWalkS_;
                out = true;
                break;
            }
        }
        if (!out) {
            ++snowWalkAt_;
            if (snowWalkAt_ < snowWalk_.size()) snowWalkS_ = snowWalk_[snowWalkAt_].first;
        }
    }
    snowPending_ = out || snowWalkAt_ < snowWalk_.size();
    if (!snowPending_) {
        if (!dirty.empty()) world.setTreeBand(slots_, dirty, false, /*soft=*/true);
        dirty.clear();
        snowWalkOn_ = false;
        snowSharePrev_ = walkShare;
        snowWalk_.clear();
    }
    static const bool kLog = std::getenv("V2_SNOW_LOG") != nullptr;
    if (kLog && turned)
        std::printf("  snow     %d plant(s)/stone(s) changed stage of %d dressable (lain %.2f; %d worked, left as they were)%s%c",
                    turned, seen, double(walkShare), worked, snowPending_ ? " -- more next frame" : "", 10);
}

bool TreeStream::findSlot(double wx, double wz, float radiusM, int slot, float *tx, float *tz, float *ty, float *hM) const {
    if (!ok || trunkGrid_.empty()) return false;
    const int c0 = int(std::floor((wx - radiusM) / kTrunkCellM)), c1 = int(std::floor((wx + radiusM) / kTrunkCellM));
    const int d0 = int(std::floor((wz - radiusM) / kTrunkCellM)), d1 = int(std::floor((wz + radiusM) / kTrunkCellM));
    double best = 1e30;
    for (int cz = d0; cz <= d1; ++cz)
        for (int cx = c0; cx <= c1; ++cx) {
            const auto it = trunkGrid_.find(cellKey(cx, cz));
            if (it == trunkGrid_.end()) continue;
            for (int s : it->second) {
                const Trunk &t = trunks_[size_t(s)];
                const double dx = double(t.x) - wx, dz = double(t.z) - wz, d2 = dx * dx + dz * dz;
                if (d2 > double(radiusM) * double(radiusM) || d2 >= best) continue;
                const World::TreeSlot &sl = slots_[size_t(s)];
                const int kind = kindOfDrawn(sl.model);
                if (kind < 0 || kinds_[size_t(kind)].genKind != 0 || kinds_[size_t(kind)].genSlot != slot) continue;
                best = d2, *tx = t.x, *tz = t.z, *ty = t.y, *hM = kinds_[size_t(kind)].hM;
            }
        }
    return best < 1e29;
}

bool TreeStream::probe(double wx, double wz, float radiusM, float *tx, float *tz, float *ty, float *ttop) const {
    if (!ok || trunkGrid_.empty()) return false;
    const int c0 = int(std::floor((wx - radiusM) / kTrunkCellM)), c1 = int(std::floor((wx + radiusM) / kTrunkCellM));
    const int d0 = int(std::floor((wz - radiusM) / kTrunkCellM)), d1 = int(std::floor((wz + radiusM) / kTrunkCellM));
    float best = -1.0f;
    for (int cz = d0; cz <= d1; ++cz)
        for (int cx = c0; cx <= c1; ++cx) {
            const auto it = trunkGrid_.find(cellKey(cx, cz));
            if (it == trunkGrid_.end()) continue;
            for (int s : it->second) {
                const Trunk &t = trunks_[size_t(s)];
                const double dx = double(t.x) - wx, dz = double(t.z) - wz;
                if (dx * dx + dz * dz > double(radiusM) * double(radiusM)) continue;
                const World::TreeSlot &sl = slots_[size_t(s)];
                const int kind = kindOfDrawn(sl.model);
                const auto op = open_.find(s);
                if (kind < 0) {
                    std::printf("  treeprobe slot %d at (%.1f, %.1f) %.1f m off: model %d -- NO KIND (snow? worked?)%c", s, double(t.x),
                                double(t.z), std::sqrt(dx * dx + dz * dz), sl.model, 10);
                    continue;
                }
                const Kind &kd = kinds_[size_t(kind)];
                const bool snow = stageOfSnow_.count(sl.model) != 0;
                std::printf("  treeprobe slot %d at (%.1f, %.1f) %.1f m off: kind %d group %d species %d gen %d/%d  %.1f m tall  "
                            "%dx%dx%d  model %d (%s)%s  slot y %.2f trunk y %.2f%c",
                            s, double(t.x), double(t.z), std::sqrt(dx * dx + dz * dz), kind, kd.group, kd.species, kd.genKind,
                            kd.genSlot, double(kd.hM), kd.sx, kd.sy, kd.sz, sl.model,
                            sl.model == kd.kitBase ? "KIT BASE" : sl.model == kd.model ? "whole" : snow ? "snow" : "other",
                            op != open_.end() ? " OPEN" : "", double(sl.y), double(t.y), 10);
                if (kd.hM > best) best = kd.hM, *tx = t.x, *tz = t.z, *ty = t.y, *ttop = t.y + kd.hM;
            }
        }
    std::fflush(stdout);
    return best > 0.0f;
}

void TreeStream::rocksNear(double wx, double wz, float radiusM, double originX, double originZ, float datumY,
                           std::vector<Solid> *out) const {
    (void)datumY;
    if (!ok || !lay_[kRockL].on || !shown_[kRockL]) return;
    const Layer &L = lay_[kRockL];
    for (const auto &kv : L.active) {
        const int rx = int(kv.first >> 32), rz = int(int32_t(uint32_t(kv.first)));
        const double mx = (rx + 0.5) * kRegionM - wx, mz = (rz + 0.5) * kRegionM - wz;
        if (mx * mx + mz * mz > (radiusM + 0.7072 * kRegionM) * (radiusM + 0.7072 * kRegionM)) continue;
        for (int s = kv.second.start; s < kv.second.start + kv.second.n; ++s) {
            const World::TreeSlot &sl = slots_[size_t(s)];
            const int h = findHandle(s);
            // (a worked one whose new mesh is on the way draws nothing for a frame or two -- it is still there: a cut
            //  piece's window built then had no stone under it and the piece fell into its own stump)
            if (sl.model < 0 && !(h >= 0 && !worked_[size_t(h)].felled)) continue;
            bool snowy = false;   // (its snow drawn: a shot regrows it with its snow -- kSnowKindBit, at its stage)
            int stage = -1;
            int kind = kindOfDrawn(sl.model, &snowy, &stage);
            if (kind < 0 && h >= 0) kind = worked_[size_t(h)].kind, snowy = worked_[size_t(h)].snow, stage = worked_[size_t(h)].snowStage;
            if (kind < 0 || kinds_[size_t(kind)].group != kRockGroup || kinds_[size_t(kind)].genKind < 0) continue;
            const Kind &kd = kinds_[size_t(kind)];
            // its middle (the slot is its corner, turned -- rebuildRockNear's arithmetic), local metres
            static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
            const float hx = 0.5f * float(kd.sx) * VOXEL_M, hz = 0.5f * float(kd.sz) * VOXEL_M;
            const float c = kC[sl.turn & 3], sn = kS[sl.turn & 3];
            const float cx = sl.x + (c * hx + sn * hz), cz = sl.z + (-sn * hx + c * hz);
            const double ddx = double(cx) + originX - wx, ddz = double(cz) + originZ - wz;
            const float ext = std::max(hx, hz);
            if (ddx * ddx + ddz * ddz > double(radiusM + ext) * double(radiusM + ext)) continue;
            Solid so;
            so.cx = cx, so.cz = cz;
            so.hx = (sl.turn & 1) ? hz : hx, so.hz = (sl.turn & 1) ? hx : hz;
            so.top = sl.y + float(kd.sy) * VOXEL_M;
            so.standable = true;   // (a Rock to the swing: the pick's, and stone chips)
            so.ownerChunk = World::kStreamTreeOwner;
            so.decorSlot = int32_t(s);
            so.modelIndex = int16_t(snowCode(kind, snowy ? std::max(stage, 0) : -1));
            so.tx = sl.x, so.tz = sl.z;
            so.yaw = uint8_t(sl.turn & 3u);
            so.baseY = sl.y;
            so.msx = int16_t(kd.sx), so.msz = int16_t(kd.sz), so.vsy = int16_t(kd.sy);
            out->push_back(so);
        }
    }
}

void TreeStream::shrubsNear(double wx, double wz, float radiusM, double originX, double originZ, std::vector<Solid> *out) const {
    // ...AND THE MUSHROOMS, the same way (user 2026-10-14: "allow the muchroom to be hit by the hand and all the other tools.
    // let the hand take chunks out of it like everything else" / "both the red and brown mushrooms"): every plantgen
    // mushroom on the forest floor (genKind 5) is a bush to the swing -- the walk keeps its own bouncy cap (mushroomsNear)
    for (const int li : {kShrubL, kMushL}) {
    if (!ok || !lay_[li].on || !shown_[li]) continue;
    const Layer &L = lay_[li];
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    for (const auto &kv : L.active) {
        const int rx = int(kv.first >> 32), rz = int(int32_t(uint32_t(kv.first)));
        const double mx = (rx + 0.5) * kRegionM - wx, mz = (rz + 0.5) * kRegionM - wz;
        if (mx * mx + mz * mz > (radiusM + 0.7072 * kRegionM) * (radiusM + 0.7072 * kRegionM)) continue;
        for (int s = kv.second.start; s < kv.second.start + kv.second.n; ++s) {
            const World::TreeSlot &sl = slots_[size_t(s)];
            const int h = findHandle(s);
            if (sl.model < 0 && !(h >= 0 && !worked_[size_t(h)].felled)) continue;   // (a bitten one's mesh on its way)
            bool snowy = false;   // (its snow-dressed copy drawn: the bite regrows it with its snow -- kSnowKindBit, its stage)
            int stage = -1;
            int kind = kindOfDrawn(sl.model, &snowy, &stage);
            if (kind < 0 && h >= 0) kind = worked_[size_t(h)].kind, snowy = worked_[size_t(h)].snow, stage = worked_[size_t(h)].snowStage;
            if (kind < 0 || layerOfGroup(kinds_[size_t(kind)].group) != li || kinds_[size_t(kind)].genKind < 0) continue;
            if (li == kMushL && kinds_[size_t(kind)].genKind != 5) continue;   // (a mushroom -- not a hive, not a web)
            const Kind &kd = kinds_[size_t(kind)];
            const float hx = 0.5f * float(kd.sx) * VOXEL_M, hz = 0.5f * float(kd.sz) * VOXEL_M;
            const float c = kC[sl.turn & 3], sn = kS[sl.turn & 3];
            const float cx = sl.x + (c * hx + sn * hz), cz = sl.z + (-sn * hx + c * hz);
            const double ddx = double(cx) + originX - wx, ddz = double(cz) + originZ - wz;
            const float ext = std::max(hx, hz);
            if (ddx * ddx + ddz * ddz > double(radiusM + ext) * double(radiusM + ext)) continue;
            Solid so;
            so.cx = cx, so.cz = cz;
            so.hx = (sl.turn & 1) ? hz : hx, so.hz = (sl.turn & 1) ? hx : hz;
            so.top = sl.y + float(kd.sy) * VOXEL_M;
            so.standable = false;   // (wood to the swing)
            so.toolOnly = true;     // a bush: every tool and the fist bite it, the walk goes through (Solid::toolOnly)
            so.ownerChunk = World::kStreamTreeOwner;
            so.decorSlot = int32_t(s);
            so.modelIndex = int16_t(snowCode(kind, snowy ? std::max(stage, 0) : -1));
            so.tx = sl.x, so.tz = sl.z;
            so.yaw = uint8_t(sl.turn & 3u);
            so.baseY = sl.y;
            so.msx = int16_t(kd.sx), so.msz = int16_t(kd.sz), so.vsy = int16_t(kd.sy);
            out->push_back(so);
        }
    }
    }
}

void TreeStream::crownsNear(double wx, double wz, float radiusM, double originX, double originZ, float datumY,
                            std::vector<Solid> *out) const {
    if (!ok || trunkGrid_.empty()) return;
    (void)originX, (void)originZ;
    const int c0 = int(std::floor((wx - radiusM) / kTrunkCellM)), c1 = int(std::floor((wx + radiusM) / kTrunkCellM));
    const int d0 = int(std::floor((wz - radiusM) / kTrunkCellM)), d1 = int(std::floor((wz + radiusM) / kTrunkCellM));
    for (int cz = d0; cz <= d1; ++cz)
        for (int cx = c0; cx <= c1; ++cx) {
            const auto it = trunkGrid_.find(cellKey(cx, cz));
            if (it == trunkGrid_.end()) continue;
            for (int s : it->second) {
                const Trunk &t = trunks_[size_t(s)];
                const double dx = double(t.x) - wx, dz = double(t.z) - wz;
                if (dx * dx + dz * dz > double(radiusM) * double(radiusM)) continue;
                const World::TreeSlot &sl = slots_[size_t(s)];
                const auto km = kindOfModel_.find(sl.model);
                if (km == kindOfModel_.end()) continue;
                const Kind &kd = kinds_[size_t(km->second)];
                if (kd.colTop.empty()) continue;
                // GROWN TREES ONLY (2026-10-11, user: "keep birds out of the baby trees and
                // shrubs. just keep them in the regular sized trees")
                if (kd.hM < kPerchMinM) continue;
                Solid so;
                // the slot's corner and quarter turn ARE the Solid's placement: TreeStream's
                // (c, s) turn is solidWorldSpace's R[yaw] (fill)
                so.tx = sl.x, so.tz = sl.z;
                so.yaw = uint8_t(sl.turn & 3u);
                so.baseY = sl.y;
                so.col = kd.colTop.data();
                so.msx = int16_t(kd.sx), so.msz = int16_t(kd.sz);
                so.cx = float(double(t.x) - originX), so.cz = float(double(t.z) - originZ);
                so.hx = so.hz = t.r;   // the TRUNK's footprint: the animals sense this list too
                so.top = sl.y + kd.hM;
                so.standable = false;
                out->push_back(so);
            }
        }
    (void)datumY;
}

void TreeStream::mushroomsNear(double wx, double wz, float radiusM, double originX, double originZ, std::vector<Solid> *out) const {
    const Layer &L = lay_[kMushL];
    if (!ok || !L.on || !shown_[kMushL]) return;
    const int rx0 = int(std::floor((wx - radiusM) / kRegionM)), rx1 = int(std::floor((wx + radiusM) / kRegionM));
    const int rz0 = int(std::floor((wz - radiusM) / kRegionM)), rz1 = int(std::floor((wz + radiusM) / kRegionM));
    for (int rz = rz0; rz <= rz1; ++rz)
        for (int rx = rx0; rx <= rx1; ++rx) {
            const int64_t kk = key(rx, rz);
            const auto ai = L.active.find(kk);
            const auto ri = L.regions.find(kk);
            if (ai == L.active.end() || ri == L.regions.end()) continue;
            const std::vector<Rec> &rs = ri->second;
            for (int i = 0; ai->second.step == 1 && i < ai->second.n && i < int(rs.size()); ++i) {
                const Rec &r = rs[size_t(i)];
                const double dx = double(r.x) - wx, dz = double(r.z) - wz;
                if (dx * dx + dz * dz > double(radiusM + 1.5f) * double(radiusM + 1.5f)) continue;
                const int s = ai->second.start + i;
                if (s < 0 || size_t(s) >= slots_.size()) continue;
                const World::TreeSlot &sl = slots_[size_t(s)];
                if (sl.model < 0) continue;
                const int kindIx = kindOfDrawn(sl.model);   // (bare or snowy: the cap is the same)
                if (kindIx < 0) continue;
                const Kind &kd = kinds_[size_t(kindIx)];
                if (kd.colTop.empty()) continue;
                Solid so;
                // the slot's corner and quarter turn ARE the Solid's placement (as crownsNear's)
                so.tx = sl.x, so.tz = sl.z;
                so.yaw = uint8_t(sl.turn & 3u);
                so.baseY = sl.y;
                so.col = kd.colTop.data();
                so.msx = int16_t(kd.sx), so.msz = int16_t(kd.sz);
                so.cx = float(double(r.x) - originX), so.cz = float(double(r.z) - originZ);
                so.hx = so.hz = 0.5f * float(std::max(kd.sx, kd.sz)) * VOXEL_M;
                so.top = sl.y + kd.hM;
                so.standable = true;   // v1.6: "Rocks and mushrooms are floors"
                so.bouncy = true;      // ...and landing on one throws you back up
                so.modelKind = 3;      // v1.6's mushroom kind (the tools call it soft)
                // ...BUT A BEEHIVE IS v1.6's HIVE KIND (user 2026-10-17: "import the hostile bee mechanc from v1.6? its
                // not present in v1.7"): the hives share this layer, and as kind 3 a blow on one was a blow on a
                // mushroom -- the swarm (bees_.anger, asked of modelKind 5) never heard it
                if (kindIx == hiveKind_) so.modelKind = 5;
                out->push_back(so);
            }
        }
}

// THE BEES' HIVES AND FLOWERS (see enableHives), LOCAL to the ground's origin as the bees fly. A hive
// is handed as v1.6's decor was -- its corner, kBeeHiveHalfM (0.25 m) under its middle on each axis --
// and a flower at its foot (the bees take kBeeBloomLiftM over it). Only what is drawn: a hidden layer,
// an empty slot (a felled tree's hive), a region not in, give nothing.
void TreeStream::hivesNear(double wx, double wz, float radiusM, double originX, double originZ, std::vector<Vec3> *out) const {
    out->clear();
    const Layer &L = lay_[kMushL];
    if (!ok || !L.on || !shown_[kMushL] || !shown_[kTreeL]) return;
    const int rx0 = int(std::floor((wx - radiusM) / kRegionM)), rx1 = int(std::floor((wx + radiusM) / kRegionM));
    const int rz0 = int(std::floor((wz - radiusM) / kRegionM)), rz1 = int(std::floor((wz + radiusM) / kRegionM));
    for (int rz = rz0; rz <= rz1; ++rz)
        for (int rx = rx0; rx <= rx1; ++rx) {
            const int64_t kk = key(rx, rz);
            const auto ai = L.active.find(kk);
            const auto ri = L.regions.find(kk);
            if (ai == L.active.end() || ri == L.regions.end()) continue;
            const std::vector<Rec> &rs = ri->second;
            for (int i = 0; ai->second.step == 1 && i < ai->second.n && i < int(rs.size()); ++i) {
                const Rec &r = rs[size_t(i)];
                if (r.group != kHiveGroup) continue;
                const double dx = double(r.x) - wx, dz = double(r.z) - wz;
                if (dx * dx + dz * dz > double(radiusM) * double(radiusM)) continue;
                const int s = ai->second.start + i;
                if (s < 0 || size_t(s) >= slots_.size() || slots_[size_t(s)].model < 0) continue;
                const auto km = kindOfModel_.find(slots_[size_t(s)].model);
                const float hM = km != kindOfModel_.end() ? kinds_[size_t(km->second)].hM : 0.5f;
                out->push_back(Vec3(float(double(r.x) - originX) - 0.25f, slots_[size_t(s)].y + 0.5f * hM - 0.25f,
                                    float(double(r.z) - originZ) - 0.25f));
            }
        }
}

// THE WEBS ROUND THE EYE (see enableWebs), as their slots draw them: only what is drawn -- a taken web, a felled
// tree's, a hidden layer give nothing.
void TreeStream::websNear(double wx, double wz, float radiusM, double originX, double originZ, std::vector<Web> *out) const {
    out->clear();
    const Layer &L = lay_[kMushL];
    if (!ok || !L.on || !shown_[kMushL] || !shown_[kTreeL] || webKind_ < 0) return;
    const Kind &kd = kinds_[size_t(webKind_)];
    const int rx0 = int(std::floor((wx - radiusM) / kRegionM)), rx1 = int(std::floor((wx + radiusM) / kRegionM));
    const int rz0 = int(std::floor((wz - radiusM) / kRegionM)), rz1 = int(std::floor((wz + radiusM) / kRegionM));
    for (int rz = rz0; rz <= rz1; ++rz)
        for (int rx = rx0; rx <= rx1; ++rx) {
            const int64_t kk = key(rx, rz);
            const auto ai = L.active.find(kk);
            const auto ri = L.regions.find(kk);
            if (ai == L.active.end() || ri == L.regions.end()) continue;
            const std::vector<Rec> &rs = ri->second;
            for (int i = 0; ai->second.step == 1 && i < ai->second.n && i < int(rs.size()); ++i) {
                const Rec &r = rs[size_t(i)];
                if (r.group != kWebGroup) continue;
                const double dx = double(r.x) - wx, dz = double(r.z) - wz;
                if (dx * dx + dz * dz > double(radiusM) * double(radiusM)) continue;
                const int s = ai->second.start + i;
                if (s < 0 || size_t(s) >= slots_.size()) continue;
                // (a broken one draws nothing; one OPEN wears its kit's frame -- shrubOpenClose)
                if (slots_[size_t(s)].model != kd.model && (kd.kitBase < 0 || slots_[size_t(s)].model != kd.kitBase)) continue;
                const World::TreeSlot &sl = slots_[size_t(s)];
                Web w;
                w.x = sl.x, w.z = sl.z, w.y = sl.y;
                w.turn = uint8_t(sl.turn & 3u);
                w.w = float(kd.sx) * VOXEL_M, w.h = float(kd.sy) * VOXEL_M, w.d = float(kd.sz) * VOXEL_M;
                w.k = kk, w.i = int32_t(i);
                w.silk = webSilk_;
                out->push_back(w);
            }
        }
    (void)originX, (void)originZ;
}

// In the web's own frame -- u out from the bark edge, v up from its bottom, t through it -- the orb's disc (webModel:
// the frame ring, its middle the box's) grown by padM
bool TreeStream::webHolds(const Web &w, const Vec3 &p, float padM) {
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    const float c = kC[w.turn & 3], s = kS[w.turn & 3];
    const float rx = p.x - w.x, rz = p.z - w.z;
    const float u = rx * c - rz * s, t = rx * s + rz * c, v = p.y - w.y;   // (the model's +x is (c, -s), its +z (s, c))
    if (t < -padM || t > w.d + padM) return false;
    const float du = u - 0.5f * w.w, dv = v - 0.5f * w.h, rr = 0.5f * std::max(w.w, w.h) + padM;
    return du * du + dv * dv <= rr * rr;
}

// ONE BLOW (see breakWeb in treestream.h): its handle made, its voxels as a felled body that breaks at once, its slot
// emptied for good (fellStreamed -- so fill and websNear leave it out from now on)
bool TreeStream::breakWeb(World &world, Physics &ph, const Web &w, double nowMs) {
    const Layer &L = lay_[kMushL];
    const auto ai = L.active.find(w.k);
    if (webKind_ < 0 || ai == L.active.end() || ai->second.step != 1 || w.i < 0 || w.i >= ai->second.n) return false;
    const int s = ai->second.start + w.i;
    if (s < 0 || size_t(s) >= slots_.size() || slots_[size_t(s)].model < 0) return false;
    const int h = handleForSlot(s);
    if (h < 0) return false;
    const World::TreeSlot sl = slots_[size_t(s)];
    if (!world.shatterWeb(ph, webVox_, kinds_[size_t(webKind_)].model, sl.x, sl.z, sl.y, int(sl.turn & 3u), nowMs)) return false;
    fellStreamed(world, h);
    return true;
}

void TreeStream::bloomsNear(double wx, double wz, float radiusM, double originX, double originZ, std::vector<Vec3> *out) const {
    out->clear();
    const Layer &L = lay_[kFlowerL];
    if (!ok || !L.on || !shown_[kFlowerL]) return;
    const int rx0 = int(std::floor((wx - radiusM) / kRegionM)), rx1 = int(std::floor((wx + radiusM) / kRegionM));
    const int rz0 = int(std::floor((wz - radiusM) / kRegionM)), rz1 = int(std::floor((wz + radiusM) / kRegionM));
    for (int rz = rz0; rz <= rz1; ++rz)
        for (int rx = rx0; rx <= rx1; ++rx) {
            const int64_t kk = key(rx, rz);
            const auto ai = L.active.find(kk);
            const auto ri = L.regions.find(kk);
            if (ai == L.active.end() || ri == L.regions.end()) continue;
            const std::vector<Rec> &rs = ri->second;
            for (int i = 0; ai->second.step == 1 && i < ai->second.n && i < int(rs.size()); ++i) {
                const Rec &r = rs[size_t(i)];
                const double dx = double(r.x) - wx, dz = double(r.z) - wz;
                if (dx * dx + dz * dz > double(radiusM) * double(radiusM)) continue;
                const int s = ai->second.start + i;
                if (s < 0 || size_t(s) >= slots_.size() || slots_[size_t(s)].model < 0) continue;
                out->push_back(Vec3(float(double(r.x) - originX), slots_[size_t(s)].y, float(double(r.z) - originZ)));
            }
        }
}

namespace {
// v1.6's CUT (world_sway.cpp cutKit, 2026-10-05), on a .vox (z up): the TRUNK is the
// thinnest layer in the lower 40%; the CROWN begins at the first layer past a tenth of the
// height wider than twice the trunk and six, else at a sixth; the BASE keeps everything
// under it and a core round the trunk's axis all the way up, and the crown above goes to
// cells -- from 3 voxels, larger until there are no more than maxPieces.
struct KitCut {
    VoxModel base;
    std::vector<VoxModel> pieces;
    std::vector<std::array<int, 3>> at;   // each piece's corner in the .vox (x, y, z)
    // WHAT THE BASE KEEPS, as a rule (.vox axes): every voxel under z = rule[2], and every one within rule[3] of the
    // trunk's axis (rule[0], rule[1]) all the way up (rule[3] < 0: no core). A carved copy is cut on the same rule
    // (World::startStreamMesh) -- cut on the pieces' BOXES alone, the trunk inside a crown piece's box left the base
    // and vanished (user 2026-10-19: "when hitting a tree with fist, the tree dissapears partly")
    float rule[4] = {0.0f, 0.0f, 0.0f, -1.0f};
};
// plant: v1.6's PLANT kit (world_sway.cpp's cutKit for flowers and shrubs) -- the base is the
// bottom quarter, no trunk core, and the rest in <= maxPieces blocks
// web: A SPIDER WEB's (user 2026-10-14: "the cobweb seems to sway as one peice. break up the web into multiple peices like
// the trees and bushes") -- the base is the FRAME it hangs by (the thread along the bark, the ground anchor's corner), the
// silk between in <= maxPieces blocks; the sheet is one voxel thick, so the blocks are its patches
KitCut cutKit(const VoxModel &m, int maxPieces, bool plant = false, bool web = false) {
    KitCut k;
    const int sx = m.sx, sy = m.sy, sz = m.sz;
    std::vector<int> layer(size_t(sz), 0);
    double ax = 0.0, ay = 0.0;
    int an = 0;
    const int lowZ = std::max(1, sz / 10);
    for (int z = 0; z < sz; ++z)
        for (int y = 0; y < sy; ++y)
            for (int x = 0; x < sx; ++x)
                if (m.at(x, y, z)) {
                    ++layer[size_t(z)];
                    if (z < lowZ) ax += x, ay += y, ++an;
                }
    if (an) ax /= an, ay /= an;
    else ax = 0.5 * sx, ay = 0.5 * sy;
    int trunk = 1 << 30;
    for (int z = 0; z < std::max(1, sz * 2 / 5); ++z)
        if (layer[size_t(z)] > 0) trunk = std::min(trunk, layer[size_t(z)]);
    if (trunk == (1 << 30)) trunk = 1;
    int zc = std::max(1, sz / 6);
    for (int z = lowZ; z < sz; ++z)
        if (layer[size_t(z)] > 2 * trunk + 6) { zc = z; break; }
    double coreR = std::sqrt(double(trunk) / 3.14159265) + 1.5;
    if (plant) zc = std::max(1, sz / 4), coreR = -1.0;
    if (web) zc = 0, coreR = -1.0;
    k.rule[0] = float(ax), k.rule[1] = float(ay), k.rule[2] = float(zc), k.rule[3] = float(coreR);
    auto inBase = [&](int x, int y, int z) {
        if (web) return x <= 0;   // (the guy threads' ends on the bark -- the orb has no ground anchor)
        const double dx = x - ax, dy = y - ay;
        return z < zc || (coreR > 0.0 && dx * dx + dy * dy <= coreR * coreR);
    };
    // ONE PASS over the volume: the base kept, the crown's voxels LISTED -- the cell search
    // below then walks the list, not the box (a 60 m fir's box is millions of cells)
    k.base = m;
    std::fill(k.base.m.begin(), k.base.m.end(), uint8_t(0));
    struct CV { int16_t x, y, z; uint8_t v; };
    std::vector<CV> crown;
    for (int z = 0; z < sz; ++z)
        for (int y = 0; y < sy; ++y)
            for (int x = 0; x < sx; ++x)
                if (const uint8_t v = m.at(x, y, z)) {
                    if (inBase(x, y, z)) k.base.m[size_t(x) + size_t(y) * sx + size_t(z) * sx * sy] = v;
                    else crown.push_back({int16_t(x), int16_t(y), int16_t(z), v});
                }
    // the crown's cells: the smallest size that keeps the count in bounds
    int c = 3;
    std::unordered_map<int64_t, int> cellOf;
    auto keyOf = [&](int x, int y, int z) { return (int64_t(x / c) << 40) | (int64_t(y / c) << 20) | int64_t((z - zc) / c); };
    for (;; ++c) {
        cellOf.clear();
        for (const CV &q : crown) {
            const int64_t key = keyOf(q.x, q.y, q.z);
            if (!cellOf.count(key)) cellOf.emplace(key, int(cellOf.size()));
        }
        if (int(cellOf.size()) <= maxPieces || c > 64) break;
    }
    // each cell its own little model, cropped to its box
    const int n = int(cellOf.size());
    std::vector<std::array<int, 6>> box(size_t(n), std::array<int, 6>{1 << 30, 1 << 30, 1 << 30, -1, -1, -1});
    std::vector<int> cellIx(crown.size());
    for (size_t q = 0; q < crown.size(); ++q) {
        const CV &cv = crown[q];
        const int i = cellOf[keyOf(cv.x, cv.y, cv.z)];
        cellIx[q] = i;
        auto &b = box[size_t(i)];
        b[0] = std::min(b[0], int(cv.x)), b[1] = std::min(b[1], int(cv.y)), b[2] = std::min(b[2], int(cv.z));
        b[3] = std::max(b[3], int(cv.x)), b[4] = std::max(b[4], int(cv.y)), b[5] = std::max(b[5], int(cv.z));
    }
    k.pieces.resize(size_t(n));
    k.at.resize(size_t(n));
    for (int i = 0; i < n; ++i) {
        const auto &b = box[size_t(i)];
        VoxModel &p = k.pieces[size_t(i)];
        p.sx = b[3] - b[0] + 1, p.sy = b[4] - b[1] + 1, p.sz = b[5] - b[2] + 1;
        p.pal = m.pal;
        p.m.assign(size_t(p.sx) * size_t(p.sy) * size_t(p.sz), 0);
        k.at[size_t(i)] = {b[0], b[1], b[2]};
    }
    for (size_t q = 0; q < crown.size(); ++q) {
        const CV &cv = crown[q];
        VoxModel &p = k.pieces[size_t(cellIx[q])];
        const auto &o = k.at[size_t(cellIx[q])];
        p.m[size_t(cv.x - o[0]) + size_t(cv.y - o[1]) * size_t(p.sx) + size_t(cv.z - o[2]) * size_t(p.sx) * size_t(p.sy)] = cv.v;
    }
    return k;
}
}  // namespace

struct TreeStream::KitState {
    int phase = 0;
    size_t i = 0;
    std::vector<KitCut> cuts;
    int kits = 0, noCrown = 0, badBase = 0;
    double cutMs = 0.0;
    std::chrono::steady_clock::time_point t0;
};

void TreeStream::buildKits(World &world, const std::vector<VoxModel> &src, const std::vector<int> &kindOf) {
    kit_.reset();
    while (!buildKitsStep(world, src, kindOf, [] { return false; })) {}
}

bool TreeStream::buildKitsStep(World &world, const std::vector<VoxModel> &src, const std::vector<int> &kindOf,
                               const std::function<bool()> &out) {
    // BUILT WHETHER THE WIND IS ON OR NOT: [L]'s wind box turns it on live (2026-10-11)
    static const bool kNoFlutter = std::getenv("V2_FLUTTER") && std::atoi(std::getenv("V2_FLUTTER")) == 0;
    if (kNoFlutter) return true;
    if (!kit_) kit_ = std::make_shared<KitState>();
    KitState &ks = *kit_;
    const size_t nk = std::min(src.size(), kindOf.size());
    std::vector<KitCut> &cuts = ks.cuts;
    int &kits = ks.kits, &noCrown = ks.noCrown, &badBase = ks.badBase;
    switch (ks.phase) {
    case 0: {
    if (out()) return false;
    ks.t0 = std::chrono::steady_clock::now();
    const auto t0 = ks.t0;
    // THE CUTS ON EVERY CORE (pure arithmetic on each tree's own voxels), then the models
    // added in order on this thread (the World is not thread-safe)
    cuts.assign(nk, KitCut{});
    {
        std::atomic<size_t> next{0};
        std::vector<std::thread> ts;
        const unsigned nt = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
        for (unsigned t = 0; t < nt; ++t)
            ts.emplace_back([&] {
                for (size_t i; (i = next.fetch_add(1)) < nk;) {
                    const bool plant = kinds_[size_t(kindOf[i])].group >= kShrubGroup;   // a shrub: v1.6's plant kit
                    const bool web = kinds_[size_t(kindOf[i])].group == kWebGroup;      // ...a web: its frame still
                    cuts[i] = cutKit(src[i], plant ? kPlantPieces : kKitPieces, plant, web);
                }
            });
        for (auto &t : ts) t.join();
    }
    ks.cutMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    world.beginFlyerBatch();
    {   // every base and piece's voxels on every core, their meshes at the end (World::beginFlyerDefer)
        std::vector<const VoxModel *> pre;
        for (size_t i = 0; i < nk; ++i) {
            if (cuts[i].pieces.empty()) continue;
            pre.push_back(&cuts[i].base);
            for (const VoxModel &m : cuts[i].pieces) pre.push_back(&m);
        }
        world.beginFlyerDefer(pre);
    }
    ks.phase = 1, ks.i = 0;
    v2::loadMark("    kits: cut + their voxels");
    }
        [[fallthrough]];
    case 1: {
    for (; ks.i < nk; ++ks.i) {
        if (out()) return false;
        if (reg_) ++reg_->done;   // (the loading bar)
        const size_t i = ks.i;
        Kind &kd = kinds_[size_t(kindOf[i])];
        const KitCut &cut = cuts[i];
        if (cut.pieces.empty()) { ++noCrown; continue; }
        int bx = 0, by = 0, bz = 0;
        const int base = world.addFlyerModel(cut.base, "kit base " + std::to_string(i), &bx, &by, &bz, false, World::kLifeMatch, false);
        if (base < 0 || bx != kd.sx || by != kd.sy || bz != kd.sz) { ++badBase; continue; }   // the base must stand where the tree did
        std::vector<Kind::Piece> ps;
        for (size_t p = 0; p < cut.pieces.size(); ++p) {
            Kind::Piece pc;
            int px = 0, py = 0, pz = 0;
            pc.model = world.addFlyerModel(cut.pieces[p], "kit piece", &px, &py, &pz, false, World::kLifeMatch, false);
            if (pc.model < 0) continue;
            // the .vox's (x, y, z up) is the world model's (x, z, y up)
            pc.ox = cut.at[p][0], pc.oz = cut.at[p][1], pc.oh = cut.at[p][2];
            const uint32_t h = uint32_t(i * 7919u + p * 104729u) * 2654435761u;
            // v1.6's flutter: a tree's piece 0.9-1.9 Hz, a plant's 0.8-1.8
            pc.f = (kd.group >= kShrubGroup ? 0.8f : 0.9f) + 1.0f * float(h & 1023u) / 1023.0f;
            pc.ph = 6.2831853f * float((h >> 10) & 1023u) / 1023.0f;
            ps.push_back(pc);
        }
        if (ps.empty()) continue;
        kd.kitBase = base;
        for (int r = 0; r < 4; ++r) kd.kitRule[r] = cut.rule[r];
        kd.pieces = std::move(ps);
        kitPieces_ += int(kd.pieces.size());
        ++kits;
    }
    ks.phase = 2;
    }
        [[fallthrough]];
    default: break;
    }
    if (out()) return false;
    const double cutMs = ks.cutMs;
    const auto t0 = ks.t0;
    v2::loadMark("    kits: every piece in");
    world.endFlyerDefer();
    v2::loadMark("    kits: meshed (every core) + structures recorded");
    world.endFlyerBatch();
    v2::loadMark("    kits: meshes + structures drained");
    std::printf("  sway     %d tree kits, %d crown pieces (<= %d a tree), opened within %.0f m, in %.0f ms (cut %.0f; %d of %zu skipped: %d no crown, %d base)\n", kits,
                kitPieces_, kKitPieces, double(kFlutterM),
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), cutMs,
                noCrown + badBase, nk, noCrown, badBase);
    kit_.reset();
    return true;
}

int TreeStream::allocPieces(int n) {
    for (size_t i = 0; i < pieceFree_.size(); ++i)
        if (pieceFree_[i].second >= n) {
            const int s = pieceFree_[i].first;
            pieceFree_[i].first += n, pieceFree_[i].second -= n;
            if (pieceFree_[i].second == 0) pieceFree_.erase(pieceFree_.begin() + ptrdiff_t(i));
            return s;
        }
    return -1;
}

void TreeStream::freePieces(int start, int n) {
    for (int s = start; s < start + n; ++s) slots_[size_t(s)] = World::TreeSlot{};
    auto it = std::lower_bound(pieceFree_.begin(), pieceFree_.end(), std::make_pair(start, 0));
    it = pieceFree_.insert(it, {start, n});
    const size_t q = size_t(it - pieceFree_.begin());
    if (q + 1 < pieceFree_.size() && pieceFree_[q].first + pieceFree_[q].second == pieceFree_[q + 1].first) {
        pieceFree_[q].second += pieceFree_[q + 1].second;
        pieceFree_.erase(pieceFree_.begin() + ptrdiff_t(q + 1));
    }
    if (q > 0 && pieceFree_[q - 1].first + pieceFree_[q - 1].second == pieceFree_[q].first) {
        pieceFree_[q - 1].second += pieceFree_[q].second;
        pieceFree_.erase(pieceFree_.begin() + ptrdiff_t(q));
    }
}

// THE NEAR TREES OPEN, THE FAR ONES CLOSE: a tree within kFlutterM wears its kit (base in
// its slot, pieces in the pool), one past kFlutterOutM its whole model again. A slot the
// stream gave to another tree (or emptied) since closes without being written.
void TreeStream::flutterOpenClose(World &world, double wx, double wz) {
    if (pieceFree_.empty() && open_.empty()) return;
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    std::vector<std::pair<int, int>> dirty;
    for (auto it = open_.begin(); it != open_.end();) {
        const int s = it->first;
        const Open &o = it->second;
        const Trunk &t = trunks_[size_t(s)];
        const bool same = slots_[size_t(s)].model == o.base && t.x == o.x && t.z == o.z;
        const double ex = double(o.x) - wx, ez = double(o.z) - wz;
        if (!same || ex * ex + ez * ez > double(kFlutterOutM) * double(kFlutterOutM)) {
            if (same) slots_[size_t(s)].model = o.full, dirty.push_back({s, s + 1});
            freePieces(o.start, o.n);
            dirty.push_back({o.start, o.start + o.n});
            it = open_.erase(it);
        } else {
            ++it;
        }
    }
    const int c0 = int(std::floor((wx - kFlutterM) / kTrunkCellM)), c1 = int(std::floor((wx + kFlutterM) / kTrunkCellM));
    const int d0 = int(std::floor((wz - kFlutterM) / kTrunkCellM)), d1 = int(std::floor((wz + kFlutterM) / kTrunkCellM));
    for (int cz = d0; cz <= d1; ++cz)
        for (int cx = c0; cx <= c1; ++cx) {
            const auto git = trunkGrid_.find(cellKey(cx, cz));
            if (git == trunkGrid_.end()) continue;
            for (int s : git->second) {
                if (open_.count(s)) continue;
                const Trunk &t = trunks_[size_t(s)];
                const double ex = double(t.x) - wx, ez = double(t.z) - wz;
                if (ex * ex + ez * ez > double(kFlutterM) * double(kFlutterM)) continue;
                World::TreeSlot &sl = slots_[size_t(s)];
                if (sl.model < 0) continue;
                // ...OR A BITTEN ONE ON ITS OWN KIT (user 2026-10-19: "fix the trees too" -- see Worked::kit)
                const int wh = findHandle(s);
                const Worked *wk = wh >= 0 && !worked_[size_t(wh)].felled && worked_[size_t(wh)].model == sl.model &&
                                           !worked_[size_t(wh)].kit.empty() ? &worked_[size_t(wh)] : nullptr;
                int kindIx = wk ? wk->kind : -1;
                if (!wk) {
                    const auto km = kindOfModel_.find(sl.model);
                    if (km == kindOfModel_.end()) continue;
                    kindIx = km->second;
                }
                if (kindIx < 0 || kindIx >= int(kinds_.size())) continue;
                const Kind &kd = kinds_[size_t(kindIx)];
                if (kd.kitBase < 0 || (!wk && sl.model != kd.model)) continue;
                if (overSrc_.count(s)) continue;   // (wearing a snow layer: it stands still -- snowOverlayUpdate)
                if (wk && wk->kit.size() != kd.pieces.size() + 1) continue;
                const int n = int(kd.pieces.size());
                const int start = allocPieces(n);
                if (start < 0) continue;   // the pool is full: this one stays whole
                Open o;
                o.start = start, o.n = n, o.full = sl.model, o.kind = kindIx, o.x = t.x, o.z = t.z;
                o.base = wk ? wk->kit[0] : kd.kitBase;
                const float c = kC[sl.turn & 3], sn = kS[sl.turn & 3];
                for (int i = 0; i < n; ++i) {
                    const Kind::Piece &pc = kd.pieces[size_t(i)];
                    World::TreeSlot &ps = slots_[size_t(start + i)];
                    ps.model = wk ? wk->kit[size_t(i) + 1] : pc.model;
                    ps.turn = sl.turn;
                    const float px = float(pc.ox) * VOXEL_M, pz = float(pc.oz) * VOXEL_M;
                    ps.x = sl.x + c * px + sn * pz;
                    ps.z = sl.z - sn * px + c * pz;
                    ps.y = sl.y + float(pc.oh) * VOXEL_M;
                }
                sl.model = o.base;
                open_.emplace(s, o);
                dirty.push_back({s, s + 1});
                dirty.push_back({start, start + n});
            }
        }
    if (!dirty.empty()) world.setTreeBand(slots_, dirty, false, /*soft=*/true);
}

// THE NEAR SHRUBS OPEN, THE FAR ONES CLOSE -- flutterOpenClose's rule for the shrub layer (v1.6
// opened its plants within 14 m; 20 here): the base takes the shrub's slot, the pieces the pool
void TreeStream::shrubOpenClose(World &world, double wx, double wz) {
    if (!lay_[kShrubL].on && !lay_[kMushL].on) return;
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    std::vector<std::pair<int, int>> dirty;
    for (auto it = shrubOpen_.begin(); it != shrubOpen_.end();) {
        const int s = it->first;
        const ShrubOpen &o = it->second;
        const bool same = size_t(s) < slots_.size() && slots_[size_t(s)].model == o.base;
        const double ex = double(o.x) - wx, ez = double(o.z) - wz;
        if (!same || ex * ex + ez * ez > double(kPlantOutM) * double(kPlantOutM)) {
            if (same) slots_[size_t(s)].model = o.full, dirty.push_back({s, s + 1});
            freePieces(o.start, o.n);
            dirty.push_back({o.start, o.start + o.n});
            it = shrubOpen_.erase(it);
        } else {
            ++it;
        }
    }
    // the shrubs' layer and the mushrooms' (they wear the same plant kit -- see loadModels)
    for (int li : {kShrubL, kMushL})
    for (const auto &kv : lay_[li].active) {
        const Layer &L = lay_[li];
        if (!L.on) break;
        const auto rit = L.regions.find(kv.first);
        if (rit == L.regions.end()) continue;
        const int rx = int(kv.first >> 32), rz = int(int32_t(uint32_t(kv.first)));
        const double cxm = (double(rx) + 0.5) * kRegionM - wx, czm = (double(rz) + 0.5) * kRegionM - wz;
        const double rr = double(kPlantM) + 0.7072 * kRegionM;
        if (cxm * cxm + czm * czm > rr * rr) continue;
        const std::vector<Rec> &rs = rit->second;
        for (int i = 0; kv.second.step == 1 && i < kv.second.n && i < int(rs.size()); ++i) {
            const Rec &r = rs[size_t(i)];
            const double ex = double(r.x) - wx, ez = double(r.z) - wz;
            if (ex * ex + ez * ez > double(kPlantM) * double(kPlantM)) continue;
            const int s = kv.second.start + i;
            if (s < 0 || size_t(s) >= slots_.size() || shrubOpen_.count(s)) continue;
            World::TreeSlot &sl = slots_[size_t(s)];
            if (sl.model < 0) continue;
            // ...OR A BITTEN ONE, WEARING ITS OWN KIT (user 2026-10-19: "when I hit a bush, it immediatly freezes up and
            // stops waving"): its carved copy in the slot, cut on the kind's boxes (Worked::kit)
            const int wh = findHandle(s);
            const Worked *wk = wh >= 0 && worked_[size_t(wh)].model == sl.model && !worked_[size_t(wh)].kit.empty() ? &worked_[size_t(wh)] : nullptr;
            int kindIx = wk ? wk->kind : -1;
            if (!wk) {
                const auto km = kindOfModel_.find(sl.model);
                if (km == kindOfModel_.end()) continue;
                kindIx = km->second;
            }
            if (kindIx < 0 || kindIx >= int(kinds_.size())) continue;
            const Kind &kd = kinds_[size_t(kindIx)];
            if (kd.kitBase < 0 || (!wk && sl.model != kd.model)) continue;
            if (overSrc_.count(s)) continue;   // (wearing a snow layer: it stands still -- snowOverlayUpdate)
            if (wk && wk->kit.size() != kd.pieces.size() + 1) continue;
            const int n = int(kd.pieces.size());
            const int start = allocPieces(n);
            if (start < 0) continue;   // the pool is full: this one stays whole (and still)
            ShrubOpen o;
            o.start = start, o.n = n, o.full = sl.model, o.kind = kindIx, o.x = r.x, o.z = r.z;
            o.base = wk ? wk->kit[0] : kd.kitBase;
            o.seed = uint32_t(std::lround(r.x * 10.0f)) * 2654435761u ^ uint32_t(std::lround(r.z * 10.0f)) * 40503u;
            o.spr.assign(size_t(n) * 4, 0.0f);
            const float c = kC[sl.turn & 3], sn = kS[sl.turn & 3];
            for (int q = 0; q < n; ++q) {
                const Kind::Piece &pc = kd.pieces[size_t(q)];
                World::TreeSlot &ps = slots_[size_t(start + q)];
                ps.model = wk ? wk->kit[size_t(q) + 1] : pc.model;
                ps.turn = sl.turn;
                const float px = float(pc.ox) * VOXEL_M, pz = float(pc.oz) * VOXEL_M;
                ps.x = sl.x + c * px + sn * pz;
                ps.z = sl.z - sn * px + c * pz;
                ps.y = sl.y + float(pc.oh) * VOXEL_M;
            }
            sl.model = o.base;
            shrubOpen_.emplace(s, std::move(o));
            dirty.push_back({s, s + 1});
            dirty.push_back({start, start + n});
        }
    }
    if (!dirty.empty()) world.setTreeBand(slots_, dirty, false, /*soft=*/true);
}

// THE BLADES' MODELS, SHADED AS THE WALK SHADES A STRAND (2026-10-11, user: "make the
// transition from sway grass to static grass more smooth ... seemless"): row r above the
// ground wears the ramp's shade r (groundShade's absolute gradient: the root darkest, the
// sixth row and up the lightest), then leans a quarter of the way to HALF the photograph's
// colour at the column (groundHit's blade rule) -- so one model a length (2..5) and a
// photograph colour (8), and an instanced blade is the very blade the ground draws.
void TreeStream::loadGrassModels(World &world, const ClipGround &ground) {
    if (grassModels_) return;
    static const uint8_t kGrass[mat::GRASS_COUNT][3] = {{0x5f, 0x6e, 0x34}, {0x6b, 0x7a, 0x3a}, {0x7a, 0x85, 0x40},
                                                       {0x8a, 0x8c, 0x48}, {0x93, 0x90, 0x4f}, {0xa1, 0x9a, 0x5c}};
    auto lin = [](uint8_t c) {
        const float s = float(c) / 255.0f;
        return s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f);
    };
    auto srgb = [](float c) {
        c = std::clamp(c, 0.0f, 1.0f);
        const float s = c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
        return uint8_t(std::lround(s * 255.0f));
    };
    const bool photo = ground.rampCount >= 8 && !std::getenv("V2_NO_PHOTO");
    world.beginFlyerBatch();   // (structures + materials in one drain -- the boot pass 2026-10-14: a GPU wait a model)
    for (int L = 2; L <= 5; ++L)
        for (int ph = 0; ph < 8; ++ph)
        for (int gr = 0; gr < 4; ++gr) {
            VoxModel m;
            m.sx = 1, m.sy = 1, m.sz = L;
            m.m.assign(size_t(L), 0);
            for (int z = 0; z < L; ++z) {
                const uint8_t *g = kGrass[std::min(z, int(mat::GRASS_COUNT) - 1)];
                float c[3] = {lin(g[0]), lin(g[1]), lin(g[2])};
                if (photo)
                    for (int q = 0; q < 3; ++q) c[q] += (lin(ground.ramp[ph * 3 + q]) * 0.5f - c[q]) * 0.25f;
                for (int q = 0; q < 3; ++q) c[q] *= ClipGround::kBladeGreen[gr][q];   // its patch's green
                m.pal[size_t(z)] = {srgb(c[0]), srgb(c[1]), srgb(c[2]), 255};
                m.m[size_t(z)] = uint8_t(z + 1);
            }
            int sx = 0, sy = 0, sz = 0;
            grassModel_[L - 2][ph][gr] = world.addFlyerModel(m, "grass blade", &sx, &sy, &sz, false, /*matchTol=*/0, false);
            world.markGrassModel(grassModel_[L - 2][ph][gr]);   // (no snow lies on a blade -- Hit::blade)
        }
    world.endFlyerBatch();
    // ...AND THEIR COLOUR TABLES: a model added after the load's assignModelTables read its
    // private ids out of the wood's table -- brown, white and red blades (2026-10-11)
    world.assignModelTables();
    grassModels_ = true;
}

void TreeStream::loadWeedModels(World &world) {
    if (weedModels_) return;
    world.beginFlyerBatch();   // (structures + materials in one drain -- the boot pass 2026-10-14: a GPU wait a model)
    int sx = 0, sy = 0, sz = 0;
    for (int h = 0; h < kWeedHeights; ++h) {
        // (bands about 1.2 m each: 2 for the short clumps, 5 for the 6 m ones -- see kWeedNearM)
        weedPieces_[h] = std::clamp(kWeedH[h] / 12, 2, kWeedMaxPieces);
        for (int s = 0; s < kWeedSeeds; ++s) {
            plantgen::PlRng r(plantgen::plMix(0x5EA3EEDu, uint32_t(h * 16 + s), 0u));
            const VoxModel m = plantgen::plSeaweed(r, kWeedH[h]);
            weedModel_[h][s] = world.addFlyerModel(m, "seaweed", &sx, &sy, &sz, false, World::kLifeMatch, false);
            const int n = weedPieces_[h];
            for (int p = 0; p < n; ++p) {   // its bands: the same box across, an nth of its height each (the reeds' cut)
                const int z0 = m.sz * p / n, z1 = m.sz * (p + 1) / n;
                VoxModel b;
                b.sx = m.sx, b.sy = m.sy, b.sz = std::max(1, z1 - z0), b.pal = m.pal;
                b.m.assign(size_t(b.sx) * size_t(b.sy) * size_t(b.sz), 0);
                for (int z = z0; z < z1; ++z)
                    for (int y = 0; y < m.sy; ++y)
                        for (int x = 0; x < m.sx; ++x)
                            b.m[size_t(x) + size_t(y) * size_t(b.sx) + size_t(z - z0) * size_t(b.sx) * size_t(b.sy)] = m.at(x, y, z);
                weedPiece_[h][s][p] = world.addFlyerModel(b, "seaweed band", &sx, &sy, &sz, false, World::kLifeMatch, false);
                weedPieceZ0_[h][s][p] = z0, weedPieceH_[h][s][p] = z1 - z0;
            }
        }
    }
    static const int kReedH[kReedModels] = {16, 19, 22, 14, 18, 22};
    for (int q = 0; q < kReedModels; ++q) {
        plantgen::PlRng r(plantgen::plMix(0xCA77A11u, uint32_t(q), 0u));
        const VoxModel m = q < 3 ? plantgen::plCattail(r, kReedH[q]) : plantgen::plReed(r, kReedH[q]);
        reedModel_[q] = world.addFlyerModel(m, q < 3 ? "cattail" : "reed", &sx, &sy, &sz, false, World::kLifeMatch, false);
        reedH_[q] = kReedH[q];
        for (int p = 0; p < kReedPieces; ++p) {   // its bands: the same box across, a third of its height each
            const int z0 = m.sz * p / kReedPieces, z1 = m.sz * (p + 1) / kReedPieces;
            VoxModel b;
            b.sx = m.sx, b.sy = m.sy, b.sz = std::max(1, z1 - z0), b.pal = m.pal;
            b.m.assign(size_t(b.sx) * size_t(b.sy) * size_t(b.sz), 0);
            for (int z = z0; z < z1; ++z)
                for (int y = 0; y < m.sy; ++y)
                    for (int x = 0; x < m.sx; ++x)
                        b.m[size_t(x) + size_t(y) * size_t(b.sx) + size_t(z - z0) * size_t(b.sx) * size_t(b.sy)] = m.at(x, y, z);
            reedPiece_[q][p] = world.addFlyerModel(b, q < 3 ? "cattail piece" : "reed piece", &sx, &sy, &sz, false, World::kLifeMatch, false);
            reedPieceZ0_[q][p] = z0, reedPieceH_[q][p] = z1 - z0;
        }
    }
    for (int ct = 0; ct < 2; ++ct)
        for (int dn = 0; dn < 2; ++dn)
            for (int sd = 0; sd < 2; ++sd) {
                plantgen::PlRng r(plantgen::plMix(0xBEDu, uint32_t(ct * 4 + dn * 2 + sd), 0u));
                const VoxModel m = plantgen::plReedBed(r, ct == 1, 18 + 4 * sd, dn ? 0.071f : 0.032f);   // (halved, then -25%: user 2026-10-14; -25% again 2026-10-17; and twice 10-25)
                reedBed_[ct][dn][sd] = world.addFlyerModel(m, ct ? "cattail bed" : "reed bed", &sx, &sy, &sz, false, World::kLifeMatch, false);
                reedBedVox_[ct][dn][sd] = m;   // (for the crumble -- cutReed)
                for (int p = 0; p < kReedPieces; ++p) {   // its bands, as the reeds' were
                    const int z0 = m.sz * p / kReedPieces, z1 = m.sz * (p + 1) / kReedPieces;
                    VoxModel b;
                    b.sx = m.sx, b.sy = m.sy, b.sz = std::max(1, z1 - z0), b.pal = m.pal;
                    b.m.assign(size_t(b.sx) * size_t(b.sy) * size_t(b.sz), 0);
                    for (int z = z0; z < z1; ++z)
                        for (int y = 0; y < m.sy; ++y)
                            for (int x = 0; x < m.sx; ++x)
                                b.m[size_t(x) + size_t(y) * size_t(b.sx) + size_t(z - z0) * size_t(b.sx) * size_t(b.sy)] = m.at(x, y, z);
                    reedBedPiece_[ct][dn][sd][p] = world.addFlyerModel(b, "reed bed band", &sx, &sy, &sz, false, World::kLifeMatch, false);
                    reedBedZ0_[ct][dn][sd][p] = z0, reedBedH_[ct][dn][sd][p] = z1 - z0;
                }
            }
    for (int q = 0; q < 3; ++q) {
        plantgen::PlRng r(plantgen::plMix(0xC1A3u, uint32_t(q), 0u));
        clamModel_[q] = world.addFlyerModel(plantgen::plClam(r, q), "clam", &sx, &sy, &sz, false, World::kLifeMatch, false);
    }
    {
        plantgen::PlRng r(plantgen::plMix(0xC4A7u, 0u, 0u));
        // (THE BEACH'S GHOST CRAB in the crayfish's slot -- user 2026-12-01: "you're using a different crab model then from the one on the beaches" / "use the same one": the
        //  very strip the beach walks (Bunnies' "gen_crab": mammalgen::walkFrameFor), all 16 frames, its exact colours as
        //  the beach loads them -- stepped by the walkers below as it goes; plCrayfish kept, unused)
        (void)r;
        gTsCrabWalk.clear();
        for (int f = 0; f < 16; ++f) {
            VoxModel mo;
            if (!mammalgen::walkFrameFor("gen_crab", f, &mo)) break;
            int fx = 0, fy = 0, fz = 0;
            const int m = world.addFlyerModel(mo, "crab", &fx, &fy, &fz, false, 1, true);
            if (m < 0) break;
            if (gTsCrabWalk.empty()) gTsCrabSX = fx, gTsCrabSY = fy, gTsCrabSZ = fz;
            gTsCrabWalk.push_back(m);
        }
        crayModel_ = gTsCrabWalk.empty() ? -1 : gTsCrabWalk[0];
    }
    // (the sea pickles' models: gone with them -- user 2026-12-01: "remove the seapickles")
    {   // THE PEBBLES (see gTsPebbleModel): each a rounded lozenge -- an ellipsoid over its box, its bottom row in the sand
        // -- its top lit a shade lighter, a speck of darker grain here and there
        // (TWICE THE SIZE, ROUND AND OVAL -- user 2026-12-01: "double the size of the pebbles. make the round" / "or ovalish":
        //  a disc or an oval from above, domed -- each column as tall as an ellipsoid is there -- over the buried row)
        static const int kSz[4][3] = {{4, 4, 3}, {6, 4, 3}, {5, 5, 3}, {8, 6, 4}};   // x, y, z (z up; the bottom row buried)
        struct PebRgb { uint8_t r, g, b; };
        static const PebRgb kCol[7] = {{214, 210, 200}, {150, 154, 158}, {92, 98, 108}, {120, 140, 156},
                                          {178, 148, 86}, {98, 138, 102}, {184, 156, 146}};   // white, grey, slate, blue-grey, gold, green, pink
        gTsPebbleModel.clear(), gTsPebbleSize.clear();
        for (int c = 0; c < 7; ++c)
            for (int z = 0; z < 4; ++z) {
                VoxModel mo;
                mo.sx = kSz[z][0], mo.sy = kSz[z][1], mo.sz = kSz[z][2];
                const auto sh = [](int v, float f) { return uint8_t(std::clamp(int(float(v) * f), 0, 255)); };
                mo.pal[0] = {kCol[c].r, kCol[c].g, kCol[c].b, 255};
                mo.pal[1] = {sh(kCol[c].r, 1.12f), sh(kCol[c].g, 1.12f), sh(kCol[c].b, 1.12f), 255};   // its lit top
                mo.pal[2] = {sh(kCol[c].r, 0.82f), sh(kCol[c].g, 0.82f), sh(kCol[c].b, 0.82f), 255};   // a darker grain
                mo.m.assign(size_t(mo.sx * mo.sy * mo.sz), 0);
                const float rx = 0.5f * float(mo.sx), ry = 0.5f * float(mo.sy), hv = float(mo.sz - 1);
                for (int k = 0; k < mo.sz; ++k)
                    for (int j = 0; j < mo.sy; ++j)
                        for (int i = 0; i < mo.sx; ++i) {
                            const float dx = (float(i) + 0.5f - rx) / rx, dy = (float(j) + 0.5f - ry) / ry;
                            const float r2 = dx * dx + dy * dy;
                            if (r2 > 1.0f) continue;   // (round or oval from above)
                            const int colH = std::max(1, int(std::lround(hv * std::sqrt(1.0f - r2) + 0.25f)));   // (the dome)
                            if (k > colH) continue;
                            const uint32_t gh = uint32_t(i * 73 + j * 31 + k * 17 + c * 7 + z * 3) * 2654435761u;
                            mo.m[size_t(i + j * mo.sx + k * mo.sx * mo.sy)] =
                                uint8_t(((gh >> 13) % 7u) == 0u ? 3 : (k == colH ? 2 : 1));
                        }
                int fx = 0, fy = 0, fz = 0;
                const int m = world.addFlyerModel(mo, "pebble", &fx, &fy, &fz, false, 1, true);
                if (m < 0) continue;
                gTsPebbleModel.push_back(m);
                gTsPebbleSize.push_back({fx, fy, fz});
            }
    }
    world.endFlyerBatch();
    world.assignModelTables();   // (see loadGrassModels: a model added after the load reads the wood's table otherwise)
    bedBoulders_.clear();
    for (size_t k = 0; k < kinds_.size(); ++k)
        if (kinds_[k].group == kRockGroup && kinds_[k].model >= 0 && kinds_[k].lenM > 0.6f && kinds_[k].lenM < 4.5f)
            bedBoulders_.push_back(int(k));
    std::printf("  lakebed  %d seaweed, %d reed/cattail, 3 clam, 1 crayfish model(s); %zu boulder kinds for the shallows\n",
                kWeedHeights * kWeedSeeds, kReedModels, bedBoulders_.size());
    std::fflush(stdout);
    weedModels_ = true;
}

namespace {
// a smooth value noise in 0..1 at `cell` metres -- where the bed's patches lie
float weedNoise(double x, double z, double cell, uint32_t salt) {
    const double fx = x / cell, fz = z / cell;
    const int ix = int(std::floor(fx)), iz = int(std::floor(fz));
    const float tx = float(fx - ix), tz = float(fz - iz);
    auto h = [&](int a, int b) {
        uint32_t v = uint32_t(a) * 73856093u ^ uint32_t(b) * 19349663u ^ salt * 83492791u;
        v ^= v >> 13, v *= 0x5bd1e995u, v ^= v >> 15;
        return float(v & 0xFFFFu) / 65535.0f;
    };
    const float sx = tx * tx * (3.0f - 2.0f * tx), sz = tz * tz * (3.0f - 2.0f * tz);
    const float a = h(ix, iz) + (h(ix + 1, iz) - h(ix, iz)) * sx;
    const float b = h(ix, iz + 1) + (h(ix + 1, iz + 1) - h(ix, iz + 1)) * sx;
    return a + (b - a) * sz;
}
// THE MOST weedNoise CAN BE anywhere in (x0, z0)-(x1, z1): the largest of its lattice corners there (a blend of corners
// never passes the largest) -- a block the bed's noise cannot reach is skipped whole (the pebble beds' pick)
float weedNoiseMax(double x0, double z0, double x1, double z1, double cell, uint32_t salt) {
    const int i0 = int(std::floor(x0 / cell)), i1 = int(std::floor(x1 / cell)) + 1;
    const int j0 = int(std::floor(z0 / cell)), j1 = int(std::floor(z1 / cell)) + 1;
    float m = 0.0f;
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            uint32_t v = uint32_t(i) * 73856093u ^ uint32_t(j) * 19349663u ^ salt * 83492791u;
            v ^= v >> 13, v *= 0x5bd1e995u, v ^= v >> 15;
            m = std::max(m, float(v & 0xFFFFu) / 65535.0f);
        }
    return m;
}
// THE BED'S KINDS: reach (m), lattice (m), depth band (m), the pool's share, the patch noise's cut, the density in it
struct BedSpec { float r, cell, dMin, dMax; int cap; float patchCut, density; uint32_t salt; };
constexpr BedSpec kBed[6] = {
    // seaweed (to 30 m since 2026-10-14: "the deeper lake beds"; reach 40 -> 80 m, user 2026-10-14: "double the seaweed render
    // distance") -- the cap is in pool SLOTS since its near clumps came in bands (2026-10-17): 20000 -> 28000 for them
    // (...and 80 -> 160 m, the cap 4x with the area -- user 2026-11-28 night, a shot over a lake: "can you double the render
    //  distance of underwater reefs"; past level 0's ~100 m the bed is read off the next level -- see the near pick)
    // (...AND x3 AGAIN, 160 -> 480 m -- user 2026-12-01: "triple the render distance of the seaweed, pebbles, and rocks. make
    //  them all on one lod": every kind on level 0's own texel at any distance, exactTexel)
    {480.0f, 0.5f, 0.6f, 30.0f, 112000, 0.50f, 0.33f, 11u},
    // (boulders: 90 -> 400 m, cap 700 -> 10000 -- user 2026-12-01: "the lakebed rocks are still popping in... it might be the LOD you set up for it, remove that LOD... make it render like the trees do": placed
    //  far out, past the water's own 150 m view, and held there as the trees are, never reloaded round you)
    // (...THREE TIMES AS MANY -- user 2026-12-01: "I want you to triple the amount of small rocks on the lake bed": the cell 5 -> 2.887 m (a third the
    //  area), the cap 10000 -> 30000)
    // (...AND HALF THAT -- user 2026-12-01: "decrease the amount of underwater rocks in half": the cell 2.887 -> 4.083 m)
    // (...AND HALF AGAIN -- user 2026-12-01, on their screen, "the pebbles is still too much": density 0.40 -> 0.20)
    // (...THE REACH x3, 400 -> 1200 m, the same evening -- "triple the render distance of the seaweed, pebbles, and rocks")
    {1200.0f, 4.083f, 0.3f, 14.0f, 30000, 0.55f, 0.20f, 31u},    // boulders: Tahoe's granite shallows
    // (THE PEBBLES' REACH -- user 2026-12-01: "make sure the seashells also render the same as the pebbles": 25 -> 384 m, the
    //  cap 1400 -> 3000 -- the pool's spare -- then 60000 with the pool +57,000 once the game was closed; nearest first)
    {384.0f, 1.2f, 0.8f, 25.0f, 60000, 0.30f, 0.20f, 41u},   // clams, strewn on the sand
    // reeds and cattails, standing out of the shallows -- half as many and a quarter nearer the bank (user 2026-10-14: "make
    // the reeds 50% thinner across the board", "bring them closer to the shore by 25%": 0.8 -> 0.6 m of water); the cap
    // is in pool slots, three a reed (its bands)
    // ...AND A QUARTER FEWER AGAIN (user 2026-10-25: "reduce the reed map wide by 25%"): 0.325 -> 0.244, the far beds' stalks
    // with them (plReedBed's densities below); and ANOTHER quarter the same hour ("reduce the reeds map wide by another
    // 25%"): 0.244 -> 0.183
    {55.0f, 0.4f, 0.05f, 0.6f, 12300, 0.45f, 0.183f, 51u},
    // (CRABS since 2026-12-01 -- user 2026-12-01: "can you add crabs to the lake bed": 30 -> 60 m, cap 60 -> 240, 0.4 m of water up)
    {60.0f, 6.0f, 0.4f, 20.0f, 240, 0.30f, 0.35f, 61u},     // crabs, on the rocks and the sand
    {2400.0f, 2.0f, 0.0f, 0.6f, 40000, 0.45f, 1.0f, 51u},   // the far reed BEDS (to the trees' radius_), 2 x 2 m tiles -- the near reeds' 0.6 m
};
constexpr float kReedNearM = 55.0f;   // kBed[kBedReed].r: the far ring starts here
const int kBedC[4] = {1, 0, -1, 0}, kBedS[4] = {0, 1, 0, -1};   // TreeSlot's quarter turns: model +x is (c, -s)

// A REED BED'S TILE (2 m, kBed[kBedReedFar].cell): does tile (gi, gj) hold one, and which, and where its foot stands --
// ONE RULE, asked by the near pick and the far worker alike, so a tile is the same tile however far off it is
struct ReedTile { double wx = 0, wz = 0; float foot = 0; int ct = 0, dn = 0, sd = 0; uint32_t hash = 0; };
bool reedTileAt(const ClipGround &g, int64_t gi, int64_t gj, ReedTile *t) {
    // (NONE where the launcher says so -- user 2026-11-12, Diablo Lake: "remove the reeds from the water": earth.bat's
    //  V2_NO_REEDS=1; near beds and far beds both ask here)
    static const bool kNoReeds = std::getenv("V2_NO_REEDS") != nullptr;
    if (kNoReeds) return false;
    const BedSpec &sp = kBed[5];   // (kBedReedFar)
    const double cm = double(sp.cell), c0f = double(ClipGround::kCell0);
    const double wx = (double(gi) + 0.5) * cm, wz = (double(gj) + 0.5) * cm;
    const float patch = 0.65f * weedNoise(wx, wz, 7.0, sp.salt) + 0.35f * weedNoise(wx, wz, 2.5, sp.salt + 6u);
    if (patch < sp.patchCut) return false;
    uint32_t v = 0;
    float cell = 0.1f;
    if (!g.texelAny(wx, wz, &v, &cell) || !ClipGround::texelWet(v)) return false;
    const float depth = float(ClipGround::texelWater(v)) * float(c0f);
    const float bedY = g.datumY + float(v & 0xFFFFu) * float(c0f);
    float foot = bedY;
    if (depth > sp.dMax) {
        // A COARSE COLUMN (a level of metres) seldom reads under the band even at the bank: a dry column beside it says
        // this is the shore -- the bed stands just under the surface there
        const double o = std::max(double(cell), cm);
        bool shore = false;
        for (int k = 0; k < 4 && !shore; ++k) {
            uint32_t vn = 0;
            const double nx = wx + (k == 0 ? o : k == 1 ? -o : 0.0), nz = wz + (k == 2 ? o : k == 3 ? -o : 0.0);
            if (g.texelAny(nx, nz, &vn) && !ClipGround::texelWet(vn)) shore = true;
        }
        if (!shore) return false;
        foot = bedY + depth - 0.4f;
    }
    uint32_t hh = uint32_t(gi) * 2654435761u ^ uint32_t(gj) * 40503u ^ 0xBEDu;
    hh ^= hh >> 15, hh *= 0x2C1B3C6Du, hh ^= hh >> 12;
    t->wx = wx, t->wz = wz, t->foot = foot, t->hash = hh;
    t->ct = weedNoise(wx, wz, 11.0, 77u) > 0.5f ? 1 : 0;   // cattails in one patch, reeds in the next
    t->dn = patch >= sp.patchCut + 0.1f ? 1 : 0;           // a dense bed in a patch's core, a thin one at its edge
    t->sd = int((hh >> 4) & 1u);
    return true;
}
}  // namespace

void TreeStream::placeWeed(int i, double originX, double originZ) {
    const Weed &w = weeds_[size_t(i)];
    World::TreeSlot &t = slots_[size_t(kWeedBase + i)];
    t.model = w.model;
    t.turn = w.kind == kBedCray ? w.dir : uint8_t((w.hash >> 20) & 3u);
    const bool odd = (t.turn & 1u) != 0u;
    const float hx = 0.5f * float(odd ? w.sz : w.sx) * VOXEL_M, hz = 0.5f * float(odd ? w.sx : w.sz) * VOXEL_M;
    t.x = float(w.wx - originX) - hx;
    t.z = float(w.wz - originZ) - hz;
    // A CRAB TURNS ABOUT ITS MIDDLE (user 2026-12-01: "the crabs are teleporting underwater" / "fix"): a tree slot turns
    // about its CORNER (World::writeTreeSlotOn's kTurn -- turn 1 lays the model's x along -z, 2 along -x, 3 along +z), so
    // the corner above, right for turn 0 only, threw a crab its own length (~0.9 m) every time it changed direction. Its
    // corner is put where each turn's box lands round (wx, wz). (The still kinds keep theirs: they never turn after placing)
    if (w.kind == kBedCray) {
        const float ax = 0.5f * float(w.sx) * VOXEL_M, az = 0.5f * float(w.sz) * VOXEL_M;
        const float cx = float(w.wx - originX), cz = float(w.wz - originZ);
        switch (t.turn & 3u) {
            case 0: t.x = cx - ax, t.z = cz - az; break;
            case 1: t.x = cx - az, t.z = cz + ax; break;
            case 2: t.x = cx + ax, t.z = cz + az; break;
            default: t.x = cx + az, t.z = cz - ax; break;
        }
    }
    t.y = w.y;
}

// THE QUARTER TURNS, AS World::writeTreeSlot WRITES THEM (row-major, about the slot's CORNER): world = R * mesh + corner,
// the mesh x the model's x, the mesh y its z (up), the mesh z its y (toWorldWhole)
static const float kReedTurn[4][9] = {{1, 0, 0, 0, 1, 0, 0, 0, 1},
                                      {0, 0, 1, 0, 1, 0, -1, 0, 0},
                                      {-1, 0, 0, 0, 1, 0, 0, 0, -1},
                                      {0, 0, -1, 0, 1, 0, 1, 0, 0}};

bool TreeStream::reedBedOf(int model, int *ct, int *dn, int *sd) const {
    if (model < 0) return false;
    for (const auto &kv : reedEdits_)
        if (kv.second.band[0] == model) { *ct = kv.second.ct, *dn = kv.second.dn, *sd = kv.second.sd; return true; }
    for (int a = 0; a < 2; ++a)
        for (int b = 0; b < 2; ++b)
            for (int c = 0; c < 2; ++c)
                if (reedBedPiece_[a][b][c][0] == model) { *ct = a, *dn = b, *sd = c; return true; }
    return false;
}

TreeStream::ReedHit TreeStream::reedUnderRay(const Vec3 &eye, const Vec3 &dir, float reach) const {
    ReedHit best;
    for (const auto &kv : weedAt_) {
        if ((kv.first >> 56) != uint64_t(kBedReed) || ((kv.first >> 52) & 15u) != 0u) continue;   // (a bed's foot band)
        const int wi = kv.second;
        const Weed &w = weeds_[size_t(wi)];
        if (w.h <= 0.0f) continue;
        const uint64_t tile = kv.first & kReedTileMask;
        const World::TreeSlot &sl = slots_[size_t(kWeedBase + wi)];
        int ct = 0, dn = 0, sd = 0;
        // the bed this tile is (its foot band's model may be an edited one, or none when that band was emptied)
        if (const auto e = reedEdits_.find(tile); e != reedEdits_.end()) ct = e->second.ct, dn = e->second.dn, sd = e->second.sd;
        else if (!reedBedOf(w.model, &ct, &dn, &sd)) continue;
        const VoxModel &vm = reedVox(tile, ct, dn, sd);
        // INTO THE MESH'S OWN FRAME, in voxels: d = eye - corner, mesh = R^T d
        const float *R = kReedTurn[sl.turn & 3];
        const float dx = eye.x - sl.x, dy = eye.y - sl.y, dz = eye.z - sl.z;
        const float o[3] = {(R[0] * dx + R[3] * dy + R[6] * dz) / VOXEL_M, (R[1] * dx + R[4] * dy + R[7] * dz) / VOXEL_M,
                            (R[2] * dx + R[5] * dy + R[8] * dz) / VOXEL_M};
        const float d[3] = {R[0] * dir.x + R[3] * dir.y + R[6] * dir.z, R[1] * dir.x + R[4] * dir.y + R[7] * dir.z,
                            R[2] * dir.x + R[5] * dir.y + R[8] * dir.z};
        const float hi[3] = {float(vm.sx), float(vm.sz), float(vm.sy)};   // mesh x, y (up), z
        float t0 = 0.0f, t1 = reach / VOXEL_M;
        bool in = true;
        for (int k = 0; k < 3 && in; ++k) {
            if (std::fabs(d[k]) < 1e-6f) {
                if (o[k] < 0.0f || o[k] > hi[k]) in = false;
                continue;
            }
            float ta = (0.0f - o[k]) / d[k], tb = (hi[k] - o[k]) / d[k];
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta), t1 = std::min(t1, tb);
            if (t0 > t1) in = false;
        }
        if (!in || (best.hit && t0 * VOXEL_M >= best.t)) continue;
        // THROUGH ITS VOXELS, a tenth of a voxel at a time: the first solid one is the stem struck
        for (float t = t0; t <= t1; t += 0.1f) {
            const int gx = int(std::floor(o[0] + d[0] * t)), gh = int(std::floor(o[1] + d[1] * t)), gz = int(std::floor(o[2] + d[2] * t));
            if (!vm.at(gx, gz, gh)) continue;
            if (best.hit && t * VOXEL_M >= best.t) break;
            best.hit = true, best.t = t * VOXEL_M, best.tile = tile;
            best.ct = ct, best.dn = dn, best.sd = sd, best.vx = gx, best.vy = gz, best.vz = gh, best.weed = wi;
            break;
        }
    }
    return best;
}

bool TreeStream::nearestReed(double wx, double wz, double *mx, double *mz, float *footY, float *topY) const {
    double bd = 1e30;
    for (const auto &kv : weedAt_) {
        if ((kv.first >> 56) != uint64_t(kBedReed) || ((kv.first >> 52) & 15u) != 0u) continue;
        const Weed &w = weeds_[size_t(kv.second)];
        if (w.h <= 0.0f) continue;
        int ct = 0, dn = 0, sd = 0;
        const uint64_t tile = kv.first & kReedTileMask;
        if (const auto e = reedEdits_.find(tile); e != reedEdits_.end()) ct = e->second.ct, dn = e->second.dn, sd = e->second.sd;
        else if (!reedBedOf(w.model, &ct, &dn, &sd)) continue;
        const VoxModel &vm = reedVox(tile, ct, dn, sd);
        // its DRAWN middle, WORLD m: the slot's corner plus the turned half-box (kReedTurn), and the slot is LOCAL --
        // placeWeed set it at the weed's middle less its (turned) half footprint, which gives the origin back
        const World::TreeSlot &sl = slots_[size_t(kWeedBase + kv.second)];
        const bool odd = (sl.turn & 1u) != 0u;
        const double ox = w.wx - double(sl.x) - 0.5 * double(odd ? w.sz : w.sx) * double(VOXEL_M);
        const double oz = w.wz - double(sl.z) - 0.5 * double(odd ? w.sx : w.sz) * double(VOXEL_M);
        const float *R = kReedTurn[sl.turn & 3];
        const float hx = 0.5f * float(vm.sx) * VOXEL_M, hz = 0.5f * float(vm.sy) * VOXEL_M;
        const double gx = double(sl.x + R[0] * hx + R[2] * hz) + ox, gz = double(sl.z + R[6] * hx + R[8] * hz) + oz;
        const double d = (gx - wx) * (gx - wx) + (gz - wz) * (gz - wz);
        if (d >= bd) continue;
        bd = d, *mx = gx, *mz = gz, *footY = w.y, *topY = w.y + float(vm.sz) * VOXEL_M;
    }
    return bd < 1e29;
}

TreeStream::ReedTaken TreeStream::cutReed(World &world, const ReedHit &hit) {
    ReedTaken out;
    if (!hit.hit || hit.weed < 0) return out;
    const World::TreeSlot sl = slots_[size_t(kWeedBase + hit.weed)];
    // ITS OWN COPY of the bed, if it has none yet
    auto ei = reedEdits_.find(hit.tile);
    if (ei == reedEdits_.end()) {
        ReedEdit e;
        e.ct = hit.ct, e.dn = hit.dn, e.sd = hit.sd, e.vox = reedBedVox_[hit.ct][hit.dn][hit.sd];
        ei = reedEdits_.emplace(hit.tile, std::move(e)).first;
    }
    ReedEdit &E = ei->second;
    VoxModel &vm = E.vox;
    if (!vm.at(hit.vx, hit.vy, hit.vz)) return out;
    // -- ONE REED IS EVERYTHING JOINED TO THE VOXEL STRUCK: 26-way, so stems touching at a face, an edge or a corner
    //    are one, and a stem a voxel's gap away from it is another ------------------------------------------------
    const int SX = vm.sx, SY = vm.sy, SZ = vm.sz;
    std::vector<uint8_t> seen(size_t(SX) * size_t(SY) * size_t(SZ), 0);
    std::vector<int> stack, comp;
    auto idx = [&](int x, int y, int z) { return x + y * SX + z * SX * SY; };
    stack.push_back(idx(hit.vx, hit.vy, hit.vz));
    seen[size_t(stack.back())] = 1;
    int x0 = SX, x1 = -1, y0 = SY, y1 = -1, z0 = SZ, z1 = -1;
    while (!stack.empty()) {
        const int i = stack.back();
        stack.pop_back();
        comp.push_back(i);
        const int x = i % SX, y = (i / SX) % SY, z = i / (SX * SY);
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y), z0 = std::min(z0, z), z1 = std::max(z1, z);
        for (int c = -1; c <= 1; ++c)
            for (int b = -1; b <= 1; ++b)
                for (int a = -1; a <= 1; ++a) {
                    const int nx = x + a, ny = y + b, nz = z + c;
                    if (nx < 0 || ny < 0 || nz < 0 || nx >= SX || ny >= SY || nz >= SZ) continue;
                    const int j = idx(nx, ny, nz);
                    if (seen[size_t(j)] || !vm.m[size_t(j)]) continue;
                    seen[size_t(j)] = 1;
                    stack.push_back(j);
                }
    }
    // the reed, in its own box, out of the bed
    VoxModel &r = out.vox;
    r.sx = x1 - x0 + 1, r.sy = y1 - y0 + 1, r.sz = z1 - z0 + 1, r.pal = vm.pal;
    r.m.assign(size_t(r.sx) * size_t(r.sy) * size_t(r.sz), 0);
    for (int i : comp) {
        const int x = i % SX, y = (i / SX) % SY, z = i / (SX * SY);
        r.m[size_t(x - x0) + size_t(y - y0) * size_t(r.sx) + size_t(z - z0) * size_t(r.sx) * size_t(r.sy)] = vm.m[size_t(i)];
        vm.m[size_t(i)] = 0;
    }
    out.voxels = int(comp.size());
    out.baseModel = reedBed_[E.ct][E.dn][E.sd];
    out.turn = int(sl.turn & 3);
    // WHERE IT STOOD: the middle of the cube the app builds round it (n on a side, the reed centred across, its foot on
    // the cube's floor -- harvestCrop's layout), carried through the slot's turn from its corner
    {
        const int n = std::max(r.sx, std::max(r.sy, r.sz));
        const float cxv = float(x0 - (n - r.sx) / 2) + 0.5f * float(n), cyv = float(y0 - (n - r.sy) / 2) + 0.5f * float(n);
        const float chv = float(z0) + 0.5f * float(n);
        const float p[3] = {cxv * VOXEL_M, chv * VOXEL_M, cyv * VOXEL_M};   // mesh x, y (up), z
        const float *R = kReedTurn[sl.turn & 3];
        out.centre = Vec3(sl.x + R[0] * p[0] + R[1] * p[1] + R[2] * p[2], sl.y + R[3] * p[0] + R[4] * p[1] + R[5] * p[2],
                          sl.z + R[6] * p[0] + R[7] * p[1] + R[8] * p[2]);
    }
    out.ok = true;
    // -- WHAT STANDS OF THE BED -------------------------------------------------------------------------------------
    bool any = false;
    for (uint8_t v : vm.m)
        if (v) { any = true; break; }
    if (!any) {
        out.bedGone = true;
        reedCut_.insert(hit.tile);
        reedEdits_.erase(ei);
        for (auto *at : {&weedAt_, &farAt_})
            for (auto it = at->begin(); it != at->end();) {
                const uint64_t kd = it->first >> 56;
                if ((kd == kBedReed || kd == kBedReedFar) && (it->first & kReedTileMask) == hit.tile) {
                    slots_[size_t(kWeedBase + it->second)] = World::TreeSlot{};
                    weeds_[size_t(it->second)].h = 0.0f;
                    weedFree_.push_back(it->second);
                    reedCutFreed_.push_back(it->second);
                    it = at->erase(it);
                } else {
                    ++it;
                }
            }
        return out;
    }
    // ...RE-MADE AS ITS OWN MODELS: the whole bed (the far ring draws it) and its bands (the near sway), cut where the
    // bed's own bands are cut -- one material upload for the four (the batch)
    world.beginMaterialBatch();
    {
        int sx = 0, sy = 0, sz = 0;
        E.whole = world.addFlyerModel(vm, "reed bed (cut)", &sx, &sy, &sz, false, World::kLifeMatch, false);
        for (int pc = 0; pc < kReedPieces; ++pc) {
            const int bz0 = reedBedZ0_[E.ct][E.dn][E.sd][pc], bh = std::max(1, reedBedH_[E.ct][E.dn][E.sd][pc]);
            VoxModel b;
            b.sx = vm.sx, b.sy = vm.sy, b.sz = bh, b.pal = vm.pal;
            b.m.assign(size_t(b.sx) * size_t(b.sy) * size_t(b.sz), 0);
            bool bandAny = false;
            for (int z = bz0; z < bz0 + bh && z < vm.sz; ++z)
                for (int y = 0; y < vm.sy; ++y)
                    for (int x = 0; x < vm.sx; ++x)
                        if (const uint8_t v = vm.at(x, y, z)) {
                            b.m[size_t(x) + size_t(y) * size_t(b.sx) + size_t(z - bz0) * size_t(b.sx) * size_t(b.sy)] = v;
                            bandAny = true;
                        }
            E.band[pc] = bandAny ? world.addFlyerModel(b, "reed bed band (cut)", &sx, &sy, &sz, false, World::kLifeMatch, false) : -1;
        }
        world.assignModelTables();   // (a model added after the load reads the wood's table otherwise -- loadWeedModels)
    }
    world.endMaterialBatch();
    // the tile's slots, near and far, onto them now
    for (auto *at : {&weedAt_, &farAt_})
        for (const auto &kv : *at) {
            const uint64_t kd = kv.first >> 56;
            if ((kd != kBedReed && kd != kBedReedFar) || (kv.first & kReedTileMask) != hit.tile) continue;
            Weed &w = weeds_[size_t(kv.second)];
            World::TreeSlot &t = slots_[size_t(kWeedBase + kv.second)];
            const int m = kd == kBedReed ? E.band[(kv.first >> 52) & 15u] : E.whole;
            w.model = m;
            if (kd == kBedReed || t.model >= 0) t.model = m;   // (a far bed hidden in the near disc stays hidden)
            reedCutFreed_.push_back(kv.second);
        }
    return out;
}

void TreeStream::weedUpdate(ClipGround &ground, const Vec3 &eye, World &world, float dt, bool on, bool sway) {
    dt = std::clamp(dt, 0.0f, 0.1f);
    weedSlots_.clear(), weedLx_.clear(), weedLz_.clear(), weedOx_.clear(), weedOz_.clear();
    static const bool kNoBed = std::getenv("V2_NO_BED") != nullptr;   // a MEASURING switch: the whole lake-bed pool off
    // ...AND PICKED AGAIN WHEN THE WATER RULES CHANGE (user 2026-12-01, the lakes made twice as deep in a running earth.bat:
    // "now theres floating seaweed in the water"): its clumps stood on the beds they were picked on -- the old, shallower
    // ones. A new ClipGround::waterRulesStamp (the trees' restreamAll's cue) empties the pool; the next frame picks again
    static long long weedWaterSeen = ClipGround::waterRulesStamp();
    const long long weedWs = ClipGround::waterRulesStamp();
    const bool weedRulesNew = weedWs != weedWaterSeen;
    weedWaterSeen = weedWs;
    // ...NOT EMPTIED ANY MORE (user 2026-12-01: "the lakebed rocks are still popping in... it might b..."): with the bank curve on (V2_BANK_CONE) the stamp
    // moves with EVERY new near window, so the pool went out and came back each time -- every stone, shell and seaweed popping.
    // Now a stamp only asks for a fresh pick, and the pick moves what stands on a changed bed in place (integrate)
    static bool weedRepick = false;
    if (weedRulesNew) weedRepick = true;
    // (NOT the lakebed pick's cache: it reads its own bed probe, never the near windows -- and with the bank curve on this stamp
    //  moves with each near window, so flying flushed it every 10 s: a 1.6 s pick and a 147 ms whole re-diff on the frame,
    //  measured 2026-12-01. Its cache goes with the [L] lakebed switches instead -- gWaterExtraBits, in the pick)
    if (!on || !ok || !ground.ok || kNoBed) {
        if (weedLive_) {
            for (int s = kWeedBase; s < kWeedBase + kWeedSlots; ++s) slots_[size_t(s)] = World::TreeSlot{};
            world.setTreeBand(slots_, {{kWeedBase, kWeedBase + int(weeds_.size())}}, false);
            if (nearFuture_.valid()) nearFuture_.get();   // (a pick in flight: let it finish, then drop it)
            weeds_.clear(), weedAt_.clear(), farAt_.clear(), weedFree_.clear();
            gTsBedFull.store(1);   // (the pool emptied: the next pick sends the whole list)
            if (gTsCrabSet) gTsCrabSet->clear(), gTsSwaySet->clear(), gTsSwayNear->clear(), gTsCrabList->clear();
            visX_ = 1e30;
            nearCx_ = nearCz_ = 1e30, holeDirty_ = true;
            weedLive_ = false;
        }
        weedPlants = 0;
        return;
    }
    loadWeedModels(world);
    weedClock_ = std::fmod(weedClock_ + dt, 600.0f);
    const double c0 = double(ClipGround::kCell0);
    // the bed under a world point: its foot (LOCAL y) and the water over it, false off level 0 or dry
    auto bedAt = [&](double wx, double wz, float *footY, float *depthM, bool *hole) {
        uint32_t v = 0;
        if (!ground.texel0(int64_t(std::floor(wx / c0)), int64_t(std::floor(wz / c0)), &v)) { if (hole) *hole = true; return false; }
        if (!ClipGround::texelWet(v)) return false;
        *depthM = float(ClipGround::texelWater(v)) * float(c0);
        *footY = ground.datumY + float(v & 0xFFFFu) * float(c0);
        return true;
    };
    const double ewx = ground.originX + double(eye.x), ewz = ground.originZ + double(eye.z);
    // THE FAR REEDS, ON A WORKER: the shallows out to the trees' reach on a 6 m lattice, off whichever clip level holds
    // each point -- ~640 k sites, so never on the frame. Started when the eye has gone 40 m or 15 s; taken when done.
    bool farFresh = false;
    if (farFuture_.valid() && farFuture_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        farCands_ = farFuture_.get();
        farFresh = true;
    }
    if (!farFuture_.valid() && reedModel_[0] >= 0 &&
        ((ewx - farCx_) * (ewx - farCx_) + (ewz - farCz_) * (ewz - farCz_) > 40.0 * 40.0 ||
         weedClock_ - farPickT_ > (farCands_.empty() ? 3.0f : 15.0f) ||   // (none yet -- the levels or the water not in: soon again)
         weedClock_ < farPickT_)) {
        farCx_ = ewx, farCz_ = ewz, farPickT_ = weedClock_;
        const ClipGround *gp = &ground;
        // AS FAR AS THE TREES (their own radius) -- as far as they WERE: the trees' doubling (2026-10-24) is theirs only
        const float farR = std::max(std::min(radius_, 1600.0f), kReedNearM + 50.0f);
        farFuture_ = std::async(std::launch::async, [this, gp, ewx, ewz, farR]() {
            std::vector<BedCand> out;
            const BedSpec &sp = kBed[kBedReedFar];
            const double cm = double(sp.cell);
            const int64_t g0 = int64_t(std::floor((ewx - farR) / cm)), g1 = int64_t(std::floor((ewx + farR) / cm));
            const int64_t h0 = int64_t(std::floor((ewz - farR) / cm)), h1 = int64_t(std::floor((ewz + farR) / cm));
            for (int64_t gj = h0; gj <= h1; ++gj)
                for (int64_t gi = g0; gi <= g1; ++gi) {
                    // a 2 m tile, its middle on the lattice: the beds meet edge to edge
                    const double wx = (double(gi) + 0.5) * cm, wz = (double(gj) + 0.5) * cm;
                    const double dx = wx - ewx, dz = wz - ewz;
                    const float d2 = float(dx * dx + dz * dz);
                    if (d2 >= farR * farR) continue;   // (no hole round the eye here: the pick cuts it where the eye IS)
                    ReedTile rt;
                    if (!reedTileAt(*gp, gi, gj, &rt)) continue;
                    Weed w;
                    w.wx = rt.wx, w.wz = rt.wz, w.hash = rt.hash, w.kind = kBedReedFar, w.y = rt.foot;
                    w.model = reedBed_[rt.ct][rt.dn][rt.sd], w.sx = w.sz = 20, w.h = 2.0f;
                    if (w.model < 0) continue;
                    const uint64_t key = (uint64_t(kBedReedFar) << 56) | ((uint64_t(uint32_t(int32_t(gi))) & 0x3FFFFFFull) << 26) |
                                         (uint64_t(uint32_t(int32_t(gj))) & 0x3FFFFFFull);
                    out.push_back({d2, key, w});
                }
            if (int(out.size()) > sp.cap) {
                std::nth_element(out.begin(), out.begin() + sp.cap, out.end(), [](const BedCand &a, const BedCand &b) { return a.d2 < b.d2; });
                out.resize(size_t(sp.cap));
            }
            return out;
        });
    }
    // -- THE POOL, KEPT UP TO DATE: a list in, the slots that changed out ------------------------------------------------
    std::vector<int> changed;
    const auto tIntegrate = std::chrono::steady_clock::now();
    auto integrate = [&](std::vector<BedCand> &&list, std::unordered_map<uint64_t, int> &at, bool isFar) {
        std::unordered_map<uint64_t, int> next;
        next.reserve(list.size() * 2 + 16);
        std::vector<size_t> fresh;
        std::unordered_map<int, char> kept;
        kept.reserve(at.size() * 2 + 16);
        // (THE PEBBLES' EDGE: with the lily pads' reach their share (kPebbleCap) runs out before 384 m in a lake of beds, so
        //  a pebble the pick cut is held only inside the farthest one it kept -- or the held ones pile up past the share)
        //  (...the seashells the same, at the pebbles' reach since the same day)
        double pebEdge2 = kPebbleReachM * kPebbleReachM, shellEdge2 = double(kBed[kBedClam].r) * double(kBed[kBedClam].r);
        if (!isFar) {
            int pebN = 0, shellN = 0;
            float pebMax = 0.0f, shellMax = 0.0f;
            for (const BedCand &c : list) {
                const uint64_t ck = c.key >> 56;
                if (ck == kPebbleKey) ++pebN, pebMax = std::max(pebMax, c.d2);
                else if (ck == kBedClam) ++shellN, shellMax = std::max(shellMax, c.d2);
            }
            if (pebN >= kPebbleCap) pebEdge2 = double(pebMax);
            if (shellN >= kBed[kBedClam].cap) shellEdge2 = double(shellMax);
        }
        for (size_t q = 0; q < list.size(); ++q) {
            // A CUT BED STAYS CUT (cutReed): its tile is left out of every list, near and far
            if (!reedCut_.empty()) {
                const uint64_t kd = list[q].key >> 56;
                if ((kd == kBedReed || kd == kBedReedFar) && reedCut_.count(list[q].key & kReedTileMask)) continue;
            }
            const auto it = at.find(list[q].key);
            if (it != at.end()) {
                next.emplace(list[q].key, it->second), kept.emplace(it->second, 1);
                // ...AND ONE STILL STANDING FOLLOWS ITS BED (the floating seaweed's fix, without emptying the pool): a
                // seaweed, stone or shell whose bed was repainted under it takes the new pick's foot and model in place
                const uint64_t kd = list[q].key >> 56;
                if (!isFar && (kd == kBedWeed || kd == kBedBoulder || kd == kBedClam || kd == kPebbleKey)) {
                    Weed &cw = weeds_[size_t(it->second)];
                    const Weed &nw = list[q].w;
                    if (cw.model != nw.model || std::fabs(cw.y - nw.y) > 0.02f) {
                        cw = nw;
                        placeWeed(it->second, ground.originX, ground.originZ);
                        changed.push_back(it->second);
                    }
                }
            } else {
                fresh.push_back(q);
            }
        }
        for (const auto &kv : at)
            if (!kept.count(kv.second)) {
                // A STONE OR A SHELL STAYS PUT (user 2026-12-01: "rocks that are in the water keep dissapering then reappearing"):
                // a pick leaves one out where its column was not in yet (out at the levels' edge) or its depth read a hair over
                // the band's edge on another level -- and the next pick put it back. Placed once, it stays until the eye is past
                // 95% of its kind's reach, or its switch goes off
                if (!isFar) {
                    const uint64_t kd = kv.first >> 56;
                    const bool on = ((kd == kBedBoulder || kd == kPebbleKey) && ((gWaterExtraBits >> 16) & 1u)) ||
                                    (kd == kBedClam && ((gWaterExtraBits >> 18) & 1u)) || (kd == kBedCray && ((gWaterExtraBits >> 19) & 1u));
                    // (...NOT THE STONES, SHELLS OR PEBBLES ANY MORE -- user 2026-12-01: "the pebble render glitch is still
                    //  happening through the water. fix": they read level 0's own texel at any distance now (exactTexel), so a
                    //  pick is final -- and holding kept the ones placed on the levels' old reading, metres over the bed near
                    //  the surface, until the eye was 365 m off. The crabs still walk the levels' reading and keep it)
                    const bool exactKind = kd == kBedBoulder || kd == kBedClam || kd == kPebbleKey;
                    if (on && !exactKind && kd < 6) {
                        const Weed &ow = weeds_[size_t(kv.second)];
                        const double ddx = ow.wx - ewx, ddz = ow.wz - ewz, rr = 0.95 * (kd == kPebbleKey ? kPebbleReachM : double(kBed[kd].r));
                        // (...ONLY PAST LEVEL 0 -- user 2026-12-01, the piles made of small stones: "look at my screen, still big
                        //  rocks": held to 95% of the reach, a stone the rules no longer place stayed for 380 m. The flicker
                        //  was the coarser levels' reading, past ~100 m; nearer, the pick is exact and its word is final)
                        const double hd2 = ddx * ddx + ddz * ddz;
                        if (ow.h > 0.0f && hd2 < rr * rr && hd2 > 100.0 * 100.0 && (kd != kPebbleKey || hd2 < pebEdge2) && (kd != kBedClam || hd2 < shellEdge2)) {
                            next.emplace(kv.first, kv.second);
                            continue;
                        }
                    }
                }
                slots_[size_t(kWeedBase + kv.second)] = World::TreeSlot{};
                weeds_[size_t(kv.second)].h = 0.0f;
                weedFree_.push_back(kv.second);
                changed.push_back(kv.second);
            }
        for (size_t q : fresh) {
            int i;
            if (!weedFree_.empty()) i = weedFree_.back(), weedFree_.pop_back();
            else if (int(weeds_.size()) < kWeedSlots) i = int(weeds_.size()), weeds_.push_back(Weed{});
            else {
                if (!isFar) gTsBedFull.store(1);   // (a near one left out: the next pick sends the whole list -- gTsBedPrev)
                continue;
            }
            weeds_[size_t(i)] = list[q].w;
            if (!reedEdits_.empty()) {   // A BED WITH REEDS TAKEN OUT is drawn with its own models (cutReed)
                const uint64_t kd = list[q].key >> 56;
                if (kd == kBedReed || kd == kBedReedFar)
                    if (const auto e = reedEdits_.find(list[q].key & kReedTileMask); e != reedEdits_.end())
                        weeds_[size_t(i)].model = kd == kBedReed ? e->second.band[(list[q].key >> 52) & 15u] : e->second.whole;
            }
            if (isFar) slots_[size_t(kWeedBase + i)] = World::TreeSlot{};   // (shown by the hole pass below)
            else placeWeed(i, ground.originX, ground.originZ);
            next.emplace(list[q].key, i);
            changed.push_back(i);
        }
        at.swap(next);
    };
    if (nearFuture_.valid() && nearFuture_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        NearPick np = nearFuture_.get();
        weedHoles_ = np.holes;
        const size_t nIn = np.cands.size();
        // A DIFF FROM THE WORKER (gTsBedPrev -- user 2026-12-01: "the performance is awful on the water now", measured: the
        // whole ~440 k list re-diffed here, 140-170 ms ON THE FRAME every pick, a hitch every 2 s standing still): the last
        // entry d2 -2 marks one -- the gone (d2 -1) let go first, then the new placed. A whole list otherwise, as before
        const bool diff = !np.cands.empty() && np.cands.back().d2 == -2.0f;
        if (diff) {
            np.cands.pop_back();
            for (const BedCand &c : np.cands) {
                if (c.d2 != -1.0f) continue;
                const auto it = weedAt_.find(c.key);
                if (it == weedAt_.end()) continue;
                const int i = it->second;
                slots_[size_t(kWeedBase + i)] = World::TreeSlot{};
                weeds_[size_t(i)].h = 0.0f;
                weedFree_.push_back(i);
                changed.push_back(i);
                weedAt_.erase(it);
            }
            for (const BedCand &c : np.cands) {
                if (c.d2 < 0.0f) continue;
                const uint64_t kd = c.key >> 56;
                if (!reedCut_.empty() && (kd == kBedReed || kd == kBedReedFar) && reedCut_.count(c.key & kReedTileMask)) continue;
                if (weedAt_.count(c.key)) continue;
                int i;
                if (!weedFree_.empty()) i = weedFree_.back(), weedFree_.pop_back();
                else if (int(weeds_.size()) < kWeedSlots) i = int(weeds_.size()), weeds_.push_back(Weed{});
                else { gTsBedFull.store(1); continue; }   // (the pool full: the next pick sends the whole list)
                weeds_[size_t(i)] = c.w;
                if (!reedEdits_.empty() && (kd == kBedReed || kd == kBedReedFar))
                    if (const auto e = reedEdits_.find(c.key & kReedTileMask); e != reedEdits_.end())
                        weeds_[size_t(i)].model = kd == kBedReed ? e->second.band[(c.key >> 52) & 15u] : e->second.whole;
                placeWeed(i, ground.originX, ground.originZ);
                weedAt_.emplace(c.key, i);
                changed.push_back(i);
            }
        } else {
            integrate(std::move(np.cands), weedAt_, false);
        }
        if (gTsBedLog)   // (the MAIN THREAD's share of a pick: the diff into the pool)
            std::printf("bedpick: integrate %.1f ms on the frame (%zu in, %zu standing, %zu changed)\n",
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tIntegrate).count(), nIn,
                        weedAt_.size(), changed.size()),
                std::fflush(stdout);
        weedLive_ = true;
        // (THE SEA PICKLES WERE PLACED HERE -- removed, user 2026-12-01: "remove the seapickles")
        nearCx_ = np.cx, nearCz_ = np.cz, holeDirty_ = true;   // (the hole goes where these near beds stand)
    }
    static const bool kNoFarReeds = std::getenv("V2_NO_FAR_REEDS") != nullptr;   // a MEASURING switch
    if (farFresh) {
        std::vector<BedCand> fl = kNoFarReeds ? std::vector<BedCand>{} : farCands_;
        integrate(std::move(fl), farAt_, true);
        holeDirty_ = true;   // (cut the hole again, all of it)
    }
    // THE FAR BEDS' HOLE, cut round THE NEAR BEDS ON SHOW -- their pick's eye, not the eye now (user 2026-10-14, a debug
    // video: "the reeds in the water are not rendering properly. they keep dissapearing"): cut where the eye IS, it ran
    // ahead of the near pick (a worker, at most every half second) when the player flew -- the far tiles hidden round the
    // new eye, the near ones still standing round the old: a strip of lake with no reeds at all, flickering as the picks
    // caught up. Round the same middle the two are each other's complement, tile for tile (reedTileAt). Only the slots
    // whose state changes are written.
    if (holeDirty_) {
        holeDirty_ = false;
        visX_ = nearCx_, visZ_ = nearCz_;
        for (const auto &kv : farAt_) {
            const int i = kv.second;
            const Weed &w = weeds_[size_t(i)];
            const double fx = w.wx - nearCx_, fz = w.wz - nearCz_;
            const bool show = fx * fx + fz * fz >= double(kReedNearM) * double(kReedNearM);
            const bool shown = slots_[size_t(kWeedBase + i)].model >= 0;
            if (show == shown) continue;
            if (show) placeWeed(i, ground.originX, ground.originZ);
            else slots_[size_t(kWeedBase + i)] = World::TreeSlot{};
            changed.push_back(i);
        }
    }
    changed.insert(changed.end(), reedCutFreed_.begin(), reedCutFreed_.end());   // (beds cut since the last frame)
    reedCutFreed_.clear();
    if (!changed.empty()) {
        std::sort(changed.begin(), changed.end());
        changed.erase(std::unique(changed.begin(), changed.end()), changed.end());
        std::vector<std::pair<int, int>> runs;
        for (int i : changed) {
            if (!runs.empty() && i - runs.back().second <= 32) runs.back().second = i + 1;
            else runs.push_back({i, i + 1});
        }
        for (auto &r : runs) r.first += kWeedBase, r.second += kWeedBase;
        world.setTreeBand(slots_, runs, false, /*soft=*/true);
    }
    // THE MOVERS' LISTS (see gTsCrabSet), kept from this frame's changes -- from the whole pool only the first time
    {
        bool crabsMoved = false, swayMoved = false;
        auto classify = [&](size_t i) {
            const bool live = i < weeds_.size() && weeds_[i].h > 0.0f;
            const uint8_t kind = live ? weeds_[i].kind : uint8_t(255);
            if (live && kind == kBedCray) crabsMoved |= gTsCrabSet->insert(int(i)).second;
            else crabsMoved |= gTsCrabSet->erase(int(i)) > 0;
            if (live && (kind == kBedWeed || kind == kBedReed || kind == kBedReedFar)) swayMoved |= gTsSwaySet->insert(int(i)).second;
            else swayMoved |= gTsSwaySet->erase(int(i)) > 0;
        };
        if (!gTsCrabSet) {
            gTsCrabSet = new std::unordered_set<int>(), gTsSwaySet = new std::unordered_set<int>();
            gTsSwayNear = new std::vector<int>(), gTsCrabList = new std::vector<int>();
            for (size_t i = 0; i < weeds_.size(); ++i) classify(i);
            crabsMoved = swayMoved = true;
        } else {
            for (int i : changed)
                if (size_t(i) < weeds_.size()) classify(size_t(i));
        }
        if (crabsMoved) {
            gTsCrabList->assign(gTsCrabSet->begin(), gTsCrabSet->end());
            std::sort(gTsCrabList->begin(), gTsCrabList->end());
        }
        // (the swaying ones near the eye, again when the set changed or the eye has gone 25 m)
        static double swayCx = 1e30, swayCz = 1e30;
        if (swayMoved || (ewx - swayCx) * (ewx - swayCx) + (ewz - swayCz) * (ewz - swayCz) > 25.0 * 25.0) {
            swayCx = ewx, swayCz = ewz;
            const double rr = std::max(kWeedSwayM, 250.0) + 30.0;
            gTsSwayNear->clear();
            for (int i : *gTsSwaySet) {
                const Weed &w = weeds_[size_t(i)];
                if ((w.wx - ewx) * (w.wx - ewx) + (w.wz - ewz) * (w.wz - ewz) <= rr * rr) gTsSwayNear->push_back(i);
            }
            std::sort(gTsSwayNear->begin(), gTsSwayNear->end());
        }
    }
    // -- THE NEXT NEAR PICK: on a worker, when the eye has gone 4 m, every 2 s, or the ground had holes ------------------
    const double mx = ewx - weedCx_, mz = ewz - weedCz_;
    if (!nearFuture_.valid() &&
        (!weedLive_ || weedRepick || weedClock_ < weedPickT_ || ((mx * mx + mz * mz > 4.0 * 4.0 || weedHoles_) && weedClock_ - weedPickT_ > 0.5f) ||
         weedClock_ - weedPickT_ > 2.0f)) {   // (and every 2 s: the ground under it can change -- water turned on, a repaint)
        weedPickT_ = weedClock_;
        weedRepick = false;
        weedCx_ = ewx, weedCz_ = ewz;
        const ClipGround *gp = &ground;
        const bool flush = bedFlush_;   // (the water's rules changed: the cache and the probe are picked again -- bedBlocks_)
        bedFlush_ = false;
        // (a WHOLE list, not a diff, after a flush, with the pool not yet live, or when the main thread asked -- gTsBedFull)
        const bool wholePick = flush || !weedLive_ || gTsBedFull.exchange(0) != 0;
        nearFuture_ = std::async(std::launch::async, [this, gp, ewx, ewz, flush, wholePick]() {
            NearPick out;
            out.cx = ewx, out.cz = ewz;
            const double c0n = double(ClipGround::kCell0);
            using Cand = BedCand;
            // (the STONES AND SHELLS FIRST, then the seaweed: a full pool turns away the last in the list -- 2026-12-01)
            static constexpr int kPickOrder[kBedKinds] = {kBedBoulder, kBedClam, kBedWeed, kBedReed, kBedCray, kBedReedFar};
            // THE BED'S OWN HEIGHT, AT ANY DISTANCE, ONE RULE (user 2026-12-01: v2_edit_011 "look at how the pebbles glitch
            // through the water", then "make them all on one lod", "the rocks and seashells ARE STILL popping in instantly"):
            // every stone, shell, pebble, crab and seaweed reads level 0's own texel off the BED PROBE (ClipGround::bedProbe --
            // the DEM, its shore and the surveyed bed over the whole reach), near or far, so where one stands never depends on
            // where the eye is -- and a block, once picked, is kept (bedBlocks_). (The levels' columns gave a stone its height
            // from a point metres off, past level 0; groundTexel's texel had no shore at all -- every far lake read dry)
            constexpr double kBedProbePadM = 250.0, kBedProbeMoveM = 200.0;
            const double maxReach = std::max({kPebbleReachM, double(kBed[kBedBoulder].r), double(kBed[kBedWeed].r), double(kBed[kBedClam].r)});
            // (the [L] lakebed switches, and THE PICK'S OWN RULES' VERSION in the top bits -- a rule changed in a live reload
            //  empties the cache, or the blocks picked before it kept their old stones: bump kBedRulesVer with any change below)
            constexpr uint32_t kBedRulesVer = 1;   // (1: no pebbles on the shore steps, 12-01)
            const uint32_t bits = gWaterExtraBits ^ (kBedRulesVer << 26);
            if (flush || bits != bedBits_) bedBlocks_.clear(), bedBits_ = bits;
            if (flush || !bedProbe_ || std::fabs(ewx - bedProbeX_) > kBedProbeMoveM || std::fabs(ewz - bedProbeZ_) > kBedProbeMoveM) {
                const double m = maxReach + kBedProbePadM;
                const auto t0 = std::chrono::steady_clock::now();
                auto p = std::make_shared<ClipGround::BedProbe>(const_cast<ClipGround *>(gp)->bedProbe(ewx - m, ewz - m, ewx + m, ewz + m));
                if (gTsBedLog)
                    std::printf("bedpick: probe %.0f ms (%d x %d, lakes %d)\n",
                                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), p->v.w, p->v.h,
                                int(p->s.any)),
                        std::fflush(stdout);
                if (p->ok) bedProbe_ = p, bedProbeX_ = ewx, bedProbeZ_ = ewz;
            }
            const ClipGround::BedProbe *probe = static_cast<const ClipGround::BedProbe *>(bedProbe_.get());
            const auto tPick = std::chrono::steady_clock::now();
            int filled = 0;
            auto exactTexel = [&](double wx, double wz, uint32_t *v) -> bool {
                if (!probe || !probe->ok) return gp->texelAny(wx, wz, v);
                *v = gp->bedTexel(int64_t(std::floor(wx / c0n)), int64_t(std::floor(wz / c0n)), *probe);
                return true;
            };
            // IS THERE WATER IN OR NEAR A BLOCK (x0, z0)-(x1, z1)? -- the probe's own cover on a 5 x 5 grid over it and 8 m round
            // (a block with no lake near it costs 25 reads, not a lattice). The probe's, not the levels': the answer is kept
            auto bedBlockWet = [&](double x0, double z0, double x1, double z1) -> bool {
                if (!probe || !probe->ok) return true;
                constexpr double kPad = 8.0;
                x0 -= kPad, z0 -= kPad, x1 += kPad, z1 += kPad;
                for (int j = 0; j < 5; ++j)
                    for (int i = 0; i < 5; ++i) {
                        const double x = x0 + (x1 - x0) * double(i) / 4.0, z = z0 + (z1 - z0) * double(j) / 4.0;
                        if ((probe->v.cover(x, z) >> 4) == 5) return true;   // (ClipGround's isWater)
                    }
                return false;
            };
            const bool bedRocks = (gWaterExtraBits >> 16) & 1u, weedVary = (gWaterExtraBits >> 17) & 1u;
            // (bit 18: the seashells; bit 19: the crabs -- the [L] water rows)
            const bool bedShells = (gWaterExtraBits >> 18) & 1u, bedCrabs = (gWaterExtraBits >> 19) & 1u;
            // (THE BEACHES' COLOURED SHELLS ON THE BED TOO -- user 2026-12-01: "I want you to add the colorful seashells to the lake
            //  beds as well": the scallop, clam and conch in orange, purple and cyan (kShellGroup -- shellModel))
            // (THE BED'S SHELLS HALVED ON water.bat TOO -- user 2026-12-03: "reduce the seashells in half on water.bat": V2_SHELL_P
            //  over the beaches' kShellP scales a bed shell's chance the same, 0.15 / 0.30 there)
            const char *bedShellEnv = std::getenv("V2_SHELL_P");
            const float bedShellK = bedShellEnv ? std::clamp(float(std::atof(bedShellEnv)), 0.0f, 1.0f) / kShellP : 1.0f;
            std::vector<int> colShells;
            for (size_t k = 0; k < kinds_.size(); ++k)
                if (kinds_[k].group == kShellGroup && kinds_[k].model >= 0) colShells.push_back(int(k));
            // ONE KIND'S BLOCK (bx, bz) -- nb x nb lattice cells from (bx * nb, bz * nb) -- into dst, whatever the eye
            auto fillBlock = [&](int kind, const BedSpec &sp, int64_t bx, int64_t bz, int64_t nb, std::vector<BedCached> &dst) {
                const double cm = double(sp.cell);
                const int64_t i0 = bx * nb, j0 = bz * nb;
                if (!bedBlockWet(double(i0) * cm, double(j0) * cm, double(i0 + nb) * cm, double(j0 + nb) * cm)) return;
                for (int64_t gj = j0; gj < j0 + nb; ++gj)
                    for (int64_t gi = i0; gi < i0 + nb; ++gi) {
                        uint32_t hh = uint32_t(gi) * 2654435761u ^ uint32_t(gj) * 40503u ^ (0x7EEDu + sp.salt * 7919u);
                        hh ^= hh >> 15, hh *= 0x2C1B3C6Du, hh ^= hh >> 12;
                        const double wx = (double(gi) + 0.2 + 0.6 * double(hh & 255u) / 255.0) * cm;
                        const double wz = (double(gj) + 0.2 + 0.6 * double((hh >> 8) & 255u) / 255.0) * cm;
                        const float patch = 0.65f * weedNoise(wx, wz, 7.0, sp.salt) + 0.35f * weedNoise(wx, wz, 2.5, sp.salt + 6u);
                        // THE ROCK PILES (user 2026-12-01: "I want you to create areas where theres piles of rock underwater"): where a slow
                        // 35 m noise runs high, every cell holds a stone whatever the patches say, and a heap of small stones on it
                        float pileT = 0.0f;
                        if (kind == kBedBoulder) {
                            const float pn = weedNoise(wx, wz, 35.0, sp.salt + 23u);
                            if (pn > 0.70f) pileT = std::min(1.0f, (pn - 0.70f) / 0.22f);
                        }
                        if (patch < sp.patchCut && pileT <= 0.0f) continue;
                        // (HALF THE PILES' CELLS -- user 2026-12-01, on their screen: "the pebbles is still too much")
                        if (kind == kBedBoulder && pileT > 0.0f && (((hh * 0x9E3779B1u) ^ (hh >> 11)) & 0x10000u)) continue;
                        // (the dice first, at the most the depth could allow -- the texel below costs more)
                        if (pileT <= 0.0f && float((hh >> 16) & 1023u) / 1023.0f >= std::clamp((patch - sp.patchCut) * 4.0f, 0.0f, 1.0f) * sp.density)
                            continue;
                        uint32_t v = 0;
                        if (!exactTexel(wx, wz, &v) || !ClipGround::texelWet(v)) continue;
                        const float depth = float(ClipGround::texelWater(v)) * float(c0n);
                        const float foot = gp->datumY + float(v & 0xFFFFu) * float(c0n);
                        if (depth < sp.dMin || depth > sp.dMax) continue;
                        const float edge = std::min(std::clamp((depth - sp.dMin) / 0.6f, 0.0f, 1.0f), std::clamp((sp.dMax - depth) / 2.0f, 0.0f, 1.0f));
                        float p = std::clamp((patch - sp.patchCut) * 4.0f, 0.0f, 1.0f) * edge * sp.density;
                        // THE SEAWEED VARIED (bit 17): bare sand between the beds, and thinner the deeper, to a quarter by ~30 m
                        if (weedVary && kind == kBedWeed) {
                            if (weedNoise(wx, wz, 25.0, sp.salt + 17u) < 0.38f) continue;
                            p *= std::clamp(1.0f - (depth - 6.0f) / 32.0f, 0.25f, 1.0f);
                        }
                        if (kind == kBedClam) p *= bedShellK;
                        if (float((hh >> 16) & 1023u) / 1023.0f >= p && pileT <= 0.0f) continue;
                        Weed w;
                        w.wx = wx, w.wz = wz, w.hash = hh, w.kind = uint8_t(kind), w.y = foot;
                        const uint64_t key = (uint64_t(kind) << 56) | ((uint64_t(uint32_t(int32_t(gi))) & 0x3FFFFFFull) << 26) |
                                             (uint64_t(uint32_t(int32_t(gj))) & 0x3FFFFFFull);
                        if (kind == kBedCray) {   // (a crab: walks the bed from here -- see the walkers below)
                            w.model = crayModel_, w.sx = gTsCrabSX, w.sz = gTsCrabSZ, w.h = float(gTsCrabSY) * VOXEL_M;
                            w.homeX = wx, w.homeZ = wz, w.dir = uint8_t((hh >> 5) & 3u), w.timer = 0.3f * float((hh >> 12) & 7u);
                            dst.push_back({key, w});
                            continue;
                        }
                        if (kind == kBedClam) {   // (a shell, flat on the sand: the beaches' coloured ones, else a plClam shape)
                            w.model = clamModel_[(hh >> 9) % 3u], w.sx = w.sz = 3, w.h = 0.1f;
                            if (!colShells.empty()) {
                                const Kind &sk = kinds_[size_t(colShells[(hh >> 14) % uint32_t(colShells.size())])];
                                w.model = sk.model, w.sx = sk.sx, w.sz = sk.sz, w.h = float(sk.sy) * VOXEL_M;
                                w.y = foot - VOXEL_M;
                            }
                            if (w.model >= 0) dst.push_back({key, w});
                            continue;
                        }
                        if (kind == kBedBoulder) {   // (a stone of the library, half its ground line into the bed; it does not sway)
                            const Kind &bk = kinds_[size_t(bedBoulders_[(hh >> 7) % uint32_t(bedBoulders_.size())])];
                            w.model = bk.model, w.sx = bk.sx, w.sz = bk.sz, w.h = float(bk.sy) * VOXEL_M;
                            w.y = foot - float(bk.groundVox) * VOXEL_M;
                            if (w.model < 0) continue;
                            // THE PILES ARE SMALL STONES (user 2026-12-01: "make the rocks much smaller when pilled up"): a mound of the
                            // pebbles' smallest sizes, 2 to 7 to the cell (halved -- "the pebbles is still too much"), heaped toward the
                            // cell's middle and the pile's (up to ~0.7 m); its keys the cell's plus 1..7
                            if (pileT > 0.0f && !gTsPebbleModel.empty()) {
                                const int n = std::min(7, 2 + int(pileT * 5.0f));
                                for (int L = 1; L <= n; ++L) {
                                    uint32_t lh = hh ^ (0x9E3779B9u * uint32_t(L));
                                    lh ^= lh >> 15, lh *= 0x2C1B3C6Du, lh ^= lh >> 12;
                                    const double ang = double(lh & 1023u) / 1023.0 * 6.2831853, rr = 1.3 * std::sqrt(double((lh >> 10) & 1023u) / 1023.0);
                                    const size_t mi = std::min(gTsPebbleModel.size() - 1, size_t((((lh >> 20) % 5u) * 4u) + ((lh >> 24) & 1u)));
                                    Weed c = w;
                                    c.hash = lh;
                                    c.model = gTsPebbleModel[mi];
                                    c.sx = gTsPebbleSize[mi][0], c.sz = gTsPebbleSize[mi][2], c.h = float(gTsPebbleSize[mi][1]) * VOXEL_M;
                                    c.wx = wx + rr * std::cos(ang), c.wz = wz + rr * std::sin(ang);
                                    const float lift = 0.7f * pileT * float(1.0 - rr / 1.3) * float((lh >> 26) & 7u) / 7.0f;
                                    c.y = foot - VOXEL_M + std::floor(lift / VOXEL_M) * VOXEL_M;
                                    if (c.y + c.h > foot + depth - 0.3f) continue;   // (never out of the water)
                                    dst.push_back({key | (uint64_t(L) << 52), c});
                                }
                                continue;
                            }
                            dst.push_back({key, w});
                            continue;
                        }
                        // (seaweed) a height the water has room for: taller the deeper, to 6 m, the tip 0.3 m under
                        // (varied -- bit 17: from an eighth of the room up, not 0.4 of it: short tufts among the tall)
                        const float room = std::min(6.0f, depth - 0.3f),
                                    lo = (weedVary ? 0.12f + 0.3f * float((hh >> 20) & 255u) / 255.0f : 0.4f) * room;
                        int ks[kWeedHeights], n = 0;
                        for (int k = 0; k < kWeedHeights; ++k) {
                            const float hm = float(kWeedH[k]) * float(c0n);
                            if (hm <= room && hm >= lo) ks[n++] = k;
                        }
                        if (n == 0) for (int k = 0; k < kWeedHeights; ++k) if (float(kWeedH[k]) * float(c0n) <= room) ks[0] = k, n = 1;
                        if (n == 0) continue;
                        const int hk = ks[(hh >> 26) % uint32_t(n)];
                        const int sd = int((hh >> 3) % uint32_t(kWeedSeeds));
                        w.model = weedModel_[hk][sd];
                        w.sx = w.sz = 5, w.h = float(kWeedH[hk]) * float(c0n);
                        if (w.model < 0) continue;
                        dst.push_back({key, w, int16_t(hk), int16_t(sd)});
                    }
            };
            // THE PEBBLE BEDS' BLOCK (see gTsPebbleModel): a 0.7 m lattice; a bed where a 22 m noise runs high, packed full in
            // its middle and thinning to its rim; 0.2..40 m of water, a quarter of them in the bank's shallows (under 3 m)
            auto fillPebbles = [&](int64_t bx, int64_t bz, int64_t nb, std::vector<BedCached> &dst) {
                const int64_t i0 = bx * nb, j0 = bz * nb;
                const double bx0 = double(i0) * kPebbleCellM, bz0 = double(j0) * kPebbleCellM;
                const double bx1 = double(i0 + nb) * kPebbleCellM, bz1 = double(j0 + nb) * kPebbleCellM;
                // (where the 22 m noise cannot reach a bed's 0.6 -- its corners all under 0.5 -- or no water is near: none)
                if (weedNoiseMax(bx0, bz0, bx1, bz1, 22.0, 0x9EBu) < 0.5f || !bedBlockWet(bx0, bz0, bx1, bz1)) return;
                for (int64_t gj = j0; gj < j0 + nb; ++gj)
                    for (int64_t gi = i0; gi < i0 + nb; ++gi) {
                        uint32_t hh = uint32_t(gi) * 2654435761u ^ uint32_t(gj) * 40503u ^ 0x9EBB1Eu;
                        hh ^= hh >> 15, hh *= 0x2C1B3C6Du, hh ^= hh >> 12;
                        const double wx = (double(gi) + 0.25 + 0.5 * double(hh & 255u) / 255.0) * kPebbleCellM;
                        const double wz = (double(gj) + 0.25 + 0.5 * double((hh >> 8) & 255u) / 255.0) * kPebbleCellM;
                        const float bed = weedNoise(wx, wz, 22.0, 0x9EBu) * 0.8f + weedNoise(wx, wz, 5.0, 0x9ECu) * 0.2f;
                        if (bed < 0.6f) continue;
                        if (float((hh >> 16) & 1023u) / 1023.0f >= std::clamp((bed - 0.6f) / 0.12f, 0.0f, 1.0f) * 0.95f) continue;
                        uint32_t v = 0;
                        if (!exactTexel(wx, wz, &v) || !ClipGround::texelWet(v)) continue;
                        const float depth = float(ClipGround::texelWater(v)) * float(c0n);
                        if (depth < 0.2f || depth > 40.0f) continue;
                        // (A QUARTER ON THE BANKS -- user 2026-12-01: "thin out the pebbles in half on the banks", "reduce the pebbles in
                        //  half again": under 3 m of water three in four go -- the hash mixed again, so not one colour or size)
                        // (...AND NONE ON THE SHORE STEPS -- user 2026-12-01: "keep the pebbles off the shore steps" ("keep seaweed",
                        //  "keep rocks": the pebble beds alone): the new water's bed steps down in kSmoothFrom 10 layers off the shore
                        //  (ClipGround waterDepthHere's terraces) and is one smooth bowl past them; the 10th layer stands at
                        //  0.15 + 0.75 x 0.4 m x 13.5 drops = 4.2 m, so a pebble bed starts under kShoreStepsM of water)
                        constexpr float kShoreStepsM = 4.3f;
                        if (depth < kShoreStepsM) continue;
                        if (depth < 3.0f && (((hh * 0x9E3779B1u) ^ (hh >> 13)) & 0xC000u)) continue;
                        // (more small than big: the sizes 0..3 by 40/30/20/10 %; the colours even)
                        const uint32_t sz = ((hh >> 20) % 10u) < 4u ? 0u : ((hh >> 20) % 10u) < 7u ? 1u : ((hh >> 20) % 10u) < 9u ? 2u : 3u;
                        const size_t mi = std::min(gTsPebbleModel.size() - 1, size_t(((hh >> 24) % 7u) * 4u + sz));
                        Weed w;
                        w.wx = wx, w.wz = wz, w.hash = hh, w.kind = kBedBoulder;
                        w.model = gTsPebbleModel[mi];
                        w.sx = gTsPebbleSize[mi][0], w.sz = gTsPebbleSize[mi][2], w.h = float(gTsPebbleSize[mi][1]) * VOXEL_M;
                        w.y = gp->datumY + float(v & 0xFFFFu) * float(c0n) - VOXEL_M;
                        const uint64_t pkey = (kPebbleKey << 56) | ((uint64_t(uint32_t(int32_t(gi))) & 0x3FFFFFFull) << 26) |
                                              (uint64_t(uint32_t(int32_t(gj))) & 0x3FFFFFFull);
                        dst.push_back({pkey, w});
                    }
            };
            // EACH KIND, BLOCK BY BLOCK: a block in the cache is taken as it is; a new one filled and kept. Then the disc's own
            // (d2 < r^2), nearest first to the kind's share of the pool. A seaweed near the eye goes in its bands (the sway)
            auto blockKey = [](int kind, int64_t bx, int64_t bz) {
                return (uint64_t(kind) << 56) | ((uint64_t(bx) & 0xFFFFFFFull) << 28) | (uint64_t(bz) & 0xFFFFFFFull);
            };
            for (int ko = 0; ko < kBedKinds + 1; ++ko) {
                const bool pebbles = ko == kBedKinds;   // (the pebble beds last: kind kPebbleKey)
                const int kind = pebbles ? int(kPebbleKey) : kPickOrder[ko];
                if (kind == kBedReedFar || kind == kBedReed) continue;   // (the beds' -- below: one placement near and far)
                if (((kind == kBedBoulder || pebbles) && (!bedRocks || bedBoulders_.empty())) || (kind == kBedClam && !bedShells) ||
                    (kind == kBedCray && (!bedCrabs || crayModel_ < 0)) || (pebbles && gTsPebbleModel.empty()))
                    continue;
                BedSpec sp = pebbles ? kBed[kBedBoulder] : kBed[kind];
                if (kind == kBedBoulder) sp.dMax = 40.0f;
                if (pebbles) sp.r = float(kPebbleReachM), sp.cell = float(kPebbleCellM), sp.cap = kPebbleCap;
                const double cm = double(sp.cell);
                const int64_t nb = std::max<int64_t>(1, int64_t(16.0 / cm));
                const double bm = double(nb) * cm, r2 = double(sp.r) * double(sp.r);
                const int64_t bx0 = int64_t(std::floor((ewx - sp.r) / bm)), bx1 = int64_t(std::floor((ewx + sp.r) / bm));
                const int64_t bz0 = int64_t(std::floor((ewz - sp.r) / bm)), bz1 = int64_t(std::floor((ewz + sp.r) / bm));
                std::vector<Cand> cand;
                for (int64_t bz = bz0; bz <= bz1; ++bz)
                    for (int64_t bx = bx0; bx <= bx1; ++bx) {
                        const double nx = std::clamp(ewx, double(bx) * bm, double(bx + 1) * bm) - ewx;
                        const double nz = std::clamp(ewz, double(bz) * bm, double(bz + 1) * bm) - ewz;
                        if (nx * nx + nz * nz >= r2) continue;
                        const uint64_t bk = blockKey(kind, bx, bz);
                        auto it = bedBlocks_.find(bk);
                        if (it == bedBlocks_.end()) {
                            std::vector<BedCached> fresh;
                            if (pebbles) fillPebbles(bx, bz, nb, fresh);
                            else fillBlock(kind, sp, bx, bz, nb, fresh);
                            it = bedBlocks_.emplace(bk, std::move(fresh)).first;
                            ++filled;
                        }
                        for (const BedCached &e : it->second) {
                            const double dx = e.w.wx - ewx, dz = e.w.wz - ewz;
                            const float d2 = float(dx * dx + dz * dz);
                            if (double(d2) >= r2) continue;
                            // NEAR, IN ITS BANDS (2026-10-17): each its own slot, stacked on the one under it, so the sway bends it
                            // (the reeds' way); past kWeedNearM the whole clump. A band's key carries its index + 1
                            if (e.hk >= 0 && d2 < kWeedNearM * kWeedNearM && weedPieces_[e.hk] > 1 && weedPiece_[e.hk][e.sd][0] >= 0) {
                                const int np = weedPieces_[e.hk];
                                for (int pc = 0; pc < np; ++pc) {
                                    Weed b = e.w;
                                    b.model = weedPiece_[e.hk][e.sd][pc], b.piece = uint8_t(pc), b.pieces = uint8_t(np);
                                    b.pz0 = float(weedPieceZ0_[e.hk][e.sd][pc]) * float(c0n);
                                    b.ph = float(weedPieceH_[e.hk][e.sd][pc]) * float(c0n);
                                    b.y = e.w.y + b.pz0;
                                    if (b.model >= 0) cand.push_back({d2, e.key | (uint64_t(pc + 1) << 52), b});
                                }
                            } else {
                                cand.push_back({d2, e.key, e.w});
                            }
                        }
                    }
                if (int(cand.size()) > sp.cap) {   // nearest first, each kind its own share of the pool
                    std::nth_element(cand.begin(), cand.begin() + sp.cap, cand.end(), [](const Cand &x, const Cand &y) { return x.d2 < y.d2; });
                    cand.resize(size_t(sp.cap));
                }
                out.cands.insert(out.cands.end(), cand.begin(), cand.end());
            }
            // (blocks well out of every kind's reach go -- the cache holds the disc and a rim, not the whole trip)
            {
                const double keep = maxReach + 300.0;
                for (auto it = bedBlocks_.begin(); it != bedBlocks_.end();) {
                    const int kind = int(it->first >> 56);
                    const double cm = kind == int(kPebbleKey) ? kPebbleCellM : double(kBed[std::min(kind, 5)].cell);
                    const double bm = double(std::max<int64_t>(1, int64_t(16.0 / cm))) * cm;
                    const int64_t bx = int64_t(int32_t(uint32_t(((it->first >> 28) & 0xFFFFFFFull) << 4)) >> 4);
                    const int64_t bz = int64_t(int32_t(uint32_t((it->first & 0xFFFFFFFull) << 4)) >> 4);
                    const double dx = (double(bx) + 0.5) * bm - ewx, dz = (double(bz) + 0.5) * bm - ewz;
                    if (dx * dx + dz * dz > keep * keep) it = bedBlocks_.erase(it);
                    else ++it;
                }
            }
            if (gTsBedLog) {
                size_t nk[8] = {};
                for (const BedCand &c : out.cands) ++nk[std::min<uint64_t>(7, c.key >> 56)];
                std::printf("bedpick: %.0f ms, %d new blocks, %zu kept, %zu candidates (weed %zu rock %zu shell %zu crab %zu pebble %zu)\n",
                            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tPick).count(), filled,
                            bedBlocks_.size(), out.cands.size(), nk[kBedWeed], nk[kBedBoulder], nk[kBedClam], nk[kBedCray], nk[7]),
                    std::fflush(stdout);
            }
            // THE NEAR BEDS: the far worker's tiles (reedTileAt -- the same rule, the same tiles) inside kReedNearM, each cut
            // in its bands so it bends in the wind; past kReedNearM the far worker's whole tiles. Walking only moves where a
            // tile changes from one to the other -- never which stems stand where.
            const double cm = double(kBed[kBedReedFar].cell);
            const int64_t g0 = int64_t(std::floor((ewx - kReedNearM) / cm)), g1 = int64_t(std::floor((ewx + kReedNearM) / cm));
            const int64_t h0 = int64_t(std::floor((ewz - kReedNearM) / cm)), h1 = int64_t(std::floor((ewz + kReedNearM) / cm));
            for (int64_t gj = h0; gj <= h1; ++gj)
                for (int64_t gi = g0; gi <= g1; ++gi) {
                    const double wx = (double(gi) + 0.5) * cm, wz = (double(gj) + 0.5) * cm;
                    const double dx = wx - ewx, dz = wz - ewz;
                    const float d2 = float(dx * dx + dz * dz);
                    if (d2 >= kReedNearM * kReedNearM) continue;
                    ReedTile rt;
                    if (!reedTileAt(*gp, gi, gj, &rt)) continue;
                    const uint64_t base = (uint64_t(kBedReed) << 56) | ((uint64_t(uint32_t(int32_t(gi))) & 0x3FFFFFFull) << 26) |
                                          (uint64_t(uint32_t(int32_t(gj))) & 0x3FFFFFFull);
                    for (int pc = 0; pc < kReedPieces; ++pc) {
                        Weed w;
                        w.wx = rt.wx, w.wz = rt.wz, w.hash = rt.hash, w.kind = kBedReed, w.piece = uint8_t(pc);
                        w.model = reedBedPiece_[rt.ct][rt.dn][rt.sd][pc], w.sx = w.sz = 20, w.h = 2.0f;
                        w.pz0 = float(reedBedZ0_[rt.ct][rt.dn][rt.sd][pc]) * float(c0n);
                        w.ph = float(reedBedH_[rt.ct][rt.dn][rt.sd][pc]) * float(c0n);
                        w.y = rt.foot + w.pz0;
                        if (w.model >= 0) out.cands.push_back({d2, base | (uint64_t(pc) << 52), w});
                    }
                }
            // THE DIFF (see gTsBedPrev): against the keys the last pick sent -- the new ones as they are, the gone with d2 -1,
            // and a last entry d2 -2 marking it a diff. The main thread then touches only what changed
            {
                const auto tDiff = std::chrono::steady_clock::now();
                std::unordered_set<uint64_t> now;
                now.reserve(out.cands.size() * 2 + 16);
                for (const BedCand &c : out.cands) now.insert(c.key);
                size_t added = 0, gone = 0;
                if (!wholePick && gTsBedPrev) {
                    std::vector<BedCand> delta;
                    for (const BedCand &c : out.cands)
                        if (!gTsBedPrev->count(c.key)) delta.push_back(c), ++added;
                    for (uint64_t k : *gTsBedPrev)
                        if (!now.count(k)) delta.push_back({-1.0f, k, Weed{}}), ++gone;
                    delta.push_back({-2.0f, ~0ull, Weed{}});
                    out.cands.swap(delta);
                }
                if (!gTsBedPrev) gTsBedPrev = new std::unordered_set<uint64_t>();
                gTsBedPrev->swap(now);
                if (gTsBedLog)
                    std::printf("bedpick: diff %.0f ms on the worker (%s: +%zu -%zu)\n",
                                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tDiff).count(),
                                wholePick ? "whole" : "diff", added, gone),
                        std::fflush(stdout);
            }
            return out;
        });
    }
    weedPlants = int(weedAt_.size() + farAt_.size());
    // THE CRAYFISH WALK THE BED: a few seconds at a crawl (0.25 m/s), a pause, a quarter turn now and then -- never off the
    // wet bed it likes (0.4..25 m) nor more than 4 m from where it was found; their slots go up every frame
    {
        std::vector<std::pair<int, int>> runs;
        // (only the crabs' own slots -- gTsCrabList, in slot order; was every slot of the pool, every frame)
        // (...and a step each kCrabStepS, with the time since the last -- see gTsCrabAcc)
        static const std::vector<int> kNone;
        gTsCrabAcc += dt;
        const float cdt = gTsCrabAcc;
        const bool crabStep = cdt >= kCrabStepS;
        if (crabStep) gTsCrabAcc = 0.0f;
        std::vector<std::pair<int, float3>> crabMoves;   // (each step's travel, for its motion vector -- World::setTreeMotion)
        for (const int ci : (crabStep && gTsCrabList) ? *gTsCrabList : kNone) {
            const size_t i = size_t(ci);
            if (i >= weeds_.size()) continue;
            Weed &w = weeds_[i];
            if (w.h <= 0.0f || w.kind != kBedCray) continue;
            w.timer -= cdt;
            w.hash = w.hash * 1664525u + 1013904223u;
            if (w.timer <= 0.0f) {
                w.walking = !w.walking;
                w.timer = w.walking ? 1.5f + float((w.hash >> 8) & 7u) * 0.6f : 0.8f + float((w.hash >> 12) & 7u) * 0.5f;
                if (!w.walking && ((w.hash >> 16) & 3u) == 0u) w.dir = uint8_t((w.dir + (((w.hash >> 18) & 1u) ? 1u : 3u)) & 3u);
            }
            if (!w.walking) continue;
            // (a crab's scuttle, 0.4 m/s -- 2026-12-01; the crayfish crawled at 0.25)
            const double nx = w.wx + double(kBedC[w.dir]) * 0.4 * double(cdt), nz = w.wz - double(kBedS[w.dir]) * 0.4 * double(cdt);
            float foot = 0.0f, depth = 0.0f;
            const bool ok2 = bedAt(nx, nz, &foot, &depth, nullptr) && depth > 0.4f && depth < 25.0f &&
                             (nx - w.homeX) * (nx - w.homeX) + (nz - w.homeZ) * (nz - w.homeZ) < 16.0;
            if (!ok2) {   // turn round and rest
                w.dir = uint8_t((w.dir + 2u) & 3u), w.walking = false, w.timer = 1.0f;
                continue;
            }
            const float3 step(float(nx - w.wx), foot - w.y, float(nz - w.wz));
            w.wx = nx, w.wz = nz, w.y = foot;
            crabMoves.push_back({kWeedBase + int(i), step});
            // (its legs go as it goes: the beach crab's walk, one 16-frame cycle each 0.24 m -- pz0 is a crab's odometer)
            if (!gTsCrabWalk.empty()) {
                w.pz0 = std::fmod(w.pz0 + 0.4f * cdt, 0.24f);
                w.model = gTsCrabWalk[size_t(int(w.pz0 / 0.24f * float(gTsCrabWalk.size()))) % gTsCrabWalk.size()];
            }
            placeWeed(int(i), ground.originX, ground.originZ);
            const int s = kWeedBase + int(i);
            if (!runs.empty() && runs.back().second == s) runs.back().second = s + 1;
            else runs.push_back({s, s + 1});
        }
        if (!runs.empty()) world.setTreeBand(slots_, runs, false, /*soft=*/true);
        // ...AND THE STEP IN ITS MOTION VECTOR (user 2026-12-01: "the crabs ... are glitching out"): setTreeBand writes a
        // slot as standing still, so each 10 Hz step was a 4 cm jump the denoiser and frame generation were told did not
        // happen. The step's travel goes in on the frame it is taken; last frame's walkers are zeroed when they stop
        if (!crabMoves.empty() || !gTsCrabMovedWas.empty()) {
            world.setTreeMotion(crabMoves, gTsCrabMovedWas);
            gTsCrabMovedWas.clear();
            for (const auto &m : crabMoves) gTsCrabMovedWas.push_back(m.first);
        }
    }
    static const bool kWeedLog = std::getenv("V2_WEED_LOG") != nullptr;   // a MEASURING switch
    static float weedLogT = 0.0f;
    if (kWeedLog && (weedLogT += dt) >= 2.0f) {
        weedLogT = 0.0f;
        int n[kBedKinds] = {};
        double best = 1e30;
        const Weed *nw = nullptr, *tw = nullptr;
        for (const Weed &w : weeds_) {
            if (w.h <= 0.0f) continue;
            ++n[w.kind];
            const double d2 = (w.wx - ewx) * (w.wx - ewx) + (w.wz - ewz) * (w.wz - ewz);
            if (w.kind == kBedWeed && d2 < best) best = d2, nw = &w;
            if (w.kind == kBedWeed && (!tw || w.h > tw->h)) tw = &w;
        }
        if (tw)
            std::printf("[weed] tallest seaweed at world (%.1f, %.1f) foot y %.1f, %.1f m tall%c", tw->wx, tw->wz, double(tw->y),
                        double(tw->h), 10);
        std::printf("[weed] seaweed %d  boulders %d  clams %d  reeds %d (pieces)  crayfish %d  far reeds %d  (holes %d)%c", n[0], n[1],
                    n[2], n[3], n[4], n[5], int(weedHoles_), 10);
        if (nw)   // (the nearest seaweed: world x, z, its foot's height, how tall, how far)
            std::printf("[weed] nearest seaweed at world (%.1f, %.1f) foot y %.1f, %.1f m tall, %.1f m off; the eye (%.1f, %.1f)%c",
                        nw->wx, nw->wz, double(nw->y), double(nw->h), std::sqrt(best), ewx, ewz, 10);
        std::fflush(stdout);
    }
    if (!sway) return;
    // THE SWAY: the shared gust (gustAt) leans every plant along the wind -- seaweed a slow, long wave (0.2..0.45 Hz),
    // further than a shrub's (it is limp), and a little swirl across it; a reed or cattail stiffer and quicker (1..2 Hz),
    // as a flower does. Metres a metre from the foot. Boulders, clams and crayfish do not sway.
    const float ux = grassHx_, uz = grassHz_;
    const float wind = std::clamp(std::max(gSp_, 1.0f) / 6.0f, 0.2f, 1.5f);
    // (only the swaying kinds near the eye -- gTsSwayNear, in slot order; was every slot of the pool, every frame. A seaweed
    //  past kWeedSwayM stands still: since the reach x3 it went out to 480 m, ~88 k clumps leaned each frame unseen)
    static const std::vector<int> kNoSway;
    for (const int si : gTsSwayNear ? *gTsSwayNear : kNoSway) {
        const size_t i = size_t(si);
        if (i >= weeds_.size()) continue;
        const Weed &w = weeds_[i];
        if (w.h <= 0.0f || (w.kind != kBedWeed && w.kind != kBedReed && w.kind != kBedReedFar)) continue;
        if (w.kind == kBedReedFar && (w.wx - ewx) * (w.wx - ewx) + (w.wz - ewz) * (w.wz - ewz) > 250.0 * 250.0) continue;
        if (w.kind == kBedWeed && (w.wx - ewx) * (w.wx - ewx) + (w.wz - ewz) * (w.wz - ewz) > kWeedSwayM * kWeedSwayM) continue;
        const float g = gustAt(w.wx, w.wz);
        const float hf = float(w.hash & 1023u) / 1023.0f;
        const float ph = 6.2831853f * float((w.hash >> 10) & 1023u) / 1023.0f;
        float along, across, ox = 0.0f, oz = 0.0f;
        if (w.kind == kBedWeed) {
            const float f = 0.2f + 0.25f * hf;
            const float s1 = std::sin(6.2831853f * f * weedClock_ + ph), s2 = std::sin(6.2831853f * 1.7f * f * weedClock_ + 2.0f * ph);
            along = wind * (0.06f + 0.10f * g) * (0.55f + 0.45f * s1);
            across = wind * 0.05f * (0.4f + g) * s2;
            if (w.pieces > 1) {
                // ...BENT IN ITS BANDS (2026-10-17, the reeds' rule): band p of n leans 2(p + 0.5)/n of the clump's lean --
                // little at the holdfast, twice it at the tip, the same lean on the whole -- and stands on the top of the
                // band under it: the lower bands' leans times their heights, carried up as an offset
                const float n = float(w.pieces);
                auto bandLean = [&](int p) { return 2.0f * (float(p) + 0.5f) / n; };
                const float a0 = along, s0 = across, hp = w.h / n;   // (the bands are an nth of the clump each, within a voxel)
                along = a0 * bandLean(w.piece), across = s0 * bandLean(w.piece);
                float carry = 0.0f, carryS = 0.0f;
                for (int p = 0; p < int(w.piece); ++p) carry += a0 * bandLean(p) * hp, carryS += s0 * bandLean(p) * hp;
                ox = ux * carry - uz * carryS, oz = uz * carry + ux * carryS;
            }
        } else {
            // the whole reed's lean -- THE GRASS'S WAVE (user 2026-10-14: "move the reeds like you move the grass", "in
            // terms of foilage sway by the wind"): the same gust, the same 5 m crests rolling downwind through the bed and
            // the same flutter as a blade (grassWave), its reach the grass's (0.08 m + 0.02 a m/s) as a lean a metre --
            // a 2 m reed's tip ~0.3 m in a full 4 m/s gust (was ~0.1 m on its own stiff 1..2 Hz rock)
            float tipA, tipC;
            grassWave(w.wx, w.wz, w.hash, std::clamp(0.08f + 0.02f * gSp_, 0.0f, 0.22f), weedClock_, &tipA, &tipC);
            const float base = tipA / 1.25f, side = tipC / 1.25f;   // (the bands' mean lean below is 1.25 of it)
            (void)g, (void)ph, (void)wind;
            if (w.kind == kBedReed) {
                // ...BENT IN ITS BANDS: band p leans (0.5 + 0.75 p) of it and stands on the top of the band under it -- the
                // bands below's lean times their heights, carried up as an offset
                auto bandLean = [&](int p) { return 0.5f + 0.75f * float(p); };
                along = base * bandLean(w.piece);
                across = side * bandLean(w.piece);
                float carry = 0.0f, carryS = 0.0f;
                for (int p = 0; p < int(w.piece); ++p) {
                    const float hp = w.ph;   // (the bands are a third of the reed each, within a voxel)
                    carry += base * bandLean(p) * hp, carryS += side * bandLean(p) * hp;
                }
                ox = ux * carry - uz * carryS, oz = uz * carry + ux * carryS;
            } else {
                along = base * 1.25f, across = side * 1.25f;   // (a far bed, whole: the mean lean)
            }
        }
        weedSlots_.push_back(kWeedBase + int(i));
        weedLx_.push_back(ux * along - uz * across);
        weedLz_.push_back(uz * along + ux * across);
        weedOx_.push_back(ox), weedOz_.push_back(oz);
    }
}

void TreeStream::grassRestore(const std::vector<uint64_t> &keys) {
    for (const uint64_t k : keys) grassGone_.erase(k);
    grassRepickUntil_ = grassClock_ + 3.0f;
}

void TreeStream::grassDug(World &world, ClipGround &ground, double wx, double wz, float rM) {
    // V2_GRASS_DUG=0: a MEASURING switch -- the old way (the blades wait for the re-pick), for an A/B
    static const bool kOff = std::getenv("V2_GRASS_DUG") && std::atoi(std::getenv("V2_GRASS_DUG")) == 0;
    if (kOff) return;
    const double c0 = double(ClipGround::kCell0);
    const int64_t ci0 = int64_t(std::floor((wx - rM) / c0)), ci1 = int64_t(std::floor((wx + rM) / c0));
    const int64_t cj0 = int64_t(std::floor((wz - rM) / c0)), cj1 = int64_t(std::floor((wz + rM) / c0));
    for (auto it = grassDug_.begin(); it != grassDug_.end();)   // (the old holds, never picked over again: let go)
        it = (grassClock_ - it->second.at >= kGrassDugHoldS || grassClock_ < it->second.at) ? grassDug_.erase(it) : std::next(it);
    std::vector<int> changed;
    for (int64_t cj = cj0; cj <= cj1; ++cj)
        for (int64_t ci = ci0; ci <= ci1; ++ci) {
            const double dx = (double(ci) + 0.5) * c0 - wx, dz = (double(cj) + 0.5) * c0 - wz;
            if (dx * dx + dz * dz > double(rM) * double(rM)) continue;
            const uint64_t k = (uint64_t(uint32_t(int32_t(ci))) << 32) | uint64_t(uint32_t(int32_t(cj)));
            uint32_t v = 0;
            if (ground.texel0(ci, cj, &v)) grassDug_[k] = DugCol{v, grassClock_};   // held out until this changes
            const auto it = bladeAt_.find(k);
            if (it == bladeAt_.end()) continue;
            slots_[size_t(kPieceSlots + it->second)] = World::TreeSlot{};
            blades_[size_t(it->second)].len = 0.0f;
            bladeFree_.push_back(it->second);
            changed.push_back(it->second);
            bladeAt_.erase(it);
        }
    grassRepickUntil_ = grassClock_ + kGrassDugHoldS;   // picked again while standing, once level 0 has the new tops
    // V2_GRASS_LOG=1: a MEASURING print -- what the dig took out, and (in grassUpdate) when its columns are let back
    static const bool kLog = std::getenv("V2_GRASS_LOG") != nullptr;
    if (kLog) std::printf("grass: dug at (%.1f, %.1f) r %.2f m -- %zu blades out, %zu columns held\n", wx, wz, double(rM),
                          changed.size(), grassDug_.size());
    if (changed.empty()) return;
    std::sort(changed.begin(), changed.end());
    std::vector<std::pair<int, int>> runs;
    for (int i : changed) {
        if (!runs.empty() && i - runs.back().second <= 32) runs.back().second = i + 1;
        else runs.push_back({i, i + 1});
    }
    for (auto &r : runs) r.first += kPieceSlots, r.second += kPieceSlots;
    world.setTreeBand(slots_, runs, false, /*soft=*/true);
    grassBlades = int(bladeAt_.size());
}

void TreeStream::grassCut(World &world, double wx, double wz, float rM) {
    const double c0 = double(ClipGround::kCell0);
    const int64_t ci0 = int64_t(std::floor((wx - rM) / c0)), ci1 = int64_t(std::floor((wx + rM) / c0));
    const int64_t cj0 = int64_t(std::floor((wz - rM) / c0)), cj1 = int64_t(std::floor((wz + rM) / c0));
    std::vector<int> changed;
    for (int64_t cj = cj0; cj <= cj1; ++cj)
        for (int64_t ci = ci0; ci <= ci1; ++ci) {
            const double dx = (double(ci) + 0.5) * c0 - wx, dz = (double(cj) + 0.5) * c0 - wz;
            if (dx * dx + dz * dz > double(rM) * double(rM)) continue;
            const uint64_t k = (uint64_t(uint32_t(int32_t(ci))) << 32) | uint64_t(uint32_t(int32_t(cj)));
            grassGone_.insert(k);
            const auto it = bladeAt_.find(k);
            if (it == bladeAt_.end()) continue;
            slots_[size_t(kPieceSlots + it->second)] = World::TreeSlot{};
            blades_[size_t(it->second)].len = 0.0f;
            bladeFree_.push_back(it->second);
            changed.push_back(it->second);
            bladeAt_.erase(it);
        }
    if (changed.empty()) return;
    std::sort(changed.begin(), changed.end());
    std::vector<std::pair<int, int>> runs;
    for (int i : changed) {
        if (!runs.empty() && i - runs.back().second <= 32) runs.back().second = i + 1;
        else runs.push_back({i, i + 1});
    }
    for (auto &r : runs) r.first += kPieceSlots, r.second += kPieceSlots;
    world.setTreeBand(slots_, runs, false, /*soft=*/true);
    grassBlades = int(bladeAt_.size());
}

Falcor::float4 TreeStream::grassUpdate(ClipGround &ground, const Vec3 &eye, World &world, const Vec3 &prevailing,
                                       float dt, bool on) {
    dt = std::clamp(dt, 0.0f, 0.1f);
    grassSlots_.clear(), grassLx_.clear(), grassLz_.clear();
    // OFF: the pool emptied once, and the walk draws every blade again
    if (!on || !ok || !ground.ok) {
        if (grassLive_) {
            for (int s = kPieceSlots; s < kFrontSlots; ++s) slots_[size_t(s)] = World::TreeSlot{};
            world.setTreeBand(slots_, {{kPieceSlots, kPieceSlots + int(blades_.size())}}, false);
            blades_.clear();
            bladeAt_.clear(), bladeFree_.clear();
            grassLive_ = false;
        }
        grassBlades = 0;
        return Falcor::float4(0.0f);
    }
    loadGrassModels(world, ground);   // the first time it is turned on (they need the photograph's colours)
    grassClock_ = std::fmod(grassClock_ + dt, 600.0f);
    const double ewx = ground.originX + double(eye.x), ewz = ground.originZ + double(eye.z);
    (void)prevailing;   // the wind is windTick's now -- one wind for every plant
    // -- THE DISC, re-picked when the eye has moved kGrassRecentreM -- or LEVEL 0 HAS TAKEN NEW COLUMNS since the last pick
    //    (ClipGround::level0Gen: a strip that streamed in after a pick, the grass switched on) -- at most 4 a second
    static const float kR = std::getenv("V2_GRASS_R") ? std::clamp(float(std::atof(std::getenv("V2_GRASS_R"))), 4.0f, kGrassR) : kGrassR;
    const double mx = ewx - grassCx_, mz = ewz - grassCz_;
    if (!grassLive_ ||
        ((mx * mx + mz * mz > kGrassRecentreM * kGrassRecentreM || grassHoles_ || grassClock_ < grassRepickUntil_ ||
          ground.level0Gen != grassL0Gen_) &&
         grassClock_ - grassPickT_ > 0.25f) ||
        grassClock_ < grassPickT_) {
        grassPickT_ = grassClock_;
        grassHoles_ = false;
        grassL0Gen_ = ground.level0Gen;
        const double c0 = double(ClipGround::kCell0);
        const int64_t ci0 = int64_t(std::floor((ewx - kR) / c0)), ci1 = int64_t(std::floor((ewx + kR) / c0));
        const int64_t cj0 = int64_t(std::floor((ewz - kR) / c0)), cj1 = int64_t(std::floor((ewz + kR) / c0));
        struct Cand { float d2; int64_t ci, cj; uint32_t v; };
        long why[4] = {0, 0, 0, 0}, lenHist[8] = {0, 0, 0, 0, 0, 0, 0, 0};   // (V2_GRASS_WHY, below)
        std::vector<Cand> cand;
        cand.reserve(size_t(kGrassSlots) * 2);
        // NONE UNDER A BOULDER (user 2026-10-21: "THE GRASS Strands is rendering through the rock. prevent that from
        // happening"): a column with a boulder standing over it (rockTopVox) grows no blade -- the blade stood on the
        // ground inside the stone and its tip came out through the rock's skin. Asked per 4 m cell first (the rocks'
        // own grid), so a column only looks up the stones where a cell holds one
        const RockNear *rn = rockNear_.load(std::memory_order_acquire);
        int64_t rockCell = INT64_MIN;
        bool rockHere = false;
        for (int64_t cj = cj0; cj <= cj1; ++cj)
            for (int64_t ci = ci0; ci <= ci1; ++ci) {
                const double dx = (double(ci) + 0.5) * c0 - ewx, dz = (double(cj) + 0.5) * c0 - ewz;
                const float d2 = float(dx * dx + dz * dz);
                if (d2 >= kR * kR) continue;
                uint32_t v = 0;
                ++why[0];
                if (!ground.texel0(ci, cj, &v)) {   // level 0 not here yet (a teleport): pick again
                    grassHoles_ = true;
                    ++why[1];
                    continue;
                }
                if (ClipGround::texelWet(v)) { ++why[2]; continue; }
                ++lenHist[ClipGround::texelStrand(v) & 7u];
                if (!grassGone_.empty() && grassGone_.count((uint64_t(uint32_t(int32_t(ci))) << 32) | uint64_t(uint32_t(int32_t(cj)))))
                    continue;   // turned by the hoe (grassCut)
                if (!grassDug_.empty()) {   // just dug (grassDug): out while level 0 still shows the old top
                    const auto dg = grassDug_.find((uint64_t(uint32_t(int32_t(ci))) << 32) | uint64_t(uint32_t(int32_t(cj))));
                    if (dg != grassDug_.end()) {
                        if (dg->second.texel == v && grassClock_ - dg->second.at < kGrassDugHoldS &&
                            grassClock_ >= dg->second.at)
                            continue;
                        static const bool kLog = std::getenv("V2_GRASS_LOG") != nullptr;
                        if (kLog)
                            std::printf("grass: column (%lld, %lld) let back after %.2f s -- top %u -> %u, blade %u\n",
                                        (long long)ci, (long long)cj, double(grassClock_ - dg->second.at),
                                        dg->second.texel & 0xFFFFu, v & 0xFFFFu, ClipGround::texelStrand(v));
                        grassDug_.erase(dg);
                    }
                }
                const uint32_t len = ClipGround::texelStrand(v);
                if (len < 2u || len > 5u) continue;   // a blade (6, 7 were the strand flowers)
                if (place().sonoranLife) continue;     // (no swaying blades in the Superstitions -- 2026-11-23, clipground's strands)
                if (rn) {   // (under a boulder: see above)
                    const double cwx = (double(ci) + 0.5) * c0, cwz = (double(cj) + 0.5) * c0;
                    const int64_t ck = cellKey(int(std::floor(cwx / 4.0)), int(std::floor(cwz / 4.0)));
                    if (ck != rockCell) rockCell = ck, rockHere = rn->grid.count(ck) != 0;
                    if (rockHere && rockTopVox(cwx, cwz) != INT_MIN) { ++why[3]; continue; }
                }
                cand.push_back({d2, ci, cj, v});
            }
        // V2_GRASS_WHY=1 (a TEST knob, 2026-10-30, user: "the grass strands are not loading in properly over the grass
        // terrain"): each pick, why the disc's columns did or did not take a blade
        static const bool kWhy = std::getenv("V2_GRASS_WHY") != nullptr;
        if (kWhy)
            std::printf("grass why: %ld in the disc, %ld no level 0, %ld wet, %ld under a boulder, strand lengths 0..7: %ld %ld %ld %ld "
                        "%ld %ld %ld %ld -> %zu blades\n", why[0], why[1], why[2], why[3], lenHist[0], lenHist[1], lenHist[2],
                        lenHist[3], lenHist[4], lenHist[5], lenHist[6], lenHist[7], cand.size()),
                std::fflush(stdout);
        // nearest first, if the pool cannot hold them all -- the disc then ends where it fills
        float rDisc = kR;
        if (int(cand.size()) > kGrassSlots) {
            std::nth_element(cand.begin(), cand.begin() + kGrassSlots, cand.end(), [](const Cand &a, const Cand &b) { return a.d2 < b.d2; });
            rDisc = std::sqrt(cand[size_t(kGrassSlots)].d2);
            cand.resize(size_t(kGrassSlots));
            cand.erase(std::remove_if(cand.begin(), cand.end(), [&](const Cand &q) { return q.d2 >= rDisc * rDisc; }), cand.end());
        }
        grassR_ = rDisc;
        // A BLADE KEEPS ITS SLOT while it stays in the disc (2026-10-11, user: "when moving the grass
        // is glitchy"): the pool used to be dealt out afresh at every re-pick -- every 1.5 m of
        // walking -- so a slot's last lean (World::swayTrees' motion: this lean minus the slot's
        // last) belonged to some other blade metres away, and thousands of blades jumped with a
        // wrong motion the denoiser smeared. Now only the blades that left (at the disc's rim,
        // standing still) give their slots up, and only the newcomers (at the rim, still) take one.
        auto colKey = [](int64_t ci, int64_t cj) { return (uint64_t(uint32_t(int32_t(ci))) << 32) | uint64_t(uint32_t(int32_t(cj))); };
        std::unordered_map<uint64_t, int> next;
        next.reserve(cand.size() * 2 + 16);
        std::vector<char> keep(blades_.size(), 0);
        std::vector<int> changed;
        std::vector<size_t> fresh;
        for (size_t q = 0; q < cand.size(); ++q) {
            const uint64_t k = colKey(cand[q].ci, cand[q].cj);
            const auto it = bladeAt_.find(k);
            if (it != bladeAt_.end()) next.emplace(k, it->second), keep[size_t(it->second)] = 1;
            else fresh.push_back(q);
        }
        for (const auto &kv : bladeAt_)   // gone out of the disc: the slot goes back
            if (!keep[size_t(kv.second)]) {
                slots_[size_t(kPieceSlots + kv.second)] = World::TreeSlot{};
                blades_[size_t(kv.second)].len = 0.0f;
                bladeFree_.push_back(kv.second);
                changed.push_back(kv.second);
            }
        for (size_t q : fresh) {
            const Cand &c = cand[q];
            int i;
            if (!bladeFree_.empty()) i = bladeFree_.back(), bladeFree_.pop_back();
            else i = int(blades_.size()), blades_.push_back(Blade{});
            const uint32_t len = ClipGround::texelStrand(c.v);
            Blade &b = blades_[size_t(i)];
            b.wx = (double(c.ci) + 0.5) * c0, b.wz = (double(c.cj) + 0.5) * c0;
            b.len = float(len) * float(c0);
            b.h = uint32_t(c.ci) * 73856093u ^ uint32_t(c.cj) * 19349663u;
            World::TreeSlot &t = slots_[size_t(kPieceSlots + i)];
            // (on the desert's floor -- bit 27, not a seed's -- the wood's green photograph colour, as TraceGround's still
            //  blades: the oasis's sward one colour near and far, user 2026-10-25)
            const uint32_t ph = ((c.v >> 27) & 1u) && !((c.v >> 25) & 1u) ? 2u : (c.v >> 29);
            t.model = grassModel_[len - 2][ph][ClipGround::texelGreen(c.v)];   // its length, the photograph's colour, its green
            t.turn = 0;
            t.x = float(double(c.ci) * c0 - ground.originX);
            t.z = float(double(c.cj) * c0 - ground.originZ);
            t.y = ground.datumY + float(c.v & 0xFFFFu) * float(c0);
            next.emplace(colKey(c.ci, c.cj), i);
            changed.push_back(i);
        }
        bladeAt_.swap(next);
        // only the slots that changed go up -- runs a few apart as one
        if (!changed.empty()) {
            std::sort(changed.begin(), changed.end());
            std::vector<std::pair<int, int>> runs;
            for (int i : changed) {
                if (!runs.empty() && i - runs.back().second <= 32) runs.back().second = i + 1;
                else runs.push_back({i, i + 1});
            }
            for (auto &r : runs) r.first += kPieceSlots, r.second += kPieceSlots;
            world.setTreeBand(slots_, runs, false, /*soft=*/true);
        }
        grassCx_ = ewx, grassCz_ = ewz;
        grassLive_ = true;
    }
    grassBlades = int(bladeAt_.size());
    // -- THE WIND: v1.6's ripple, off the prevailing Flow wind (its heading eased; the gusts'
    //    travel INTEGRATED, so a wandering heading never jumps a crest), and each blade's own
    //    flutter. A blade leans from its root, its tip at most ~9 cm.
    // THE GRASS'S REACH, ~2.3x what it was (user 2026-10-11: "make the grass sway a bit more
    // dramatic. make the grass sway match the intensity of the tree sway"): a blade's tip ~16 cm
    // at 4 m/s in a full gust (was 3-9 cm whatever the gust), scaled by gustAt like every plant
    grassA_ = std::clamp(0.08f + 0.02f * gSp_, 0.0f, 0.22f);
    grassSlots_.reserve(blades_.size()), grassLx_.reserve(blades_.size()), grassLz_.reserve(blades_.size());
    // the fade's distances scale with the disc -- and stay inside it if the pool cut it short
    grassStill_ = std::max(1.0f, std::min(kGrassStillM * kR / kGrassR, grassR_ - kGrassRecentreM - 0.5f));
    grassFull_ = grassStill_ * (kGrassFullM / kGrassStillM);
    grassEx_ = ewx, grassEz_ = ewz;
    for (size_t i = 0; i < blades_.size(); ++i) {
        const Blade &b = blades_[i];
        if (b.len <= 0.0f) continue;   // a free slot
        float tx, tz;
        grassTip(b.wx, b.wz, b.h, &tx, &tz);
        // the lean, metres a metre -- held under 0.6 so a short blade bends, never lies down (0.8 bared
        // a dark overhanging underside on the 20 cm blades, 2026-10-11)
        const float lx = tx / b.len, lz = tz / b.len, ll = std::sqrt(lx * lx + lz * lz);
        const float cap = ll > 0.6f ? 0.6f / ll : 1.0f;
        grassSlots_.push_back(kPieceSlots + int(i));
        grassLx_.push_back(lx * cap);
        grassLz_.push_back(lz * cap);
    }
    return Falcor::float4(float(grassCx_ - ground.originX), float(grassCz_ - ground.originZ), grassR_, 0.0f);
}

void TreeStream::grassWave(double wx, double wz, uint32_t h, float A, float t, float *tipA, float *tipC) const {
    const float ux = grassHx_, uz = grassHz_;
    // THE SHARED GUST (gustAt) sets how hard this blade is pushed -- the trees and shrubs round it
    // read the same number -- and the blades' own small ripple (5 m crests riding the gust) and
    // flutter play on top, both as strong as the gust
    const float g = gustAt(wx, wz);
    const float px = float(wx - gAx_), pz = float(wz - gAz_);
    const float along = px * ux + pz * uz;
    const float crest = 0.5f + 0.5f * std::sin(6.2831853f * (along / 5.0f - gPh0_));
    const float hf = float(h & 1023u) / 1023.0f;
    const float f = std::sin(t * (2.5f + 1.5f * hf) + 6.2831853f * hf);
    *tipA = A * g * (0.75f + 0.25f * crest + 0.15f * f), *tipC = 0.10f * A * g * f * (hf - 0.5f) * 2.0f;
}

void TreeStream::grassTip(double wx, double wz, uint32_t h, float *tx, float *tz) const {
    const float ux = grassHx_, uz = grassHz_, vx = -uz, vz = ux;
    float tipA, tipC;
    grassWave(wx, wz, h, grassA_, grassClock_, &tipA, &tipC);
    // FADED OUT BEFORE THE DISC ENDS, by the distance to the EYE (2026-10-11, "make the
    // transition ... seemless"): full sway to kGrassFullM, none past kGrassStillM -- and the
    // eye is never kGrassRecentreM off the disc's centre, so a blade the disc lets go of
    // (or takes on) is standing still, as the walk's own blades stand: nothing changes as
    // the disc moves, and the fade itself moves smoothly with the eye
    const double ex = wx - grassEx_, ez = wz - grassEz_;
    float fade = std::clamp((grassStill_ - float(std::sqrt(ex * ex + ez * ez))) / std::max(grassStill_ - grassFull_, 1e-3f), 0.0f, 1.0f);
    fade = fade * fade * (3.0f - 2.0f * fade);
    *tx = fade * (ux * tipA + vx * tipC);
    *tz = fade * (uz * tipA + vz * tipC);
}

// THE TREES' GIVE AND ROCK (sway, and the asset editor's tree -- deckLean)
constexpr float kTreeSwayLean = 0.0012f;               // the steady lean, metres a metre per m/s (a 30 m fir: 18 cm at 5 m/s)
constexpr float kTreeSwayGive = 2.0f * kTreeSwayLean;  // ...IN A FULL GUST twice that (gustAt averages ~0.45, so the mean lean is about what it was)
constexpr float kTreeSwayRock = 0.0016f;               // the rock's swing, metres a metre, at a light wind

// A TREE'S OR A SHRUB'S LEAN IN THE SHARED GUST, along and across the wind (metres a metre):
// `give` a metre per m/s at a full gust, and its own rock round it (st: phase and rate) -- the
// rock as strong as the gust too, so a lull stills a wood and a gust works it
void TreeStream::treeLean(double wx, double wz, SwayState &st, float dt, float give, float rock, float *sp,
                          float *along, float *across) {
    const float g = gustAt(wx, wz);
    *sp = std::max(gSp_, 1.0f);
    st.ph += 6.2831853f * st.f * dt;
    if (st.ph > 6.2831853f) st.ph -= 6.2831853f;
    const float amp = rock * (0.4f + 0.12f * *sp) * (0.4f + 1.2f * g);
    *along = give * *sp * g + amp * std::sin(st.ph);
    *across = 0.3f * amp * std::sin(1.7f * st.ph + 1.3f);
}

void TreeStream::windTick(double eyeWX, double eyeWZ, const Vec3 &prevailing, float dt) {
    dt = std::clamp(dt, 0.0f, 0.1f);
    gClock_ += double(dt);
    // the prevailing wind, eased: its speed over ~2 s, its heading too (a heading that jumped
    // would swing every plant at once)
    const float sp = std::sqrt(prevailing.x * prevailing.x + prevailing.z * prevailing.z);
    const float k = 1.0f - std::exp(-0.5f * dt);
    gSp_ += (sp - gSp_) * k;
    if (sp > 0.05f) {
        grassHx_ += (prevailing.x / sp - grassHx_) * k, grassHz_ += (prevailing.z / sp - grassHz_) * k;
        const float gl = std::sqrt(grassHx_ * grassHx_ + grassHz_ * grassHz_);
        if (gl > 1e-4f) grassHx_ /= gl, grassHz_ /= gl;
    }
    // THE FIELD'S ANCHOR follows the eye every 400 m (positions stay small numbers -- world metres
    // 20 km out would swing a front metres a frame as the heading eases) and the fronts are
    // carried over, so nothing moves when it does
    auto wrap = [](float v) { return v - std::floor(v); };
    const double dx = eyeWX - gAx_, dz = eyeWZ - gAz_;
    if (!gAnch_ || dx * dx + dz * dz > 400.0 * 400.0) {
        if (gAnch_) {
            const float al = float(dx * grassHx_ + dz * grassHz_), ac = float(-dx * grassHz_ + dz * grassHx_);
            gPh0_ = wrap(gPh0_ - al / 5.0f), gPh1_ = wrap(gPh1_ - al / 19.0f), gPh2_ = wrap(gPh2_ - al / 53.0f);
            gAcross_ += ac;
        }
        gAx_ = eyeWX, gAz_ = eyeWZ, gAnch_ = true;
    }
    // the fronts roll downwind, a little slower than the air
    const float v = 0.6f * gSp_ + 1.0f;
    gPh0_ = wrap(gPh0_ + v * dt / 5.0f), gPh1_ = wrap(gPh1_ + v * dt / 19.0f), gPh2_ = wrap(gPh2_ + v * dt / 53.0f);
}

float TreeStream::gustAt(double wx, double wz) const {
    const float hx = grassHx_, hz = grassHz_;
    const float px = float(wx - gAx_), pz = float(wz - gAz_);
    const float along = px * hx + pz * hz, across = -px * hz + pz * hx + gAcross_;
    // two sets of fronts, bent across the wind so a gust is a patch, not a wall
    const float g1 = 0.5f + 0.5f * std::sin(6.2831853f * (along / 19.0f - gPh1_) + 1.3f * std::sin(across / 23.0f));
    const float g2 = 0.5f + 0.5f * std::sin(6.2831853f * (along / 53.0f - gPh2_) + 0.9f * std::sin(across / 41.0f + 1.1f));
    // ...and the whole field in LULLS and GUSTS over tens of seconds -- the variety of intensity
    const float t = float(std::fmod(gClock_, 21600.0));
    const float lull = 0.62f + 0.23f * std::sin(t * 0.29f) + 0.15f * std::sin(t * 0.67f + 1.7f);
    return lull * (0.30f + 0.70f * g1 * (0.45f + 0.55f * g2));
}

void TreeStream::deckLean(const DeckTree &t, float dt, float *lx, float *lz, std::vector<float> *pieceX,
                          std::vector<float> *pieceZ) {
    *lx = *lz = 0.0f;
    pieceX->assign(t.kit.size(), 0.0f), pieceZ->assign(t.kit.size(), 0.0f);
    // (THE DECK'S TREE ALWAYS SWAYS since 2026-11-28 -- user: "I want you to add the foilage sway to the trees": this returned
    //  unless treeSwayOn, which only the wood's frame sets from [L]'s saved wind switch -- never run in asset.bat's room, so
    //  every tree there stood rigid. The deck is where a tree is looked at; it sways there whatever the wood's switch says)
    dt = std::clamp(dt, 0.0f, 0.05f);
    deckClock_ += dt;
    if (deckClock_ > 3600.0f) deckClock_ -= 3600.0f;
    // the middle of sway()'s 0.30-0.55 Hz rock, slower the taller
    deckSway_.f = 0.42f * std::clamp(std::sqrt(25.0f / std::max(2.0f, t.hM)), 0.6f, 1.6f);
    float sp, along, across;
    treeLean(gAx_, gAz_, deckSway_, dt, kTreeSwayGive, kTreeSwayRock, &sp, &along, &across);
    *lx = grassHx_ * along - grassHz_ * across;
    *lz = grassHz_ * along + grassHx_ * across;
    // ...and the crown's pieces, as sway() moves an open tree's: its own flutter along the wind and a little across it,
    // larger the stronger the wind and the higher up the crown (the lean that carries them is the caller's turn)
    const float g = gustAt(gAx_, gAz_), ux = grassHx_, uz = grassHz_;
    const float amp0 = (0.018f + 0.006f * std::min(sp, 12.0f)) * (0.4f + 1.2f * g);   // metres
    for (size_t i = 0; i < t.kit.size(); ++i) {
        const DeckTree::Piece &pc = t.kit[i];
        const float up = std::clamp(float(pc.oh) * VOXEL_M / std::max(t.hM, 1.0f), 0.2f, 1.0f);
        const float ph = pc.ph + 6.2831853f * pc.f * deckClock_;
        const float al = amp0 * up * std::sin(ph), ac = 0.5f * amp0 * up * std::sin(1.37f * ph + 2.1f);
        (*pieceX)[i] = ux * al - uz * ac;
        (*pieceZ)[i] = uz * al + ux * ac;
    }
}

bool TreeStream::deckKit(World &world, const VoxModel &vm, DeckTree *d) {
    d->kitBase = -1, d->kit.clear();
    const KitCut cut = cutKit(vm, kKitPieces);
    if (cut.pieces.empty()) return false;
    int bx = 0, by = 0, bz = 0;
    const int base = world.addFlyerModel(cut.base, "deck kit base", &bx, &by, &bz, false, World::kLifeMatch, false);
    if (base < 0) return false;
    if (bx != d->sx || by != d->sy || bz != d->sz) {   // the base must stand where the tree did (buildKitsStep's rule)
        world.releaseFlyerModel(base);
        return false;
    }
    d->kitBase = base;
    for (size_t p = 0; p < cut.pieces.size(); ++p) {
        DeckTree::Piece pc;
        int px = 0, py = 0, pz = 0;
        pc.model = world.addFlyerModel(cut.pieces[p], "deck kit piece", &px, &py, &pz, false, World::kLifeMatch, false);
        if (pc.model < 0) continue;
        pc.ox = cut.at[p][0], pc.oz = cut.at[p][1], pc.oh = cut.at[p][2];   // (the .vox's z is up)
        const uint32_t h = uint32_t(p * 104729u + 7919u) * 2654435761u;
        pc.f = 0.9f + 1.0f * float(h & 1023u) / 1023.0f;   // (a tree's piece: 0.9-1.9 Hz)
        pc.ph = 6.2831853f * float((h >> 10) & 1023u) / 1023.0f;
        d->kit.push_back(pc);
    }
    return true;
}

void TreeStream::sway(World &world, const Vec3 &eye, double originX, double originZ, float datumY,
                      const WindField::View &wind, float dt) {
    // (not "|| trunkGrid_.empty()" -- with [L]'s trees switched off the grid is empty, and that
    // stopped every shrub, flower, mushroom and grass blade too: their leans are applied below)
    if (!ok) return;
    // NOTHING SWAYS AT A JET'S SPEED (swayPaused -- the streaming core, 2026-11-15): flying, every frame brings a new disc
    // of trees, bushes and blades in and lets the last go -- 20-25,000 slots written again a frame (World::swayTrees 2.4-4.0
    // ms against 0.9 standing), the crowns' and bushes' kits opened and shut behind the eye -- for 10 cm of motion on
    // things that cross the screen in half a second. Past it both groups are taken as switched off: the kits close and
    // every slot stands back up straight, as [L]'s wind box does it; slower again they sway as before
    const bool treeOn = treeSwayOn && !swayPaused(), plantOn = plantSwayOn && !swayPaused();
    // A GROUP SWITCHED OFF ([L]'s wind box): its kits closed -- asked from an eye no plant is near --
    // and below, every slot that stops moving is stood back up straight
    static bool treesWere = false, plantsWere = false;
    if (treesWere && !treeOn) flutterOpenClose(world, 1e12, 1e12);
    if (plantsWere && !plantOn) shrubOpenClose(world, 1e12, 1e12);
    treesWere = treeOn, plantsWere = plantOn;
    constexpr float kSwayM = 150.0f;    // v1.6's kSwayTreeMaxM: past it the motion does not read
    constexpr float kTreeGive = kTreeSwayGive, kRock = kTreeSwayRock;   // (file scope: the deck's tree takes them too)
    dt = std::clamp(dt, 0.0f, 0.05f);
    swayClock_ += dt;
    const double wx = originX + double(eye.x), wz = originZ + double(eye.z);
    const int c0 = int(std::floor((wx - kSwayM) / kTrunkCellM)), c1 = int(std::floor((wx + kSwayM) / kTrunkCellM));
    const int d0 = int(std::floor((wz - kSwayM) / kTrunkCellM)), d1 = int(std::floor((wz + kSwayM) / kTrunkCellM));
    // the near trees wear their kits -- re-picked twice a second, not every frame: a change
    // re-lays the band, and the top level is rebuilt for it (v1.6 kept its re-picks >= 0.75 s apart)
    static float pickedAt = -1.0f;
    if (swayClock_ - pickedAt >= 0.5f || pickedAt < 0.0f) {
        pickedAt = swayClock_;
        if (treeOn) flutterOpenClose(world, wx, wz);
        if (plantOn) shrubOpenClose(world, wx, wz);
    }
    swaySlots_.clear(), swayLx_.clear(), swayLz_.clear(), swayOx_.clear(), swayOz_.clear();
    // V2_SWAY_PROF=1 (a MEASURING switch, the streaming core 2026-11-15: "pub: tree sway" was 5.8 ms of every frame): every
    // 300 calls, this function by its parts -- the trees, the floor's plants, the open crowns, the tail, the World's write
    static const bool kSwayProf = std::getenv("V2_SWAY_PROF") != nullptr;
    static double swayAcc[5] = {};
    static long swayAccN = 0, swayAccSlots = 0;
    auto swayNow = [] { return std::chrono::steady_clock::now(); };
    auto swayLap = [&](int q, std::chrono::steady_clock::time_point &t) {
        const auto n = swayNow();
        swayAcc[q] += std::chrono::duration<double, std::milli>(n - t).count();
        t = n;
    };
    auto swayT = swayNow();
    for (int cz = d0; cz <= d1 && treeOn; ++cz)
        for (int cx = c0; cx <= c1; ++cx) {
            const auto it = trunkGrid_.find(cellKey(cx, cz));
            if (it == trunkGrid_.end()) continue;
            for (int s : it->second) {
                const Trunk &t = trunks_[size_t(s)];
                const double ex = double(t.x) - wx, ez = double(t.z) - wz;
                if (ex * ex + ez * ez > double(kSwayM) * double(kSwayM)) continue;
                const float H = std::max(2.0f, 2.0f * (t.top - t.y));
                SwayState &st = sway_[s];
                if (st.x != t.x || st.z != t.z) {   // a new tree in this slot
                    st = SwayState{};
                    st.x = t.x, st.z = t.z;
                    const uint32_t h = uint32_t(std::lround(t.x * 10.0f)) * 2654435761u ^ uint32_t(std::lround(t.z * 10.0f)) * 40503u;
                    st.f = (0.30f + 0.25f * float(h & 1023u) / 1023.0f) * std::clamp(std::sqrt(25.0f / H), 0.6f, 1.6f);
                    st.ph = 6.2831853f * float((h >> 10) & 1023u) / 1023.0f;
                }
                // THE SHARED GUST (2026-10-11, user: "make sure that at any moment that the tree,
                // shrub, and grass sway are all equal"): the lean is the gust at THIS tree now --
                // the grass and shrubs round it read the same number -- times the wind; and its own
                // slow rock round that lean, as strong as the gust. (It was a spring toward Flow's
                // wind at the crown: a lag and a field of its own, out of step with the grass.)
                float sp, along, across;
                treeLean(double(t.x), double(t.z), st, dt, kTreeGive, kRock, &sp, &along, &across);
                swaySlots_.push_back(s);
                swayLx_.push_back(grassHx_ * along - grassHz_ * across);
                swayLz_.push_back(grassHz_ * along + grassHx_ * across);
                swayOx_.push_back(0.0f), swayOz_.push_back(0.0f);
            }
        }
    const size_t nTreeEnd = swaySlots_.size();   // (V2_GUST_LOG: where the trees' entries end)
    swayLap(0, swayT);
    // -- ...AND THE SHRUBS AND FLOWERS (v1.6 swayed every plant: "all trees" is every
    //    species, and the floor's plants with them) -----------------------------------------
    // The same smooth lean from the base, stiffer and quicker the smaller the plant -- a
    // manzanita 1-2 Hz, a lupine 2-3 -- and twice the give a metre: a bush bends where a fir
    // only leans. Sampled half way up. Out to 80 m (shrubs) and 40 m (flowers): past that a
    // 10 cm voxel of motion is under a pixel.
    int mushSwaying = 0;   // V2_MUSH_LOG: the fly agarics moved, and the nearest
    double mushNearD = 1e30, mushNearX = 0.0, mushNearZ = 0.0;
    for (int li : {kShrubL, kFlowerL, kMushL}) {
        const Layer &L = lay_[li];
        if (!L.on || !plantOn) continue;
        const bool flower = li == kFlowerL, mush = li == kMushL;
        const float reachM = flower ? 40.0f : 80.0f;
        // THE FLOWERS SWAY AS THE GRASS DOES (user 2026-10-11: "the flowers dont seem to have
        // foilage sway?"): the shrubs' 2x of the trees' give was millimetres on a 40 cm stalk --
        // there, never seen. A flower leans kFlowerLean a metre per m/s (to 10 m/s) and swings
        // kFlowerRock a metre round it, quicker (2-3.5 Hz): its head 3-5 cm off, as a blade's tip.
        for (const auto &kv : L.active) {
            const auto rit = L.regions.find(kv.first);
            if (rit == L.regions.end()) continue;
            const int rx = int(kv.first >> 32), rz = int(int32_t(uint32_t(kv.first)));
            const double cxm = (double(rx) + 0.5) * kRegionM - wx, czm = (double(rz) + 0.5) * kRegionM - wz;
            const double rr = double(reachM) + 0.7072 * kRegionM;
            if (cxm * cxm + czm * czm > rr * rr) continue;   // the whole region out of reach
            const std::vector<Rec> &rs = rit->second;
            for (int i = 0; kv.second.step == 1 && i < kv.second.n && i < int(rs.size()); ++i) {
                const Rec &r = rs[size_t(i)];
                if (r.group == kHiveGroup) continue;   // a beehive hangs still on its trunk
                // ...AND WHAT LIES ON THE FLOOR LIES STILL (user 2026-11-21: "the pinecones seem to be swaying even when on
                // the ground... prevent that from happening.. they can keep swaying in the trees tho"): a fallen cone, a stick,
                // an apple are not plants -- they took the flowers' grass sway. (The cones hung in the pines are the tree's
                // own voxels and sway with it.)
                if (r.group == kUnderGroup) {
                    const int pl = understorygen::plantOf(int(r.sp));
                    if (pl == understorygen::kCones || pl == understorygen::kSticks || pl == understorygen::kApples) continue;
                }
                const double ex = double(r.x) - wx, ez = double(r.z) - wz;
                if (ex * ex + ez * ez > double(reachM) * double(reachM)) continue;
                const int s = kv.second.start + i;
                if (s < 0 || size_t(s) >= slots_.size() || slots_[size_t(s)].model < 0) continue;
                const World::TreeSlot &sl = slots_[size_t(s)];
                const auto km = kindOfModel_.find(sl.model);
                const float H = std::max(0.2f, km != kindOfModel_.end() ? kinds_[size_t(km->second)].hM : 1.0f);
                // A SPIDER WEB BILLOWS (user 2026-10-14: "make the spider web sway in the wind like the trees/shrubs and
                // everything else"): the shared gust's lean (treeLean, a shrub's give) taken along the web's FACE -- its
                // model +z, (s, c) for the slot's quarter turn: a sheet of silk is pushed through, never along itself --
                // and a quick flutter of its own (2-3.5 Hz) as strong as the gust. A lean from its foot, as every plant's.
                if (r.group == kWebGroup) {
                    SwayState &st = sway_[s];
                    const uint32_t hh = uint32_t(std::lround(r.x * 10.0f)) * 2654435761u ^ uint32_t(std::lround(r.z * 10.0f)) * 40503u;
                    if (st.x != r.x || st.z != r.z) {   // a new web in this slot
                        st = SwayState{};
                        st.x = r.x, st.z = r.z;
                        st.f = 1.0f + 1.0f * float(hh & 1023u) / 1023.0f;
                        st.ph = 6.2831853f * float((hh >> 10) & 1023u) / 1023.0f;
                    }
                    float sp, along, across;
                    treeLean(double(r.x), double(r.z), st, dt, 2.0f * kTreeGive, kRock, &sp, &along, &across);
                    static const float kWebS[4] = {0, 1, 0, -1}, kWebC[4] = {1, 0, -1, 0};
                    const float nx = kWebS[sl.turn & 3u], nz = kWebC[sl.turn & 3u];
                    const float lx = grassHx_ * along - grassHz_ * across, lz = grassHz_ * along + grassHx_ * across;
                    const float g = gustAt(double(r.x), double(r.z));
                    const float flut = 0.02f * g * std::sin(6.2831853f * (2.0f + 1.5f * float((hh >> 20) & 1023u) / 1023.0f) * swayClock_ + st.ph);
                    const float push = std::clamp(lx * nx + lz * nz + flut, -0.08f, 0.08f);   // metres a metre: ~10 cm at the top
                    // ...IN PIECES WHEN IT IS OPEN (user 2026-10-14: "the cobweb seems to sway as one peice. break up the web
                    // into multiple peices like the trees and bushes"): its frame stands still (cutKit's web) and every patch
                    // of silk is pushed through the face on its own spring -- the same push the whole web took, as far as its
                    // height and its reach from the bark carry it, and a flutter of its own; the middle of the sheet billows
                    // most, the threads it hangs by least
                    const auto wo = shrubOpen_.find(s);
                    if (wo != shrubOpen_.end()) {
                        ShrubOpen &o = wo->second;
                        const Kind &kd = kinds_[size_t(o.kind)];
                        if (o.spr.size() == size_t(o.n) * 4 && int(kd.pieces.size()) >= o.n) {
                            swaySlots_.push_back(s);   // the frame: still
                            swayLx_.push_back(0.0f), swayLz_.push_back(0.0f);
                            swayOx_.push_back(0.0f), swayOz_.push_back(0.0f);
                            for (int q = 0; q < o.n; ++q) {
                                const Kind::Piece &pc = kd.pieces[size_t(q)];
                                float *spv = &o.spr[size_t(q) * 4];
                                const float uN = std::clamp((float(pc.ox) + 1.0f) / float(std::max(kd.sx, 1)), 0.0f, 1.0f);
                                const float vN = std::clamp((float(pc.oh) + 1.0f) / float(std::max(kd.sy, 1)), 0.0f, 1.0f);
                                const float w = std::clamp(2.0f * std::sqrt(uN * vN), 0.2f, 1.0f);   // loose in the middle
                                const float target = push * float(pc.oh) * w;                          // voxels (push is m a m)
                                spv[2] += (30.0f * (target - spv[0]) - 9.0f * spv[2]) * dt;
                                spv[0] += spv[2] * dt;
                                const float pf = 0.5f * w * (0.3f + g) * std::sin(6.2831853f * (1.5f + pc.f) * swayClock_ + pc.ph);
                                const float d = std::clamp(spv[0] + pf, -2.5f, 2.5f);
                                swaySlots_.push_back(o.start + q);
                                swayLx_.push_back(0.0f), swayLz_.push_back(0.0f);
                                swayOx_.push_back(nx * d * VOXEL_M), swayOz_.push_back(nz * d * VOXEL_M);
                            }
                            continue;
                        }
                    }
                    swaySlots_.push_back(s);
                    swayLx_.push_back(nx * push);
                    swayLz_.push_back(nz * push);
                    swayOx_.push_back(0.0f), swayOz_.push_back(0.0f);
                    continue;
                }
                // A FLOWER SWAYS AS THE GRASS ROUND IT DOES (user 2026-10-11: "the flowers are not
                // swaying correctly. make them sway like the grass"): the same ripple running
                // through the meadow, its own flutter, the same fade with the eye's distance -- its
                // head moves as far as a blade's tip. (The grass off: the old spring below.)
                if (flower && grassLive_) {
                    const uint32_t h = uint32_t(std::lround(r.x * 10.0f)) * 2654435761u ^ uint32_t(std::lround(r.z * 10.0f)) * 40503u;
                    float tx, tz;
                    grassTip(double(r.x), double(r.z), h, &tx, &tz);
                    swaySlots_.push_back(s);
                    swayLx_.push_back(tx / H);
                    swayLz_.push_back(tz / H);
                    swayOx_.push_back(0.0f), swayOz_.push_back(0.0f);
                    continue;
                }
                // A SHRUB SWAYS AS v1.6's DID (user 2026-10-11: "can you just port the bush swaying
                // mechanics from v1.6. they looked fine over there" -- after "they look like they
                // are just bouncing"): within kPlantM it is OPEN (shrubOpenClose) -- a still base and
                // up to 28 pieces -- and each piece moves on its own, world_sway.cpp's tickSway word
                // for word: a LEAN through a spring (k 30, c 9; 0.16 voxel a m/s at the top), the
                // shrub's own ROCK (0.75-1.2 Hz, the top a quarter turn behind), the piece's own
                // FLUTTER (0.8-1.8 Hz), held to +-(1 or 2 + 0.5) voxels. The wind it reads is the
                // shared gust's (gustAt), so it still moves with the trees and grass round it. Past
                // kPlantM it stands still, as v1.6's plants did.
                // A MUSHROOM SWAYS AS A BUSH DOES (user 2026-10-11: "are the mushrooms on the same sway
                // pattern as the bushes? if not make it so") -- it was its own whole lean, a stiff nod at
                // 1.6-2.6 Hz; now it takes the shrub's path below word for word: open within kPlantM (its
                // kit's pieces on v1.6's spring, rock and flutter), past it the whole lean at a bush's
                // give and 1-2 Hz rock.
                if (mush) {
                    ++mushSwaying;
                    if (ex * ex + ez * ez < mushNearD) mushNearD = ex * ex + ez * ez, mushNearX = r.x, mushNearZ = r.z;
                }
                const auto so = shrubOpen_.find(s);
                if (so == shrubOpen_.end()) {
                    // ...AND ONE NOT OPEN LEANS WHOLE (user 2026-10-11: "double check that every tree,
                    // every shrub is effected by motion sway"): past kPlantM -- or with the piece pool
                    // full -- a shrub stood dead still out to its reach. Now it leans from its base as
                    // a tree does, in the same gust (treeLean), twice a tree's give a metre and a
                    // quicker rock (1-2 Hz, a shrub is short and springy) -- smooth, a shear.
                    SwayState &st = sway_[s];
                    if (st.x != r.x || st.z != r.z) {   // a new shrub in this slot
                        st = SwayState{};
                        st.x = r.x, st.z = r.z;
                        const uint32_t h = uint32_t(std::lround(r.x * 10.0f)) * 2654435761u ^ uint32_t(std::lround(r.z * 10.0f)) * 40503u;
                        st.f = 1.0f + 1.0f * float(h & 1023u) / 1023.0f;
                        st.ph = 6.2831853f * float((h >> 10) & 1023u) / 1023.0f;
                    }
                    float sp, along, across;
                    treeLean(double(r.x), double(r.z), st, dt, 2.0f * kTreeGive, kRock, &sp, &along, &across);
                    swaySlots_.push_back(s);
                    swayLx_.push_back(grassHx_ * along - grassHz_ * across);
                    swayLz_.push_back(grassHz_ * along + grassHx_ * across);
                    swayOx_.push_back(0.0f), swayOz_.push_back(0.0f);
                    continue;
                }
                ShrubOpen &o = so->second;
                const Kind &kd = kinds_[size_t(o.kind)];
                if (o.spr.size() != size_t(o.n) * 4 || int(kd.pieces.size()) < o.n) continue;
                swaySlots_.push_back(s);   // the base: still
                swayLx_.push_back(0.0f), swayLz_.push_back(0.0f);
                swayOx_.push_back(0.0f), swayOz_.push_back(0.0f);
                const float tt = swayClock_;
                const float speed = std::max(gSp_, 0.5f) * (0.4f + 1.2f * gustAt(double(r.x), double(r.z)));
                const float ux = grassHx_, uz = grassHz_;
                const float gust = std::clamp(speed / 5.0f, 0.0f, 2.0f);
                const float maxS = kd.sy >= 15 ? 2.0f : 1.0f, lim = maxS + 0.5f;
                auto hf = [](uint32_t a, uint32_t b) { return float((a * 2654435761u ^ b * 40503u) >> 22) / 1023.0f; };
                const float rockHz = 0.75f + 0.45f * hf(o.seed, 7u), rockPh = 6.2831853f * hf(o.seed, 8u);
                for (int q = 0; q < o.n; ++q) {
                    const Kind::Piece &pc = kd.pieces[size_t(q)];
                    float *spv = &o.spr[size_t(q) * 4];
                    const float w = std::clamp((float(pc.oh) + 2.0f) / float(std::max(kd.sy, 1)), 0.1f, 1.0f);   // how high up it is
                    const float lx = ux * w * speed * 0.16f, lz = uz * w * speed * 0.16f;
                    spv[2] += (30.0f * (lx - spv[0]) - 9.0f * spv[2]) * dt;
                    spv[3] += (30.0f * (lz - spv[1]) - 9.0f * spv[3]) * dt;
                    spv[0] += spv[2] * dt, spv[1] += spv[3] * dt;
                    const float rock = std::sin(6.2831853f * rockHz * tt + rockPh - 1.57f * w) * 0.75f * w * (0.45f + 0.55f * gust);
                    const float flut = std::sin(6.2831853f * pc.f * tt + pc.ph) * (0.65f + 0.35f * std::sin(0.53f * tt + 2.0f * pc.ph)) *
                                       0.45f * w * gust;
                    const float ax = std::clamp(spv[0] + ux * (rock + flut) - uz * flut * 0.5f, -lim, lim);
                    const float az = std::clamp(spv[1] + uz * (rock + flut) + ux * flut * 0.5f, -lim, lim);
                    swaySlots_.push_back(o.start + q);
                    swayLx_.push_back(0.0f), swayLz_.push_back(0.0f);
                    swayOx_.push_back(ax * VOXEL_M), swayOz_.push_back(az * VOXEL_M);   // voxels -> metres, a translation
                }
            }
        }
    }
    swayLap(1, swayT);
    // -- THE OPEN TREES' CROWN PIECES: each rides the tree's lean -- the same shear, and
    //    the lean times its own height as a shift, so the crown stays on the trunk -- plus
    //    its own FLUTTER, 0.9-1.9 Hz along the wind and a little across it, larger the
    //    stronger the wind and the higher up the crown. Smooth: a translation, never a step.
    if (!open_.empty()) {
        std::unordered_map<int, size_t> at;
        at.reserve(open_.size() * 2);
        for (size_t i = 0; i < swaySlots_.size(); ++i)
            if (open_.count(swaySlots_[i])) at.emplace(swaySlots_[i], i);
        for (const auto &kv : open_) {
            const auto ai = at.find(kv.first);
            if (ai == at.end()) continue;
            const float lx = swayLx_[ai->second], lz = swayLz_[ai->second];
            const Kind &kd = kinds_[size_t(kv.second.kind)];
            const Trunk &t = trunks_[size_t(kv.first)];
            // the shared wind and gust (the tree's own lean above already reads them)
            const float sp = std::max(gSp_, 1.0f), g = gustAt(double(t.x), double(t.z));
            const float ux = grassHx_, uz = grassHz_;
            const float amp0 = (0.018f + 0.006f * std::min(sp, 12.0f)) * (0.4f + 1.2f * g);   // metres
            for (int i = 0; i < kv.second.n && i < int(kd.pieces.size()); ++i) {
                const Kind::Piece &pc = kd.pieces[size_t(i)];
                const float hgt = float(pc.oh) * VOXEL_M;
                const float up = std::clamp(hgt / std::max(kd.hM, 1.0f), 0.2f, 1.0f);
                const float ph = pc.ph + 6.2831853f * pc.f * swayClock_;
                const float along = amp0 * up * std::sin(ph), across = 0.5f * amp0 * up * std::sin(1.37f * ph + 2.1f);
                swaySlots_.push_back(kv.second.start + i);
                swayLx_.push_back(lx), swayLz_.push_back(lz);
                swayOx_.push_back(lx * hgt + ux * along - uz * across);
                swayOz_.push_back(lz * hgt + uz * along + ux * across);
            }
        }
    }
    // the states of trees out of reach go (a slot coming back starts from rest)
    if (sway_.size() > swaySlots_.size() * 2 + 1024)
        for (auto it = sway_.begin(); it != sway_.end();) {
            const double ex = double(it->second.x) - wx, ez = double(it->second.z) - wz;   // (its own plant's place)
            it = (ex * ex + ez * ez > double(kSwayM + 20.0f) * double(kSwayM + 20.0f)) ? sway_.erase(it) : std::next(it);
        }
    const size_t nShrubEnd = swaySlots_.size();
    swayLap(2, swayT);
    swaying = int(swaySlots_.size());
    // V2_MUSH_LOG=1 (a MEASURING switch): every 2 s, the fly agarics drawn and swaying, the nearest
    static const bool kMushLog = std::getenv("V2_MUSH_LOG") != nullptr;
    static float mushLogT = 0.0f;
    if (kMushLog && (mushLogT += dt) >= 2.0f) {
        mushLogT = 0.0f;
        std::printf("[mush] drawn %d  swaying %d  nearest %.1f m at world %.1f %.1f (local %.1f %.1f)  wind %s\n", activeMushrooms,
                    mushSwaying, mushNearD < 1e29 ? std::sqrt(mushNearD) : -1.0, mushNearX, mushNearZ, mushNearX - originX,
                    mushNearZ - originZ, plantOn ? "on" : "off");
        std::fflush(stdout);
    }
    // ...AND THE GRASS (grassUpdate, earlier this frame)
    for (size_t i = 0; i < grassSlots_.size(); ++i) {
        swaySlots_.push_back(grassSlots_[i]);
        swayLx_.push_back(grassLx_[i]), swayLz_.push_back(grassLz_[i]);
        swayOx_.push_back(0.0f), swayOz_.push_back(0.0f);
    }
    // ...AND THE SEAWEED (weedUpdate, earlier this frame)
    for (size_t i = 0; i < weedSlots_.size(); ++i) {
        swaySlots_.push_back(weedSlots_[i]);
        swayLx_.push_back(weedLx_[i]), swayLz_.push_back(weedLz_[i]);
        swayOx_.push_back(weedOx_[i]), swayOz_.push_back(weedOz_[i]);   // (a reed band rides on the one under it)
    }
    // V2_GUST_LOG=1: four times a second, the gust at the eye and each kind's mean lean (metres a
    // metre) -- the three should rise and fall together
    static const bool kGustLog = std::getenv("V2_GUST_LOG") != nullptr;
    static float gustLogT = 0.0f;
    if (kGustLog && (gustLogT += dt) >= 0.25f) {
        gustLogT = 0.0f;
        auto mean = [&](size_t a, size_t b) {
            double m = 0.0;
            for (size_t i = a; i < b; ++i) m += std::sqrt(double(swayLx_[i]) * swayLx_[i] + double(swayLz_[i]) * swayLz_[i]);
            return b > a ? m / double(b - a) : 0.0;
        };
        std::printf("[gust] t %.2f  at eye %.2f  wind %.1f m/s | trees %zu %.4f | shrubs+flowers %zu %.4f | grass %zu %.3f\n",
                    gClock_, gustAt(wx, wz), gSp_, nTreeEnd, mean(0, nTreeEnd), nShrubEnd - nTreeEnd, mean(nTreeEnd, nShrubEnd),
                    swaySlots_.size() - nShrubEnd, mean(nShrubEnd, swaySlots_.size()));
        std::fflush(stdout);
    }
    // ...AND EVERY SLOT THAT MOVED LAST FRAME BUT NOT THIS ONE STANDS BACK UP STRAIGHT -- a group the wind
    // box switched off, a plant gone out of reach (the World keeps a slot's last lean until told)
    ++swayFrame_;
    if (swayMark_.size() < slots_.size()) swayMark_.resize(slots_.size(), 0u);
    for (int s : swaySlots_)
        if (s >= 0 && size_t(s) < swayMark_.size()) swayMark_[size_t(s)] = swayFrame_;
    const size_t moved = swaySlots_.size();
    for (int s : swayPrev_)
        if (s >= 0 && size_t(s) < swayMark_.size() && swayMark_[size_t(s)] != swayFrame_) {
            swaySlots_.push_back(s);
            swayLx_.push_back(0.0f), swayLz_.push_back(0.0f), swayOx_.push_back(0.0f), swayOz_.push_back(0.0f);
        }
    swayPrev_.assign(swaySlots_.begin(), swaySlots_.begin() + ptrdiff_t(moved));
    swayLap(3, swayT);
    world.swayTrees(swaySlots_, swayLx_, swayLz_, swayOx_, swayOz_);
    swayLap(4, swayT);
    swayAccSlots += long(swaySlots_.size());
    if (kSwayProf && ++swayAccN == 300) {
        std::printf("[swayprof] trees %.2f  plants %.2f  open crowns %.2f  tail %.2f  world %.2f ms a frame | %ld slots a frame "
                    "(%zu trees, %zu plants, %zu grass, %zu weed), %zu open, %zu shrubs open, %zu states\n",
                    swayAcc[0] / 300.0, swayAcc[1] / 300.0, swayAcc[2] / 300.0, swayAcc[3] / 300.0, swayAcc[4] / 300.0,
                    swayAccSlots / 300, nTreeEnd, nShrubEnd - nTreeEnd, grassSlots_.size(), weedSlots_.size(), open_.size(),
                    shrubOpen_.size(), sway_.size());
        std::fflush(stdout);
        for (double &v : swayAcc) v = 0.0;
        swayAccN = 0, swayAccSlots = 0;
    }
}

// (V2_CORE_OLD=1: the far thinned trees' trunks in the grid too, as before 2026-11-15 -- see fill)
bool TreeStream::farTrunksInGrid() {
    static const bool kOld = std::getenv("V2_CORE_OLD") != nullptr;
    return kOld;
}

// THE WIND'S MOTION WAITS WHILE THE EYE IS FAST (fastEye_, update's: past 90 m/s, until under 70) -- sway() and the app's
// grass and seaweed ask. V2_SWAY_FAST=0: never, as before
bool TreeStream::swayPaused() const {
    static const bool kOn = !(std::getenv("V2_SWAY_FAST") && std::atoi(std::getenv("V2_SWAY_FAST")) == 0) && !std::getenv("V2_CORE_OLD");
    return kOn && fastEye_;
}

bool TreeStream::trunkAt(double wx, double wz, float bodyM) const {
    if (!ok || trunkGrid_.empty()) return false;
    const int cx = int(std::floor(wx / kTrunkCellM)), cz = int(std::floor(wz / kTrunkCellM));
    for (int b = -1; b <= 1; ++b)
        for (int a = -1; a <= 1; ++a) {
            const auto it = trunkGrid_.find(cellKey(cx + a, cz + b));
            if (it == trunkGrid_.end()) continue;
            for (int s : it->second) {
                const Trunk &t = trunks_[size_t(s)];
                const double dx = double(t.x) - wx, dz = double(t.z) - wz, rr = double(t.r + bodyM);
                if (dx * dx + dz * dz < rr * rr) return true;
            }
        }
    return false;
}

static double gFillMs[5] = {}, gRockNearMs = 0.0, gPublishMs = 0.0;   // (the hitch trace, below)
static double gRecMs[5] = {}, gRegMs[5] = {};   // (...and a REGION's share of a pooled batch's time -- 2026-12-01: 384 far regions of 2-50 trees, 88 ms)   // (a layer's pooled fill, ms a record -- the batch cap in update, user 2026-12-01)
static int gFillN[5] = {};
// THE TREE LAYER'S FLAT INDEX (wideIx_, treestream.h), made from its two maps: the square that holds every region with
// crowns and every one drawn, a byte and a step each. Not made (valid stays false) for a square past 4096 x 4096 regions.
void TreeStream::wideRebuild(const Layer &L) {
    WideIx &W = wideIx_;
    W.valid = false;
    int x0 = INT32_MAX, z0 = INT32_MAX, x1 = INT32_MIN, z1 = INT32_MIN;
    auto grow = [&](int64_t k) {
        const int rx = int(k >> 32), rz = int(int32_t(uint32_t(k)));
        x0 = std::min(x0, rx), x1 = std::max(x1, rx), z0 = std::min(z0, rz), z1 = std::max(z1, rz);
    };
    for (const auto &kv : L.regions) grow(kv.first);
    for (const auto &kv : L.active) grow(kv.first);
    W.regionsN = L.regions.size(), W.activeN = L.active.size();
    if (x1 < x0) x0 = z0 = 0, x1 = z1 = -1;   // (nothing at all: an empty square)
    if (int64_t(x1) - x0 >= 4096 || int64_t(z1) - z0 >= 4096) return;
    W.rx0 = x0, W.rz0 = z0, W.w = x1 - x0 + 1, W.h = z1 - z0 + 1;
    W.has.assign(size_t(W.w) * size_t(W.h), uint8_t(0));
    W.step.assign(size_t(W.w) * size_t(W.h), int32_t(-1));
    auto at = [&](int64_t k) { return size_t(int(int32_t(uint32_t(k))) - z0) * size_t(W.w) + size_t(int(k >> 32) - x0); };
    for (const auto &kv : L.regions) W.has[at(kv.first)] = 1;
    for (const auto &kv : L.active) W.step[at(kv.first)] = std::max(0, kv.second.step);
    W.valid = true;
}

// ...one region's step in it (-1: no longer drawn), as update's pass takes it out or puts it in
void TreeStream::wideSet(int64_t k, int32_t st) {
    WideIx &W = wideIx_;
    const int ix = int(k >> 32) - W.rx0, iz = int(int32_t(uint32_t(k))) - W.rz0;
    if (!W.valid || ix < 0 || iz < 0 || ix >= W.w || iz >= W.h) {
        W.valid = false;   // (outside its square: made again on the next pass)
        return;
    }
    W.step[size_t(iz) * size_t(W.w) + size_t(ix)] = st;
}

void TreeStream::filledMap(double wx, double wz, std::vector<uint32_t> *out, int *rx0, int *rz0, float *filledR) const {
    constexpr int N = kFilledN;
    out->assign(size_t(N) * N, 0u);
    const int cx = int(std::floor(wx / kRegionM)), cz = int(std::floor(wz / kRegionM));
    *rx0 = cx - N / 2, *rz0 = cz - N / 2;
    const Layer &L = lay_[kTreeL];
    // (OFF THE FLAT INDEX when it stands for the maps as they are -- the streaming core, 2026-11-15: this walked every
    //  region drawn, ~37,000 list nodes, and then the thinned trees' 317 x 317 cells with two probes of the maps a cell,
    //  ~6 ms of every frame standing still; update's own pass has the answer to the second for the same eye)
    const WideIx &W = wideIx_;
    const bool ix = W.valid && W.regionsN == L.regions.size() && W.activeN == L.active.size();
    if (ix) {
        for (int r = 0; r < N; ++r) {
            const int iz = *rz0 + r - W.rz0;
            if (iz < 0 || iz >= W.h) continue;
            for (int q = 0; q < N; ++q) {
                const int jx = *rx0 + q - W.rx0;
                if (jx >= 0 && jx < W.w && W.step[size_t(iz) * size_t(W.w) + size_t(jx)] >= 0) (*out)[size_t(r) * N + size_t(q)] = 1u;
            }
        }
    } else {
        for (const auto &kv : L.active) {
            const int q = int(kv.first >> 32) - *rx0, r = int(int32_t(uint32_t(kv.first))) - *rz0;
            if (q >= 0 && r >= 0 && q < N && r < N) (*out)[size_t(r) * N + size_t(q)] = 1u;
        }
    }
    // ...and how far out every region the disc wants (it has crowns, its middle within the radius) is in
    double best = L.radius;
    if (ix && W.notInValid && W.notInEx == wx && W.notInEz == wz) {
        *filledR = float(std::min(best, W.notInBest));
        return;
    }
    const int span = int(std::ceil(L.radius / kRegionM)) + 1;
    for (int dz = -span; dz <= span; ++dz)
        for (int dx = -span; dx <= span; ++dx) {
            const double mx = (cx + dx + 0.5) * kRegionM - wx, mz = (cz + dz + 0.5) * kRegionM - wz;
            const double d = std::sqrt(mx * mx + mz * mz);
            if (d > L.radius || d >= best) continue;
            const int64_t k = key(cx + dx, cz + dz);
            if (L.regions.count(k) && !L.active.count(k)) best = d;
        }
    *filledR = float(best);
}

std::unordered_set<int64_t> gTsRefreshKeys[8];   // (external -- see gTsCrabWalk's note: THIS was the crash)   // (restreamAll: regions to fill again in place, by layer)
static double gTsEyeX = 0.0, gTsEyeZ = 0.0;          // (the eye, world metres -- update)
bool TreeStream::update(ClipGround &ground, const Vec3 &eye, World &world) {
    // STICK_1 OFF THE TERRAIN, IN A GAME ALREADY RUNNING (user 2026-12-04): new regions never grow it (growUnder) and a
    // region placed again drops it (the slot fill), but the ones already out keep theirs -- so once, every understory
    // stick_1 in the flower layer's live regions is emptied, as burnStick empties one (no gCarrotPicked: nothing to save)
    if (!gTsStickAllSwept) {   // (was gTsStickOneSwept: the 12-08 sweep takes stick_2 off a running game too)
        gTsStickOneSwept = gTsStickAllSwept = true;
        const Layer &L = lay_[kFlowerL];
        std::vector<std::pair<int, int>> gone;
        for (const auto &kv : L.active) {
            const auto rit = L.regions.find(kv.first);
            if (rit == L.regions.end()) continue;
            const std::vector<Rec> &rs = rit->second;
            for (int i = 0; kv.second.step == 1 && i < kv.second.n && i < int(rs.size()); ++i) {
                const Rec &rc = rs[size_t(i)];
                if (rc.group != kUnderGroup || !stickOneOnFloor(int(rc.sp))) continue;
                const int s = kv.second.start + i;
                if (s < 0 || size_t(s) >= slots_.size() || slots_[size_t(s)].model < 0) continue;
                slots_[size_t(s)] = World::TreeSlot{};
                gone.push_back({s, s + 1});
            }
        }
        if (!gone.empty()) world.setTreeBand(slots_, gone, false);
        std::fprintf(stderr, "v2: sticks taken off the terrain -- %d in the live regions\n", int(gone.size()));
    }
    {   // V2_SAMPLE_PROF=1 (MEASURING, the 11-23 tree-LOD pass: "update 16.6 ms" with 0.6 ms of fills -- where is the rest?):
        // this, the frame's thread, sampled; --profile prints the report at exit
        static const bool kReg = (sampleprof::registerThisThread(), true);
        (void)kReg;
    }
    // (the tree layer's slots and the eye, for the top level's split -- World::setFarTreeRange)
    world.setFarTreeRange(lay_[kTreeL].on ? lay_[kTreeL].base : 0, lay_[kTreeL].on ? lay_[kTreeL].base + kSlots : 0);
    {   // the short-range layers' slots, for their fades (World::setPlantFadeRange, plantFade)
        static const int kLay[4] = {kFlowerL, kMushL, kShrubL, kRockL};
        static const uint32_t kFlag[4] = {64u, 128u, 64u | 128u, 4u};
        for (int q = 0; q < 4; ++q) {
            const Layer &PL = lay_[kLay[q]];
            world.setPlantFadeRange(q, PL.on ? PL.base : 0, PL.on ? PL.base + PL.slots : 0, kFlag[q]);
        }
    }
    world.setTlasEye(eye.x, eye.z);
    world.setFarTreeReserve(allCrowns_ > 0 ? allCrowns_ : farReserve_);
    {   // THE FAR BUILD IN THE BACKGROUND (World::farAsync_): each of its two far structures holds World::farStreamCap() --
        // the far trees are thinned to fit (kFarNearRoom, 1.19 of the reserve, is the most the fills let in): the densest
        // view a little thinner, the rest as it was. 0 (before the first build, or the background build off): as before
        const uint32_t cap = world.farStreamCap();
        farResEff_ = (cap > 0 && farReserve_ > 0) ? std::min(farReserve_, uint32_t(double(cap) / 1.19)) : farReserve_;
    }
    {   // the freed blocks whose wait is over (limbo_): a far build since, or ~25 s
        limboOn_ = world.farSplitOn();
        farBuildsSeen_ = world.farBuilds(); const bool ghostsWait = world.farGhostsWaiting();   // (see World::farGhostsWaiting)
        size_t w = 0;
        std::vector<std::pair<int, int>> back;
        for (size_t q = 0; q < limbo_.size(); ++q) {
            const Limbo &b = limbo_[q];
            if (!limboOn_ || (b.builds < farBuildsSeen_ && !ghostsWait) || regionTick_ - b.tick > 1500u) back.push_back({b.start, b.n});
            else limbo_[w++] = b;
        }
        limbo_.resize(w);
        giveBackMany(lay_[kTreeL], back);   // (one sorted merge -- giveBackMany)
    }
    if (!ok || kinds_.empty() || !ground.ok) return false;
    const auto t0 = std::chrono::steady_clock::now();
    const double ex = ground.originX + eye.x, ez = ground.originZ + eye.z;
    gTsEyeX = ex, gTsEyeZ = ez;   // (restreamAll's middle)
    {   // HOW FAST THE EYE IS GOING over the ground (world metres a second of the clock) -- fastEye_, for the flowers' and
        // mushrooms' regions below: on past kPlantFastMs, off under kPlantSlowMs. A hop's one frame of "speed" (G, /tp, a
        // respawn) holds a single update's plant fills back, no more
        static const bool kPlantFast = !(std::getenv("V2_PLANT_FAST") && std::atoi(std::getenv("V2_PLANT_FAST")) == 0);
        constexpr double kPlantFastMs = 90.0, kPlantSlowMs = 70.0;
        const auto now = std::chrono::steady_clock::now();
        const double dtS = std::chrono::duration<double>(now - eyeT_).count();
        if (eyeSeen_ && dtS > 1e-4 && dtS < 1.0) {
            const double v = std::hypot(ex - eyeX_, ez - eyeZ_) / dtS;
            eyeMps_ = v > 4.0 * kPlantFastMs ? eyeMps_ : 0.7 * eyeMps_ + 0.3 * v;   // (a hop is not a speed)
            fastEye_ = kPlantFast && (fastEye_ ? eyeMps_ > kPlantSlowMs : eyeMps_ > kPlantFastMs);
        }
        eyeSeen_ = true, eyeX_ = ex, eyeZ_ = ez, eyeT_ = now;
    }
    {   // ...AND HOW HIGH (user 2026-11-23, flying over dia100: "THE TREE LODs are loading in painfully slow? can this be
        // sped up?" -- the log: "trees: update 16-37 ms -- ... tree 0.4-3 (~1,000) flower 7-25 (~13,000)", 19 fps; flying
        // slower than kPlantFastMs the flowers' 140 m ring was grown under the player every update, on this thread, before
        // the trees' fills got the frame's slice). A 10 cm flower is nothing from kPlantHighM up: past it no new flower or
        // mushroom region is grown (the ones standing stay); under kPlantHighM - 15 m they grow again, nearest first.
        // V2_PLANT_HIGH_M=0: as before
        static const float kPlantHighM = std::getenv("V2_PLANT_HIGH_M") ? float(std::atof(std::getenv("V2_PLANT_HIGH_M"))) : 60.0f;
        const float agl = eye.y - ground.topAt(eye.x, eye.z);
        highEye_ = kPlantHighM > 0.0f && (highEye_ ? agl > kPlantHighM - 15.0f : agl > kPlantHighM);
    }
    bool changed = false, all = false;
    std::vector<std::pair<int, int>> dirty;   // the slot blocks written: only they go up
    // A STREAMED MAP'S SQUARES COME IN (readSectioned, startSections): their records into their regions; a region already
    // standing (it straddles a square's edge, half of it in) let go -- filled again whole on this pass
    secX_ = ex, secZ_ = ez;
    if (sec_[0].on || sec_[1].on) {
        startSections();
        std::vector<SecGot> got;
        {
            std::lock_guard<std::mutex> l(secMu_);
            got.swap(secPending_);
        }
        for (auto &g : got) {
            const int li = g.layer == 1 ? kTreeL : kShrubL;
            Layer &L = lay_[li];
            std::unordered_set<int64_t> touched;
            {
                std::unique_lock<std::shared_mutex> wl(regionsMu_);
                if (g.replace) {   // (its coarse trees out: every region the square meets, the records inside the square)
                    const int rx0 = int(std::floor(g.x0 / kRegionM)), rx1 = int(std::floor((g.x1 - 1e-3) / kRegionM));
                    const int rz0 = int(std::floor(g.z0 / kRegionM)), rz1 = int(std::floor((g.z1 - 1e-3) / kRegionM));
                    for (int rz = rz0; rz <= rz1; ++rz)
                        for (int rx = rx0; rx <= rx1; ++rx) {
                            const int64_t k = key(rx, rz);
                            auto it = L.regions.find(k);
                            if (it == L.regions.end()) continue;
                            auto &v = it->second;
                            v.erase(std::remove_if(v.begin(), v.end(), [&](const Rec &r) {
                                        return r.x >= g.x0 && r.x < g.x1 && r.z >= g.z0 && r.z < g.z1;
                                    }), v.end());
                            touched.insert(k);
                        }
                }
                for (const Rec &r : g.recs) {
                    const int64_t k = key(int(std::floor(r.x / kRegionM)), int(std::floor(r.z / kRegionM)));
                    L.regions[k].push_back(r);
                    touched.insert(k);
                    wideIx_.valid = false;   // (the tree layer's index is made again -- see the wide pass below)
                }
            }
            for (const int64_t k : touched) {
                const auto it = L.active.find(k);
                if (it == L.active.end()) continue;
                if (li == kTreeL) {
                    const int rx = int(k >> 32), rz = int(int32_t(uint32_t(k)));
                    const int per = int(kRegionM / kTrunkCellM);
                    for (int gz = rz * per; gz < (rz + 1) * per; ++gz)
                        for (int gx = rx * per; gx < (rx + 1) * per; ++gx) trunkGrid_.erase(cellKey(gx, gz));
                    activeTrees -= it->second.n;
                } else {
                    activeShrubs -= it->second.n;
                }
                freeBlock(L, it->second.start, it->second.n);
                dirty.push_back({it->second.start, it->second.start + it->second.n});
                L.active.erase(it);
                wideIx_.valid = false;
                changed = true;
            }
        }
    }
    // THE SAVED CUTS (see restoreWork): the slots last frame's fills found with one -- regrown and cut again; the model
    // follows a frame or two later off the mesher, as a blow's does (World::restoreStreamHurt)
    for (const int s : restoreSlots_) {
        if (s < 0 || size_t(s) >= slotTree_.size()) continue;
        const auto p = pendingWork_.find(slotTree_[size_t(s)]);
        if (p == pendingWork_.end() || findHandle(s) >= 0) continue;
        const int h = handleForSlot(s);
        if (h >= 0) world.restoreStreamHurt(h, p->second.removed);
        if (h >= 0) worked_[size_t(h)].hiveOff = p->second.hiveOff;
        pendingWork_.erase(p);
    }
    restoreSlots_.clear();
    growTick(world);   // THE SAPLINGS: their stages, and the trees they grow back into
    int pendingNow = 0;   // regions wanted and not filled yet, every layer (pendingRegions)
    // THE MUSHROOMS REGROWN LIVE (see kMushGenRev): every mushroom kind gets a new model from the
    // grower as it is now, and every mushroom region gives its slots back -- the loop below fills them
    // again, nearest first, with the new models (a frame or two). The old models stay in the World,
    // unused; an old column-top array is let go of, never freed, as a walk may still hold it this frame.
    if (lay_[kMushL].on && mushBuiltRev() != kMushGenRev && !std::getenv("V2_MUSHROOM_SCAN")) {
        setMushBuiltRev(kMushGenRev);
        const auto m0 = std::chrono::steady_clock::now();
        shrubOpenClose(world, 1e12, 1e12);   // every open kit closed (they reopen on the next pick)
        std::vector<VoxModel> kitSrc;
        std::vector<int> kitKind;
        int regrown = 0;
        for (size_t q = 0; q < kinds_.size(); ++q) {
            Kind &kd = kinds_[q];
            // (the mushrooms' own: not the seashells, the web or the hive that share their layer)
            if (layerOfGroup(kd.group) != kMushL || kd.species < 0 || kd.group >= kMushGroup + plantgen::kShKinds) continue;
            const int sp = kd.group - kMushGroup;
            const VoxModel vm = mushModel(sp, kd.species);
            int sx = 0, sy = 0, sz = 0;
            const int m = world.addFlyerModel(vm, std::string(plantgen::plShroomName(sp)) + " " + std::to_string(kd.species), &sx, &sy, &sz,
                                              /*keepVoxels=*/false, World::kLifeMatch, /*avoidFoliage=*/false);
            if (m < 0) continue;
            auto *letGo = new std::vector<int16_t>(std::move(kd.colTop));   // let go of, not freed (see above)
            (void)letGo;
            kd.model = m, kd.sx = sx, kd.sy = sy, kd.sz = sz;
            kd.hM = float(sy) * VOXEL_M, kd.rM = 0.25f * float(sx + sz) * VOXEL_M;
            kd.colTop = colTopOf(vm, sx, sy, sz);
            if (kd.genKind == 5 && kd.genSlot >= 0 && kd.genSlot < int(mushVox_.size())) mushVox_[size_t(kd.genSlot)] = vm;   // (a bite's)
            kd.kitBase = -1, kd.pieces.clear();   // its kit is cut again from the new model, below
            kitSrc.push_back(vm), kitKind.push_back(int(q));
            kindOfModel_[m] = int(q);
            for (int st = 0; st < kSnowStages; ++st)
                if (const int old = snowModelAt(int(q), st); old >= 0) kindOfSnow_.erase(old), stageOfSnow_.erase(old);
            addSnowStages(world, vm, kd, int(q), std::string(plantgen::plShroomName(sp)) + " " + std::to_string(kd.species));
            ++regrown;
        }
        buildKits(world, kitSrc, kitKind);
        for (int q : kitKind)
            if (kinds_[size_t(q)].kitBase >= 0) kindOfModel_[kinds_[size_t(q)].kitBase] = q;
        // ...AND THEIR OWN COLOUR TABLES. The palette is full, so a mushroom's colours are PRIVATE -- and a model born
        // after the load's assignModelTables kept matBase 0 and read them out of the wood's table: the "broken
        // palette" (as the steak's green, 2026-09-20). Idempotent; it uploads.
        int hadNone = 0, noTable = 0;   // (before and after -- the log line below)
        for (int q : kitKind)
            if (world.flyerMatBase(kinds_[size_t(q)].model) == 0u) ++hadNone;
        world.assignModelTables();
        for (int q : kitKind)
            if (world.flyerMatBase(kinds_[size_t(q)].model) == 0u) ++noTable;
        Layer &L = lay_[kMushL];
        for (const auto &kv : L.active) {
            freeBlock(L, kv.second.start, kv.second.n);
            dirty.push_back({kv.second.start, kv.second.start + kv.second.n});
            activeMushrooms -= kv.second.n;
        }
        L.active.clear();
        changed = true;
        std::printf("  mushrooms regrown live: %d models (grower rev %d), %d without a colour table (%d before the assign), in %.0f ms\n",
                    regrown, kMushGenRev, noTable, hadNone,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m0).count());
        std::fflush(stdout);
    }
    // RE-BASED: every slot's position moves with the origin
    if (ground.originX != placedOX_ || ground.originZ != placedOZ_) {
        const float dx = float(ground.originX - placedOX_), dz = float(ground.originZ - placedOZ_);
        const auto rb0 = std::chrono::steady_clock::now();   // (what the re-base costs this thread, said below)
        // ...THE HIDDEN ONES TOO: a tree coming down hides its slot (setTreeModel -2) until its stump's mesh lands IN THAT
        // SLOT'S PLACE -- left behind by a re-base, the stump stood where the old origin put it. And a sapling's tree.
        // ONLY THE SLOTS THAT HOLD SOMETHING (the streaming core, 2026-11-15: "trees: re-based -- 6201344 slots moved in
        // 8.6 ms, the World's copy in 20.8 ms"). The tree layer is 5.8 M slots and the thinned trees fill a quarter of
        // them; the rest are free blocks -- empty slots, moved from nowhere to nowhere, here and in the World's two
        // copies of the band. The layer's slots are its regions' blocks and nothing else (the pools, the flowers, the
        // shrubs stand before it, the rocks and mushrooms after), so: every slot outside the layer, and inside it the
        // blocks of the regions drawn. V2_CORE_OLD=1: every slot, as before
        std::vector<std::pair<uint32_t, uint32_t>> rb;
        {
            static const bool kAllSlots = std::getenv("V2_CORE_OLD") != nullptr;
            const Layer &T = lay_[kTreeL];
            const size_t n = slots_.size();
            const size_t lay0 = size_t(std::max(T.base, 0)), lay1 = std::min(n, lay0 + size_t(kSlots));
            if (kAllSlots || !T.on || lay1 <= lay0) {
                rb.push_back({0u, uint32_t(n)});
            } else {
                rb.reserve(T.active.size() + 2);
                rb.push_back({0u, uint32_t(lay0)});
                for (const auto &kv : T.active) {
                    const size_t a = size_t(std::max(kv.second.start, 0)), b = std::min(n, a + size_t(std::max(kv.second.n, 0)));
                    if (b > a && a >= lay0 && b <= lay1) rb.push_back({uint32_t(a), uint32_t(b)});
                    else if (b > a) { rb.assign(1, {0u, uint32_t(n)}); break; }   // (a block outside its layer: every slot, as before)
                }
                if (rb.size() > 1 || rb[0].second != uint32_t(n)) rb.push_back({uint32_t(lay1), uint32_t(n)});
                std::sort(rb.begin(), rb.end());
            }
            // (on every core, each its share of the SLOTS, not of the ranges: the two ends are most of them)
            size_t total = 0;
            for (const auto &r : rb) total += r.second - r.first;
            const unsigned nt = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
            std::vector<std::thread> ts;
            std::vector<size_t> cut(nt + 1, rb.size());   // (the first range of each core's share)
            {
                size_t acc = 0, q = 0;
                for (unsigned k = 0; k < nt; ++k) {
                    cut[k] = q;
                    const size_t want = total * (k + 1) / nt;
                    while (q < rb.size() && acc < want) acc += rb[q].second - rb[q].first, ++q;
                }
                cut[nt] = rb.size();
            }
            for (unsigned k = 0; k < nt; ++k)
                ts.emplace_back([&, k] {
                    for (size_t q = cut[k]; q < cut[k + 1]; ++q)
                        for (size_t i = rb[q].first; i < rb[q].second; ++i) slots_[i].x -= dx, slots_[i].z -= dz;
                });
            for (auto &t : ts) t.join();
            // (V2_REBASE_CHECK=1, a TEST: no slot left out holds a model)
            if (std::getenv("V2_REBASE_CHECK")) {
                size_t missed = 0, at = 0;
                for (const auto &r : rb) {
                    for (size_t i = at; i < r.first; ++i) missed += slots_[i].model >= 0 ? 1 : 0;
                    at = std::max(at, size_t(r.second));
                }
                for (size_t i = at; i < n; ++i) missed += slots_[i].model >= 0 ? 1 : 0;
                std::printf("trees: re-base check -- %zu ranges, %zu of %zu slots moved, %zu slot(s) with a model left out\n", rb.size(), total, n, missed);
            }
        }
        for (Worked &w : worked_)
            if (w.plantS >= 0.0) w.was.x -= dx, w.was.z -= dz;
        placedOX_ = ground.originX, placedOZ_ = ground.originZ;
        // (World's copy shifted where it is -- World::rebaseTreeBand; the band sent whole only when it cannot be)
        const auto rb1 = std::chrono::steady_clock::now();
        if (!world.rebaseTreeBand(dx, dz, &rb)) changed = all = true;
        std::printf("trees: re-based -- %zu slots moved in %.1f ms, the World's copy in %.1f ms\n", slots_.size(),
                    std::chrono::duration<double, std::milli>(rb1 - rb0).count(),
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - rb1).count());
    }
    // A CAVE'S DUG GROUND CAME (addNoPlace): the regions over it filled again, without what stood there
    if (noPlaceDirty_) {
        noPlaceDirty_ = false;
        for (int li = 0; li < kLayers; ++li)
            for (const auto &kv : lay_[li].active) {
                const int rx = int(kv.first >> 32), rz = int(int32_t(uint32_t(kv.first)));
                bool over = false;
                for (const auto *list : {&noPlace_, &noPlaceGone_})
                for (const NoPlace &np : *list) {
                    const double x0 = double(np.i0) * ClipGround::kCell0 - 8.0, x1 = double(np.i0 + np.w) * ClipGround::kCell0 + 8.0;
                    const double z0 = double(np.j0) * ClipGround::kCell0 - 8.0, z1 = double(np.j0 + np.d) * ClipGround::kCell0 + 8.0;
                    over = over || (rx * kRegionM < x1 && (rx + 1) * kRegionM > x0 && rz * kRegionM < z1 && (rz + 1) * kRegionM > z0);
                }
                if (!over) continue;
                if (li == kTreeL) {   // (its trunks out of the grid first -- fill puts them back)
                    const int per = int(kRegionM / kTrunkCellM);
                    for (int gz = rz * per; gz < (rz + 1) * per; ++gz)
                        for (int gx = rx * per; gx < (rx + 1) * per; ++gx) trunkGrid_.erase(cellKey(gx, gz));
                }
                fill(ground, li, kv.first, kv.second);
                dirty.push_back({kv.second.start, kv.second.start + kv.second.n});
                changed = true;
            }
        noPlaceGone_.clear();
    }
    lay_[kTreeL].radius = radius_;
    // THE TREES SWITCHED ON OR OFF: the beehives hung on them come or go with them (see fill)
    if (shown_[kTreeL] != gHiveTreesShown) {
        gHiveTreesShown = shown_[kTreeL];
        for (const auto &kv : lay_[kMushL].active) {
            fill(ground, kMushL, kv.first, kv.second);
            dirty.push_back({kv.second.start, kv.second.start + kv.second.n});
            changed = true;
        }
    }
    for (int li = 0; li < kLayers; ++li) {
        Layer &L = lay_[li];
        if (!L.on) continue;
        const bool isTree = li == kTreeL;
        int &count = isTree ? activeTrees : li == kShrubL ? activeShrubs : li == kRockL ? activeRocks
                   : li == kMushL ? activeMushrooms : activeFlowers;
        // THE REGIONS WANTED: every one whose middle is within the layer's radius
        // -- ...OR, FOR THE SHORT-RANGE LAYERS, ANY OF IT (user 2026-10-12: "ive seen brown mushrooms
        //    dissapear from the field"): the mushrooms' 160 m and the flowers' 140 m are less than a
        //    256 m region's half-diagonal (181 m), so near a region's corner the region you stood in
        //    went out by the middle rule -- every mushroom round you vanished, a few metres off, and
        //    came back a step later. These take the region's NEAREST point instead.
        const bool nearest = li == kMushL || li == kFlowerL;
        const int r = int(std::ceil(L.radius / kRegionM)) + 1;
        const int cx = int(std::floor(ex / kRegionM)), cz = int(std::floor(ez / kRegionM));
        // THE WIDE LAYER'S WANT, OFF A FLAT INDEX (2026-11-15, the streaming core: "the game is currently running very
        // poor"). The thinned trees reach 40 km, so this walked 317 x 317 cells a frame -- a probe of the regions' map
        // each, ~37,000 of them put in a map made and thrown away every frame, then a probe of that map for every region
        // drawn and of the drawn ones for every region wanted: 9-15 ms of EVERY frame, standing still, with nothing to do
        // (--profile, the Rockies: "trees 8.8 ms" median; the player's own log: "trees: update 15-17 ms" with 4 ms of
        // fills in it). Walking the two maps once a frame instead was still 7 ms: ~75,000 list nodes, a cache miss each.
        // So the tree layer keeps wideIx_ (treestream.h): a byte and a step a region over the map's own square, made from
        // the maps when they change outside this pass (the load, a streamed square, forgetWork -- and the maps' sizes are
        // checked every frame) and kept in step by this pass's own outs and ins. One walk of that square finds the regions
        // out and in -- the same ones; the list is sorted by distance and key, as ever. V2_WANT_OLD=1: the maps, as before.
        // (V2_CORE_OLD=1: every one of the 2026-11-15 streaming-core changes the old way -- this, the flowers' rows on
        //  the pool, the sway's pause, the bridges' batch, the wreck's piece count -- a before and an after off one build)
        static const bool kWantOld = std::getenv("V2_WANT_OLD") != nullptr || std::getenv("V2_CORE_OLD") != nullptr;
        const int gridN = 2 * r + 1;
        bool wide = !kWantOld && isTree && gridN * gridN > 4096;
        std::vector<int64_t> outKeys;   // (wide: the regions drawn and no longer wanted)
        std::vector<std::pair<double, int64_t>> in;
        const bool thin = isTree && thinR_ > 0.0f;
        if (isTree) wideIx_.notInValid = false;
        if (wide) {
            if (!wideIx_.valid || wideIx_.regionsN != L.regions.size() || wideIx_.activeN != L.active.size()) wideRebuild(L);
            wide = wideIx_.valid;   // (not made: a map too wide for it -- the maps, as before)
        }
        if (wide) {
            WideIx &W = wideIx_;
            const double R2 = double(L.radius) * L.radius;
            const bool shown = shown_[li];   // (a layer not shown wants nothing -- see setShown)
            // (the distances, squared, a region drawn at step 2^b stays at it between -- treeStepAt's own rule, which is
            //  still what decides near an edge: a log2 a region a frame was most of what was left of this pass)
            double keepLo2[kThinMaxB + 1], keepHi2[kThinMaxB + 1];
            for (int b = 0; b <= kThinMaxB; ++b) {
                const double lo = b == 0 ? 0.0 : double(thinR_) * std::pow(2.0, (double(b) - 0.75) / double(kThinP));
                const double hi = double(thinR_) * std::pow(2.0, (double(b) + 0.75) / double(kThinP));
                keepLo2[b] = lo * lo * 1.0002, keepHi2[b] = b == kThinMaxB ? 1e300 : hi * hi * 0.9998;
            }
            double notIn = 1e300;   // (the nearest wanted and not drawn at all, squared -- filledMap's answer)
            for (int iz = 0; iz < W.h; ++iz) {
                const double mz = (W.rz0 + iz + 0.5) * kRegionM - ez;
                const size_t row = size_t(iz) * size_t(W.w);
                for (int ix = 0; ix < W.w; ++ix) {
                    const int32_t st = W.step[row + size_t(ix)];   // (>= 0: drawn, at this step)
                    const bool has = W.has[row + size_t(ix)] != 0;
                    if (!has && st < 0) continue;
                    const double mx = (W.rx0 + ix + 0.5) * kRegionM - ex;
                    const double d2 = mx * mx + mz * mz;
                    if (!(shown && has && d2 <= R2)) {
                        if (st >= 0) outKeys.push_back(key(W.rx0 + ix, W.rz0 + iz));
                        continue;
                    }
                    if (st >= 0) {
                        // (THINNED: one whose step is to change goes in the list too -- see the maps' pass below)
                        if (!thin) continue;
                        int b0 = 0;
                        while ((1 << b0) < st && b0 < 30) ++b0;
                        if (st == (1 << b0) && b0 <= kThinMaxB && d2 >= keepLo2[b0] && d2 < keepHi2[b0]) continue;
                        if (treeStepAt(std::sqrt(d2), st) == st) continue;
                    } else {
                        notIn = std::min(notIn, d2);
                    }
                    in.push_back({d2, key(W.rx0 + ix, W.rz0 + iz)});
                }
            }
            if (shown) W.notInValid = true, W.notInEx = ex, W.notInEz = ez, W.notInBest = std::sqrt(notIn);
        }
        std::unordered_map<int64_t, bool> want;
        for (int dz = -r; dz <= r && shown_[li] && !wide; ++dz)   // (a layer not shown wants nothing -- see setShown)
            for (int dx = -r; dx <= r; ++dx) {
                double mx = (cx + dx + 0.5) * kRegionM - ex, mz = (cz + dz + 0.5) * kRegionM - ez;
                if (nearest)
                    mx = std::max(0.0, std::abs(mx) - 0.5 * kRegionM), mz = std::max(0.0, std::abs(mz) - 0.5 * kRegionM);
                if (mx * mx + mz * mz > double(L.radius) * L.radius) continue;
                const int64_t k = key(cx + dx, cz + dz);
                if (L.regions.count(k) || li == kFlowerL) want[k] = true;   // flowers: every region, grown on demand
                else if (li == kMushL && lay_[kTreeL].regions.count(k)) want[k] = true;   // mushrooms: wherever there are trees
                // ...and every region when seashells or ice spikes are in (a beach, Antarctica: no trees -- genMushrooms)
                else if (li == kMushL && (shells_ || ice_)) want[k] = true;
            }
        // ...OUT: their blocks back
        auto letGo = [&](std::unordered_map<int64_t, Active>::iterator it) {
            // (a thinned one has none in it -- see fill)
            if (isTree && (it->second.step <= 1 || farTrunksInGrid())) {   // its trunks out of the grid (a region's cells are its own: 256 m is 32 cells)
                const int rx = int(it->first >> 32), rz = int(int32_t(uint32_t(it->first)));
                const int per = int(kRegionM / kTrunkCellM);
                for (int gz = rz * per; gz < (rz + 1) * per; ++gz)
                    for (int gx = rx * per; gx < (rx + 1) * per; ++gx) trunkGrid_.erase(cellKey(gx, gz));
            }
            freeBlock(L, it->second.start, it->second.n);
            dirty.push_back({it->second.start, it->second.start + it->second.n});
            count -= it->second.n;
            changed = true;
            return L.active.erase(it);
        };
        if (wide) {
            for (const int64_t k : outKeys)
                if (const auto it = L.active.find(k); it != L.active.end()) letGo(it), wideSet(k, -1);
        } else {
            for (auto it = L.active.begin(); it != L.active.end();) {
                if (want.count(it->first)) ++it;
                else it = letGo(it);
            }
        }
        // ...IN: a block each, filled -- THE NEAREST FIRST, a few a frame: a 256 m
        // step at 2400 m brings ~60 regions, ~40k trees, too many for one frame
        for (const auto &kv : want) {
            const int rx = int(kv.first >> 32), rz = int(int32_t(uint32_t(kv.first)));
            const double mx = (rx + 0.5) * kRegionM - ex, mz = (rz + 0.5) * kRegionM - ez;
            const auto ac = L.active.find(kv.first);
            if (ac != L.active.end()) {
                // (THINNED: one whose step is to change goes in the list too -- filled again into a new block, the old one
                //  drawn until then and let go as the new one goes in, so nothing blinks)
                // (...AND ONE MARKED TO BE PLACED AGAIN -- restreamAll: the same way, drawn until its new fill goes in)
                if (!gTsRefreshKeys[li].count(kv.first) &&
                    (!thin || treeStepAt(std::sqrt(mx * mx + mz * mz), ac->second.step) == ac->second.step)) continue;
            }
            in.push_back({mx * mx + mz * mz, kv.first});
        }
        // NO FLOWERS OR MUSHROOMS GROWN AT A JET'S SPEED (user 2026-11-15: "the jet is still causing alot of lag"): they
        // stand within 140-160 m, 10 cm things nobody sees at 250 m/s -- and a 256 m region of them is grown and filled on
        // this thread, a new row every second of flight: 38-48 ms of a 75-85 ms frame, four of a jet flight's ten worst
        // (the Rockies, --hitch). Past kPlantFastMs the regions wanted simply wait; slower again (kPlantSlowMs) they fill
        // nearest first, as they do after a hop. (V2_PLANT_FAST=0: as before)
        // (not counted as pending: a respawn's curtain waits on that count, and these wait on purpose)
        if ((li == kFlowerL || li == kMushL) && (fastEye_ || highEye_) && !bootRush) in.clear();
        size_t newEnd = in.size();
        bool anyRe = false;
        int bareKnown = -1;   // (the bare count, when the order below has it -- else counted after the fills)
        // THE ORDER, WITHOUT SORTING EVERY REGION EVERY FRAME (user 2026-11-23, "The tree LODs system is very broken....
        // investigate this deeply": V2_SAMPLE_PROF on a dia100 flight -- TreeStream::update 4.2% of the frame thread, of it
        // std::sort of `in` 2.2% and the three stable_partitions 1.5% (each a hash lookup a region), the fills themselves
        // 0.6%: "update 16.6 ms" with 0.6 ms of fills -- ~70,000 regions wanted to 40 km, fully sorted every frame to
        // take a few dozen). Now: the nearest first; every other region given its group in ONE pass (one lookup) -- the
        // groups as the partitions had them: over the reserve the ones to go coarser, then the near ones drawn too coarse,
        // then the new ones within kNewFirst, then the rest -- and only the first kOrderK of the groups ahead and of the
        // rest found (nth_element) and sorted. The fills take a few hundred at most. V2_TREE_FULL_SORT=1: as before
        static const bool kFullSort = std::getenv("V2_TREE_FULL_SORT") != nullptr;
        if (thin && in.size() > 1 && !kFullSort) {
            static const bool kThinFirst = !(std::getenv("V2_THIN_FIRST") && std::atoi(std::getenv("V2_THIN_FIRST")) == 0);
            static const double kRefineNearX = std::getenv("V2_REFINE_NEAR_X") ? std::atof(std::getenv("V2_REFINE_NEAR_X")) : 2.0;
            constexpr size_t kOrderK = 4096;
            const bool overRes = kThinFirst && isTree && farResEff_ > 0 && count > int(farResEff_);
            const double rn2 = (isTree && kRefineNearX > 0.0) ? (kRefineNearX * double(thinR_)) * (kRefineNearX * double(thinR_)) : -1.0;
            const double kNewFirst2 = std::max(6000.0, 3.0 * double(thinR_)) * std::max(6000.0, 3.0 * double(thinR_));
            size_t nb = 0;
            for (size_t i = 1; i < in.size(); ++i)
                if (in[i].first < in[nb].first) nb = i;
            std::swap(in[0], in[nb]);
            struct Ord { uint8_t cat; double d2; int64_t k; };
            std::vector<Ord> ord;
            ord.reserve(in.size() - 1);
            int nCat[4] = {0, 0, 0, 0};
            // (A NEAR REGION WITH NOTHING IN IT GOES BEFORE ONE DRAWN TOO COARSE -- user 2026-11-24, a shot from the jet:
            //  "theres patches not even loading in until much later": bare tan squares beside the forest, behind ~1,000
            //  coarse refills in the queue. A bare one reads as a hole; a coarse one as a thinner wood. V2_BARE_FIRST=0: the
            //  coarse first, as before)
            static const bool kBareFirst = !(std::getenv("V2_BARE_FIRST") && std::atoi(std::getenv("V2_BARE_FIRST")) == 0);
            int bare = L.active.find(in[0].second) == L.active.end() ? 1 : 0;
            for (size_t i = 1; i < in.size(); ++i) {
                const double d2 = in[i].first;
                const auto ac = L.active.find(in[i].second);
                uint8_t cat = 3;
                if (ac != L.active.end()) {
                    const int st = ac->second.step;
                    const int ws = treeStepAt(std::sqrt(d2), st);
                    if (overRes && ws > st) cat = 0;
                    else if (d2 < rn2 && ws < st) cat = kBareFirst ? 2 : 1;
                } else {
                    ++bare;
                    if (d2 < kNewFirst2) cat = kBareFirst ? 1 : 2;
                }
                ++nCat[cat];
                ord.push_back({cat, d2, in[i].second});
            }
            coarseNear_ = nCat[kBareFirst ? 2 : 1];
            nearWant_ = nCat[1] + nCat[2];   // (the near bare and the near coarse -- the extra room's trigger)
            bareKnown = bare;
            const auto ahead = std::partition(ord.begin(), ord.end(), [](const Ord &o) { return o.cat < 3; });
            auto firstK = [](std::vector<Ord>::iterator b, std::vector<Ord>::iterator e, size_t k) {
                const auto byKey = [](const Ord &a, const Ord &c) { return a.cat != c.cat ? a.cat < c.cat : a.d2 < c.d2; };
                const size_t n = size_t(e - b);
                if (n > k) std::nth_element(b, b + ptrdiff_t(k), e, byKey);
                std::sort(b, b + ptrdiff_t(std::min(n, k)), byKey);
            };
            firstK(ord.begin(), ahead, kOrderK);
            firstK(ahead, ord.end(), kOrderK);
            for (size_t i = 0; i < ord.size(); ++i) in[i + 1] = {ord[i].d2, ord[i].k};
            newEnd = 1 + size_t(ahead - ord.begin());
            anyRe = ahead != ord.end();
        } else {
            std::sort(in.begin(), in.end());
            // THE FAR MOUNTAINS GET THEIR TREES (user 2026-11-13: "your still painting the distance moutains green instead of
            // filling it with trees"): thinned, a far region is a few dozen trees -- but regions went in 6 a frame, nearest
            // first, and flying, the ones round the eye filled again at a new step took every frame's six: at 400 m/s only
            // ~5,000 of dia50's 34,156 regions were ever in, the rest painted ground. Now, thinned: after the nearest of all,
            // the regions with NO trees yet go in before the ones to fill again, up to 16x as many regions an update, under
            // the same count of trees (kFillRecs) -- half of it kept for the ones to fill again while both wait
            if (thin && in.size() > 1) {
                // ...BUT OVER THE RESERVE, THE ONES THAT THIN GO FIRST (user 2026-11-14 "game crashed": DEVICE REMOVED, HUNG
                // in the far trees' build after a 4th re-base, flying dia50 at 2,400 m -- the far count went 2.16 -> 2.53 ->
                // 2.74 M against a 2.19 M reserve, its buffers grown twice mid-flight on a 4070 whose budget had dropped to
                // 9.8 GB). A region to go COARSER keeps its old block drawn until the new one is in, and behind a fast flight
                // those waited behind every new region, so the count only climbed. Over the reserve they are taken right
                // after the nearest, before the new regions: each one in lowers the count. V2_THIN_FIRST=0: as before
                static const bool kThinFirst = !(std::getenv("V2_THIN_FIRST") && std::atoi(std::getenv("V2_THIN_FIRST")) == 0);
                auto it0 = in.begin() + 1;
                if (kThinFirst && isTree && farResEff_ > 0 && count > int(farResEff_)) {
                    it0 = std::stable_partition(it0, in.end(), [&](const std::pair<double, int64_t> &q) {
                        const auto ac = L.active.find(q.second);
                        return ac != L.active.end() && treeStepAt(std::sqrt(q.first), ac->second.step) > ac->second.step;
                    });
                }
                // ...BUT ONLY THE NEARER NEW ONES (user 2026-11-22: "can you speed up the speed in which the extra tree detail
                // load in... its worse when moving fast"): every region to 40 km is wanted, so moving, new ones keep coming at
                // the far edge -- a few dozen trees each, under the canopy's tint -- and all of them went before a single
                // region near the eye was filled in finer. The new ones past kNewFirstM now wait in distance order with the
                // refills, so the detail you are flying into comes first
                // ...AND THE NEAR ONES DRAWN TOO COARSE BEFORE ANY NEW ONE (user 2026-11-23, dia100: "the distant trees not
                // loading in and are remaining sparse" -- slopes 2-5 km off at the far trees' every-4th/16th tree, sparse dots on
                // bare ground: a region you come up to keeps its far step until filled again finer, and those waited behind
                // every NEW region within kNewFirst -- after a respawn or a long flight, tens of thousands). Within
                // kRefineNearX x the whole-tree radius, a region whose wanted step is finer than its drawn one goes right
                // after the nearest. V2_REFINE_NEAR_X=0: as before
                static const double kRefineNearX = std::getenv("V2_REFINE_NEAR_X") ? std::atof(std::getenv("V2_REFINE_NEAR_X")) : 2.0;
                if (isTree && kRefineNearX > 0.0) {
                    const double rn2 = (kRefineNearX * double(thinR_)) * (kRefineNearX * double(thinR_));
                    it0 = std::stable_partition(it0, in.end(), [&](const std::pair<double, int64_t> &q) {
                        if (q.first >= rn2) return false;
                        const auto ac = L.active.find(q.second);
                        return ac != L.active.end() && treeStepAt(std::sqrt(q.first), ac->second.step) < ac->second.step;
                    });
                    coarseNear_ = int(it0 - (in.begin() + 1));
                }
                const double kNewFirst2 = std::max(6000.0, 3.0 * double(thinR_)) * std::max(6000.0, 3.0 * double(thinR_));
                const auto mid = std::stable_partition(it0, in.end(), [&](const std::pair<double, int64_t> &q) {
                    return q.first < kNewFirst2 && L.active.find(q.second) == L.active.end();
                });
                newEnd = size_t(mid - in.begin());
                anyRe = mid != in.end();
            }
        }
        // (V2_FAR_FILL_MULT, MEASURING: the far regions' multiple of the regions an update -- each region is a ground
        //  view of its own, and 16x put 72 ms tree updates in a 90 m/s flight, 11-13 afternoon)
        static const int kFarMult = std::getenv("V2_FAR_FILL_MULT") ? std::max(1, std::atoi(std::getenv("V2_FAR_FILL_MULT"))) : 16;
        // (x the slice's growth too, up to 4x -- the frame's time is what bounds it, and the slice says how much there is)
        const int regionCap = (thin ? kFarMult : 1) * (bootRush ? 8 * kFillsPerUpdate
                                                                : int(kFillsPerUpdate * std::clamp(gFrameBudget.budgetMs / 4.0, 1.0, 4.0)));
        int fills = 0;
        // THE FRAME'S SLICE (platform/framebudget.h): past the first region, another is taken only while what this
        // layer's regions have been costing (fillAvgMs_ -- the main thread's whole share of one, pooled fills included)
        // still fits in what the frame has left. The caps above stay the most it ever takes
        const auto tSlice0 = std::chrono::steady_clock::now();
        const double perRegion = std::max(0.05, fillAvgMs_[li]);
        int notReady = 0;   // (regions whose ground is still being read in -- see the warming below)
        // ...AND A FEW THOUSAND RECORDS A FRAME, NOT ONLY A FEW REGIONS (user 2026-10-28: "when flying ... it was very
        // laggy"): a streamed square's regions, released and filled again together, were 7-11k trees a frame, 16-22 ms;
        // flying at 110 m/s the wood's edge wants ~230 a frame. The nearest region always goes in.
        // ...SCALED BY THE FRAME'S SLICE (2026-11-22, the same ask): 4,000 at the 4 ms slice, up to 6x that when the slice
        // has grown with the card's wait (gFrameBudget -- app_frame's) -- the time is there, the trees go in with it
        static const double kRecsX = std::getenv("V2_FILL_RECS_X") ? std::atof(std::getenv("V2_FILL_RECS_X")) : 1.0;   // (a MEASURING knob)
        const int kFillRecs = bootRush ? 4000 : int(4000.0 * kRecsX * std::clamp(gFrameBudget.budgetMs / 4.0, 1.0, 6.0));
        int recs = 0;
        double srcRecs = 0.0;   // (the picks' SOURCE records -- the region's whole list, which a thinned fill walks: the batch cap)
        int recsNet = 0;   // (this update's picks' net change in the layer's trees -- the far room's guard below)
        // ...ON EVERY CORE (the 10-30 optimisation pass: "optimize terrain generation"): the regions are picked and their
        // blocks taken here in the same order as ever; a tree or shrub region with no worked or saved tree in it
        // (fillsAlone) then fills on the pool, its trunks handed back and put in trunkGrid_ in the old order after --
        // the same slots and grid as one at a time. The rest fill here, after. V2_FILL_SERIAL=1: all here, as before.
        static const bool kFillSerial = std::getenv("V2_FILL_SERIAL") != nullptr;
        struct Job { int64_t k; Active a; bool par, done; std::vector<std::pair<int64_t, int>> trunks; float ms = 0.0f; };
        std::vector<Job> jobs;
        const bool pool = !kFillSerial && (li == kTreeL || li == kShrubL);   // (the rest fill as they are picked, as ever)
        // THE FLOWERS' REGIONS GROWN ON EVERY CORE FIRST (2026-11-12, earth.bat's hitches: genFlowers walks a region's
        // 65,536 square metres on this thread, 13 ms median and 36 ms worst an update on Diablo's meadows). The regions the
        // loop below may take -- the same ones, in its order, as far as its region cap reaches -- are grown here into their
        // own vectors, then put in L.regions in that order; the loop then finds them there and grows nothing itself
        if (li == kFlowerL && !kFillSerial) {
            const int cap = bootRush ? 8 * kFillsPerUpdate : kFillsPerUpdate;
            std::vector<int64_t> grow;
            for (const auto &q : in) {
                if (int(grow.size()) >= cap) break;
                if (L.regions.count(q.second)) continue;
                const int rx = int(q.second >> 32), rz = int(int32_t(uint32_t(q.second)));
                const double pad = 32.0;
                if (!ground.viewReady(rx * kRegionM - pad, rz * kRegionM - pad, (rx + 1) * kRegionM + pad, (rz + 1) * kRegionM + pad))
                    continue;
                grow.push_back(q.second);
            }
            if (grow.size() > 1) {
                const auto tg0 = std::chrono::steady_clock::now();
                std::vector<std::vector<Rec>> got(grow.size());
                std::vector<size_t> idx(grow.size());
                for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
                std::for_each(std::execution::par, idx.begin(), idx.end(),
                              [&](size_t i) { genFlowers(ground, grow[i], got[i]); });
                for (size_t i = 0; i < grow.size(); ++i) L.regions[grow[i]] = std::move(got[i]);
                gFillMs[li] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tg0).count();
            }
        }
        // THE TREES' OWN FLOOR OF THE SLICE (user 2026-11-23: "The tree LODs system is very broken.... they should be loading
        // quicker and consistently" -- away from spawn 22,000-53,000 regions stayed bare for minutes; the log's reasons
        // (ground tiles, band, region cap) were all near 0: the frame's 4 ms slice was spent by the ground's slices and the
        // world before the trees asked, so an update filled ONE region -- ~20 a second, CPU-bound, against tens of
        // thousands). While any are bare, the tree layer may take kTreeFloorMs of its own whatever the others spent.
        // V2_TREE_FILL_FLOOR_MS=0: as before
        static const double kTreeFloorMs = std::getenv("V2_TREE_FILL_FLOOR_MS") ? std::atof(std::getenv("V2_TREE_FILL_FLOOR_MS")) : 3.0;
        // ...AND THE NEAR DETAIL FIRST, WITH ROOM OF ITS OWN (user 2026-11-24: "when I fly in a jet outside of the initial spawn,
        // the distant tree detail is not loading in until the distance is very close. it just shows blobs of trees that are
        // sparse"): the regions within 2 x the whole-tree radius drawn COARSER than their distance wants (coarseNear_, the
        // ordering's cat 1 -- the blobs) climbed to 283-872 on a 250 m/s flight: the frame's 4,000 trees (kFillRecs, half of
        // it for the near and new) let one dense refill in a frame. While any wait, the near, the coarse and the new share
        // kNearRecsX times that and the floor's time -- measured: 11-200 waiting instead; the far ones keep the old pace.
        // V2_FILL_NEAR_X=1: as before
        static const double kNearRecsX = std::getenv("V2_FILL_NEAR_X") ? std::atof(std::getenv("V2_FILL_NEAR_X")) : 3.0;
        const bool nearWaits = isTree && nearWant_ > 0 && kNearRecsX > 1.0;
        // (...MORE THE FURTHER BEHIND IT IS -- the user's own flight, same day: 365 then 347 waiting at 3x, the cap again the
        //  brake: kNearRecsX up to 8x and the floor up to 8 ms as the count climbs past 50 -- 3x / 3 ms under it)
        const double nearX = nearWaits ? std::clamp(double(nearWant_) / 50.0, kNearRecsX, std::max(kNearRecsX, 8.0)) : 1.0;
        const double floorMs = nearWaits ? std::clamp(double(nearWant_) / 40.0, kTreeFloorMs, 8.0) : kTreeFloorMs;
        const double sliceLeft = (isTree && (bareRegions_ > 0 || nearWaits)) ? std::max(gFrameBudget.left(), floorMs) : gFrameBudget.left();
        for (size_t qi = 0; qi < in.size(); ++qi) {
            const auto &q = in[qi];
            if (fills >= regionCap) break;   // (bootRush: nobody sees these frames)
            if (!bootRush && fills > 0 && double(fills + 1) * perRegion > sliceLeft) {
                if (isTree) ++waitSlice_;   // (said with the other reasons -- see "still bare")
                break;
            }
            if (!bootRush && fills > 0) {
                if (thin && qi < newEnd) {   // (the new regions' share is spent: on to the ones to fill again)
                    // (...AND WITH NO COUNT AT ALL while the near wait -- the user's flight again: 689-812 waiting at the
                    //  scaled cap, each region 0.23 ms of this thread (the fill is the pool's) -- only the slice and its
                    //  floor bound them then. V2_FILL_NEAR_UNCAPPED=0: the scaled cap)
                    // (...OFF AGAIN, same day: a 718 ms frame flying -- "pre: trees update 670.4": with no count, one frame took a
                    //  batch of regions whose fills ran long (the average said 0.2 ms each). The scaled cap -- up to 8x -- holds.
                    //  V2_FILL_NEAR_UNCAPPED=1: no count)
                    static const bool kNearUncapped = std::getenv("V2_FILL_NEAR_UNCAPPED") && std::atoi(std::getenv("V2_FILL_NEAR_UNCAPPED")) == 1;
                    if (!(nearWaits && kNearUncapped) && recs >= int(double(anyRe ? kFillRecs / 2 : kFillRecs) * nearX)) {
                        qi = newEnd - 1;
                        continue;
                    }
                } else if (recs >= kFillRecs) {
                    break;
                }
            }
            {   // A STREAMED MAP'S GROUND NOT HERE YET: asked for, and this region waits (DemTiles::ready) -- never fetched
                // on this thread (the colorado flight's 170-840 ms frames). ...A MAP ON DISK TOO since 11-13: its tiles read
                // in by DemTiles' warming workers, never by this thread (a region's disk reads were 68-75 ms frames). AT THE
                // LEVEL THE FILL READS: a far thinned region's coarser one (fill's viewD), not level 0's sixteen times the data
                const int rx = int(q.second >> 32), rz = int(int32_t(uint32_t(q.second)));
                const double pad = 32.0;
                int vd = 0;
                if (thin) {
                    const auto ac = L.active.find(q.second);
                    const int st = treeStepAt(std::sqrt(q.first), ac != L.active.end() ? ac->second.step : 0);
                    // (BY ITS THINNING FACTOR, as fill picks its view -- user 2026-12-01's hitch watch: 1-region fills of 51-987
                    //  trees taking 60-180 ms. This compared the step's CODE (kThinCode0 + level, ~1003) with 2 << vd, so every
                    //  thinned region was asked ready at level 3 while fill read level 0 -- the 1 m ground over 300 m, never
                    //  warmed, read off the packed map on the fill's own thread)
                    while (double(2 << vd) <= thinFactor(st) && vd < 3) ++vd;
                }
                if (!ground.viewReadyAt(vd, rx * kRegionM - pad, rz * kRegionM - pad, (rx + 1) * kRegionM + pad, (rz + 1) * kRegionM + pad)) {
                    // (...and not the whole list asked, every frame: a load's thousands of regions not in yet were each
                    //  asked of the cache a frame -- ~2 ms; 48 waiting is enough to keep the warming workers busy)
                    if (isTree) ++waitGround_;   // (said every 10 s -- see the end of update)
                    if (++notReady >= 48) break;
                    continue;
                }
            }
            Active a;
            const auto tf0 = std::chrono::steady_clock::now();
            if (li == kFlowerL && !L.regions.count(q.second)) genFlowers(ground, q.second);
            if (li == kMushL && !L.regions.count(q.second)) genMushrooms(ground, q.second);
            a.n = int(L.regions[q.second].size());
            if (thin) {
                const auto ac = L.active.find(q.second);
                a.step = treeStepAt(std::sqrt(q.first), ac != L.active.end() ? ac->second.step : 0);
                a.n = thinKeep(a.n, a.step);
                // ...NEVER PAST WHAT THE FAR STRUCTURE HOLDS (user 2026-11-15: bare 256 m squares in the forest from a jet):
                // a build past its buffers keeps the first that many trees and leaves the rest out -- whole regions, as each
                // is one block. A region that would ADD trees over the room (new, or filled again finer) waits instead, the
                // nearest always going in; coarser fills (fewer) and the regions left behind bring the count back down.
                // kFarRoom of the reserve: under the far buffers' (x1.1 x1.125), with the near trees and ghosts in the count
                static const double kFarRoom = std::getenv("V2_FAR_ROOM") ? std::atof(std::getenv("V2_FAR_ROOM")) : 1.12;
                // ...BUT NEVER LEFT BARE FOR IT (user 2026-11-22, two shots from a jet at 550 mph -- bare 256 m squares in
                // the forest, right under the plane too: "its also missing patches that dissapear and reappear" / "the tree
                // LODs are very buggy"; the log: "3081360 region fill(s) held for the far structure's room"). The guard
                // held every region that would add trees while the count was over the room -- at a jet's speed the count
                // stays over it (the regions behind have not thinned yet), so every NEW region waited with no trees at all.
                // Now: a region already drawn and wanting more keeps what it has, as before; a NEW one goes in COARSER --
                // a halving at a time until it fits the room, or to the coarsest (a region's trees / 256: next to nothing)
                // -- sparse where it would have been bare, and filled again at its own step as the room comes back. And
                // the regions round the eye (inside the whole-tree radius) go in whole up to kFarNearRoom: the far
                // buffers' own size (x1.1 x1.125 of the reserve) is still over that
                static const double kFarNearRoom = 1.19;
                if (isTree && farResEff_ > 0 && fills > 0 && kFarRoom > 0.0) {
                    const bool isNew = ac == L.active.end();
                    int grow = a.n - (isNew ? 0 : ac->second.n);
                    const double room = kFarRoom * double(farResEff_), nearRoom = kFarNearRoom * double(farResEff_);
                    if (grow > 0 && double(count + recsNet + grow) > room) {
                        if (!isNew) {
                            ++heldFar_;
                            continue;
                        }
                        const bool nearEye = std::sqrt(q.first) <= double(thinR_) + double(kRegionM);
                        if (!(nearEye && double(count + recsNet + grow) <= nearRoom)) {
                            const int nAll = int(L.regions[q.second].size());
                            const int maxL = kThinMaxB * kThinLevels;
                            int lv = thinLevel(a.step);
                            while (lv < maxL && double(count + recsNet + a.n) > room) {
                                lv = std::min(maxL, lv + kThinLevels);   // (a halving)
                                a.step = kThinCode0 + lv;
                                a.n = thinKeep(nAll, a.step);
                            }
                            grow = a.n;
                            ++coarseFar_;
                        }
                    }
                    recsNet += grow;
                }
            }
            // THE BATCH BY ITS MEASURED COST A TREE (user 2026-12-01, flying earth.bat: "you cant patch that?" -- hitches of
            // 100-260 ms, "pre: trees update" all of it, at 45-470 m/s): the picks above are bounded by an AVERAGE region's
            // time and by records x up to 8 while near detail waits -- dense regions (the North Cascades' lidar forest) make
            // one pooled batch run far past both. Now each layer keeps what its pooled batches cost a record (gRecMs, below),
            // and past the first region no more go in once the batch would cost over kBatchMs (or the frame's slice, if more).
            // Near detail comes in over a few more frames instead of in one long one. V2_FILL_BATCH_MS=0: as before
            static const double kBatchMs = std::getenv("V2_FILL_BATCH_MS") ? std::atof(std::getenv("V2_FILL_BATCH_MS")) : 12.0;
            if (!bootRush && fills > 0 && kBatchMs > 0.0 && gRecMs[li] > 0.0 &&
                std::max((srcRecs + double(L.regions[q.second].size())) * gRecMs[li], double(fills + 1) * gRegMs[li]) >
                    std::max(kBatchMs, sliceLeft)) {
                if (isTree) ++waitSlice_;
                break;
            }
            srcRecs += double(L.regions[q.second].size());
            a.start = allocBlock(L, a.n);
            if (a.start < 0) {   // the band is full: this region waits
                if (isTree) ++waitBand_;
                // (SAID, for the short-range layers too -- 2026-11-22, the bushes that "spawned in really late": a region
                //  with no room in its layer's pool stands bare until another is let go, and nothing said so)
                if (!isTree) {
                    static std::chrono::steady_clock::time_point told[kLayers];
                    if (std::chrono::steady_clock::now() - told[li] > std::chrono::seconds(5)) {
                        told[li] = std::chrono::steady_clock::now();
                        int freeN = 0, biggest = 0;
                        for (const auto &f : L.free) freeN += f.second, biggest = std::max(biggest, f.second);
                        std::printf("plants: layer %d has NO ROOM for a region of %d (%.0f m off) -- %d of %d slots free, the largest "
                                    "run %d, %zu regions in%c", li, a.n, std::sqrt(q.first), freeN, L.slots, biggest, L.active.size(), 10);
                    }
                }
                continue;
            }
            // (A REGION ALREADY IN, FILLED AGAIN -- finer, or coarser: it shows its old trees till the far structure's next
            //  build, so its trees are not urgent there -- World::markFarRefill)
            // (...but a NEAR one -- within 2 x the whole-tree radius -- is the detail being looked at: drawn at the quick
            //  cadence, user 2026-11-24 "the distant tree detail is not loading in until the distance is very close")
            if (isTree && L.active.count(q.second) && q.first > 4.0 * double(thinR_) * double(thinR_)) world.markFarRefill(a.start, a.n);
            if (!pool) fill(ground, li, q.second, a);
            gFillMs[li] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tf0).count();
            if (static const bool kSlowFill = std::getenv("V2_SLOW_FILL") != nullptr; kSlowFill) {
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tf0).count();
                if (ms > 10.0)
                    std::printf("slow fill (select): layer %d region %d,%d -- %d recs, step %d, %.1f ms, pooled %d\n", li, int(q.second >> 32),
                                int(int32_t(uint32_t(q.second))), a.n, a.step, ms, int(pool));
            }
            jobs.push_back({q.second, a, pool && a.n > 0 && fillsAlone(li, q.second), !pool, {}});
            ++fills;
            recs += a.n;
        }
        if (!jobs.empty()) {
            const auto tf0 = std::chrono::steady_clock::now();
            int nPar = 0;
            for (const Job &j : jobs) nPar += j.par ? 1 : 0;
            if (nPar > 0) {
                // (the slots' side tables sized here, not inside a fill)
                if (slotTree_.size() < slots_.size()) slotTree_.resize(slots_.size());
                if (slotPeakSnow_.size() < slots_.size()) slotPeakSnow_.resize(slots_.size(), 0);
                if (slotDesert_.size() < slots_.size()) slotDesert_.resize(slots_.size(), 0);
                if (nPar == 1) {
                    for (Job &j : jobs)
                        if (j.par) fill(ground, li, j.k, j.a, &j.trunks);
                } else {
                    std::for_each(std::execution::par, jobs.begin(), jobs.end(), [&](Job &j) {
                        if (!j.par) return;
                        const auto tj = std::chrono::steady_clock::now();
                        fill(ground, li, j.k, j.a, &j.trunks);
                        j.ms = float(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tj).count());
                    });
                }
                {   // (what a record cost this batch, wall time on this thread -- the batch cap above reads it)
                    // (...A SOURCE RECORD, not a kept one -- 2026-12-01's log: 34 far regions at step 1010 kept 4,016 trees and took
                    //  167 ms, a thinned fill walking each region's whole list: kept records made that batch look free)
                    double recsP = 0.0;
                    for (const Job &j : jobs)
                        if (j.par) recsP += double(L.regions.count(j.k) ? L.regions[j.k].size() : size_t(j.a.n));
                    if (recsP >= 256.0) {
                        const double per = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tf0).count() / recsP;
                        gRecMs[li] = gRecMs[li] > 0.0 ? 0.8 * gRecMs[li] + 0.2 * per : per;
                        int nPj = 0;
                        for (const Job &j : jobs) nPj += j.par ? 1 : 0;
                        const double perReg = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tf0).count() / double(std::max(1, nPj));
                        gRegMs[li] = gRegMs[li] > 0.0 ? 0.8 * gRegMs[li] + 0.2 * perReg : perReg;
                    }
                }
                if (static const bool kSlowFill = std::getenv("V2_SLOW_FILL") != nullptr; kSlowFill) {
                    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tf0).count();
                    int recsN = 0, maxStep = 0;
                    for (const Job &j : jobs) recsN += j.par ? j.a.n : 0, maxStep = std::max(maxStep, j.a.step);
                    if (ms > 10.0) {
                        std::printf("slow fill (pool): layer %d -- %d regions, %d recs, max step %d, %.1f ms%c", li, nPar, recsN, maxStep, ms, 10);
                        // (THE SLOWEST REGION OF IT, 2026-12-01: 14 regions, 7,205 trees, 165 ms -- one region is the hitch; which,
                        //  and what it holds)
                        const Job *w = nullptr;
                        for (const Job &j : jobs)
                            if (j.par && (!w || j.ms > w->ms)) w = &j;
                        if (w)
                            std::printf("slow fill (slowest): layer %d region %d,%d -- %.1f ms, %zu in its list, %d kept, step %d, refill %d%c", li,
                                        int(w->k >> 32), int(int32_t(uint32_t(w->k))), double(w->ms),
                                        L.regions.count(w->k) ? L.regions[w->k].size() : size_t(0), w->a.n, w->a.step,
                                        int(L.active.count(w->k)), 10);
                    }
                }
            }
            // (V2_FILL_CHECK=1: each pooled region filled again here, one at a time, and every slot and trunk compared)
            static const bool kFillCheck = std::getenv("V2_FILL_CHECK") != nullptr;
            if (kFillCheck && nPar > 0) {
                static long checked = 0, differ = 0;
                for (Job &j : jobs) {
                    if (!j.par) continue;
                    const size_t s0 = size_t(j.a.start), s1 = s0 + size_t(j.a.n);
                    const std::vector<World::TreeSlot> sl(slots_.begin() + ptrdiff_t(s0), slots_.begin() + ptrdiff_t(s1));
                    const std::vector<Trunk> tr(trunks_.begin() + ptrdiff_t(s0), trunks_.begin() + ptrdiff_t(s1));
                    const std::vector<TreeId> id(slotTree_.begin() + ptrdiff_t(s0), slotTree_.begin() + ptrdiff_t(s1));
                    const std::vector<uint8_t> pk(slotPeakSnow_.begin() + ptrdiff_t(s0), slotPeakSnow_.begin() + ptrdiff_t(s1));
                    const std::vector<uint8_t> de(slotDesert_.begin() + ptrdiff_t(s0), slotDesert_.begin() + ptrdiff_t(s1));
                    std::vector<std::pair<int64_t, int>> again;
                    fill(ground, li, j.k, j.a, &again);
                    bool same = again == j.trunks;
                    for (size_t s = s0; same && s < s1; ++s) {
                        const World::TreeSlot &p = sl[s - s0], &q = slots_[s];
                        const Trunk &u = tr[s - s0], &w = trunks_[s];
                        same = p.model == q.model && p.turn == q.turn && p.x == q.x && p.y == q.y && p.z == q.z &&
                               u.x == w.x && u.z == w.z && u.y == w.y && u.top == w.top && u.r == w.r &&
                               id[s - s0].k == slotTree_[s].k && id[s - s0].i == slotTree_[s].i &&
                               pk[s - s0] == slotPeakSnow_[s] && de[s - s0] == slotDesert_[s];
                    }
                    ++checked, differ += same ? 0 : 1;
                }
                if (checked % 50 < long(nPar) || differ)
                    std::printf("[fillcheck] %ld pooled region fills checked, %ld differ\n", checked, differ), std::fflush(stdout);
            }
            // (V2_SLOW_FILL: the hand-over by its parts -- the old blocks out, the trunks in, the regions filled here)
            static const bool kCommitProf = std::getenv("V2_SLOW_FILL") != nullptr;
            const double tPool = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tf0).count();
            double cOut = 0.0, cTrunks = 0.0, cSerial = 0.0;
            int nOut = 0, nSerial = 0, nSerialRecs = 0;
            auto cNow = [] { return std::chrono::steady_clock::now(); };
            auto cMs = [](std::chrono::steady_clock::time_point a) {
                return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
            };
            for (Job &j : jobs) {
                // (a thinned region filled again at its new step: its old block and trunks out first)
                const auto c0 = cNow();
                if (gTsRefreshKeys[li].erase(j.k) && li == kRockL) rockNearDirty_ = true;   // (placed again -- restreamAll)
                if (const auto ac = L.active.find(j.k); ac != L.active.end()) {
                    if (isTree && (ac->second.step <= 1 || farTrunksInGrid())) {   // (a thinned one has none in it -- see fill)
                        const int rx = int(j.k >> 32), rz = int(int32_t(uint32_t(j.k)));
                        const int per = int(kRegionM / kTrunkCellM);
                        for (int gz = rz * per; gz < (rz + 1) * per; ++gz)
                            for (int gx = rx * per; gx < (rx + 1) * per; ++gx) trunkGrid_.erase(cellKey(gx, gz));
                    }
                    freeBlock(L, ac->second.start, ac->second.n);
                    dirty.push_back({ac->second.start, ac->second.start + ac->second.n});
                    count -= ac->second.n;
                    L.active.erase(ac);
                    ++nOut;
                }
                if (kCommitProf) cOut += cMs(c0);
                if (wide) wideSet(j.k, std::max(0, j.a.step));
                const auto c1 = cNow();
                if (j.par) {
                    for (const auto &t : j.trunks) trunkGrid_[t.first].push_back(t.second);
                    if (kCommitProf) cTrunks += cMs(c1);
                } else if (!j.done) {
                    fill(ground, li, j.k, j.a);
                    if (kCommitProf) cSerial += cMs(c1), ++nSerial, nSerialRecs += j.a.n;
                }
                gFillN[li] += j.a.n;
                L.active[j.k] = j.a;
                dirty.push_back({j.a.start, j.a.start + j.a.n});
                count += j.a.n;
                changed = true;
            }
            gFillMs[li] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tf0).count();
            if (kCommitProf && cMs(tf0) > 12.0)
                std::printf("slow fill (hand-over): layer %d -- %zu regions (%d on the pool), pool %.1f ms | old blocks out %.1f (%d) | "
                            "trunks in %.1f | filled here %.1f (%d regions, %d recs) | all %.1f ms\n", li, jobs.size(), nPar, tPool,
                            cOut, nOut, cTrunks, cSerial, nSerial, nSerialRecs, cMs(tf0));
        }
        if (wide) wideIx_.activeN = L.active.size();   // (this pass's own outs and ins are in the index already)
        pendingNow += int(in.size()) - fills;
        if (isTree) {   // (the bare ones: wanted, no trees drawn yet -- said every 10 s, below)
            int bare = 0;
            if (bareKnown >= 0) bare = std::max(0, bareKnown - fills);   // (the order counted them -- less this update's fills)
            else
                for (const auto &q : in) bare += L.active.find(q.second) == L.active.end() ? 1 : 0;
            bareRegions_ = bare;
            if (bare > 0 && fills >= regionCap) ++waitCap_;
        }
        {   // (what this layer's fills took, booked -- and per region, for the next frame's guess)
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tSlice0).count();
            gFrameBudget.charge(li == kTreeL || li == kShrubL ? kJobTreeFill : kJobPlantFill, ms, /*counts=*/!bootRush);
            if (fills > 0) fillAvgMs_[li] = 0.8 * fillAvgMs_[li] + 0.2 * (ms / double(fills));
        }
    }
    activeRegions = int(lay_[kTreeL].active.size());
    // WHY THE BARE ONES WAIT (user 2026-11-19: bare squares in dia50's forest that "do eventually load"), every 10 s while
    // there are any: its ground's tiles not in memory yet (and the warming's line), no block in the band, the update's
    // region cap reached -- the far room's guard says its own line below
    if (bareRegions_ > 0 && std::chrono::steady_clock::now() - waitTold_ > std::chrono::seconds(10)) {
        waitTold_ = std::chrono::steady_clock::now();
        std::printf("trees: %d region(s) still bare, %d near ones drawn too coarse -- waited on: ground tiles %llu, no block in "
                    "the band %llu, region cap %llu updates, the frame's slice %llu updates (%.2f ms a region) | tiles %zu MB "
                    "cached, %zu read, %zu queued to warm\n",
                    bareRegions_, coarseNear_, (unsigned long long)waitGround_, (unsigned long long)waitBand_,
                    (unsigned long long)waitCap_, (unsigned long long)waitSlice_, fillAvgMs_[kTreeL],
                    ground.demTiles().cachedBytes >> 20, ground.demTiles().loads, ground.tilesWarmQueued());
        std::fflush(stdout);
        waitGround_ = waitBand_ = waitCap_ = waitSlice_ = 0;
    }
    if (coarseFar_ > 0 && regionTick_ - coarseFarTold_ > 600u) {   // (said every ~10 s, as the held ones are)
        coarseFarTold_ = regionTick_;
        std::printf("trees: %llu new region(s) filled coarser for the far structure's room (never bare) -- %d trees, reserve %u%c",
                    (unsigned long long)coarseFar_, activeTrees, farReserve_, 10);
        coarseFar_ = 0;
    }
    if (heldFar_ > 0 && regionTick_ - heldFarTold_ > 600u) {   // (the far room's guard, said every ~10 s it is holding)
        heldFarTold_ = regionTick_;
        std::printf("trees: %llu region fill(s) held for the far structure's room -- %d trees, reserve %u\n",
                    (unsigned long long)heldFar_, activeTrees, farReserve_);
        std::fflush(stdout);
        heldFar_ = 0;
    }
    pendingRegions = pendingNow;
    slotsUsed = kSlots;
    for (const auto &fr : lay_[kTreeL].free) slotsUsed -= fr.second;
    // -- THE REGIONS' SLOTS GO UP EVERY kRegionEvery-th FRAME (2026-10-11, the perf pass) ---------
    // Each change of the band is a top-level rebuild (~2.2 ms of GPU), and flying at 300 m/s the
    // fills (6 a frame, nearest first) rebuilt it on over half the frames. The fills still run every
    // frame -- their CPU stays spread -- but what they wrote is handed over at most every
    // kRegionEvery frames: a region 1.5 km off shows (or goes) up to three frames later. A re-base
    // (every slot moved) is never held. V2_REGION_EVERY=1: every frame, as before.
    static const int kRegionEvery = std::getenv("V2_REGION_EVERY") ? std::max(1, std::atoi(std::getenv("V2_REGION_EVERY"))) : 1;   // 1: measured no gain at 4 (7-10% fewer rebuilds, p99 flat)
    ++regionTick_;
    if (changed) {
        pendDirty_.insert(pendDirty_.end(), dirty.begin(), dirty.end());
        pendAll_ = pendAll_ || all;
        ++changes;
        ++bandGen_;   // (a region came, went or was refilled -- snowOverlayUpdate walks again)
    }
    bool published = false;
    const auto tp0 = std::chrono::steady_clock::now();
    FrameBudget::Scope publishJob(gFrameBudget, kJobTreePublish, /*counts=*/false);   // (booked -- framebudget.h)
    if ((!pendDirty_.empty() || pendAll_) && (pendAll_ || regionTick_ - lastPublish_ >= uint32_t(kRegionEvery))) {
        world.setTreeBand(slots_, pendDirty_, pendAll_);
        pendDirty_.clear();
        pendAll_ = false;
        lastPublish_ = regionTick_;
        published = true;
    }
    if (lay_[kRockL].on) {
        const RockNear *rn = rockNear_.load(std::memory_order_relaxed);
        const bool away = !rn || (rn->cx - ex) * (rn->cx - ex) + (rn->cz - ez) * (rn->cz - ez) > 16.0 * 16.0;
        const auto tr0 = std::chrono::steady_clock::now();
        if (away || rockNearDirty_ || published || all) rebuildRockNear(ground, ex, ez);
        gRockNearMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tr0).count();
    }
    gPublishMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tp0).count() - gRockNearMs;
    {   // V2 HITCH TRACE (2026-10-12, user: "what were the 45 ms hitches?"): an update over 15 ms says where it went
        const double total = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (total > 15.0)
            std::printf("trees: update %.1f ms -- fills shrub %.1f (%d) tree %.1f (%d) flower %.1f (%d) rock %.1f (%d) mush %.1f (%d) | "
                        "publish %.1f | rock walk grid %.1f\n", total, gFillMs[kShrubL], gFillN[kShrubL], gFillMs[kTreeL],
                        gFillN[kTreeL], gFillMs[kFlowerL], gFillN[kFlowerL], gFillMs[kRockL], gFillN[kRockL], gFillMs[kMushL],
                        gFillN[kMushL], gPublishMs, gRockNearMs);
        // V2_FILL_PROF=1 (a MEASURING knob, the 10-30 optimisation pass): every 300 updates, each layer's fills -- ms,
        // records, and the part of it that was making the regions' ground views
        static const bool kFillProf = std::getenv("V2_FILL_PROF") != nullptr;
        if (kFillProf) {
            static double accF[5] = {}, accV[5] = {};
            static long accN[5] = {};
            static int frames = 0;
            for (int q = 0; q < 5; ++q) accF[q] += gFillMs[q], accV[q] += gFillViewMs[q], accN[q] += gFillN[q];
            if (++frames == 300) {
                static const char *kName[5] = {"shrub", "tree", "flower", "rock", "mush"};   // (kShrubL 0, kTreeL 1, ...)
                std::printf("fillprof (300 updates):");
                for (int q = 0; q < 5; ++q)
                    if (accN[q] > 0)
                        std::printf("  %s %.1f ms / %ld recs (view %.1f ms, %.2f us a rec)", kName[q], accF[q], accN[q], accV[q],
                                    1000.0 * accF[q] / double(accN[q]));
                std::printf("\n"), std::fflush(stdout);
                for (int q = 0; q < 5; ++q) accF[q] = accV[q] = 0.0, accN[q] = 0;
                frames = 0;
            }
        }
        for (int q = 0; q < 5; ++q) gFillMs[q] = 0.0, gFillN[q] = 0, gFillViewMs[q] = 0.0;
        gRockNearMs = gPublishMs = 0.0;
    }
    updateWorstMs = std::max(updateWorstMs, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    return published;
}


// -- A STREAMED MAP'S TREES AND SHRUBS BY 5 km SQUARE (world/mapstream.h, tools/mapserve.py's sections) --------------
TreeStream::~TreeStream() {
    secQuit_ = true;
    if (secWorker_.valid()) secWorker_.wait();
    if (snowDressJob_.valid()) snowDressJob_.wait();   // (the snow's workers write into snowDressed_ -- wait them out first)
}

// a block's records -> Recs, as load()/loadShrubs() make them (salt: the square's, so each crown's species draw is its own)
void TreeStream::toRecs(int which, const std::vector<float> &rec, double offX, double offZ, uint32_t salt, std::vector<Rec> *out) const {
    const int n = int(rec.size() / 4);
    out->resize(size_t(n));
    for (int i = 0; i < n; ++i) {
        Rec &r = (*out)[size_t(i)];
        const uint32_t h = uint32_t(i) + salt;
        r.x = float(double(rec[size_t(i) * 4 + 0]) + offX);
        r.z = float(double(rec[size_t(i) * 4 + 1]) + offZ);
        r.h = rec[size_t(i) * 4 + 2];
        r.r = rec[size_t(i) * 4 + 3];
        if (which == 1) {
            r.group = groupAt(r.x, r.z, h * 2654435761u);
            if (r.group == kDesertTree)
                r.sp = oasisAt(r.x, r.z) ? oasisTreeSpecies(r.h, r.r, h * 2246822519u + 0x9E3779B9u)
                                         : desertTreeSpecies(r.h, r.r, h * 2246822519u + 0x9E3779B9u);
            if (r.group == kConifer) r.sp = speciesAt(r.x, r.z, h * 2246822519u + 0x9E3779B9u, r.h);
        } else {
            r.group = shrubAt(r.x, r.z, h * 2654435761u);
            if (r.group == kDesertShrubGroup)
                r.sp = oasisAt(r.x, r.z) ? oasisShrubSpecies(r.h, h * 2246822519u + 0x9E3779B9u)
                                         : desertShrubSpecies(h * 2246822519u + 0x9E3779B9u);
        }
    }
}

// V2_LIVE_FINE_M: within it a live map's tree squares are the fine ones (beyond, their coarse copies first)
double TreeStream::liveFineM() {
    static const double r = [] {
        const char *e = std::getenv("V2_LIVE_FINE_M");
        return e && *e ? std::max(0.0, std::atof(e)) : 1500.0;
    }();
    return r;
}

// V2_LIVE_REACH_M (earth.bat's live map): how far round the eye the squares are fetched; 0 = a published map, all of them
double TreeStream::liveReachM() {
    static const double r = [] {
        const char *e = std::getenv("V2_LIVE_REACH_M");
        return e && *e ? std::max(0.0, std::atof(e)) : 0.0;
    }();
    return r;
}

bool TreeStream::readSectioned(int which, const std::string &path, double offX, double offZ, std::vector<float> *rec, std::string *err) {
    std::ifstream idx(path + ".idx");
    std::string magic, word;
    SecLayer &S = sec_[which];
    if (!idx || !std::getline(idx, magic) || magic != "VBSECT1") {
        if (err) *err = "no " + path + " and no squares of it (.idx)";
        return false;
    }
    idx >> word >> S.sectM >> word >> S.densest;
    S.dir = path + ".sec", S.offX = offX, S.offZ = offZ, S.on = true;
    S.lodDir = (liveReachM() > 0.0 && which == 1) ? path + ".lod" : std::string();
    // THE SQUARES NEAR THE STREAM CENTRE NOW (their records as one file's), the rest to the worker
    double nearM = which == 1 ? 4500.0 : 1500.0;   // (the trees' draw distance and a square; the shrubs' 484 m and more)
    // A LIVE MAP (tools/livemap.py, earth.bat -- user 2026-11-11: "make the live converter"): every square is made from
    // the public lidar when asked, so none is waited for at the start -- the ground comes first, the woods as they are made
    if (liveReachM() > 0.0) nearM = 0.0;
    std::vector<std::array<int, 2>> now;
    int i = 0, j = 0, cnt = 0;
    while (idx >> i >> j >> cnt) {
        const double x0 = double(i) * S.sectM + offX, z0 = double(j) * S.sectM + offZ;
        const double dx = std::max({x0 - secX_.load(), 0.0, secX_.load() - (x0 + S.sectM)});
        const double dz = std::max({z0 - secZ_.load(), 0.0, secZ_.load() - (z0 + S.sectM)});
        (dx * dx + dz * dz <= nearM * nearM ? now : S.rest).push_back({i, j});
    }
    std::vector<std::future<std::vector<float>>> got;
    for (const auto &q : now)
        got.push_back(std::async(std::launch::async, [&S, q]() {
            const std::string lp = S.dir + "/" + std::to_string(q[0]) + "_" + std::to_string(q[1]) + ".vbtrees";
            std::vector<float> part;
            std::string e;
            if (!mapstream::onDemand(lp, &e) || !readRecs(lp, &part, &e)) std::printf("  trees    WARNING: square %s -- %s\n", lp.c_str(), e.c_str());
            return part;
        }));
    for (auto &f : got) {
        const std::vector<float> part = f.get();
        rec->insert(rec->end(), part.begin(), part.end());
    }
    std::printf("  %s   streamed by 5 km square: %zu round you now, %zu to come as you go (densest region %d)\n",
                which == 1 ? "trees " : "shrubs", now.size(), S.rest.size(), S.densest);
    return true;
}

// THE REST, NEAREST THE EYE FIRST, on a worker: a square fetched, read and made Recs, handed to update
void TreeStream::startSections() {
    if (secWorker_.valid() || (sec_[0].rest.empty() && sec_[1].rest.empty())) return;
    secWorker_ = std::async(std::launch::async, [this]() {
        const bool live = liveReachM() > 0.0;
        auto squareBox = [](const SecLayer &S, const std::array<int, 2> &q, SecGot *g) {
            g->x0 = double(q[0]) * S.sectM + S.offX, g->z0 = double(q[1]) * S.sectM + S.offZ;
            g->x1 = g->x0 + S.sectM, g->z1 = g->z0 + S.sectM;
        };
        auto fetch = [&](int w, const std::array<int, 2> &q, bool coarse, bool replace) -> bool {
            SecLayer &S = sec_[w];
            const std::string lp = (coarse ? S.lodDir : S.dir) + "/" + std::to_string(q[0]) + "_" + std::to_string(q[1]) + ".vbtrees";
            std::vector<float> part;
            std::string e;
            if (!mapstream::onDemand(lp, &e) || !readRecs(lp, &part, &e)) {
                std::printf("  trees    WARNING: square %s -- %s\n", lp.c_str(), e.c_str());
                return false;
            }
            SecGot g;
            g.layer = w, g.replace = replace;
            squareBox(S, q, &g);
            toRecs(w, part, S.offX, S.offZ, uint32_t(q[0] * 7919 + q[1] * 104729) * 1000003u, &g.recs);
            std::lock_guard<std::mutex> l(secMu_);
            secPending_.push_back(std::move(g));
            return true;
        };
        for (;;) {
            if (secQuit_) return;
            const double ex = secX_.load(), ez = secZ_.load();
            auto dist = [&](const SecLayer &S, const std::array<int, 2> &q) {
                const double cx = (q[0] + 0.5) * S.sectM + S.offX, cz = (q[1] + 0.5) * S.sectM + S.offZ;
                return std::hypot(cx - ex, cz - ez);
            };
            // 1. A COARSE SQUARE THE EYE HAS COME NEAR: its fine trees, replacing
            if (live) {
                SecLayer &T = sec_[1];
                size_t bi = 0;
                double bd = 1e300;
                for (size_t k = 0; k < T.fineLater.size(); ++k)
                    if (const double d = dist(T, T.fineLater[k]); d < bd) bd = d, bi = k;
                if (bd <= liveFineM()) {
                    const std::array<int, 2> q = T.fineLater[bi];
                    T.fineLater.erase(T.fineLater.begin() + std::ptrdiff_t(bi));
                    if (!fetch(1, q, false, true)) T.fineLater.push_back(q);
                    continue;
                }
            }
            // 2. THE NEAREST SQUARE STILL TO COME that may be fetched now (trees first: a shrub square counts 3x as
            //    far; on a live map trees within the reach, shrubs within the fine distance -- they are drawn to 446 m)
            int bw = -1;
            size_t bi = 0;
            double bd = 1e300, bdist = 0.0;
            for (int w = 0; w < 2; ++w)
                for (size_t k = 0; k < sec_[w].rest.size(); ++k) {
                    const double d = dist(sec_[w], sec_[w].rest[k]);
                    if (live && d > (w == 1 ? liveReachM() : std::min(liveReachM(), liveFineM()))) continue;
                    const double pr = d * (w == 0 ? 3.0 : 1.0);
                    if (pr < bd) bd = pr, bw = w, bi = k, bdist = d;
                }
            if (bw < 0) {
                if (!live || (sec_[0].rest.empty() && sec_[1].rest.empty() && sec_[1].fineLater.empty())) return;
                std::this_thread::sleep_for(std::chrono::milliseconds(500));   // (nothing within reach: the eye moves on)
                continue;
            }
            SecLayer &S = sec_[bw];
            const std::array<int, 2> q = S.rest[bi];
            S.rest.erase(S.rest.begin() + std::ptrdiff_t(bi));
            const bool coarse = live && bw == 1 && !S.lodDir.empty() && bdist > liveFineM();
            if (fetch(bw, q, coarse, false) && coarse) S.fineLater.push_back(q);
        }
    });
}

void TreeStream::canopyIn(double x0, double z0, double x1, double z1, std::vector<CanopyCrown> *out) const {
    std::shared_lock<std::shared_mutex> rl(regionsMu_);   // (update's merge of a streamed square writes them)
    out->clear();
    const Layer &T = lay_[kTreeL];
    if (!T.on) return;
    const int rx0 = int(std::floor(x0 / kRegionM)), rx1 = int(std::floor(x1 / kRegionM));
    const int rz0 = int(std::floor(z0 / kRegionM)), rz1 = int(std::floor(z1 / kRegionM));
    for (int rz = rz0; rz <= rz1; ++rz)
        for (int rx = rx0; rx <= rx1; ++rx) {
            const auto it = T.regions.find(key(rx, rz));
            if (it == T.regions.end()) continue;
            for (const Rec &r : it->second) {
                if (r.x < x0 || r.x >= x1 || r.z < z0 || r.z >= z1) continue;
                CanopyCrown c;
                c.x = r.x, c.z = r.z, c.h = r.h, c.r = r.r;
                c.aspen = r.group == kAspen;
                out->push_back(c);
            }
        }
}

bool TreeStream::loadRocks(const std::string &path, std::string *err) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) {
        if (err) *err = "cannot open " + path;
        return false;
    }
    char mg[8] = {};
    int32_t n = 0;
    struct B { float x, z, len, wid, yaw, hMax, hMean, area; };
    std::vector<B> bs;
    bool good = std::fread(mg, 8, 1, f) == 1 && std::memcmp(mg, "VBBOULD1", 8) == 0 && std::fread(&n, 4, 1, f) == 1 && n >= 0;
    if (good) {
        bs.resize(size_t(n));
        good = std::fread(bs.data(), sizeof(B), bs.size(), f) == bs.size();
    }
    std::fclose(f);
    if (!good) {
        if (err) *err = path + " is not a .vbboulders";
        return false;
    }
    v2::loadMark("    index: trees sorted, rocks read");
    {
        std::string sp = path;
        if (sp.size() > 11 && sp.compare(sp.size() - 11, 11, ".vbboulders") == 0) sp.replace(sp.size() - 11, 11, ".vbbshapes");
        if (const char *e = std::getenv("V2_ROCK_SHAPES")) sp = e;   // (a test's: another map's lidar stones)
        gTsRockShapes.clear();
        if (sp != path && std::filesystem::exists(sp) && !stonegen::loadLidarShapes(sp, &gTsRockShapes)) gTsRockShapes.clear();
        if (!gTsRockShapes.empty()) std::printf("  rocks    %zu stones from the map's own lidar boulders (%s)\n", gTsRockShapes.size(), sp.c_str());
    }
    Layer &L = lay_[kRockL];
    for (const B &b : bs) {
        Rec r;
        r.x = b.x, r.z = b.z, r.h = b.hMax, r.r = 0.5f * b.len;
        r.group = kRockGroup;
        float yw = b.yaw;   // the long side's heading, folded into a half turn
        while (yw < 0.0f) yw += 3.14159265f;
        while (yw >= 3.14159265f) yw -= 3.14159265f;
        r.sp = uint8_t(std::clamp(std::lround(yw / 3.14159265f * 255.0f), 0L, 255L));
        r.aux = uint8_t(std::clamp(std::lround(b.wid / std::max(b.len, 0.01f) * 255.0f), 1L, 255L));
        L.regions[key(int(std::floor(r.x / kRegionM)), int(std::floor(r.z / kRegionM)))].push_back(r);
    }
    double densest = 0.0;
    for (const auto &kv : L.regions) densest = std::max(densest, double(kv.second.size()));
    const double perM2 = densest / double(kRegionM * kRegionM);
    L.radius = kRockRadiusM;
    if (perM2 > 0.0) L.radius = float(std::min(double(kRockRadiusM), std::sqrt(0.8 * kRockSlots / (perM2 * 3.14159265))));
    if (const char *e = std::getenv("V2_ROCK_RADIUS")) L.radius = float(std::atof(e));
    // after the trees' slots
    const Layer &T = lay_[kTreeL];
    L.base = T.base + kSlots, L.slots = kRockSlots;
    L.free.assign(1, {L.base, kRockSlots});
    L.on = true;
    slots_.resize(size_t(L.base + kRockSlots), World::TreeSlot{});
    trunks_.resize(slots_.size(), Trunk{});
    std::printf("  rocks    %s: %d lidar boulders as bodies in %zu regions, drawn to %.0f m (densest %.0f a hectare, %d slots)\n",
                path.c_str(), n, L.regions.size(), double(L.radius), perM2 * 1e4, kRockSlots);
    return true;
}

void TreeStream::rebuildRockNear(const ClipGround &ground, double ex, double ez) {
    constexpr double kReach = 72.0, kCell = 4.0;
    auto rn = std::make_unique<RockNear>();
    rn->cx = ex, rn->cz = ez, rn->datumY = ground.datumY;
    const Layer &L = lay_[kRockL];
    for (const auto &kv : L.active) {
        const int rx = int(kv.first >> 32), rz = int(int32_t(uint32_t(kv.first)));
        const double mx = (rx + 0.5) * kRegionM - ex, mz = (rz + 0.5) * kRegionM - ez;
        if (mx * mx + mz * mz > (kReach + 0.7072 * kRegionM) * (kReach + 0.7072 * kRegionM)) continue;
        for (int s = kv.second.start; s < kv.second.start + kv.second.n; ++s) {
            const World::TreeSlot &t = slots_[size_t(s)];
            const int h = findHandle(s);
            const Worked *wk = h >= 0 ? &worked_[size_t(h)] : nullptr;
            // (A WORKED ONE STAYS while its new mesh is on the way -- its slot draws nothing for a frame or two after
            //  a cut, and dropping it then took its stone out from under the walk and every body's ground)
            if (t.model < 0 && !(wk && !wk->felled)) continue;
            int kindIx = -1;
            kindIx = kindOfDrawn(t.model);   // (bare or snowy)
            if (kindIx < 0 && wk) kindIx = wk->kind;   // (a carved boulder)
            if (kindIx < 0) continue;
            const Kind &kd = kinds_[size_t(kindIx)];
            if (kd.colTop.empty()) continue;
            RockBody b;
            b.x = double(t.x) + ground.originX, b.z = double(t.z) + ground.originZ, b.y = t.y;
            b.kind = kindIx, b.turn = t.turn, b.slot = s;
            if (wk && wk->colTop && wk->colTop->size() == kd.colTop.size()) b.colTop = wk->colTop;
            b.rev = wk ? wk->rev : 0u;
            const double r = 0.5 * std::max(kd.sx, kd.sz) * double(VOXEL_M) * 1.42;
            // its middle: the corner plus the turned half-size
            static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
            const double hx = 0.5 * kd.sx * double(VOXEL_M), hz = 0.5 * kd.sz * double(VOXEL_M);
            const double cx = b.x + (kC[b.turn & 3] * hx + kS[b.turn & 3] * hz), cz = b.z + (-kS[b.turn & 3] * hx + kC[b.turn & 3] * hz);
            if ((cx - ex) * (cx - ex) + (cz - ez) * (cz - ez) > (kReach + r) * (kReach + r)) continue;
            const uint32_t id = uint32_t(rn->bodies.size());
            rn->bodies.push_back(b);
            for (int gz = int(std::floor((cz - r) / kCell)); gz <= int(std::floor((cz + r) / kCell)); ++gz)
                for (int gx = int(std::floor((cx - r) / kCell)); gx <= int(std::floor((cx + r) / kCell)); ++gx)
                    rn->grid[cellKey(gx, gz)].push_back(id);
        }
    }
    rockNear_.store(rn.get(), std::memory_order_release);
    rockOwn_.push_back(std::move(rn));
    while (rockOwn_.size() > 6) rockOwn_.erase(rockOwn_.begin());   // a reader holds one for microseconds
    rockNearDirty_ = false;
    ++rockNearGen_;
}

int TreeStream::rockBaseNear(double wx, double wz, double r) const {
    const RockNear *rn = rockNear_.load(std::memory_order_acquire);
    if (!rn) return INT_MAX;
    static const float kR[4][4] = {{1, 0, 0, 1}, {0, 1, -1, 0}, {-1, 0, 0, -1}, {0, -1, 1, 0}};   // rockTopVox's
    const int rv = int(std::ceil(r / double(VOXEL_M)));
    int best = INT_MAX;
    const int gx0 = int(std::floor((wx - r) / 4.0)), gx1 = int(std::floor((wx + r) / 4.0));
    const int gz0 = int(std::floor((wz - r) / 4.0)), gz1 = int(std::floor((wz + r) / 4.0));
    for (int gz = gz0; gz <= gz1; ++gz)
        for (int gx = gx0; gx <= gx1; ++gx) {
            const auto it = rn->grid.find(cellKey(gx, gz));
            if (it == rn->grid.end()) continue;
            for (uint32_t id : it->second) {
                const RockBody &b = rn->bodies[id];
                const Kind &kd = kinds_[size_t(b.kind)];
                const float *R = kR[b.turn & 3];
                const double px = wx - b.x, pz = wz - b.z;
                const int ix = int(std::floor((R[0] * px + R[2] * pz) / double(VOXEL_M)));
                const int iz = int(std::floor((R[1] * px + R[3] * pz) / double(VOXEL_M)));
                if (ix + rv < 0 || iz + rv < 0 || ix - rv >= kd.sx || iz - rv >= kd.sz) continue;
                const int base = int(std::lround((b.y + float(kd.groundVox) * VOXEL_M - rn->datumY) / VOXEL_M));
                if (base >= best) continue;
                bool any = false;
                for (int z = std::max(0, iz - rv); z <= std::min(kd.sz - 1, iz + rv) && !any; ++z)
                    for (int x = std::max(0, ix - rv); x <= std::min(kd.sx - 1, ix + rv); ++x)
                        if (kd.colTop[size_t(x) + size_t(z) * size_t(kd.sx)] > 0) { any = true; break; }
                if (any) best = base;
            }
        }
    return best;
}

uint64_t TreeStream::rockSignature(double x0, double z0, double x1, double z1) const {
    const RockNear *rn = rockNear_.load(std::memory_order_acquire);
    if (!rn) return 0;
    uint64_t sig = 0;
    for (const RockBody &b : rn->bodies) {
        const Kind &kd = kinds_[size_t(b.kind)];
        const double r = std::max(kd.sx, kd.sz) * double(VOXEL_M);   // its corner plus a turned box: a generous reach
        if (b.x + r < x0 || b.x - r > x1 || b.z + r < z0 || b.z - r > z1) continue;
        uint64_t h = uint64_t(uint32_t(b.slot)) * 0x9E3779B97F4A7C15ull + uint64_t(b.kind) + (uint64_t(b.rev) << 40);
        h ^= h >> 29, h *= 0xBF58476D1CE4E5B9ull, h ^= h >> 32;
        sig += h;   // (the snapshot's order is not fixed: a sum is)
    }
    return sig;
}

int TreeStream::rockTopVox(double wx, double wz) const {
    const RockNear *rn = rockNear_.load(std::memory_order_acquire);
    if (!rn) return INT_MIN;
    const auto it = rn->grid.find(cellKey(int(std::floor(wx / 4.0)), int(std::floor(wz / 4.0))));
    if (it == rn->grid.end()) return INT_MIN;
    // turn t takes the model's (x, z) to the world's by kTurn (World::writeTreeSlot); back is its transpose
    static const float kR[4][4] = {{1, 0, 0, 1}, {0, 1, -1, 0}, {-1, 0, 0, -1}, {0, -1, 1, 0}};   // r0 r2 r6 r8
    int best = INT_MIN;
    for (uint32_t id : it->second) {
        const RockBody &b = rn->bodies[id];
        const Kind &kd = kinds_[size_t(b.kind)];
        const float *R = kR[b.turn & 3];
        const double px = wx - b.x, pz = wz - b.z;
        const double lx = R[0] * px + R[2] * pz, lz = R[1] * px + R[3] * pz;
        const int ix = int(std::floor(lx / double(VOXEL_M))), iz = int(std::floor(lz / double(VOXEL_M)));
        if (ix < 0 || iz < 0 || ix >= kd.sx || iz >= kd.sz) continue;
        const int h = (b.colTop ? *b.colTop : kd.colTop)[size_t(ix) + size_t(iz) * size_t(kd.sx)];
        if (h <= 0) continue;
        best = std::max(best, int(std::lround((b.y + float(h) * VOXEL_M - rn->datumY) / VOXEL_M)));
    }
    return best;
}
int TreeStream::rockBaseVox(double wx, double wz, bool workedOnly) const {
    const RockNear *rn = rockNear_.load(std::memory_order_acquire);
    if (!rn) return INT_MAX;
    const auto it = rn->grid.find(cellKey(int(std::floor(wx / 4.0)), int(std::floor(wz / 4.0))));
    if (it == rn->grid.end()) return INT_MAX;
    static const float kR[4][4] = {{1, 0, 0, 1}, {0, 1, -1, 0}, {-1, 0, 0, -1}, {0, -1, 1, 0}};   // rockTopVox's
    int best = INT_MAX;
    for (uint32_t id : it->second) {
        const RockBody &b = rn->bodies[id];
        if (workedOnly && !b.colTop) continue;   // (a whole boulder: see the header)
        const Kind &kd = kinds_[size_t(b.kind)];
        const float *R = kR[b.turn & 3];
        const double px = wx - b.x, pz = wz - b.z;
        const double lx = R[0] * px + R[2] * pz, lz = R[1] * px + R[3] * pz;
        const int ix = int(std::floor(lx / double(VOXEL_M))), iz = int(std::floor(lz / double(VOXEL_M)));
        if (ix < 0 || iz < 0 || ix >= kd.sx || iz >= kd.sz) continue;
        // THE FOOTPRINT AS IT WAS GROWN, not as it is now: the lidar's lump under it is the rock itself, seen from above,
        // and stays not-ground where a cut has taken the stone over it away (a cut-off top's overhang came down on it)
        if (kd.colTop[size_t(ix) + size_t(iz) * size_t(kd.sx)] <= 0) continue;
        best = std::min(best, int(std::lround((b.y + float(kd.groundVox) * VOXEL_M - rn->datumY) / VOXEL_M)));   // (rockTopVox's units)
    }
    return best;
}
std::string TreeStream::drawnNear(double wx, double wz, float r) const {
    std::string out;
    int n = 0;
    for (size_t s = 0; s < slots_.size() && s < trunks_.size(); ++s) {
        if (slots_[s].model < 0) continue;
        const Trunk &t = trunks_[s];
        const double dx = double(t.x) - wx, dz = double(t.z) - wz;
        if (dx * dx + dz * dz > double(r) * double(r)) continue;
        const auto km = kindOfModel_.find(slots_[s].model);
        const char *what = km == kindOfModel_.end() ? "carved" : kinds_[size_t(km->second)].model == slots_[s].model ? "whole" : "kit base";
        for (const auto &gk : grow_)
            for (const GrowStage &g : gk)
                if (g.model == slots_[s].model) what = "sapling";
        char b[96];
        std::snprintf(b, sizeof b, " [slot %zu model %d %s, trunk r %.2f]", s, slots_[s].model, what, double(t.r));
        out += b;
        ++n;
    }
    return std::to_string(n) + " drawn" + out;
}

// -- A FELLED TREE GROWS BACK (see Worked::plantS in treestream.h) --------------------------------
double TreeStream::clockS() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

double TreeStream::regrowS() {
    static const double s = std::getenv("V2_REGROW_S") ? std::max(1.0, std::atof(std::getenv("V2_REGROW_S"))) : 300.0;
    return s;
}

// THE TREE, SMALLER -- the same tree's voxels in blocks of f, each block the commonest colour in it, so the sapling is the
// tree it grows into (its bark, its needles, its shape), not a stand-in. 10 cm voxels, as everything is: the stage is a
// coarser copy, never a scaled one. The block under the trunk is centred on the tree's middle column, and the ground line
// (kPlantVox rows up) is a block edge: a stage stands on the ground with its stem planted kPlantVox deep, as the tree does.
std::vector<VoxModel> TreeStream::growStages(const VoxModel &tree) {
    std::vector<VoxModel> out;
    static constexpr int kPlantVox = 5;
    if (tree.sx <= 0 || tree.sy <= 0 || tree.sz <= kPlantVox) return out;
    const float hM = float(tree.sz - kPlantVox) * VOXEL_M;
    // a ~1.2 m sapling, then a third of the way to the tree, then a ninth -- each a factor three bigger
    const int f0 = std::max(2, int(std::lround(hM / 1.2f)));
    std::vector<int> fs;
    for (int f : {f0, f0 / 3, f0 / 9})
        if (f >= 2 && (fs.empty() || f < fs.back())) fs.push_back(f);
    for (const int f : fs) {
        const int cx = tree.sx / 2, cy = tree.sy / 2;
        const int hx = std::max(0, (cx - f / 2 + f - 1) / f), hy = std::max(0, (cy - f / 2 + f - 1) / f);
        const int x0 = cx - f / 2 - hx * f, y0 = cy - f / 2 - hy * f;
        VoxModel m;
        m.sx = 2 * hx + 1, m.sy = 2 * hy + 1;
        m.sz = kPlantVox + (tree.sz - kPlantVox + f - 1) / f;
        m.pal = tree.pal;
        m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
        // the commonest colour of a block, one pass over the tree (Boyer-Moore's vote: the colour it keeps is the
        // majority's when there is one; a block of mixed colours keeps the last one standing, or its last voxel)
        std::vector<uint8_t> cand(m.m.size(), 0), last(m.m.size(), 0);
        std::vector<int32_t> cnt(m.m.size(), 0);
        for (int z = kPlantVox; z < tree.sz; ++z) {
            const int oz = kPlantVox + (z - kPlantVox) / f;
            for (int y = 0; y < tree.sy; ++y) {
                if (y < y0) continue;
                const int oy = (y - y0) / f;
                if (oy >= m.sy) continue;
                const uint8_t *row = &tree.m[size_t(y) * size_t(tree.sx) + size_t(z) * size_t(tree.sx) * size_t(tree.sy)];
                for (int x = 0; x < tree.sx; ++x) {
                    const uint8_t v = row[x];
                    if (!v || x < x0) continue;
                    const int ox = (x - x0) / f;
                    if (ox >= m.sx) continue;
                    const size_t o = size_t(ox) + size_t(oy) * size_t(m.sx) + size_t(oz) * size_t(m.sx) * size_t(m.sy);
                    last[o] = v;
                    if (cnt[o] == 0) cand[o] = v, cnt[o] = 1;
                    else cnt[o] += cand[o] == v ? 1 : -1;
                }
            }
        }
        for (size_t o = 0; o < m.m.size(); ++o) m.m[o] = cnt[o] > 0 ? cand[o] : last[o];
        // ...and its stem down into the ground, the colour of its foot
        const size_t mid = size_t(hx) + size_t(hy) * size_t(m.sx), plane = size_t(m.sx) * size_t(m.sy);
        const uint8_t foot = m.m[mid + size_t(kPlantVox) * plane];
        if (foot)
            for (int z = 0; z < kPlantVox; ++z) m.m[mid + size_t(z) * plane] = foot;
        out.push_back(std::move(m));
    }
    return out;
}

void TreeStream::addGrowStages(World &world, int kind, const std::vector<VoxModel> &stages) {
    if (kind < 0) return;
    if (grow_.size() <= size_t(kind)) grow_.resize(size_t(kind) + 1);
    for (const VoxModel &m : stages) {
        GrowStage g;
        int sy = 0;
        g.model = world.addFlyerModel(m, "sapling " + std::to_string(kind), &g.sx, &sy, &g.sz, /*keepVoxels=*/false, World::kLifeMatch,
                                      /*avoidFoliage=*/false);
        if (g.model >= 0) grow_[size_t(kind)].push_back(g);
    }
}

// the stage's slot: the tree's turn and planted foot, its middle where the tree's middle was -- exactly where it stood
World::TreeSlot TreeStream::growSlot(const Worked &w, int stage) const {
    World::TreeSlot t;
    if (w.kind < 0 || size_t(w.kind) >= grow_.size() || stage < 0 || stage >= int(grow_[size_t(w.kind)].size())) return t;
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    const Kind &kd = kinds_[size_t(w.kind)];
    const GrowStage &g = grow_[size_t(w.kind)][size_t(stage)];
    const float c = kC[w.was.turn & 3u], s = kS[w.was.turn & 3u];
    const float hx = 0.5f * float(kd.sx) * VOXEL_M, hz = 0.5f * float(kd.sz) * VOXEL_M;
    const float mx = w.was.x + (c * hx + s * hz), mz = w.was.z + (-s * hx + c * hz);
    const float gx = 0.5f * float(g.sx) * VOXEL_M, gz = 0.5f * float(g.sz) * VOXEL_M;
    t.model = g.model;
    t.turn = w.was.turn;
    t.x = mx - (c * gx + s * gz);
    t.z = mz - (-s * gx + c * gz);
    t.y = w.was.y;
    return t;
}

int TreeStream::growStageAt(const Worked &w, double nowS) const {
    if (w.kind < 0 || size_t(w.kind) >= grow_.size() || grow_[size_t(w.kind)].empty()) return -1;
    const int n = int(grow_[size_t(w.kind)].size());
    return std::clamp(int((nowS - w.plantS) / regrowS() * double(n)), 0, n - 1);
}

bool TreeStream::slotHolds(const Worked &w) const {
    if (w.slot < 0 || size_t(w.slot) >= slots_.size() || size_t(w.slot) >= slotTree_.size()) return false;
    const TreeId &t = slotTree_[size_t(w.slot)];
    return t.k == w.id.k && t.i == w.id.i;
}

// THE TREE AGAIN: its handle let go (the next blow makes a new one, from the tree as grown), its slot and trunk as fill
// gives an untouched tree. A handle is never reused -- World keeps what it knew of the old one -- so it is marked dead.
void TreeStream::regrowTree(World &world, int handle) {
    if (handle < 0 || handle >= int(worked_.size())) return;
    Worked &w = worked_[size_t(handle)];
    const bool here = slotHolds(w);
    workedOf_.erase(w.id);
    if (here && w.was.model >= 0) {
        const int s = w.slot;
        slots_[size_t(s)] = w.was;
        Trunk &t = trunks_[size_t(s)];
        const Kind &kd = kinds_[size_t(w.kind)];
        t.r = w.trunkR;
        t.top = t.y + std::max(0.5f * kd.hM, std::min(kd.hM, 2.2f));   // (fill's)
        trunkGrid_[cellKey(int(std::floor(t.x / kTrunkCellM)), int(std::floor(t.z / kTrunkCellM)))].push_back(s);
        world.setTreeBand(slots_, {{s, s + 1}}, false);
    }
    w.id.i = -1;   // dead: no tree is this one any more
    w.felled = false, w.plantS = -1.0, w.stage = -1, w.slot = -1;
}

void TreeStream::forgetWork() {
    for (Worked &w : worked_) {   // (handles stay valid indices, dead -- as regrowTree leaves one)
        w.id.i = -1;
        w.felled = false, w.plantS = -1.0, w.stage = -1, w.slot = -1, w.model = -1;
        w.hiveOff = false;
        w.colTop.reset();
        w.kit.clear();
    }
    workedOf_.clear();
    pendingWork_.clear();
    restoreSlots_.clear();
    growing_.clear();
    grassRestore(std::vector<uint64_t>(grassGone_.begin(), grassGone_.end()));
    reedCut_.clear();
    gCarrotPicked.clear();
    // every region out (update's own way out, all at once) -- the next updates fill them again
    for (Layer &L : lay_) {
        for (const auto &kv : L.active) {
            freeBlock(L, kv.second.start, kv.second.n);
            pendDirty_.push_back({kv.second.start, kv.second.start + kv.second.n});
        }
        L.active.clear();
    }
    wideIx_.valid = false;
    trunkGrid_.clear();
    trunkGrid_.reserve(size_t(1) << 18);   // (its room kept -- see fill)
    activeRegions = activeTrees = activeShrubs = activeFlowers = activeRocks = activeMushrooms = 0;
    pendAll_ = true;
    rockNearDirty_ = true;
}

void TreeStream::restreamAll() {
    // IN PLACE, AND ONLY ROUND THE EYE (user 2026-11-30: "the trees keep unloading and loading themselves ... when moving"):
    // every region was let go and streamed in again -- the whole wood blinked each time the walk's window moved. Now the
    // regions within kRefreshM of the eye (all the cut ground reaches: ClipGround::easedGroundM answers inside the window
    // alone) are marked, and each is filled again while the old one is still drawn, swapped in as it lands (update's
    // commit, the thinned regions' own way) -- nothing blinks
    constexpr double kRefreshM = 420.0;
    int n = 0;
    for (int li = 0; li < kLayers; ++li)
        for (const auto &kv : lay_[li].active) {
            const int rx = int(kv.first >> 32), rz = int(int32_t(uint32_t(kv.first)));
            const double dx = std::max({0.0, double(rx) * kRegionM - gTsEyeX, gTsEyeX - double(rx + 1) * kRegionM});
            const double dz = std::max({0.0, double(rz) * kRegionM - gTsEyeZ, gTsEyeZ - double(rz + 1) * kRegionM});
            if (dx * dx + dz * dz <= kRefreshM * kRefreshM) gTsRefreshKeys[li].insert(kv.first), ++n;
        }
    std::printf("  trees    %d regions round you placed again, in place -- the ground under them changed\n", n);
    std::fflush(stdout);
}

void TreeStream::growTick(World &world) {
    static bool said = false;
    if (!said && !grow_.empty()) {
        size_t n = 0;
        for (const auto &g : grow_) n += g.size();
        std::printf("  regrow   %zu growth stage models for %zu tree kinds%c", n, grow_.size(), 10);
        said = true;
    }
    if (growing_.empty()) return;
    const double now = clockS();
    std::vector<std::pair<int, int>> dirty;
    for (size_t g = 0; g < growing_.size();) {
        const int h = growing_[g];
        Worked &w = worked_[size_t(h)];
        if (!w.felled || w.plantS < 0.0) {
            growing_.erase(growing_.begin() + ptrdiff_t(g));
            continue;
        }
        if (now - w.plantS >= regrowS()) {
            std::printf("  regrow   tree %d stands again (%s)%c", h, slotHolds(w) ? "in its slot" : "its place streamed out", 10);
            regrowTree(world, h);
            growing_.erase(growing_.begin() + ptrdiff_t(g));
            continue;
        }
        const int st = growStageAt(w, now);
        if (st != w.stage && slotHolds(w)) {
            slots_[size_t(w.slot)] = growSlot(w, st);
            w.stage = st;
            dirty.push_back({w.slot, w.slot + 1});
        }
        ++g;
    }
    if (!dirty.empty()) world.setTreeBand(slots_, dirty, false);
}

// -- THE WORLD KEPT BETWEEN LAUNCHES (see savedWork in treestream.h) ------------------------------
void TreeStream::savedWork(World &world, std::vector<SavedWork> *out) {
    out->clear();
    for (size_t h = 0; h < worked_.size(); ++h) {
        const Worked &w = worked_[h];
        if (w.id.i < 0) continue;   // (grown back: see regrowTree)
        SavedWork s;
        s.k = w.id.k, s.i = w.id.i, s.felled = w.felled, s.hiveOff = w.hiveOff, s.plantS = w.plantS;
        if (!w.felled && (!world.streamHurtRemoved(int(h), &s.removed) || s.removed.empty())) continue;   // (touched, not cut)
        out->push_back(std::move(s));
    }
    for (const auto &kv : pendingWork_)   // (loaded, its place not come near yet -- a sapling grown up meanwhile is the tree)
        if (!(kv.second.plantS >= 0.0 && clockS() - kv.second.plantS >= regrowS())) out->push_back(kv.second);
}

void TreeStream::restoreWork(std::vector<SavedWork> &&w) {
    // A SAVE FROM BEFORE idKey: an id with bit 63 set is a region west of x 0 in the old keys, where a tree, a boulder, a
    // bush and a web were one record -- which of them it was cannot be told, so it is let go: that thing is as it grew
    int dropped = 0;
    for (const SavedWork &s : w) dropped += s.k < 0;
    if (dropped)
        std::printf("  world    %d worked trees/rocks/bushes from an older save let go (their ids were shared -- see idKey)%c", dropped, 10);
    for (SavedWork &s : w) {
        if (s.k < 0) continue;
        const TreeId id{s.k, s.i};
        if (!workedOf_.count(id)) pendingWork_[id] = std::move(s);
    }
}

bool TreeStream::fillSaved(int slot, const TreeId &id, int kind) {
    const auto p = pendingWork_.find(id);
    if (p == pendingWork_.end()) return false;
    if (!p->second.felled) {   // a cut one: regrown and cut in the next update (it needs the World)
        restoreSlots_.push_back(slot);
        return false;
    }
    // ...A SAPLING GROWN UP WHILE ITS PLACE WAS AWAY (or the launches between): the tree, untouched
    if (p->second.plantS >= 0.0 && clockS() - p->second.plantS >= regrowS()) {
        pendingWork_.erase(p);
        return false;
    }
    Worked w;   // a gone one: gone now, as fellStreamed leaves it -- or its sapling growing (fill draws the stage)
    w.id = id, w.kind = kind, w.felled = true, w.slot = slot;
    w.plantS = p->second.plantS;
    worked_.push_back(w);
    workedOf_[id] = int(worked_.size()) - 1;
    if (w.plantS >= 0.0) growing_.push_back(int(worked_.size()) - 1);
    pendingWork_.erase(p);
    return true;
}

// -- THE TREES YOU WORK (see handleForSlot in treestream.h) ---------------------------------------
int TreeStream::findHandle(int slot) const {
    if (slot < 0 || size_t(slot) >= slotTree_.size() || slotTree_[size_t(slot)].i < 0) return -1;
    const auto w = workedOf_.find(slotTree_[size_t(slot)]);
    return w == workedOf_.end() ? -1 : w->second;
}

int TreeStream::handleForSlot(int slot) {
    if (const int h = findHandle(slot); h >= 0) return h;
    if (slot < 0 || size_t(slot) >= slotTree_.size() || slotTree_[size_t(slot)].i < 0) return -1;
    bool snowy = false;   // the kind's model or its kit's base -- or its snow-dressed copy, at a stage
    int stage = -1;
    const int kind = kindOfDrawn(slots_[size_t(slot)].model, &snowy, &stage);
    if (kind < 0) return -1;
    if (kind < 0 || kinds_[size_t(kind)].genKind < 0) return -1;
    Worked w;
    w.id = slotTree_[size_t(slot)];
    w.kind = kind;
    w.snow = snowy;   // (drawn as its snow-dressed copy: regrown with its snow -- kSnowKindBit)
    if (snowy) w.snowStage = std::max(stage, 0);
    w.slot = slot;
    worked_.push_back(w);
    workedOf_[w.id] = int(worked_.size()) - 1;
    return int(worked_.size()) - 1;
}

bool TreeStream::regenVoxels(int kind, VoxModel *out) const {
    if (kind < 0 || kind >= int(kinds_.size()) || !out) return false;
    const Kind &kd = kinds_[size_t(kind)];
    if (kd.genKind == 2) {   // A BOULDER: the library loadModels grew, kept (boulderVox_ -- never grown again mid-game)
        if (kd.genSlot < 0 || kd.genSlot >= int(boulderVox_.size()) || boulderVox_[size_t(kd.genSlot)].m.empty()) return false;
        *out = boulderVox_[size_t(kd.genSlot)];
        return true;
    }
    // EXACTLY THE SEEDS loadModels grew them with (generatePines' and the aspen loop's), so the
    // copy that is carved is the tree that was drawn
    if (const auto tv = treeVox_.find(kind); tv != treeVox_.end() && !tv->second.m.empty()) {   // a tree, kept from loadModels
        *out = tv->second;
        return true;
    }
    if (kd.genKind == 4) {   // A SPIDER WEB: kept from loadModels (webVox_)
        if (webVox_.m.empty()) return false;
        *out = webVox_;
        return true;
    }
    if (kd.genKind == 5) {   // A MUSHROOM: kept from loadModels (mushVox_)
        if (kd.genSlot < 0 || kd.genSlot >= int(mushVox_.size()) || mushVox_[size_t(kd.genSlot)].m.empty()) return false;
        *out = mushVox_[size_t(kd.genSlot)];
        return true;
    }
    if (kd.genKind == 3) {   // A SHRUB: kept from loadModels (shrubVox_)
        if (kd.genSlot < 0 || kd.genSlot >= int(shrubVox_.size()) || shrubVox_[size_t(kd.genSlot)].m.empty()) return false;
        *out = shrubVox_[size_t(kd.genSlot)];
        return true;
    }
    if (kd.genKind == 0) {
        *out = pinegen::pgTree(pinegen::pgHash(0x9A1E5EEDu * 31u + 0x5100u + uint32_t(kd.genSlot)), kd.genSlot);
        return true;
    }
    if (kd.genKind == 1) {
        *out = birchgen::growBirch(0xA5BE17u, kd.genSlot);
        return true;
    }
    return false;
}

// AN OPEN KIT ON A SLOT CLOSES NOW, not at the next re-pick (half a second): a web broken or a bush, a mushroom or a tree
// bitten kept its swaying pieces in the air until then, over its carved copy or over nothing
void TreeStream::closeKitAt(World &world, int s) {
    std::vector<std::pair<int, int>> dirty;
    if (const auto so = shrubOpen_.find(s); so != shrubOpen_.end()) {
        freePieces(so->second.start, so->second.n);
        dirty.push_back({so->second.start, so->second.start + so->second.n});
        shrubOpen_.erase(so);
    }
    if (const auto to = open_.find(s); to != open_.end()) {
        freePieces(to->second.start, to->second.n);
        dirty.push_back({to->second.start, to->second.start + to->second.n});
        open_.erase(to);
    }
    if (!dirty.empty()) world.setTreeBand(slots_, dirty, false);
}

void TreeStream::setTreeModel(World &world, int handle, int model) {
    if (handle < 0 || handle >= int(worked_.size())) return;
    Worked &w = worked_[size_t(handle)];
    w.model = model;
    // A FELLED ONE'S SLOT IS NOT ITS OWN TO DRAW ANY MORE (user 2026-10-14: "a tree falling, creating a copy of itself and
    // breaking into chunks while a copy stays behind"): a blow's mesh still on the mesher when the fell took the whole tree
    // (World::finishStreamFell, nothing left standing) landed after it -- the carved WHOLE tree put back in a slot that is
    // empty now, or that the sapling holds. And a slot the stream has given another tree since is never written.
    if (w.felled || !slotHolds(w)) return;
    // ITS KIT OPEN AND ITS OWN KIT IN HAND: THE PARTS SWAPPED IN PLACE (user 2026-10-19: "the bushes still freeze breifly
    // when hitting it ... pursue further fixes"): closing it and waiting for the next re-pick (half a second --
    // flutterOpenClose / shrubOpenClose) stood it still between; now the open kit just wears the carved parts, the
    // springs and the pool run as they were, and the carved whole is what it closes back to
    if (model >= 0 && w.kit.size() >= 2) {
        const int s = w.slot;
        const auto so = shrubOpen_.find(s);
        const auto to = open_.find(s);
        int start = -1, n = 0;
        if (so != shrubOpen_.end()) start = so->second.start, n = so->second.n, so->second.base = w.kit[0], so->second.full = model;
        else if (to != open_.end()) start = to->second.start, n = to->second.n, to->second.base = w.kit[0], to->second.full = model;
        if (start >= 0 && int(w.kit.size()) == n + 1) {
            slots_[size_t(s)].model = w.kit[0];
            for (int q = 0; q < n; ++q) slots_[size_t(start + q)].model = w.kit[size_t(q) + 1];
            world.setTreeBand(slots_, {{s, s + 1}, {start, start + n}}, false, /*soft=*/true);
            return;
        }
    }
    closeKitAt(world, w.slot);
    // a crown kit open on it closes by itself: the slot no longer shows the kit's base (flutterOpenClose);
    // -1 is the kind's own model again, -2 nothing for now (the stump's mesh on its way -- fellStreamTree)
    const int own = w.snow && snowModelAt(w.kind, w.snowStage) >= 0 ? snowModelAt(w.kind, w.snowStage) : kinds_[size_t(w.kind)].model;
    slots_[size_t(w.slot)].model = model >= 0 ? model : model == -1 ? own : -1;
    world.setTreeBand(slots_, {{w.slot, w.slot + 1}}, false);
}

void TreeStream::fellStreamed(World &world, int handle) {
    if (handle < 0 || handle >= int(worked_.size())) return;
    Worked &w = worked_[size_t(handle)];
    w.felled = true;
    rockNearDirty_ = true;   // (a boulder gone whole leaves the walk's snapshot)
    const int s = w.slot;
    if (s < 0 || size_t(s) >= slots_.size()) return;
    closeKitAt(world, s);
    // ...AND THE BEEHIVE HUNG ON IT goes with it, as v1.6's did (World's "hide the cones and hives") -- and its web
    // (a TREE's only: a web or a bush felled has no hive -- and r.r is its host's index, which a web's own index could
    //  have matched, taking another tree's hive or web with it)
    if (size_t(s) < slotTree_.size() && (slotTree_[size_t(s)].k & (kRockIdBit | kShrubIdBit | kWebIdBit | kFlowerIdBit)) == 0) {
        const TreeId id = slotTree_[size_t(s)];
        const Layer &M = lay_[kMushL];
        const auto ai = M.active.find(regionOfId(id.k));
        const auto ri = M.regions.find(regionOfId(id.k));
        if (ai != M.active.end() && ri != M.regions.end())
            for (int i = 0; ai->second.step == 1 && i < ai->second.n && i < int(ri->second.size()); ++i) {
                const Rec &r = ri->second[size_t(i)];
                if ((r.group != kHiveGroup && r.group != kWebGroup) || int32_t(r.r) != id.i) continue;
                if (r.group == kWebGroup && r.h > 0.5f) continue;   // (a web on a BUSH of that index: not this tree's)
                const int hs = ai->second.start + i;
                // ITS WEB COMES DOWN WITH IT (takeWebsDown): left drawn for the app to break as a blow does
                if (r.group == kWebGroup && webKind_ >= 0 && slots_[size_t(hs)].model >= 0) {
                    const Kind &kd = kinds_[size_t(webKind_)];
                    const World::TreeSlot &sl = slots_[size_t(hs)];
                    Web wd;
                    wd.x = sl.x, wd.z = sl.z, wd.y = sl.y;
                    wd.turn = uint8_t(sl.turn & 3u);
                    wd.w = float(kd.sx) * VOXEL_M, wd.h = float(kd.sy) * VOXEL_M, wd.d = float(kd.sz) * VOXEL_M;
                    wd.k = ai->first, wd.i = int32_t(i);
                    wd.silk = webSilk_;
                    websDown_.push_back(wd);
                    continue;
                }
                slots_[size_t(hs)] = World::TreeSlot{};
                world.setTreeBand(slots_, {{hs, hs + 1}}, false);
            }
    }
    // ...A SAPLING OF IT, WHERE IT STOOD (see Worked::plantS): a TREE's (not a boulder's, a bush's or a web's), as its
    // slot drew it -- its turn, its corner and its planted foot; its model the kind's own, not the stump it last wore
    // (a tree is a kind with growth stages -- pinegen's and birchgen's; not the id's layer bits, which a region west or
    //  south of the origin already has set: its key is negative)
    const bool isTree = w.kind >= 0 && size_t(w.kind) < kinds_.size() && (kinds_[size_t(w.kind)].genKind == 0 || kinds_[size_t(w.kind)].genKind == 1);
    // NO SAPLING OF ITSELF ANY MORE (user 2026-11-29: "remove the sapling mechanic after a tree falls and then it grows. keep
    // it in code though. in the future the player has to plant the sapling"): a felled tree leaves its ground bare. The
    // growing -- growStages, plantS, growing_, the save's 'S' -- all stays, for a sapling the player plants;
    // kFellSapling true brings the old regrowth back
    constexpr bool kFellSapling = false;
    if (kFellSapling && isTree && slotHolds(w) && w.kind >= 0 && size_t(w.kind) < grow_.size() && !grow_[size_t(w.kind)].empty()) {
        w.was = slots_[size_t(s)];
        w.was.model = w.snow && snowModelAt(w.kind, w.snowStage) >= 0 ? snowModelAt(w.kind, w.snowStage) : kinds_[size_t(w.kind)].model;
        w.trunkR = trunks_[size_t(s)].r;
        w.plantS = clockS();
        w.stage = 0;
        growing_.push_back(handle);
        slots_[size_t(s)] = growSlot(w, 0);
        std::printf("  regrow   tree %d (kind %d) felled: a sapling planted where it stood, %zu stage(s), the tree again in %.0f s%c", handle,
                    w.kind, grow_[size_t(w.kind)].size(), regrowS(), 10);
    } else {
        std::printf("  regrow   tree %d felled, no sapling (tree %d, slot %s, kind %d, stages %zu)%c", handle, isTree ? 1 : 0,
                    slotHolds(w) ? "its own" : "NOT its own", w.kind, w.kind >= 0 && size_t(w.kind) < grow_.size() ? grow_[size_t(w.kind)].size() : size_t(0), 10);
        slots_[size_t(s)] = World::TreeSlot{};
    }
    // ...AND ITS TRUNK: out of the grid the walk and the swing read (a sapling is walked through, and not cut)
    Trunk &t = trunks_[size_t(s)];
    auto g = trunkGrid_.find(cellKey(int(std::floor(t.x / kTrunkCellM)), int(std::floor(t.z / kTrunkCellM))));
    if (g != trunkGrid_.end()) g->second.erase(std::remove(g->second.begin(), g->second.end(), s), g->second.end());
    t.r = 0.0f;
    world.setTreeBand(slots_, {{s, s + 1}}, false);
}

void TreeStream::toppleHive(World &world, Physics &ph, int handle, int bodySlot, float stumpTopM, double nowMs) {
    const bool hives = hiveKind_ >= 0 && !hiveVox_.m.empty(), webs = webKind_ >= 0 && !webVox_.m.empty();
    if (handle < 0 || handle >= int(worked_.size()) || (!hives && !webs)) return;
    Worked &w = worked_[size_t(handle)];
    const int s = w.slot;
    if (s < 0 || size_t(s) >= slots_.size() || size_t(s) >= slotTree_.size() || size_t(s) >= trunks_.size()) return;
    const TreeId id = slotTree_[size_t(s)];
    const Layer &M = lay_[kMushL];
    const auto ai = M.active.find(regionOfId(id.k));
    const auto ri = M.regions.find(regionOfId(id.k));
    if (ai == M.active.end() || ri == M.regions.end()) return;
    // the stump's top, local metres: the model's base is planted kPlantVox (5) voxels under the trunk's ground (fill)
    const float cutY = trunks_[size_t(s)].y - 5.0f * VOXEL_M + stumpTopM;
    for (int i = 0; ai->second.step == 1 && i < ai->second.n && i < int(ri->second.size()); ++i) {
        const Rec &r = ri->second[size_t(i)];
        // ...AND ITS SPIDER WEB RIDES IT DOWN TOO (user 2026-10-31: "the spider web doesnt fall with the tree. fix this"):
        // a web on this TREE (not a bush's of that index -- fellStreamed's rule) above the cut is a body on the falling
        // trunk as the hive is; when the trunk comes apart it falls and breaks into the string pieces a blow makes (its
        // voxels are the web model's -- creditAbsorbed), and its slot is felled as breakWeb fells it (it stays gone)
        if (webs && r.group == kWebGroup && int32_t(r.r) == id.i && r.h <= 0.5f) {
            const int ws = ai->second.start + i;
            if (ws < 0 || size_t(ws) >= slots_.size() || slots_[size_t(ws)].model < 0) continue;
            const World::TreeSlot sl = slots_[size_t(ws)];
            const Kind &wk = kinds_[size_t(webKind_)];
            if (sl.y + 0.5f * float(wk.sy) * VOXEL_M < cutY) continue;   // on the stump: it stays
            world.rideHive(ph, webVox_, wk.model, sl.x, sl.z, sl.y, int(sl.turn & 3u), bodySlot, nowMs);
            const int wh = handleForSlot(ws);
            if (wh >= 0) fellStreamed(world, wh);
            else {
                slots_[size_t(ws)] = World::TreeSlot{};
                world.setTreeBand(slots_, {{ws, ws + 1}}, false);
            }
            std::printf("v2: a spider web rides its falling tree down%c", 10);
            continue;
        }
        if (!hives || r.group != kHiveGroup || int32_t(r.r) != id.i) continue;
        const int hs = ai->second.start + i;
        if (hs < 0 || size_t(hs) >= slots_.size() || slots_[size_t(hs)].model < 0) continue;
        const World::TreeSlot sl = slots_[size_t(hs)];
        if (sl.y + 0.5f * kinds_[size_t(hiveKind_)].hM < cutY) continue;   // on the stump: it stays
        world.rideHive(ph, hiveVox_, kinds_[size_t(hiveKind_)].model, sl.x, sl.z, sl.y, int(sl.turn & 3u), bodySlot, nowMs);
        w.hiveOff = true;   // (even if there was no room for the body: it is not left in the air)
        {   // ...AND ITS BEES COME FOR YOU (takeHivesDown): its middle, the slot's corner turned as fill placed it
            static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
            const Kind &hk = kinds_[size_t(hiveKind_)];
            const float hx = 0.5f * float(hk.sx) * VOXEL_M, hz = 0.5f * float(hk.sz) * VOXEL_M;
            const float c = kC[sl.turn & 3u], sn = kS[sl.turn & 3u];
            hivesDown_.push_back(Vec3(sl.x + (c * hx + sn * hz), sl.y + 0.5f * float(hk.sy) * VOXEL_M, sl.z + (-sn * hx + c * hz)));
        }
        slots_[size_t(hs)] = World::TreeSlot{};
        world.setTreeBand(slots_, {{hs, hs + 1}}, false);
    }
}

void TreeStream::hookWorld(World &world) {
    World *wp = &world;
    world.streamTrees.handleOf = [this](int slot) { return handleForSlot(slot); };
    world.streamTrees.findHandle = [this](int slot) { return findHandle(slot); };
    world.streamTrees.kindOf = [this](int h) {
        if (h < 0 || h >= int(worked_.size())) return -1;
        return snowCode(worked_[size_t(h)].kind, worked_[size_t(h)].snow ? worked_[size_t(h)].snowStage : -1);
    };
    // (a kind with kSnowKindBit: the pine's SNOW-DRESSED copy -- its model, and its voxels grown as loadModels dressed them)
    world.streamTrees.baseModel = [this](int kind) {
        const int k = snowCodeKind(kind), st = snowCodeStage(kind);
        if (k < 0 || k >= int(kinds_.size())) return -1;
        if (st >= 0 && snowModelAt(k, st) >= 0) return snowModelAt(k, st);
        return kinds_[size_t(k)].model;
    };
    world.streamTrees.regen = [this](int kind, VoxModel *out) {
        const int k = snowCodeKind(kind), st = snowCodeStage(kind);
        if (!regenVoxels(k, out)) return false;
        if (st == kPeakStage && snowModelAt(k, st) >= 0 && kinds_[size_t(k)].genKind == 0)
            *out = pgSnowDressed(*out, 0x5A0B0000u + uint32_t(kinds_[size_t(k)].genSlot));   // (the peaks' own, all of it)
        else if (st >= 0 && snowModelAt(k, st) >= 0) {
            *out = snowDressKind(kinds_[size_t(k)], k, *out, st);   // (as loadModels dressed it -- the same seed, depth)
            // ...LESS WHAT HAS NOT COME YET (user 2026-10-19: "when hit, more of the tree chunk that breaks off turns more
            // white then it should"): the tracer shows a snow voxel only from its moment (treeSnowHidden), and this copy is
            // what the hit carves, regrows and breaks off -- so it keeps exactly the snow that was showing, no more
            stripSnowNotCome(*out, worldSnow_);
        }
        return true;
    };
    world.streamTrees.setModel = [this, wp](int h, int model) { setTreeModel(*wp, h, model); };
    // (a plant's kit, for its bitten copy -- see World::startStreamMesh)
    world.streamTrees.plantKit = [this](int kind, std::vector<std::array<int, 4>> *kit) {
        kit->clear();
        static const bool noKit = std::getenv("V2_NO_WORKED_KIT") != nullptr;   // the old way (a bitten one stands still), for an A/B
        if (noKit || kind < 0 || kind >= int(kinds_.size())) return false;   // (a snow-dressed kind carries kSnowKindBit: none)
        const Kind &kd = kinds_[size_t(kind)];
        if (kd.group == kRockGroup || kd.group == kWebGroup || kd.kitBase < 0 || kd.pieces.empty()) return false;
        kit->push_back({kd.kitBase, 0, 0, 0});
        for (const Kind::Piece &pc : kd.pieces) kit->push_back({pc.model, pc.ox, pc.oh, pc.oz});
        return true;
    };
    world.streamTrees.plantKitRule = [this](int kind, float rule[4]) {
        if (kind < 0 || kind >= int(kinds_.size()) || kinds_[size_t(kind)].kitBase < 0) return false;
        for (int r = 0; r < 4; ++r) rule[r] = kinds_[size_t(kind)].kitRule[r];
        return true;
    };
    world.streamTrees.setKit = [this](int h, const std::vector<int> &models) {
        if (h < 0 || h >= int(worked_.size())) return;
        // (a base carved to nothing has no kit: the copy stands -- as a lone whole -- until it is gone)
        worked_[size_t(h)].kit = models.empty() || models[0] < 0 ? std::vector<int>{} : models;
    };
    world.streamTrees.felled = [this, wp](int h) { fellStreamed(*wp, h); };
    world.streamTrees.toppleHive = [this, wp](int h, int bodySlot, float stumpTopM, Physics &ph, double nowMs) {
        toppleHive(*wp, ph, h, bodySlot, stumpTopM, nowMs);
    };
    world.streamTrees.speciesOfKind = [this](int kind) {
        const int k = snowCodeKind(kind);
        return (kind >= 0 && k >= 0 && k < int(kinds_.size())) ? kinds_[size_t(k)].species : -1;
    };
    // A FELLED TREE'S STUMP: its trunk collider stands only as tall as what is left
    world.streamTrees.isRockKind = [this](int kind) {
        const int k = snowCodeKind(kind);   // (a snowy stone is a stone)
        return kind >= 0 && k < int(kinds_.size()) && kinds_[size_t(k)].group == kRockGroup;
    };
    world.streamTrees.setColTop = [this](int h, std::vector<int16_t> &&colTop) {
        if (h < 0 || h >= int(worked_.size())) return;
        worked_[size_t(h)].colTop = std::make_shared<const std::vector<int16_t>>(std::move(colTop));
        ++worked_[size_t(h)].rev;
        rockNearDirty_ = true;   // the walk's snapshot again, this frame
    };
    world.streamTrees.setTrunkTop = [this](int h, float topM) {
        if (h < 0 || h >= int(worked_.size())) return;
        const int s = worked_[size_t(h)].slot;
        if (s < 0 || size_t(s) >= trunks_.size()) return;
        Trunk &t = trunks_[size_t(s)];
        // topM is over the MODEL's base, which is planted kPlantVox (5) voxels under the trunk's ground (fill)
        t.top = std::min(t.top, std::max(t.y, t.y - 5.0f * VOXEL_M + topM));
    };
}

}  // namespace v2
