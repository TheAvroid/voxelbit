// ---------------------------------------------------------------------------
// treestream.h -- THE LIDAR TREES, STREAMED BY REGION (user 2026-10-09: "Bring
// back the tree models. Give each region a block of tree instance slots, filled
// and freed as you move. Rebuild the TLAS once per region change").
//
// The trees are the strip's lidar crowns (forest.vbtrees: x, z in the DEM's own
// sample grid, height, crown radius), bucketed into kRegionM squares at load.
// Every region within kRadiusM of the eye is ACTIVE and owns one contiguous
// block of the World's tree band (kSlots slots, first-fit); a region that
// leaves gives its block back. Each tree is drawn as the nearest of pinegen's
// 50 live pines by height and crown, standing on the streamed ground
// (ClipGround), turned a quarter by its own hash. The band changes only when a
// region comes or goes (or the origin re-bases): one top-level rebuild then.
// ---------------------------------------------------------------------------
#pragma once
#include <array>

#include "world/world.h"
#include "world/world_wind.h"   // TreeStream::sway reads the Flow wind
#include "world/place.h"        // westSlope: which place the slope is

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace v2 {

struct ClipGround;
struct CanopyCrown;

struct TreeStream {
    static constexpr float kRegionM = 256.0f;
    // DOUBLED AGAIN (user 2026-10-24: "I want to double the render distance of the trees"): the slots x4 (the band was
    // full at 1,581 m on Tahoe's densest lidar -- see radius_), so the radius doubles with them, and the cap with it
    // (9600 since 2026-10-30: only a cap -- the density sets the radius; V2_TREE_SLOTS x4 lets it double for the no-LOD A/B)
    // (12000 since 2026-11-12 -- user: "double the tree distance" from ~5 km: Tahoe's density at run.bat's 4x slots asks
    //  10.25 km, over the old 9600)
    static constexpr float kRadiusM = 12000.0f;   // a region whose middle is within this is drawn (doubled 2026-10-09, 10-24)
    // ...AS FAR AS THE SLOTS GO (the Kebler prototype, 2026-10-10): its lidar is
    // ~170 crowns a hectare -- 2400 m of it is ~3 M trees, six times the band. The
    // radius is set at load from the density (radius_, V2_TREE_RADIUS overrides).
    float radius_ = kRadiusM;
    uint32_t farReserve_ = 0;   // ...or, thinned, what the far structure is sized for once (update -> World::setFarTreeReserve)
    uint32_t farResEff_ = 0;    // ...what the thinning holds the far trees to: the reserve, or less to fit the background build's (update)
    uint32_t allCrowns_ = 0;   // every crown of the map, when they all fit the band (World::setFarTreeReserve)
    // THE FAR TREES THINNED (thin_far, 2026-11-13): past thinR_ a tree region draws every step-th record, step = 2^b with
    // b = round(kThinP * log2(d / thinR_)), d its middle's distance; 0 = off (every region whole, or the disc)
    float thinR_ = 0.0f;
    // (2: a pixel's trees about level with distance -- 1.5 drew 3.1 M on dia50 and left the 12 GB card no room, user
    //  2026-11-13: "why is the game running so poorly now")
    static constexpr float kThinP = 2.0f;
    static constexpr int kThinMaxB = 8;
    // THE THINNING IN QUARTER STEPS, ON STABLE SLOTS (user 2026-11-21, a video flying over the forest: "look at the tree
    // shadows... how the dissapear and reappaer" -> "would this be lod shadows?"): a far region drew every 2^b-th record,
    // its slot j holding record j * 2^b -- so a change of b moved EVERY slot to another tree (a region thinned 4 -> 2 kept
    // records 0..n/2 at once, the rest of its trees and their shadows gone until the far structure's next build took the
    // added slots, up to 6 s later), and half the region's trees came or went in one frame, each left one ~1.4x wider.
    // Now a region draws the first K of its records in a fixed shuffled order (thinRecord) -- a change only adds or drops
    // slots at the END -- and K moves in quarter steps of the same curve (kThinLevels a halving: ~16% of them at a time,
    // the kept ones widened by a quarter step). A step is coded 1 (whole) or kThinCode0 + L, L quarter steps in
    int treeStepAt(double d, int cur) const;   // the step for a region d m off that has cur now (0: not drawn)
    static constexpr int kThinLevels = 4, kThinCode0 = 1000;
    static int thinLevel(int step) { return step <= 1 ? 0 : step - kThinCode0; }
    static double thinFactor(int step) { return step <= 1 ? 1.0 : std::exp2(double(thinLevel(step)) / double(kThinLevels)); }
    static int thinKeep(int n, int step) { return step <= 1 ? n : std::max(1, int(std::ceil(double(n) / thinFactor(step)))); }
    // ...the shuffled order: a golden-ratio stride through the region's n records (coprime with n), the same for every K
    static uint64_t thinStride(int n) {
        if (n <= 1) return 1;
        uint64_t s = uint64_t(std::llround(double(n) * 0.6180339887)) % uint64_t(n);
        if (s == 0) s = 1;
        const auto gcd = [](uint64_t a, uint64_t b) { while (b) { const uint64_t t = a % b; a = b, b = t; } return a; };
        while (gcd(s, uint64_t(n)) != 1) s = s + 1 < uint64_t(n) ? s + 1 : 1;
        return s;
    }
    static int thinRecord(int j, int n, uint64_t stride) { return n <= 1 ? j : int((uint64_t(j) * stride) % uint64_t(n)); }
    float thinFrom() const { return thinR_; }
    // THE FOREST'S COVER for the far ground (load): 0..255 a kCoverCellM square, row z, from (coverX0_, coverZ0_) WORLD m
    static constexpr double kCoverCellM = 32.0;
    std::vector<uint8_t> coverMap_;
    int coverW_ = 0, coverH_ = 0;
    double coverX0_ = 0.0, coverZ0_ = 0.0;
    // 4x the area: 4x the slots (x4 again 2026-10-24: twice the distance). V2_TREE_SLOTS=<n> (2026-10-30, user: "double
    // the tree render distance again ... compare lod trees against no lod trees"): a MEASURING switch -- 8388608 draws
    // every model twice as far again, the no-LOD side of that comparison (the band's arrays are all sized from it)
    static int slotsFromEnv() {
        const char *e = std::getenv("V2_TREE_SLOTS");
        // (5767168 BY DEFAULT since 2026-11-01 -- run.bat's own, user: "make sure player.bat is up to date": the players'
        //  build cannot be handed an environment variable by the launcher, and its trees stopped at half run.bat's distance.
        //  Was 2097152)
        return e && std::atoi(e) > 0 ? std::atoi(e) : 5767168;
    }
    inline static const int kSlots = slotsFromEnv();
    static constexpr int kFillsPerUpdate = 6;      // regions filled a frame, nearest first (a 256 m step brings ~60)
    uint32_t regionTick_ = 0, lastPublish_ = 0;
    double fillAvgMs_[8] = {1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0};   // a region's fill, ms, by layer (the frame's slice -- update)    // see update: the regions' slots go up every kRegionEvery-th frame
    std::vector<std::pair<int, int>> pendDirty_;   // ...written since, not yet handed to the World
    bool pendAll_ = false;

    // -- THE LIDAR SHRUBS (the Kebler prototype, 2026-10-10, user: "what about the
    //    bushes from the lidar?"): <name>.vbshrubs (tools/lpc2trees --layer shrubs),
    //    a second layer streamed the same way to a shorter radius (V2_SHRUB_RADIUS,
    //    600 m), drawn as shrubgen's Colorado set by LANDFIRE's type there. Its slots
    //    come FIRST in the band (so a band with no shrubs costs nothing): call this
    //    BEFORE load().
    // (x3 THE DISTANCE, 2026-11-28 -- user 2026-11-28: "on earth.bat I need you to make mushroom, plants, and flowers appear at a distance. Try to triple the current render distance": the radius is the slots' to give (loadShrubs:
    //  sqrt(0.8 x slots / densest)) -- dia100 held 441 m on 65536 -- so x9 slots for x3, 1323 m there; the cap 600 -> 1800 m)
    static constexpr int kShrubSlots = 589824;
    // V2_SHRUB_SLOTS=<n>: a MEASURING switch -- the shrub layer's slots (2026-10-11, the perf pass)
    static int shrubSlots() {
        static const int n = std::getenv("V2_SHRUB_SLOTS") ? std::max(256, std::atoi(std::getenv("V2_SHRUB_SLOTS"))) : kShrubSlots;
        return n;
    }
    static constexpr float kShrubRadiusM = 1800.0f;   // (600 until 2026-11-28 -- see kShrubSlots)
    // -- v1.6's FLOWERS (the Lake Tahoe build, 2026-10-10, user: "can you redo the
    //    flowers. v1.6 flowers were fine"): plantgen's six real models -- shooting
    //    star, pussypaws, penstemon, lupine, mule's ears, paintbrush -- instanced on
    //    the ground as v1.6 did, not coloured tips on grass blades. The lidar cannot
    //    see a flower, so each 256 m region grows its own when it first comes near,
    //    from the cover: the green meadows thickest, the aspens' floor, the dry
    //    meadows, the odd sunny opening in the woods -- in colonies of one or two
    //    kinds (genFlowers). Their slots lead the band; call this FIRST.
    // (x4, 2026-11-22 -- user, a shot of bushes that "spawned in really late": a region here is ~10,000 plants now -- the
    //  understory, the floor's cones, sticks and apples joined the flowers -- and near a region's corner FOUR are wanted
    //  (the nearest-point rule, 140 m), ~40,000 against 32,768: the fourth found no block and stood bare until you had
    //  walked far enough for another to be let go, then came in at your feet. 131,072: four regions of up to 32,000)
    // (x3 THE DISTANCE, 2026-11-28 -- user 2026-11-28: "on earth.bat I need you to make mushroom, plants, and flowers appear at a distance. Try to triple the current render distance": 140 -> 420 m -- the flowers, the understory, the floor's
    //  cones, sticks and apples. A region is wanted when its nearest point is in reach: ~4 regions at 140 m, ~16 at 420 m,
    //  so x4 the slots, 524,288 -- not x9: every slot is a TLAS instance whether it holds a plant or not)
    static constexpr int kFlowerSlots = 524288;
    static constexpr float kFlowerRadiusM = 420.0f;
    // -- THE BOULDERS AS BODIES (user 2026-10-11: "overhaul the rocks. they need to resemble rocks
    //    as their own bodies. currently they seem to just be glued to the flore") -----------------
    // <name>.vbboulders (tools/rock2boulders: every free-standing lidar rock -- its middle, long and
    // short side, heading, height), each drawn as the nearest-fitting of stonegen's boulder library
    // (generateBoulderLibrary), turned a quarter so its long side runs as the rock's does, its ground
    // line on the lowest ground under it; never swaying. The terrain keeps only the outcrops then
    // (<name>.vboutcrops -- ClipGround), and the walk stands on the bodies (rockTopVox). A layer of
    // its own after the trees' slots, streamed by region as they are. Call AFTER load().
    // (x3 THE DISTANCE, 2026-11-23 -- user: "3x the rock render distance and everything associated with it": 820 -> 2460 m,
    //  and the slots x9 with it -- the radius is the SLOTS' to give (loadRocks: sqrt(0.8 x slots / density)), which held
    //  dia100 at 361 m and sup10 at 486 m, so x9 slots is what lets every map reach x3. Was 131072 / 820 m)
    // (...AND x1.5 MORE, 2026-11-28 -- user 2026-11-28: "on earth.bat I need you to make mushroom, plants, and flowers appear at a distance. Try to triple the current render distance ... like the rocks as well": dia100 held 1082 m on 1,179,648 slots
    //  (its densest 2565 a hectare); x3 would want x9 the slots, 10.6 M, and the band's instance ids are 24 bits (16.7 M,
    //  DXR's InstanceID -- World treeBase_ + slot) with the trees' 5.8 M in it. x2.25 the slots: x1.5 the distance, ~1620 m)
    static constexpr int kRockSlots = 2654208;
    static constexpr float kRockRadiusM = 2460.0f;   // 3x where the terrain's own rocks end (clip levels 0..3, 819 m)
    bool loadRocks(const std::string &path, std::string *err);
    // -- THE FLY AGARICS (user 2026-10-11: "find me some high quality red mushrooms on the internet"
    //    -> "voxelize it and spread it around the pine forest" + "make sure it obeys foilage sway") ----
    // A real scan (diffdaff's, Salt Point CA; tools/bake_amanita.py) of a button, a mature plate and an
    // old one, baked to plantgen's three mushroom boxes: game/assets/foilage/amanita/amanita_<age>.vox
    // (V2_MUSHROOM_GEN=1: plantgen's grown fly agaric). The lidar cannot see a mushroom, so each region
    // grows its own when it first comes near -- from the lidar CONIFERS: the fly agaric lives on their
    // roots, so its troops fruit in arcs under a tree's drip line (genMushrooms). Their slots END the
    // band: call this LAST (after loadRocks). Sway: the plants' wind (sway), off with it.
    // ...REPLACED THE SAME DAY (user: "could you actually just procedurally generate organic red mushroom
    // with lots of variety between them" + "also generate brown mushrooms as well"): plantgen's plShroomRaw
    // -- fly agaric, spring king, slippery jack, honey tuft, many variants each by age (genMushrooms).
    // (x3 THE DISTANCE, 2026-11-28 -- user 2026-11-28: "on earth.bat I need you to make mushroom, plants, and flowers appear at a distance. Try to triple the current render distance": 160 -> 480 m, ~4.5 regions -> ~19.5: x4 the slots)
    static constexpr int kMushSlots = 65536;
    static constexpr float kMushRadiusM = 480.0f;
    void enableMushrooms(const std::string &dir);
    // THE CAVES' DUG GROUND (world/app_cave.cpp -- user 2026-10-26: "you have rocks floating at the cave entrance"): those
    // columns are taken down to the cave's floor, and a boulder, plant or stick stood on the DEM's height over them -- in
    // the air over the mouth. Columns [i0, i0 + w) x [j0, j0 + d) of 10 cm, mask nonzero = dug; nothing streamed stands
    // with any of its footprint on one (fill), and the regions already filled are filled again (update).
    void addNoPlace(int64_t i0, int64_t j0, int w, int d, std::vector<uint8_t> &&mask);
    // ...TAKEN AWAY (the cave streamed out): the mask cornered at (i0, j0) gone, the regions over it filled again whole
    void removeNoPlace(int64_t i0, int64_t j0);
    // v1.6's MUSHROOM BOUNCE (user 2026-10-11: "make sure to also import the mushroom bounce mechanics
    // from v1.6"): every drawn mushroom within radiusM of WORLD (wx, wz) as v1.6's world_far made one --
    // standable, BOUNCY, its own voxel tops (colTop) the surface -- appended to `out`, LOCAL metres.
    // The walk's landing then throws you up, the chain compounding (Player::kBounceGain).
    void mushroomsNear(double wx, double wz, float radiusM, double originX, double originZ, std::vector<Solid> *out) const;
    // the tallest rock body's top over WORLD (wx, wz), 10 cm voxels above the datum -- INT_MIN for none.
    // Any thread: it reads a snapshot of the rocks round the eye (update rebuilds it).
    int rockTopVox(double wx, double wz) const;
    // ...and its GROUND LINE there: where a boulder stands on the column, the lowest of their ground lines (their
    // corner y plus the voxels sunk under it), 10 cm voxels above the datum (INT_MAX: none) -- ClipGround::bodyBaseVox
    // workedOnly: a boulder you have CUT only -- the walk's (a whole one's top stands over its lump; where the lump
    // pokes out past the stone, the lump stays the ground the eye sees: user 2026-10-13 "I fell right through the terrain")
    int rockBaseVox(double wx, double wz, bool workedOnly = false) const;
    // ...and the lowest ground line of any boulder with stone within r m of the point, square (INT_MAX: none) --
    // where the physics' coarse height field steps down out of the way (World::groundPatch)
    int rockBaseNear(double wx, double wz, double r) const;
    // ...WHICH BOULDERS THE SNAPSHOT HOLDS over a WORLD box, as one number (their slots, mixed; 0 none), and how many
    // times the snapshot has been rebuilt -- the physics' ground patch re-samples when its boulders change
    // (ForestApp::maybeRebuildGroundPatch): it reads rockBaseVox, and a stale snapshot left the lidar's lump in it
    uint64_t rockSignature(double x0, double z0, double x1, double z1) const;
    uint32_t rockNearGen() const { return rockNearGen_; }
    void enableFlowers();
    // v1.6's BEEHIVES ON THE LIDAR TREES (user 2026-10-12: "import the ... bees ... from v1.6"): its
    // beehive.vox, hung on the trunk of one aspen in twenty -- v1.6 hung one in twenty birches -- and of
    // one tall conifer in kHiveConiferN, in the mushrooms' layer (genMushrooms: the same regions, the
    // same reach, no sway kit, nothing to stand on). Hidden with its tree (felled, or the trees off).
    // The bees (ai/bees.h) fly from hivesNear and forage the flowers bloomsNear finds.
    void enableHives(const std::string &voxPath);
    // THE CARROTS (user 2026-10-20: "make the carrot sway in the wind like everything else. also put them in groups of
    // 3-7 around the terrain. also make the green stem of the carrot match the grass strands of the terrain" ...
    // "have it where when the player left clicks the carrot, the player picks it up"): the user's carrot.vox, planted
    // as the flowers' seventh kind (kFlowerGroup + kCarrotFlower) -- so it streams and sways as they do -- in patches of
    // 3 to 7 (genFlowers). Call before the models are made.
    // ...AND THE ONIONS (user 2026-10-20: "can you also add onions around the map just like you did carrots. apply all
    // the mechanics to the onion as you did the carrot") -- the eighth kind, kCarrotFlower + kVegOnion. A VEGETABLE is
    // one of these (kVegCarrot, kVegOnion): the same patches, sway, grass-green stalk and pulling up.
    static constexpr int kVegCarrot = 0, kVegOnion = 1, kVegKinds = 2;
    // ...AND THE APPLE ON THE FOREST FLOOR (user 2026-11-21: "let the player pick up the apple by right clicking"):
    // takeVeg answers kVegApple for one (an understory record, plantOf == kApples) -- not a vegetable kind, no patch
    static constexpr int kVegApple = 2;
    void enableVeg(int veg, const std::string &voxPath);
    void enableCarrots(const std::string &voxPath) { enableVeg(kVegCarrot, voxPath); }
    static constexpr int kCarrotFlower = 6;   // the first vegetable's flower slot; the onion's is 7
    // the vegetable along the ray from `eye` (local) within reachM, taken out of the ground for good (this session):
    // which one (kVeg*, -1 none) and where it stood (local, its middle at the ground)
    int takeVeg(World &world, const Vec3 &eye, const Vec3 &dir, float reachM, Vec3 *at);
    // ...and a blow on the foliage or a flower along that ray (a fist, a tool, a round -- user 2026-11-23): the nearest
    // understory plant or flower knocked out for the session; where it stood (local, its middle) and how far, or false
    bool cutPlant(World &world, const Vec3 &eye, const Vec3 &dir, float reachM, Vec3 *at, float *dist);
    // THE FLOWER LAYER'S PLANT THE RAY MEETS FIRST, as a bush to bite (Solid::toolOnly, as shrubsNear's): an understory
    // plant or a flower (not a picking), from `eye` (local) within reachM -- its solid and the distance to its box
    bool plantAlong(const Vec3 &eye, const Vec3 &dir, float reachM, Solid *so, float *dist) const;
    // ...and the nearest one of a kind standing, local (the /tp)
    bool nearestVeg(int veg, const Vec3 &from, Vec3 *at) const;
    // THE FOREST FLOOR'S STICKS CATCH (user 2026-12-03: "theres a 10% chance the spark catches the thing on fire. have it
    // only work on sticks for now"): the understory stick (plantOf == kSticks) whose middle is nearest a LOCAL point within
    // r m across -- where it lies (local, its middle at the ground) and its record's world x / z, its key; false none
    bool stickNear(const Vec3 &p, float r, Vec3 *mid, float *wx, float *wz) const;
    // ...and that stick burned away, for the session (gCarrotPicked, as a pulled carrot) -- false if it is no longer out
    bool burnStick(World &world, float wx, float wz);
    void hivesNear(double wx, double wz, float radiusM, double originX, double originZ, std::vector<Vec3> *out) const;
    // -- SPIDER WEBS ON THE LIDAR TREES (user 2026-10-13: "add spider webs to the world. with one spider in each of
    //    them. find my spider in my vox files" -- the way to get STRING) ------------------------------------------
    // One grown orb web (webModel: a frame on the bark and the ground, spokes, two rings) with the user's spider
    // (game/assets/life/spider.vox, its biggest piece) at the hub, on one tree in kWebTreeN of kWebMinH or more, in
    // the mushrooms' layer as the hives are: its edge against the trunk's bare side, its anchor on the ground.
    // Hidden with its tree. ONE BLOW BREAKS IT into pieces as a felled tree breaks (user 2026-10-13: "have it break
    // apart into peices when the player hits it just once"): breakWeb, its worked state (kWebIdBit, genKind 4) keeping
    // it gone; and every piece of it the memory takes is STRING (World::setWebSilkModel) -- the bow's.
    void enableWebs(const std::string &spiderVox);
    // NO PEAK SNOW ON THIS MAP (its highest ground well under the snow line -- ClipGround::mapMaxAsl): the trees' always-white
    // peak copies are not grown (generateModels) -- nothing would ever wear one
    bool noPeakSnow = false;
    struct Web {
        float x = 0, z = 0, y = 0;   // the model's corner, LOCAL metres (the slot's), and its bottom
        uint8_t turn = 0;            // the slot's quarter turn: the model's +x (out from the bark) is (c, -s)
        float w = 0, h = 0, d = 0;   // out from the bark, up, thick -- metres
        int64_t k = 0;               // its region and index there
        int32_t i = -1;
        int silk = 0;                // its silk voxels -- the string it gives
    };
    void websNear(double wx, double wz, float radiusM, double originX, double originZ, std::vector<Web> *out) const;
    // is LOCAL point p within padM of the web's threads' triangle (bark edge, bridge, lower line)
    static bool webHolds(const Web &w, const Vec3 &p, float padM);
    // ONE BLOW BREAKS IT (World::shatterWeb): into a felled tree's loot pieces, its slot gone for good (its worked state,
    // fellStreamed). False if it could not be broken now.
    bool breakWeb(World &world, Physics &ph, const Web &w, double nowMs);
    // THE SPIDER ON IT (ForestApp::tickSpiders): the web's walkable cells -- its silk and the hub -- webMaskW (u, out
    // from the bark) by webMaskH (v, up), u + v * W; the hub cell it rests on; its two parts' models (-1: none)
    std::vector<uint8_t> webMask;
    int webMaskW = 0, webMaskH = 0, webHubU = 0, webHubV = 0;
    int spiderBodyModel = -1, spiderLegModel = -1;
    void bloomsNear(double wx, double wz, float radiusM, double originX, double originZ, std::vector<Vec3> *out) const;
    bool loadShrubs(const std::string &path, double offX, double offZ, std::string *err);
    // forest.vbtrees: world = file + (offX, offZ)
    bool load(const std::string &path, double offX, double offZ, std::string *err);
    // the pine models (pinegen), once
    void loadModels(World &world);
    // ...IN TWO HALVES (the 3D loading screen, user 2026-10-14): every model's VOXELS, grown on any thread
    // (generateModels: pure CPU, reads only what load/loadShrubs/enable* set), and then put into the world in
    // the same order as ever (loadModels(world, gen) -- so every colour and model index is what it was)
    struct GenBoulder {
        VoxModel model;
        float len = 0, wid = 0, high = 0;
        int ground = 0;
        bool alongY = false;
        bool desert = false;   // one of the desert's volcanic stones (world/desertstone.h), not the Sierra's granite
        bool basalt = false;   // one of the oasis's Kualoa lava rocks (world/basaltgen.h)
    };
    struct ModelGen {
        std::vector<VoxModel> pines, snowy, peak, aspens, coShrubs, sgShrubs, flowers;
        std::vector<VoxModel> under;   // the understory's (understorygen.h), in its own order: species = the index
        std::vector<VoxModel> desertTrees, desertCacti, desertShrubs;   // desertgen's three sets (the desert's crowns)
        std::vector<VoxModel> oasisPalms, oasisBroad;   // the oasis's: palmgen's live slots, islandgen's broadleaves
        std::vector<int> aspenSlot;                 // birchgen slot of each aspen
        std::vector<std::vector<VoxModel>> pineGrow, aspenGrow;   // each tree's growth stages, smallest first (growStages)
        std::vector<GenBoulder> boulders;
        std::vector<std::vector<VoxModel>> mush;    // per species
        std::vector<std::string> mushErr;
        bool hiveOk = false;
        VoxModel hive;
        std::string hiveErr;
        bool spiderOk = false;
        std::vector<VoxModel> spider;
        std::string spiderErr;
        bool webOn = false;
        VoxModel web;
        int webSilk = 0, webHubU = 0, webHubV = 0;
        double ms = 0.0;                            // how long the growing took
    };
    ModelGen generateModels() const;
    void loadModels(World &world, ModelGen gen);
    // ...AND THE SECOND HALF A FEW MILLISECONDS A FRAME (the boot's 3D loading screen): beginModels takes the grown
    // models, stepModels puts them in -- in loadModels' own order -- until budgetMs has gone, true once all are in
    // (the sway kits too). update / grassUpdate / weedUpdate / sway wait for it (modelsLoading).
    void beginModels(World &world, ModelGen gen);
    bool stepModels(World &world, double budgetMs);
    bool modelsLoading() const { return reg_ != nullptr; }
    float modelsProgress() const;
    // THE FAR FOREST'S CROWNS (ClipGround::canopyCrowns, 2026-10-11): every lidar crown in a
    // WORLD rectangle. Read-only over the regions load() made, so the clipmap's worker may ask.
    void canopyIn(double x0, double z0, double x1, double z1, std::vector<CanopyCrown> *out) const;
    // Once a frame: regions in and out by the eye (LOCAL) and the ground's origin;
    // true when the band changed (the World rebuilds the top level)
    bool update(ClipGround &ground, const Vec3 &eye, World &world);
    // A STREAMED MAP'S TREES AND SHRUBS BY 5 km SQUARE (world/mapstream.h; user 2026-10-28): the world point the squares
    // round it are fetched first -- set before load(), the eye's after (update)
    void setStreamCenter(double wx, double wz) { secX_ = wx, secZ_ = wz; }
    ~TreeStream();

    bool ok = false;
    float radius() const { return radius_; }
    float thinRadius() const { return thinR_; }   // where the far trees start being thinned (0: they are not)
    // -- THE TRUNKS ARE SOLID (the Kebler prototype, user 2026-10-10: "your running
    //    into trees by the way") -- every drawn tree's trunk as a v1.6 Solid: a disc
    //    ~1.2% of its height across (8..60 cm), standing to half its height (the
    //    crown above walks through, as v1.6's leaves do). An 8 m grid of the drawn
    //    trees, kept with their regions, so a 6 m ask looks at a handful.
    // the trunks within radiusM of WORLD (wx, wz), appended to `out` in LOCAL metres
    // THE BOULDERS AS SOLIDS for a shot or a blow (user 2026-10-12: "the bullet needs to take chunks out of
    // everything, not just trees"): every boulder drawn within radiusM, carvable as a tree is (its own copy,
    // World::carveStreamTree) -- for the swing's and the shot's world only: the walk stands on rockTopVox
    void rocksNear(double wx, double wz, float radiusM, double originX, double originZ, float datumY,
                   std::vector<Solid> *out) const;
    // /treeprobe: every streamed tree within radiusM printed (its kind, model, kit), the tallest's trunk
    // returned (WORLD m, its top above the datum) -- false if none
    bool probe(double wx, double wz, float radiusM, float *tx, float *tz, float *ty, float *ttop) const;
    // (a test's hand -- /treeslot) the nearest drawn pine grown from pinegen slot `slot` within radiusM: where, its foot, height
    bool findSlot(double wx, double wz, float radiusM, int slot, float *tx, float *tz, float *ty, float *hM) const;
    // ...and which pinegen slot a kind was grown from (-1: not a pine)
    int kindGenSlot(int kind) const {
        return (kind >= 0 && kind < int(kinds_.size()) && kinds_[size_t(kind)].genKind == 0) ? kinds_[size_t(kind)].genSlot : -1;
    }
    // THE ASSET EDITOR'S TREES (user 2026-10-23: "setup trees on the asset editor instead of the toucan"): every tree
    // kind (the conifers and the aspens, kinds_ order), its whole model, its size in voxels (world axes, sy the height)
    // and a name. Empty until the boot's models are in (modelsLoading).
    struct DeckTree {
        int model = -1;
        int sx = 0, sy = 0, sz = 0;
        float hM = 0.0f;
        int groundVox = 0;   // a boulder's: its buried rows under the deck's top (the tree's 0)
        int slot = -1;       // V2_DECK_ALL: no model of the map's -- the slot deckVoxels grows (model -1 until then)
        bool sways = true;   // leans in the wind on the deck (deckLean) -- a boulder does not
        const char *name = "";
        // ITS CROWN KIT (user 2026-10-29: "the foilage isnt moving right in the asset editor"): the wood's Kind::kitBase
        // and pieces -- the still base in the tree's place, the crown's pieces each fluttering on its own (deckLean).
        // A grown tree's is cut for it (deckKit) and let go with it. kitBase -1: none, the whole tree leans as one.
        struct Piece {
            int model = -1;
            int ox = 0, oh = 0, oz = 0;   // voxels, in the world model's axes (Kind::Piece)
            float f = 1.2f, ph = 0.0f;    // its own flutter
        };
        int kitBase = -1;
        std::vector<Piece> kit;
    };
    std::vector<DeckTree> deckTrees() const;
    // THE FAR FOREST'S HAND-OFF (user 2026-10-30: "the further out tree band just instantly appears ... sometimes it loads
    // and then unloads itself and then loads again"): the regions whose MODELS ARE IN, a kFilledN-square map round world
    // (wx, wz) -- *rx0, *rz0 its corner region -- and the radius out to which every wanted region is in. The canopy
    // columns stand on a region until its models are in (TraceGround gTexCanopyUp), not by distance: at the radius's edge
    // a region entered the disc (canopy off) a few frames before its trees were filled (nearest first), and stood empty
    static constexpr int kFilledN = 64;
    void filledMap(double wx, double wz, std::vector<uint32_t> *out, int *rx0, int *rz0, float *filledR) const;
    static VoxModel deckVoxels(int slot);
    static bool deckScans();   // asset.bat's [L] switch: the scanned Douglas-firs in the line-up (V2_DECK_SCANS -- deckTrees)
    // a deck tree grown from vm (deckVoxels) its crown kit, cut as the wood's are (cutKit; false: none -- no crown)
    static bool deckKit(World &world, const VoxModel &vm, DeckTree *d);
    // a boulder's TreeId lives apart from the trees' (its region key with this bit): one worked-tree table for both
    static constexpr int64_t kRockIdBit = int64_t(1) << 62;
    // ...and a shrub's, the same way (user 2026-10-13: "shrubs should be hittable though?")
    static constexpr int64_t kShrubIdBit = int64_t(1) << 61;
    // ...and a spider web's (user 2026-10-13: "let me take chunks out of the spider web")
    static constexpr int64_t kWebIdBit = int64_t(1) << 60;
    // ...and the flower layer's plants, bitten as bushes (user 2026-11-24: "when hitting this fower/bush it instantly
    // dissapears... it should only take a chunk out like everything else"): the last of the four top bits
    static constexpr int64_t kFlowerIdBit = int64_t(uint64_t(1) << 63);
    // ...ON A KEY WITH ROOM FOR THEM (user 2026-10-14: "a tree falling, creating a copy of itself and breaking into chunks
    // while a copy stays behind ... this has been a persistent issue for a while"): key() puts the region's x, SIGNED, in
    // the top half -- every region west of x 0 (all of Tahoe's play) already had bits 60..63 set, so a tree, the boulder,
    // the bush and the web of the same index in its region were ONE worked thing. A bush's region filling again (a walk
    // took it out and back in) moved the tree's handle onto the bush's slot: the fell hid the bush, the tree stood on.
    // An id's key is the region's with its top four bits cleared, then the layer's bit; regionOfId gives the region back.
    static constexpr int64_t kIdTopBits = int64_t(0xF) << 60;
    static int64_t idKey(int64_t region, int64_t layerBit) { return (region & ~kIdTopBits) | layerBit; }
    static int64_t regionOfId(int64_t idk) { return int64_t(uint64_t(idk) << 4) >> 4; }   // (bit 59 is the sign again)
    // A SNOWY PINE'S KIND, as World sees it (kindOf, Solid::modelIndex): its kinds_ index with this bit -- baseModel,
    // regen and the chips' colours then mean the snow-dressed copy (user 2026-10-13: "when hitting a tree/baby tree with
    // snow on it, the snow dissapears immediatly")
    static constexpr int kSnowKindBit = 0x4000;
    // ...AND HOW DEEP ITS SNOW HAS GROWN (user 2026-10-19: "it needs to accumulate the snow like the terrain does. same
    // system"): every dressed kind wears kSnowStages copies, each column's snow coming in at its own moment as the cover
    // rises (snowDress -- the ground's snowPileRows rule); the stage rides in bits 10..13 of a snowy kind's code (so a
    // kind with snow is one under 1024). 8, not 4 (user 2026-10-19: "THERE ARE still some trees that are accumulating
    // snow instantly"): a quarter of a big pine's snow came in one swap
    // ONE, since the voxels themselves come one at a time (user 2026-10-19: "it needs to be one snow voxel at a time
    // accumulatively"): every kind wears ONE fully dressed copy as soon as snow lies, and the tracer shows each of
    // its snow voxels once the cover passes that voxel's own moment (treeSnowHidden in TraceRadiance.slang)
    static constexpr int kSnowStages = 1, kSnowKindMask = 0x03FF;
    // ...and the PEAKS' always-white copy rides as stage 1 (peakModel_): a hit regrows it as it was, its snow all there
    static constexpr int kPeakStage = 1;
    static int snowCode(int kind, int stage) { return stage < 0 ? kind : (kind | kSnowKindBit | (stage << 10)); }
    static int snowCodeKind(int code) { return code & kSnowKindMask; }
    static int snowCodeStage(int code) { return (code & kSnowKindBit) ? ((code >> 10) & 15) : -1; }
    // THE SHRUBS AS BUSHES for a blow (Solid::toolOnly: every tool and the fist take a bite, the walk goes through):
    // every drawn shrub within radiusM, carvable as a tree is -- for the swing's world only (wideWalkWorld)
    void shrubsNear(double wx, double wz, float radiusM, double originX, double originZ, std::vector<Solid> *out) const;
    // is that plant slot open as its kit now -- and on a bitten one's own (/chiptest report)
    bool plantKitOpen(int slot, bool *own) const {
        const auto t = open_.find(slot);
        const auto it = shrubOpen_.find(slot);
        const bool open = t != open_.end() || it != shrubOpen_.end();
        if (own) {   // on a bitten one's own kit (Worked::kit) -- whose base may still be the kind's, if the bite missed it
            const int h = findHandle(slot);
            const int base = t != open_.end() ? t->second.base : it != shrubOpen_.end() ? it->second.base : -2;
            *own = open && h >= 0 && !worked_[size_t(h)].kit.empty() && worked_[size_t(h)].kit[0] == base;
        }
        return open;
    }
    bool isMushroomKind(int kind) const { return kind >= 0 && kind < int(kinds_.size()) && kinds_[size_t(kind)].genKind == 5; }
    void trunksNear(double wx, double wz, float radiusM, double originX, double originZ, float datumY,
                    std::vector<Solid> *out) const;
    // ...THE WHOLE TREE, for the perched birds (2026-10-10, the hummingbird): each drawn
    // pine as a Solid with its model's column tops, corner and turn (solidColumnTop) and
    // its full height -- not for collision, which keeps trunksNear
    void crownsNear(double wx, double wz, float radiusM, double originX, double originZ, float datumY,
                    std::vector<Solid> *out) const;
    // -- THE WIND IN THEM (2026-10-10, user: "can you also port v1.6 wind from nvidia flow") --
    // v1.6's tree sway, for the streamed wood: every drawn tree within kSwayM of the eye (every
    // species -- "all trees" means all of them -- to v1.6's 150 m), a spring per tree pushed
    // by the Flow wind sampled at its crown, plus the tree's own rock along the wind at
    // 0.30-0.55 Hz (slower the taller), the gusts arriving tree by tree as Flow carries them.
    // SMOOTH, the rule: the whole tree leans from its base (World::swayTrees), never steps.
    // Once a frame, before the refit; `eye` in LOCAL metres. V2_TREE_SWAY=0 turns it off.
    void sway(World &world, const Vec3 &eye, double originX, double originZ, float datumY, const WindField::View &wind,
              float dt);
    int swaying = 0;   // trees moved by the last sway
    // THE ASSET EDITOR'S TREE IN THE SAME WIND (user 2026-10-29: "wind doesnt seem to work on the trees in the asset
    // editor"): the lean (metres a metre, world x and z) a tree hM tall takes in the shared gust at the field's anchor --
    // sway()'s give and rock, so the deck's tree moves as the wood's do. 0 with the trees' sway switched off.
    // ...AND ITS CROWN PIECES' FLUTTER (t.kit): each piece's own shift, metres (world x and z), on top of the lean --
    // sway()'s open-kit flutter word for word. 0 with the sway off.
    void deckLean(const DeckTree &t, float dt, float *lx, float *lz, std::vector<float> *pieceX, std::vector<float> *pieceZ);
    // LIVE SWITCHES ([L]'s wind box, app_frame): the trees (their lean and crown kits), and the shrubs
    // and flowers. A group switched off has its kits closed and stands up straight the next frame.
    bool treeSwayOn = false, plantSwayOn = false;
    // WHICH LAYERS STREAM IN ([L]'s WORLD box, 2026-10-11): a layer not shown wants no region, so the
    // next update gives every one of its blocks back -- and fills them again when it is shown
    void setShown(bool trees, bool shrubs, bool flowers, bool rocks, bool mushrooms) {
        shown_[kTreeL] = trees, shown_[kShrubL] = shrubs, shown_[kFlowerL] = flowers, shown_[kRockL] = rocks;
        shown_[kMushL] = mushrooms;
    }
    // -- THE GRASS IN THE WIND, v1.6's WAY (2026-10-11, user: "implement the v1.6 grass sway
    //    approach") -----------------------------------------------------------------------
    // Every grass blade within kGrassR of the eye -- read off the clipmap's own level-0 texels,
    // so the very blades the ground draws -- is an INSTANCE in the GRASS POOL (the band's slots
    // after the piece pool): a 10 cm column of its length's model, leaning from its root in the
    // Flow wind (v1.6's downwind ripple under a gust envelope, and its own flutter) through
    // World::swayTrees like the trees. The walk leaves the disc's blades out (gClip8). Once a
    // frame, before sway(); `on` false clears it. Returns the disc for the tracer (local x, z,
    // radius; radius 0 = none).
    Falcor::float4 grassUpdate(ClipGround &ground, const Vec3 &eye, World &world, const Vec3 &prevailing, float dt,
                               bool on);
    int grassBlades = 0;   // instanced now
    // -- SEAWEED ON THE LAKES' BEDS (user 2026-10-14: "add seaweed to the water" -> "make the seaweed start on the floor
    //    of the lakes and grow upwards. give it foilage sway as well") -------------------------------------------------
    // Lidar cannot see under water (the vegetation-from-lidar rule's own exception), so the next measured thing places
    // it: the bed's DEPTH. Within kWeedR of the eye, on a kWeedCellM lattice, a clump stands where level 0's column is a
    // lake kWeedMinM..kWeedMaxM deep (the sunlit shelf weed grows on), in ~7 m patches (a hash noise), on the bed, never
    // reaching nearer than 0.3 m to the surface. One of plantgen's plSeaweed clumps per site (kWeedVariants by height);
    // the SEAWEED POOL holds them. It leans from its holdfast in the shared gust, slower and further than a shrub (sway
    // true: the [L] wind box). Once a frame, before sway(); `on` false (the water off) clears it.
    void weedUpdate(ClipGround &ground, const Vec3 &eye, World &world, float dt, bool on, bool sway);
    int weedPlants = 0;   // standing now
    // ...AND WHETHER THE DISC IS WHOLE (2026-10-14, user: "when teleporting ... the grass isnt generated in, and
    // then generates in in front of me"): a pick made before level 0 stood under the disc found no columns there,
    // and the walk leaves the disc's blades to the pool -- bare ground until the eye walked 1.5 m. A disc with
    // holes is picked again (4 a second) until it is whole; the teleport's curtain waits on this.
    bool grassReady() const { return !grassLive_ || !grassHoles_; }
    // THE HOE TOOK THE GRASS (user 2026-10-15: "the grass strands should dissapear instantly when the hoe tills ground
    // underneath it"): the swaying blades on the columns within rM of WORLD (wx, wz) out at once -- the pool only
    // re-picks every kGrassRecentreM walked, and level 0's texels (strand 0 on turned earth) come a job later -- and
    // never picked there again (grassGone_)
    void grassCut(World &world, double wx, double wz, float rM);
    // ...and back where the turned earth grew over (ClipGround::tillRevert): re-picked for a few seconds, until level 0
    // has the columns' blades again
    void grassRestore(const std::vector<uint64_t> &keys);
    // THE GROUND WAS DUG (user 2026-10-23: "when taking out of chunks of dirt, the grass strands float above it breifly
    // before dissapearing"): a blade is placed at its column's top ONCE, when picked, and the pool re-picks only every
    // kGrassRecentreM walked -- so the blades over a fresh hole stood at the old top, in the air, until you moved on.
    // Now the blades within rM of WORLD (wx, wz) go at once, and their columns are kept out of the pick while level 0
    // still holds the texel they had (the repaint comes a job later); a changed texel (or kGrassDugHoldS) lets the
    // column in again, at its new top, if it still grows a blade. Not the hoe's grassGone_: dug ground may grass over.
    void grassDug(World &world, ClipGround &ground, double wx, double wz, float rM);
    struct DugCol { uint32_t texel; float at; };
    std::unordered_map<uint64_t, DugCol> grassDug_;
    static constexpr float kGrassDugHoldS = 5.0f;
    float grassRepickUntil_ = -1.0f;
    // is a body of radius bodyM at WORLD (wx, wz) inside a trunk (the scripted walk)
    bool trunkAt(double wx, double wz, float bodyM) const;
    // -- THE TREES YOU WORK (user 2026-10-11: "import the chunking mechanics from the axe, pick, etc.
    //    then bring back the tree tilting mechanic. then when the tree falls break it up into chunks
    //    ... this was all done in v1.6, so just do a clean port") -----------------------------------
    // A tree is known by its region and its index in it, which outlive the slot it is drawn in. Once
    // hit it has a HANDLE: its own carved model (World::carveStreamTree) or felled (gone, its trunk
    // too) -- kept whenever its region streams back in (fill). World asks through World::streamTrees,
    // which loadModels hooks up. trunksNear's Solids carry the slot (decorSlot, owner
    // World::kStreamTreeOwner) and the model's placement, so the swing knows which tree it struck.
    // -- ...KEPT BETWEEN LAUNCHES (user 2026-10-13: "have the world remember the world we left behind") ---------------
    // A worked thing is known by (region key with its layer's bit, index): savedWork lists every one -- gone, or the
    // voxels taken out of it (World::streamHurtRemoved) -- and the ones loaded but not yet streamed in; restoreWork
    // hands the saved list back, and each is put back as its region fills (gone at once; a cut one regrown and cut
    // again on the next update).
    struct SavedWork {
        int64_t k = 0;
        int32_t i = -1;
        bool felled = false;
        std::vector<uint32_t> removed;
        bool hiveOff = false;   // (Worked::hiveOff) -- saved as "H" for a cut tree
        double plantS = -1.0;   // (Worked::plantS) a felled tree's sapling planted then (clockS); saved as "S", its seconds grown
    };
    void savedWork(World &world, std::vector<SavedWork> *out);
    // the regrowth's clock, seconds -- a monotonic clock, so the saved "seconds grown" is all a launch carries over
    static double clockS();
    // how long a sapling takes to be the tree again (V2_REGROW_S: shorter, for a test)
    static double regrowS();
    // THE TEST'S EYE ON A FELL (--fell-live): every tree slot drawn with its trunk within r of a WORLD point -- slot,
    // model, and whether that is the kind's own, its kit's base or a carved copy
    std::string drawnNear(double wx, double wz, float r) const;
    void restoreWork(std::vector<SavedWork> &&w);
    // [\]'s FRESH START (ForestApp::resetToFirstBoot, developer runs -- user 2026-10-21: "can you reset this as well",
    // the felled trees and the digs): everything worked this session forgotten -- felled, cut, carved, saplings, rocks,
    // webs, mushrooms -- and every region dropped, so update streams them all in again as the data has them, nearest
    // first, as at boot. The hoe's bare columns grow grass again, cut reeds stand, pulled vegetables are back.
    void forgetWork();
    // EVERY REGION OUT AND STREAMED IN AGAIN, ON THE GROUND AS IT IS NOW (the live watcher, user 2026-11-30: "theres floating
    // items in the current shot. fix" -- water rules changed in a running game cut the banks, and what stood on them stayed
    // at the old ground): as walking away and back does -- the worked state (felled, carved, kit) is kept
    void restreamAll();
    size_t workedCount() const { return workedOf_.size(); }   // (the things worked this session, standing or not)
    int handleForSlot(int slot);         // the tree drawn in this slot, a handle made if it has none
    int findHandle(int slot) const;      // ...or -1, making nothing
    bool regenVoxels(int kind, VoxModel *out) const;   // the kind's voxels again (pinegen / birchgen)
    void setTreeModel(World &world, int handle, int model);
    // THE FALLING SNOW ON THE PINES (user 2026-10-19: "DO NOT RECOLOR VOXELS TO WHITE" -- snow is voxels of its own):
    // `share` 0..1 how much snow has lain ([\\]'s snowLain_). Each pine on the band whose own threshold (a hash of
    // its TreeId, 0.15..0.85) it has passed wears its SNOW-DRESSED copy (snowModel_ -- pgSnowDressed: new voxels on
    // every surface open to the sky, nothing recoloured), one tree after another as it lies, back as it melts; a
    // swaying kit closes first (a snowy pine stands still, as the peaks' always have); a worked tree and a pine in
    // the peaks' own snow are left as they are. fill() takes the same rule for what streams in.
    // `full`: every slot looked at (new snowy copies have landed); otherwise only the slots whose turn the share has just
    // crossed since the last call (snowSharePrev_) -- a hash each, no lookups (2026-11-20: 40-50 ms a call, every 2 s)
    void setWorldSnow(World &world, float share, bool full = true);
    bool snowPending() const { return snowPending_; }   // its cap left plants to turn -- call again next frame
    // THE HIVES THAT CAME DOWN WITH THEIR TREES since the last ask (toppleHive), LOCAL metres, their middles -- the app
    // sends the bees at you from each (Bees::anger + Bees::swarm)
    std::vector<Vec3> takeHivesDown() {
        std::vector<Vec3> v;
        v.swap(hivesDown_);
        return v;
    }
    // ...AND THE WEBS (user 2026-10-21: "if the player knocks down a tree with a web, make sure they get the string voxels
    // stored" / "make sure the web comes down with the tree if the player fells it"): a felled tree's web, still drawn,
    // for the app to break as a blow would (breakWeb: its silk pieces fall and are absorbed as STRING, its spider drops)
    std::vector<Web> takeWebsDown() {
        std::vector<Web> v;
        v.swap(websDown_);
        return v;
    }
    void fellStreamed(World &world, int handle);
    // -- THE BEEHIVE GOES WITH ITS TREE (user 2026-10-14: "when knocking over a tree with a beehive, the beehive just
    //    floats and does not go with the tree") -- a fell that leaves a stump never called fellStreamed, so the hive
    //    hung on in the air. A hive above the stump's top (stumpTopM: metres over the model's base) is taken off its
    //    slot and made a body that RIDES the falling tree's body `bodySlot` (World::rideHive) until that comes apart;
    //    one on the stump stays.
    void toppleHive(World &world, Physics &ph, int handle, int bodySlot, float stumpTopM, double nowMs);
    // -- the measure (the app prints it with the clipmap's)
    int activeRegions = 0, activeTrees = 0, slotsUsed = 0, changes = 0;
    int activeShrubs = 0, activeFlowers = 0, activeRocks = 0, activeMushrooms = 0;
    int pendingRegions = 0;   // regions wanted round the eye and not filled yet, every layer (a respawn waits on 0)
    // ...AND WHILE THE LOADING SCREEN HIDES THE FRAMES, FILLED 8x FASTER (user 2026-10-25: "there was an inital hitch when
    // first starting the game within the first 5 seconds" -- the splash went at its cap with 94 regions still to come,
    // and they came in the player's first seconds): set by app_frame until the world is shown
    bool bootRush = false;
    double updateWorstMs = 0.0;

  private:
    struct Rec {
        float x, z, h, r;   // world metres; height and crown radius
        uint8_t group = 0;  // kConifer / kAspen, from the LANDFIRE map at the trunk (loadSpecies)
        uint8_t sp = 255;   // a conifer's SPECIES (pinegen's PgKind), from the same map (speciesAt); 255: any
                            // (a ROCK's: its long side's heading, 0..255 over a half turn)
        uint8_t aux = 0;    // a ROCK's short side over its long, 0..255 (the record's spare byte)
        uint8_t dense = 0;  // 1: left out where the wood is too thick (V2_DENSE_CAP -- load; the padding byte, Rec stays 20 B)
    };
    // THE SPECIES (the Kebler prototype, 2026-10-10): LANDFIRE's existing
    // vegetation type at each lidar crown picks the model set -- the aspen stands
    // get birchgen's quaking aspens, everything else pinegen's conifers
    static constexpr uint8_t kConifer = 0, kAspen = 1;
    // THE DESERT'S (v1.5's Sonoran plants, world/desertgen.h -- the makeshift desert, 2026-10-24): its trees and tall
    // cacti on the tree layer, its shrubs and small cacti on the shrub layer; Kind::species and Rec::sp = kDesertSp +
    // desertgen's DgSpecies
    static constexpr uint8_t kDesertTree = 2;
    static constexpr uint8_t kDesertShrubGroup = 30;
    static constexpr int kDesertSp = 100;
    // ...AND ITS OASIS (user 2026-10-25: "a small lush tropical island spot in the desert"; v1.7's Kualoa): Kualoa's
    // palms (world/palmgen.h: coconut, loulu, royal, hala -- 0..3) and broadleaves (world/islandgen.h: kukui, hau,
    // monkeypod, ironwood, 'ohi'a -- 4..8) on the desert's two groups, where the species map says oasis
    // (ClipGround::kOasisEvt); species = kOasisSp + that
    static constexpr int kOasisSp = 140;
    // a shrub's group: kShrubGroup + its shrubgen::CoSpecies
    static constexpr uint8_t kShrubGroup = 10;
    static constexpr uint8_t kSierraGroup = 20;   // + shrubgen::SgSpecies (v1.6's Sierra chaparral)
    // ...the CoSpecies past the first seven (the Sierra's own, 2026-10-25) take 31.. -- 20.. is the chaparral's, 30 the
    // desert's; still the shrub layer (layerOfGroup)
    static constexpr uint8_t kWestShrubGroup = 31;
    static constexpr int kCoFirstWest = 7;
    // ...and the North Cascades' four (shrubgen::kCoFirstPnw.., 2026-11-27) take 26..29: 31..39 are full, the Sierra's
    // chaparral ends at 25 and 30 is the desert's -- still the shrub layer
    static constexpr uint8_t kPnwShrubGroup = 26;
    static constexpr int kCoFirstPnw = 16;   // (= shrubgen::kCoFirstPnw -- checked in treestream.cpp)
    static uint8_t coGroup(int s) {
        return uint8_t(s < kCoFirstWest ? kShrubGroup + s
                       : s < kCoFirstPnw ? kWestShrubGroup + (s - kCoFirstWest)
                                         : kPnwShrubGroup + (s - kCoFirstPnw));
    }
    static int coSpeciesOfGroup(int g) {
        return g >= kWestShrubGroup && g < kFlowerGroup       ? kCoFirstWest + (g - kWestShrubGroup)
               : g >= kPnwShrubGroup && g < kDesertShrubGroup ? kCoFirstPnw + (g - kPnwShrubGroup)
               : g >= kShrubGroup && g < kSierraGroup         ? g - kShrubGroup
                                                              : -1;
    }
    static constexpr uint8_t kFlowerGroup = 40;   // + plantgen's flower slot (0..5), the carrot (6) and the onion (7)
    static constexpr uint8_t kMushGroup = 50;     // + plantgen's PlShroom species (Kind::species = the variant, by age)
    // THE UNDERSTORY (the ecological floor's phase 3, user 2026-11-17: "continue with the understory plants"): ferns,
    // huckleberry, beargrass, kinnikinnick and sedge (world/understorygen.h), in the flowers' layer -- streamed, swaying
    // and drawn as they are -- one group, Kind::species / Rec::sp = the model (understorygen::model's index). Laid by
    // genFlowers from the floor's wetness and the crowns' cover, every map one rule
    static constexpr uint8_t kUnderGroup = 48;
    // which layer a model group belongs to
    static constexpr uint8_t kRockGroup = 60;     // a boulder (generateBoulderLibrary)
    static constexpr uint8_t kHiveGroup = 58;     // v1.6's beehive, in the mushrooms' layer (enableHives)
    static constexpr float kHiveAspenP = 0.05f;   // v1.6: one birch in twenty
    static constexpr int kHiveConiferN = 40;      // ...and one conifer of 12 m or more in this many (400 left most
                                                  //  256 m regions with none -- 216 tall conifers in one at Tahoe)
    // SEASHELLS ON THE BEACHES (user 2026-10-31: "procedurally generate seashells on the beaches of various colors. do
    // orange, purple, and cyan seashells"): grown (shellModel, treestream.cpp) -- a scallop, a clam and a conch in each
    // of the three colours, species = shape * 3 + colour -- in the mushrooms' layer, laid on the beach class by genMushrooms
    static constexpr uint8_t kShellGroup = 59;
    static constexpr int kShellKinds = 9;
    static constexpr float kShellCellM = 3.0f;    // one try a cell this wide of beach...
    static constexpr float kShellP = 0.30f;       // ...this often a shell (~1 in 30 m2 of sand)
    bool shells_ = false;                         // their models are in (loadModels)
    // ICE SPIKES IN ANTARCTICA (place.h `arctic`, the island prototype -- user 2026-10-31: "ice spikes, etc, make it look
    // like antartica"): grown (iceSpikeModel) -- single spires and clusters, 2-9 m, pale blue ice over a deeper core --
    // in the mushrooms' layer (57: the old litter's free group), laid on Antarctica's ground by genMushrooms
    static constexpr uint8_t kIceGroup = 57;
    static constexpr int kIceKinds = 6;
    static constexpr float kIceCellM = 14.0f;     // one try a cell this wide...
    static constexpr float kIceP = 0.12f;         // ...this often a spike (~6 a hectare)
    bool ice_ = false;                            // their models are in (loadModels)
    static constexpr uint8_t kWebGroup = 56;      // a spider web (enableWebs), in the mushrooms' layer
    static constexpr int kWebTreeN = 34;          // one tree in this many holds a web (12 m+ only since 2026-10-21; V2_WEB_COUNT measured: ~40% of the picks hang in the boughs -> 420 = the old ~0.22 webs a region; six spots sampled at 420: 2.0 webs within 300 m, the old count -> 340 for the +25% -> 272, another +25% ("increase the webs by another 25%") -> 181, +50% ("increase the webs by another 50%") -> 40 -> 34, as common as the hives ("make the webs as common as hives": six spots at 40 counted 123 webs to 144 hives) -- user: "increase the spider web frequency by 25%") (was: of kWebMinH or more, conifer or
                                                  //  aspen -- 30 -> 60, "make the spider web twice as rare"; 60 -> 80, "decrease
                                                  //  the web frequency by another 25%"); since 2026-10-21 any tree of
                                                  //  kWebMinTreeH and any bush (kWebBushN), tuned to the same count
    static constexpr int kWebBushN = 9360;        // ...and one bush in this many (both tuned on what HANGS: the old rule's fill kept
                                                  //  ~1 pick in 20, the orb almost every one -- 2 webs within 300 m of the start
                                                  //  then, 24 at 155 / 780: x12)
    static constexpr float kWebMinTreeH = 12.0f;  // ONLY THE LARGER TREES (user 2026-10-21: "only have the spider webs in the larger trees.
                                                  //  avoid bushes and tiny trees"): the lidar crown AND the model drawn this tall
    // GROWN TREES ONLY (user 2026-10-13: "avoid putting webs on little trees" -- a 5 m pine's web hung in its low boughs):
    // the lidar crown AND the model drawn for it this tall, and the bark it touches a trunk (kWebBarkMinM..kWebBarkMaxM
    // out from the tree's middle -- less is a sapling's stick, more is a bough)
    static constexpr float kWebMinH = 12.0f;
    // A BEEHIVE'S TREE IS A GROWN ONE (user 2026-10-14: "try to avoid putting beehives on little baby trees"): a conifer
    // of 16 m or more (was 12), an aspen of 9 (was 6) -- by the lidar's height AND by the model fill draws for it
    static constexpr float kHiveMinTreeM = 16.0f, kHiveMinAspenM = 9.0f;
    static constexpr float kWebBarkMinM = 0.12f, kWebBarkMaxM = 0.8f;
    static constexpr float kWebLeafMinM = 0.9f, kWebLeafMaxM = 4.0f;   // a bough's reach -- where a tree's web hangs (fill)
    int webKind_ = -1, webSilk_ = 0;              // its kinds_ index, its silk voxels (loadModels)
    VoxModel webVox_;                             // its voxels, kept (regenVoxels, genKind 4)
    VoxModel hiveVox_;                            // the beehive's voxels, kept (toppleHive: it falls with its tree)
    int hiveKind_ = -1;                           // its kinds_ index (loadModels)
    static int layerOfGroup(int g) {
        return g >= kRockGroup ? kRockL : g >= kMushGroup ? kMushL : g >= kFlowerGroup ? kFlowerL : g >= kShrubGroup ? kShrubL : kTreeL;
    }
    bool sierra_ = false;   // the species map has the Sierra's codes (loadSpecies)
    static uint8_t desertTreeSpecies(float h, float r, uint32_t hash);   // a desert crown's plant (kDesertSp + DgSpecies)
    static uint8_t desertShrubSpecies(uint32_t hash);                    // ...a desert shrub's
    static const char *desertName(int species);
    static uint8_t oasisTreeSpecies(float h, float r, uint32_t hash);   // an oasis crown's (kOasisSp + ...)
    static uint8_t oasisShrubSpecies(float h, uint32_t hash);           // ...an oasis shrub's
    struct Kind {
        int group = kConifer;
        int species = -1;   // pinegen's PgKind for a pine; -1 otherwise
        int model = -1;
        float hM = 0.0f, rM = 0.0f;
        int sx = 0, sy = 0, sz = 0;
        std::vector<int16_t> colTop;   // the top of each (x, z) column, voxels (0 empty) -- crownsNear
        // a BOULDER's (generateBoulderLibrary): its footprint's long and short side, the voxels under
        // its ground line, whether its long side runs along the world's z
        float lenM = 0.0f, widM = 0.0f;
        int groundVox = 0;
        bool alongZ = false;
        bool desertStone = false;   // a boulder of the desert's own (GenBoulder::desert) -- drawn where desertAt
        bool basaltStone = false;   // ...of the oasis's (GenBoulder::basalt) -- drawn where oasisAt
        // THE SWAY KIT (v1.6's world_sway.cpp, for the streamed wood): the tree as a fixed
        // BASE -- the trunk, the lowest boughs, and a core up through the crown -- the full
        // model's size, so it takes the tree's own slot; and the rest of the crown cut into
        // <= kKitPieces blocks, each its own model at a voxel offset (x, height, z) in it
        struct Piece {
            int model = -1;
            int ox = 0, oh = 0, oz = 0;   // voxels, in the world model's axes
            float f = 1.2f, ph = 0.0f;    // its own flutter
        };
        int kitBase = -1;
        float kitRule[4] = {0.0f, 0.0f, 0.0f, -1.0f};   // what its kit base keeps (KitCut::rule, .vox axes)
        std::vector<Piece> pieces;
        // how to grow its voxels again (regenVoxels): 0 pinegen::pgTree, 1 birchgen::growBirch; -1 none
        int genKind = -1, genSlot = -1;
        // A TREE'S BARK, row by row (barkOf): from the model's middle to the trunk's outside along the model's +x, -x,
        // +z and -z, metres; -1e9 where no wood is near the middle -- a beehive is hung against it (fill)
        std::vector<std::array<float, 4>> bark;
    };
    // the kind fill draws a lidar record with (its group, its species, nearest in height and crown)
    int kindFor(const Rec &r, int layer) const;
    std::vector<Kind> kinds_;
    // THE BOULDERS' VOXELS, KEPT from loadModels (user 2026-10-13: "sometimes right as I punch a rock with my fist,
    // the game freezes/hitches really bad"): regenVoxels used to grow the whole 108-stone library again (~1 s) on
    // the first boulder it was asked for -- on the main thread, inside a swing -- once the bodies' windows decorated
    // untouched boulders (World::decorateStreamSolid). By genSlot; a few MB.
    std::vector<VoxModel> boulderVox_;
    // ...AND THE SHRUBS' (genKind 3, by genSlot), so a bush bitten is grown again as it was drawn (regenVoxels)
    std::vector<VoxModel> shrubVox_;
    // ...AND THE MUSHROOMS' (genKind 5, by genSlot): a cap bitten is the mushroom as it was drawn (shrubsNear, regenVoxels)
    std::vector<VoxModel> mushVox_;
    // ...AND THE TREES' (pines and aspens, by kinds_ index), so a swing can be given a tree's own voxels at once -- its
    // leaves and boughs are hit, not only its trunk column -- with no regrow on the frame (user 2026-10-13: "this tree
    // for example could not be hit with the fist")
    std::unordered_map<int, VoxModel> treeVox_;
    std::unordered_map<int, int> kindOfModel_;   // World model -> kinds_ index (crownsNear)
    // SNOW ON THE BOUGHS (user 2026-10-12: "put snow on top of the trees where there is snow on the peaks.
    // This was already done on v1.6"): by kinds_ index, the pine's SNOW-DRESSED copy (pinegen::pgSnowDressed,
    // v1.6's -- two voxels of snow on every surface open to the sky), -1 for none. fill() gives it to a
    // pine whose foot stands in the peaks' snow (ClipGround::peakSnowAt). It is not in kindOfModel_, so a
    // snowy tree opens no flutter kit (whose pieces are the bare tree's) and hosts no perched bird.
    // V2_TREE_SNOW=0 leaves them bare.
    std::vector<int> snowModel_;
    // ...AND EVERY OTHER PLANT'S (user 2026-10-19: "make sure 100% of trees/bushes and mushrooms get snow on top"): the
    // aspens, the bushes and the mushrooms wear one too (addSnowCopy -- snowDressKind: voxels of snow ADDED over what the
    // sky sees, as deep as the plant is big: 3 on a tree, 2 on a bush, 1 on a mushroom; nothing recoloured)
    std::unordered_map<int, int> kindOfSnow_;    // a snow stage's World model -> its kinds_ index (kindOfDrawn)
    std::unordered_map<int, int> stageOfSnow_;   // ...and which stage it is, 0..kSnowStages-1
    std::vector<std::array<int, kSnowStages>> snowStage_;   // per kind: its stages' models (-1: none); snowModel_ = the last
    // A PINE IN THE PEAKS' SNOW (fill): v1.6's always-white copy (pgSnowDressed, an ordinary colour -- never hidden by
    // the falling snow's cover), by kinds_ index, -1 none
    std::vector<int> peakModel_;
    bool snowForced_ = false;
    std::vector<Web> websDown_;     // see takeWebsDown
    std::vector<Vec3> hivesDown_;   // see takeHivesDown   // the falling snow's three colours sent to mat::SNOW_0..2 (addSnowStages)
    // a slot's model -> its kind, bare or snowy (-1: neither); *stage its snow stage (-1 bare)
    int kindOfDrawn(int model, bool *snowy = nullptr, int *stage = nullptr) const;
    int snowModelAt(int kind, int stage) const;   // a kind's snow stage's model (-1: none)
    int snowStageFor(float share, int64_t idK, int32_t idI) const;   // the stage a plant wears at this cover (-1 bare)
    VoxModel snowDressKind(const Kind &k, int kindIx, const VoxModel &bare, int stage) const;
    // THE SNOWY COPIES, MADE WHEN THE SNOW COMES (2026-11-01: 1.7 GB held all session for 5 minutes in 30): addSnowStages
    // remembers a kind's recipe (snowRecipe_, snowable_); buildSnow makes them a few a frame as it snows, releaseSnow
    // gives them all back once no plant wears one
    struct SnowRecipe {
        VoxModel bare;
        std::string name;
        std::vector<VoxModel> pre;   // the pines' own, made with them (else snowDressKind)
    };
    std::unordered_map<int, SnowRecipe> snowRecipe_;
    std::vector<uint8_t> snowable_;   // per kind: it has a recipe (the peaks' pines go by this, not by a made copy)
    size_t snowNext_ = 0;             // buildSnow's place among the kinds (0: none made since the last release)
    bool makeSnowKind(World &world, int kindIx, const VoxModel *dressed = nullptr);
    // THE DRESSING ON EVERY CORE (2026-11-20, "can you optimize the snow... it runs terrible": buildSnow dressed one kind a
    // frame on the main thread, 60-200 ms each -- 316 kinds, ~21 s at 6-9 fps): when the snow comes, every kind's snowy
    // voxels are made on worker threads (snowDressJob_ -- snowDressKind, pure); each frame buildSnow adds the ready ones as
    // ONE batch, their meshes on every core (World::beginFlyerDefer)
    std::future<void> snowDressJob_;
    std::vector<VoxModel> snowDressed_;                    // (unused since the meshes are made there too -- kept empty)
    // ...AND MESHED THERE TOO (the same day: a batch's voxels and meshes on the main thread were still 55-230 ms a frame, a
    // 3 s dip): each kind's snowy MESH made on the worker -- with its bare model's colour table, the snow's rows pointed at
    // mat::SNOW_0..2 -- and put in as a CLONE of the bare model (World::cloneFlyerMesh: ~0.25 ms, its structure recorded)
    std::vector<VoxMesh> snowMesh_;
    std::vector<std::array<int, 3>> snowDims_;
    std::unique_ptr<std::atomic<bool>[]> snowDressReady_;  // ...and whether it is made
    size_t snowDressN_ = 0;
    // NEAREST FIRST (user 2026-11-25, a screenshot: "some trees are not getting snow: make sure everything gets snow" -- the
    // card ran out of room part way, "snow copies held -- 0.24 GB free", and the kinds were made in index order, so the
    // ones round the player could be the ones left bare): the kinds by how near their nearest plant stands, taken when the
    // snow starts (startSnowDress) -- dressed and put in in this order
    std::vector<int> snowOrder_;
    std::vector<float> snowNearD_;   // (per kind: its nearest plant's region, m from the eye -- 1e30 none within 2 km)
    // THE SNOW ALONE (user 2026-11-25, "go ahead" with drawing the snow as a layer of its own): per kind, the dressed
    // copy's snow voxels without the tree -- drawn as a second instance over a bare tree near the eye, at a fraction of
    // a whole copy's room on the card
    std::vector<VoxMesh> snowOverMesh_;
    std::vector<std::array<int, 3>> snowOverDims_;
    std::vector<size_t> snowFullTris_, snowOverTris_;
    bool snowMeasured_ = false;
    // ...ITS MODELS (clones of the bare ones -- buildSnow, short of room), and WHO WEARS ONE: every plant and stone within
    // kOverInM of the eye whose slot shows its bare model gets a slot of the PIECE POOL with the kind's snow-alone model on
    // the same corner and turn; the tracer brings its voxels in with the cover as it does a whole copy's (treeSnowHidden)
    static constexpr double kOverInM = 300.0, kOverOutM = 340.0;   // (in when a region's middle is this near; out past the second)
    static constexpr int kOverAddPerFrame = 3000;                  // (a few thousand a frame: never all at once -- 11-01's GPU fault)
    std::vector<int> snowOver_;          // per kind: its snow-alone model, -1 none yet
    std::vector<uint8_t> overWant_;      // per kind: a plant within reach waits for its model (buildSnow makes these first)
    struct OverRun {
        int start = 0, n = 0;            // the region's run when its layers went on (a refill moves it: they come off)
        int gen = -1;                    // snowOverGen_ when last walked (a newer model may cover more of it)
        bool partial = false;            // some plant in it still waits for its kind's model
        std::vector<std::array<int, 3>> pairs;   // (the plant's slot, the pool slot, the plant's model then)
    };
    std::map<std::pair<int, int64_t>, OverRun> overRuns_;   // (layer, region) -> its snow layers
    std::unordered_set<int> overSrc_;    // the plants' slots wearing one (no kit opens on them -- flutterOpenClose)
    int snowOverGen_ = 0;                // bumped when a kind's snow-alone model is made
    // (NOT ALL OF IT EVERY FRAME -- the first test, 11-25: ~3 ms a frame with 8,190 layers on): the walk for new runs only
    // when the eye has moved kOverScanM, a model came, a run went, the band's regions changed (bandGen_), or every 120th frame; the changed-plant check a slice a frame
    static constexpr double kOverScanM = 10.0;
    uint32_t overTick_ = 0;
    double overScanX_ = 1e30, overScanZ_ = 1e30;
    int overScanGen_ = -1;
    uint32_t bandGen_ = 0, overScanBand_ = ~0u;   // (bumped when the band's regions change -- update)
    size_t overCheckAt_ = 0;
    bool overPoolFullSaid_ = false, overPoolSaid_ = false;
    int overReleased_ = 0;   // (releaseSnow: snow-alone models given back so far this melt)
    int snowNearKinds_ = 0;   // (how many of snowOrder_'s first kinds have plants near -- snowProgress)
    bool snowDressStarted_ = false;
    float snowSharePrev_ = -1.0f;   // (setWorldSnow: the share it last applied; -1 none)
    // ...A WALK OVER SEVERAL FRAMES (2026-11-20: one walk was 30-40 ms -- a dip every 3% of the lay): the active slots'
    // ranges taken when it starts, ~4 ms of them a frame, resumed where it stopped (snowPending_ meanwhile)
    std::vector<std::pair<int, int>> snowWalk_;
    size_t snowWalkAt_ = 0;
    int snowWalkS_ = 0;
    float snowWalkShare_ = -1.0f, snowWalkLo_ = 0.0f, snowWalkHi_ = 0.0f;
    bool snowWalkInc_ = false, snowWalkOn_ = false;
    std::vector<std::pair<int, int>> snowWalkDirty_;   // (its changes, sent to the band ONCE when it ends -- a band update a frame was a dip)
    void startSnowDress();
    World *worldForSnow_ = nullptr;   // (buildSnow's -- startSnowDress copies the bare models' colour tables from it)
  public:
    // kinds' snowy copies made, up to budgetMs this call; how many. roomMB >= 0: short of room -- only kinds with plants
    // near, each if its estimated size (kSnowBytesPerTri) still fits; usedMB gets the estimate of what was made
    int buildSnow(World &world, double budgetMs, double roomMB = -1.0, double *usedMB = nullptr);
    // a snowy copy's cost on the card per triangle -- its mesh and its share of the structure. MEASURED 2026-11-25 (dia100,
    // the cabin): 19 near kinds took 0.54 -> 0.14 GB free against ~300 MB estimated at 80 B -- ~110 B a triangle
    static constexpr double kSnowBytesPerTri = 110.0;
    // the triangle pool's run kept for the snow layers' models (World::holdTriRoom): 8 M units, 16 MB
    static constexpr size_t kSnowHoldUnits = size_t(8) << 20;
    // THE SNOW ALONE, DRAWN OVER THE NEAR PLANTS (see snowOver_): called every frame while snow lies or falls -- and with
    // lain 0 once more when it has gone, to take every layer off. Returns how many plants wear one
    int snowOverlayUpdate(World &world, float lain);
    // how far the snowy copies have come: kinds with one / kinds that can have one, and of the kinds with plants near the
    // eye (snowOrder_'s first), how many still have none -- the log's "snow copies" lines
    void snowProgress(int *made, int *total, int *nearBare) const {
        *made = *total = *nearBare = 0;
        for (size_t q = 0; q < snowable_.size(); ++q) {
            const bool has = q < snowModel_.size() && snowModel_[q] >= 0;
            *total += snowable_[q] || has;
            *made += has;
        }
        for (int i = 0; i < snowNearKinds_ && size_t(i) < snowOrder_.size(); ++i) {
            const size_t q = size_t(snowOrder_[size_t(i)]);
            *nearBare += q < snowable_.size() && snowable_[q] && !(q < snowModel_.size() && snowModel_[q] >= 0);
        }
    }
    // WHERE A SHORT-RANGE LAYER'S PLANTS ARE ALL THERE, AND WHERE THE LAST IS GONE (the shader's gPlantFade -- q: 0 the
    // flowers' layer, 1 mushrooms, 2 shrubs, 3 boulders): every plant within `gone` of the eye is loaded -- the layer's
    // radius for the two that take a region by its NEAREST point, and a region's half diagonal (181 m) short of it for
    // the two that take it by its middle -- so nothing past `gone` is drawn and a region coming or going is not seen
    void plantFade(int q, float *full, float *gone) const {
        static const int kLay[4] = {kFlowerL, kMushL, kShrubL, kRockL};
        *full = *gone = 0.0f;
        if (q < 0 || q >= 4 || !lay_[kLay[q]].on) return;
        const float R = lay_[kLay[q]].radius;
        const bool nearest = q < 2;
        const float g = nearest ? R - 2.0f : R - 0.7072f * kRegionM - 2.0f;
        if (g < 20.0f) return;
        *gone = g;
        *full = nearest ? g * 0.72f : g * 0.80f;
    }
    void reserveSnowRoom(World &world);             // the triangle pool grown at load for every snowy copy (no mid-game growth)
    bool releaseSnow(World &world);                  // all given back if no plant wears one -- false: not yet
  private:
    void addSnowStages(World &world, const VoxModel &bare, const Kind &k, int kindIx, const std::string &name,
                       const VoxModel *pre = nullptr);
    struct SwayState {
        float x = 0, z = 0;           // the trunk it belongs to (a slot can be given another tree)
        float ax = 0, az = 0;         // the spring's lean, metres a metre
        float vx = 0, vz = 0;
        float ph = 0, f = 0.4f;       // the rock's phase and frequency
    };
    std::unordered_map<int, SwayState> sway_;   // by slot
    SwayState deckSway_;                        // the asset editor's tree (deckLean)
    float deckClock_ = 0.0f;                    // ...its pieces' flutter clock
    std::vector<int> swayPrev_;                 // the slots last frame's sway moved -- one that stops is stood straight
    std::vector<uint32_t> swayMark_;            // per slot: the frame that last moved it
    uint32_t swayFrame_ = 0;
    std::vector<int> swaySlots_;
    std::vector<float> swayLx_, swayLz_, swayOx_, swayOz_;
    // -- THE CROWNS FLUTTER (v1.6: "every tree ... its own ROCK ... and the piece's own
    //    FLUTTER") -- a tree within kFlutterM opens: its slot takes the kit's base and its
    //    pieces take a run of the PIECE POOL, the band's first kPieceSlots (ahead of the
    //    flowers, so the band's length -- and the top level's -- does not grow with it)
    static constexpr float kPerchMinM = 8.0f;   // a bird perches only in a tree this tall (crownsNear)
    static constexpr int kKitPieces = 48;
    static constexpr int kPlantPieces = 28;   // a shrub's kit: v1.6's plant cut (base = bottom quarter)
    // x4 (user 2026-10-11: "some bushes are not moving with motion sway"): in a thick wood the ~80
    // trees within kFlutterM took ~3,900 of 4,096 for their crowns, and every shrub that found the pool
    // full stayed whole and still. With the top level packed (World::treeRuns_) an empty slot costs
    // a rebuild nothing.
    // ...x4 AGAIN with the flutter's radius doubled (2026-10-11): four times the area, four times the crowns
    static constexpr int kPieceSlots = 65536;
    // THE GRASS POOL (grassUpdate): the band's slots [kPieceSlots, kFrontSlots)
    // DOUBLED (user 2026-10-11: "double the grass sway circumference"): 15 -> 30 m, the pool x4 --
    // and BACK TO 15 m the same day (user: "ok put the grass sway back"; measured at their spot,
    // 3820x1990 FG off: the 30 m disc cost ~2-2.5 ms, camera trace 6.4 vs 4.5 ms with no sway).
    // V2_GRASS_R=<m> sets a smaller radius for an A/B (the fade scales with it).
    static constexpr int kGrassSlots = 40960;
    // THE SEAWEED POOL (weedUpdate): [kWeedBase, kWeedBase + kWeedSlots), after the grass
    // (+84,000 since 2026-11-28 night: the seaweed to 160 m -- "double the render distance of underwater reefs" -- 4x its area)
    // (+12,000 since 2026-12-01: the lakebed rocks' own -- the caps above filled the pool to ~220 spare, so the stones got the
    //  leftovers and came in whenever a seaweed went out; user 2026-12-01: "the lakebed rocks are still popping in... ...")
    // (...+32,000 for them since the same evening -- user 2026-12-01: "I want you to triple the amount of small rocks on the lake bed": three times the stones)
    // (...+24,000 for the pebble beds, the same evening -- user 2026-12-01: "can you also create piles of pebbles like this" (a p...")
    // (...+276,000 for the pebbles and +57,000 for the seashells, the same evening -- user 2026-12-01: "make it the same as the
    //  lillypads" / "make sure the seashells also render the same as the pebbles": both to 384 m; kPebbleCap 24000 -> 300000,
    //  kBed[kBedClam].cap 3000 -> 60000)
    static constexpr int kWeedSlots = 81920 + 84000 + 32000 + 24000 + 276000 + 57000;   // (the far reed beds, the reeds' pieces, the seaweed to 160 m, the stones, the pebbles, their 384 m, the shells' 384 m)
    static constexpr int kWeedBase = kPieceSlots + kGrassSlots;
    static constexpr int kFrontSlots = kPieceSlots + kGrassSlots + kWeedSlots;
    static constexpr float kGrassR = 15.0f;        // the swaying disc's radius
    static constexpr float kGrassRecentreM = 1.5f; // ...re-centred when the eye is this far off
    // the sway fades out between these distances from the EYE -- still well inside the disc
    // (kGrassStillM + kGrassRecentreM < kGrassR), so the instances meet the walk's blades still
    static constexpr float kGrassFullM = 8.0f, kGrassStillM = 12.5f;
    static_assert(kGrassStillM + kGrassRecentreM + 0.5f < kGrassR, "the sway must be gone before the disc's edge");
    int grassModel_[4][8][4] = {};                 // [length 2..5][the photograph's colour, bits 29..31][green, bits 22..23]
    bool grassModels_ = false;
    struct Blade {
        double wx = 0, wz = 0;   // the column's middle, WORLD m
        float len = 0;           // m
        uint32_t h = 0;          // its hash (flutter)
    };
    std::vector<Blade> blades_;   // pool slot kPieceSlots + i (len 0: a free slot)
    std::unordered_map<uint64_t, int> bladeAt_;   // a blade's world column -> its slot, kept while it stays in the disc
    std::vector<int> bladeFree_;                   // the pool's free slots
    std::vector<int> grassSlots_;
    std::vector<float> grassLx_, grassLz_;
    double grassCx_ = 0.0, grassCz_ = 0.0;   // the disc's centre, WORLD m
    bool grassLive_ = false;
    std::unordered_set<uint64_t> grassGone_;   // columns the hoe turned (grassCut): no blade stands on them
    bool grassHoles_ = false;   // the last pick met columns level 0 did not hold yet (grassReady)
    uint32_t grassL0Gen_ = 0;   // ClipGround::level0Gen at the last pick: level 0 took new columns since -> pick again
    // THE LAKE'S BED (weedUpdate, user 2026-10-14): seaweed, boulders, clams, reeds and cattails, crayfish -- one pool
    // kBedReedFar (user 2026-10-14: "render the reeds and cattails as far as the trees"): past the near reeds' reach, out
    // to the trees' radius, one whole reed or cattail on a coarse lattice along the shallows -- picked off any clip level
    // (ClipGround::texelAny) on a worker every 40 m / 15 s
    enum BedKind : uint8_t { kBedWeed = 0, kBedBoulder, kBedClam, kBedReed, kBedCray, kBedReedFar, kBedKinds };
    static constexpr float kWeedR = 160.0f;   // (the seaweed's reach -- each kind's own in weedUpdate's table)
    static constexpr int kWeedHeights = 10, kWeedSeeds = 3;
    // ...TALLER IN DEEP WATER (user 2026-10-14: "put seaweed in the deeper lake beds and make it taller"): to 6 m
    static constexpr int kWeedH[kWeedHeights] = {6, 9, 12, 16, 20, 24, 32, 40, 50, 60};   // voxels
    int weedModel_[kWeedHeights][kWeedSeeds] = {};
    // ...AND THE NEAR SEAWEED IN BANDS (user 2026-10-17: "break up the seaweed into multiple peices, like the trees and
    // everything else"): within kWeedNearM each clump is cut in weedPieces_[h] bands of height (2 for the short, up to
    // kWeedMaxPieces for the 6 m), each its own model and slot, stacked -- the sway bends it as it does the reeds;
    // further out the whole clump, as before
    static constexpr int kWeedMaxPieces = 5;
    static constexpr float kWeedNearM = 30.0f;
    int weedPieces_[kWeedHeights] = {};
    int weedPiece_[kWeedHeights][kWeedSeeds][kWeedMaxPieces] = {};
    int weedPieceZ0_[kWeedHeights][kWeedSeeds][kWeedMaxPieces] = {}, weedPieceH_[kWeedHeights][kWeedSeeds][kWeedMaxPieces] = {};
    static constexpr int kReedModels = 6;   // 0..2 cattails, 3..5 reeds
    int reedModel_[kReedModels] = {}, reedH_[kReedModels] = {};
    int clamModel_[3] = {}, crayModel_ = -1;
    // A NEAR REED IN PIECES (user 2026-10-14: "break the foilage sway on the reeds into multiples peices like the trees"):
    // each reed / cattail model cut in kReedPieces bands of height, each its own model and slot, stacked; the sway bends
    // them -- each band leans more than the one under it and rides on its top
    static constexpr int kReedPieces = 3;
    int reedBed_[2][2][2] = {};   // the reed beds: [cattail][dense][seed] (plReedBed)
    // ...AND THE SAME BEDS IN BANDS, near the eye (user 2026-10-14: "keep the density the same, no matter if the player is
    // moving or not"): one placement at every distance -- the near reeds ARE the beds, cut in kReedPieces bands to bend
    int reedBedPiece_[2][2][2][kReedPieces] = {}, reedBedZ0_[2][2][2][kReedPieces] = {}, reedBedH_[2][2][2][kReedPieces] = {};
    int reedPiece_[kReedModels][kReedPieces] = {}, reedPieceZ0_[kReedModels][kReedPieces] = {}, reedPieceH_[kReedModels][kReedPieces] = {};
    std::vector<int> bedBoulders_;   // kinds_ of the boulder library small enough to lie in the shallows
    bool weedModels_ = false, weedLive_ = false, weedHoles_ = false;
    struct Weed {
        double wx = 0, wz = 0;   // its middle, WORLD m
        float h = 0;             // its height, m (0: a free slot)
        uint32_t hash = 0;
        uint8_t kind = kBedWeed;
        int model = -1, sx = 1, sz = 1;   // its model and footprint (voxels, world x / z, unturned)
        float y = 0;                      // its foot, LOCAL m
        uint8_t piece = 0;    // a near reed's or seaweed's band (0 the foot)
        uint8_t pieces = 1;   // ...of how many (a near seaweed's: weedPieces_)
        float pz0 = 0, ph = 0;  // ...its foot over the reed's, and its height, m
        // a crayfish's walk
        double homeX = 0, homeZ = 0;
        uint8_t dir = 0;
        float timer = 0;
        bool walking = false;
    };
    struct BedCand { float d2; uint64_t key; Weed w; };
    std::vector<BedCand> farCands_;                // the far reeds, as the worker last picked them
    // THE NEAR PICK ON A WORKER TOO (2026-10-14 optimisation pass: seaweed's ~100 k lattice cells and the near reed tiles,
    // and the whole far list re-diffed with them, were ~11.5 ms on the frame every 4 m walked): the worker lists the near
    // kinds, the frame only diffs them into the pool; the far beds keep their own map, diffed when the far worker returns,
    // and the near disc's hole in them is a cheap pass over their slots
    struct NearPick { std::vector<BedCand> cands; bool holes = false; double cx = 1e30, cz = 1e30; };   // (cx, cz: where it was picked)
    std::future<NearPick> nearFuture_;
    // THE LAKEBED PICK'S CACHE (user 2026-12-01: "the performance is awful on the water now. can you pursue water
    // optimizations.. namely on the new pebbles, seaweed, rocks": the reach x3 made each pick 9x the cells, every one read
    // through the bed probe, and the whole disc was picked again every 0.5-2 s). The WORKER'S ALONE -- one pick in flight
    // at a time: each kind's candidates by WORLD block (fixed blocks, so a pick after a few metres only fills the new rim),
    // dropped once out of reach; and the bed probe they are read from (a ClipGround::BedProbe -- held as void, this header
    // has no clipground.h), made again when the eye is kBedProbeMoveM off its middle
    struct BedCached { uint64_t key = 0; Weed w; int16_t hk = -1, sd = -1; };   // (hk/sd: a seaweed's height and seed, its bands near)
    std::unordered_map<uint64_t, std::vector<BedCached>> bedBlocks_;
    std::shared_ptr<void> bedProbe_;
    double bedProbeX_ = 1e30, bedProbeZ_ = 1e30;
    uint32_t bedBits_ = 0xFFFFFFFFu;
    bool bedFlush_ = false;          // (the main thread's ask: the water's rules changed -- see weedUpdate)
    float bedFlushT_ = -1e9f;
    std::unordered_map<uint64_t, int> farAt_;      // a far bed's tile -> its slot
    double visX_ = 1e30, visZ_ = 1e30;             // where the far beds' hole was last cut
    double nearCx_ = 1e30, nearCz_ = 1e30;         // ...the middle of the near beds ON SHOW (their pick's eye)
    bool holeDirty_ = true;
    std::future<std::vector<BedCand>> farFuture_;
    double farCx_ = 1e30, farCz_ = 1e30;
    float farPickT_ = -1e9f;
    std::vector<Weed> weeds_;                      // pool slot kWeedBase + i
    std::unordered_map<uint64_t, int> weedAt_;     // a lattice site (its kind in the top byte) -> its slot
    std::vector<int> weedFree_;
    std::vector<int> weedSlots_;
    std::vector<float> weedLx_, weedLz_, weedOx_, weedOz_;
    double weedCx_ = 0.0, weedCz_ = 0.0;
    float weedClock_ = 0.0f, weedPickT_ = -1.0f;
    void loadWeedModels(World &world);
    void placeWeed(int i, double originX, double originZ);   // its slot from its state
    float grassR_ = 0.0f;   // the disc's radius (kGrassR, or less if the pool filled)
    float grassAcross_ = 0.0f;   // the wave's offset across the wind, carried over re-centres
    float grassPickT_ = -1.0f, grassClock_ = 0.0f, grassTravel_ = 0.0f, grassHx_ = 1.0f, grassHz_ = 0.0f;
    // this frame's wind for grassTip (set by grassUpdate): the tip's reach, the fade's distances
    // from the eye, and the eye (WORLD m)
    float grassA_ = 0.0f, grassStill_ = 0.0f, grassFull_ = 0.0f;
    double grassEx_ = 0.0, grassEz_ = 0.0;
    // THE GRASS'S WIND AT A WORLD POINT: the tip's offset (m, x and z) of a plant with hash h --
    // the shared gust (gustAt), its own flutter, the fade by the eye's distance. A blade and a flower alike.
    void grassTip(double wx, double wz, uint32_t h, float *tx, float *tz) const;
    // THE GRASS'S WAVE, unfaded (grassTip's and the reeds' -- user 2026-10-14: "move the reeds like you move the grass"):
    // a plant at (wx, wz), hash h, at clock t -- its tip's reach along the wind and across it, metres, for reach A
    void grassWave(double wx, double wz, uint32_t h, float A, float t, float *along, float *across) const;
    // a tree's or a shrub's lean in the shared gust (along / across the wind, metres a metre)
    void treeLean(double wx, double wz, SwayState &st, float dt, float give, float rock, float *sp, float *along,
                  float *across);
  public:
    // -- ONE WIND FOR EVERY PLANT (2026-10-11, user: "make sure that at any moment that the tree,
    //    shrub, and grass sway are all equal to each other at any given time" + "add different
    //    variations of the intensity of the foilage sway") ------------------------------------
    // windTick once a frame, BEFORE grassUpdate and sway: the prevailing wind eased (speed and
    // heading), and the gust field moved on. gustAt: how hard the gust blows at a WORLD point now,
    // ~0.07..1 -- fronts ~19 m and ~53 m apart rolling downwind, bent across the wind, the whole
    // field rising and falling in lulls over tens of seconds. Trees, shrubs, grass and flowers all
    // lean by it, so a gust crossing a meadow moves every plant in it together.
    void windTick(double eyeWX, double eyeWZ, const Vec3 &prevailing, float dt);
    float gustAt(double wx, double wz) const;
    // -- A REED CUT DOWN (user 2026-10-18: "let the reeds in the water able to be hit down like the wheat" + "make it
    //    count towards wheat voxels", then: "when I hit a reed, it teleports to a new location. sometimes I hit a reed
    //    and it doesnt register. sometimes I hit a reed and it takes chunks from another reed. make sure the distances
    //    are measured to determine whether they will be connected as one") -------------------------------------------
    // reedUnderRay: the first STEM VOXEL the ray meets within reach, in any near bed -- walked voxel by voxel through
    // the bed's own grid, placed exactly as the TLAS places it (World::writeTreeSlot's quarter turns about the slot's
    // CORNER: the first version boxed the tile's middle, and a turned bed is drawn up to 2 m off that middle -- which
    // is the teleport, the missed swing and the wrong bed). cutReed: from that voxel, every voxel joined to it (26-way:
    // touching, edges and corners counted) is ONE REED; it comes out of that bed alone and the rest stands -- the bed
    // re-made as its own models (whole + bands) -- or, nothing left, the tile is gone for the session. The cut voxels
    // come back for the app's crumble (ForestApp::cutReed), with where their box's middle stood.
    struct ReedHit {
        bool hit = false;
        float t = 0.0f;
        uint64_t tile = 0;
        int ct = 0, dn = 0, sd = 0;   // which bed
        int vx = 0, vy = 0, vz = 0;   // the voxel struck (the model's x, y across, z up)
        int weed = -1;                // its foot band's pool index (whose slot places it)
    };
    struct ReedTaken {
        bool ok = false;
        VoxModel vox;                 // the reed, in its own box (the bed's palette)
        int baseModel = -1;           // the bed's model, for the colours (World::flyerId)
        Vec3 centre{0.0f, 0.0f, 0.0f};   // the box's middle, LOCAL m
        int turn = 0;
        int voxels = 0;
        bool bedGone = false;
    };
    ReedHit reedUnderRay(const Vec3 &eye, const Vec3 &dir, float reach) const;
    ReedTaken cutReed(World &world, const ReedHit &hit);
    // (a test's hand -- /reedcut) the nearest near bed's middle (WORLD m) and its foot and top (LOCAL m)
    bool nearestReed(double wx, double wz, double *mx, double *mz, float *footY, float *topY) const;
  private:
    VoxModel reedBedVox_[2][2][2];          // the beds' voxels, kept for the cut
    // A BED WITH REEDS TAKEN OUT: what stands of it, and the models it is drawn with now (-1: that band is empty)
    struct ReedEdit {
        int ct = 0, dn = 0, sd = 0;
        VoxModel vox;
        int whole = -1, band[kReedPieces] = {-1, -1, -1};
    };
    std::unordered_map<uint64_t, ReedEdit> reedEdits_;
    std::unordered_set<uint64_t> reedCut_;  // tiles with nothing left, this session (the key's low 52 bits: gi << 26 | gj)
    std::vector<int> reedCutFreed_;         // pool slots cutReed changed, for the next weedUpdate's band
    static constexpr uint64_t kReedTileMask = (1ull << 52) - 1ull;
    const VoxModel &reedVox(uint64_t tile, int ct, int dn, int sd) const {
        const auto it = reedEdits_.find(tile);
        return it != reedEdits_.end() ? it->second.vox : reedBedVox_[ct][dn][sd];
    }
    bool reedBedOf(int model, int *ct, int *dn, int *sd) const;   // a foot band's model -> its bed
    double gAx_ = 0.0, gAz_ = 0.0;   // the field's anchor, WORLD m (re-anchored as the eye travels)
    bool gAnch_ = false;
    double gClock_ = 0.0;            // the lulls' clock, s
    float gSp_ = 3.0f;               // the eased prevailing speed, m/s
    float gPh0_ = 0.0f, gPh1_ = 0.0f, gPh2_ = 0.0f;   // the 5 / 19 / 53 m fronts' phases (0..1)
    float gAcross_ = 0.0f;           // the across-wind offset, carried over re-anchors
    void loadGrassModels(World &world, const ClipGround &ground);
    // DOUBLED (user 2026-10-11: "double the cirumference of the foilage sway across trees and shrubs.
    // leave grass alone"): 22 / 26 m -> 44 / 52 m (the shrubs' kPlantM with it; the pool x4, kPieceSlots)
    static constexpr float kFlutterM = 44.0f, kFlutterOutM = 52.0f;
    struct Open {
        int start = 0, n = 0;   // its pieces' run in the pool
        int full = -1;          // the whole tree's model, put back when it closes
        int kind = -1;
        int base = -1;          // the kit base its slot shows (the kind's, or a bitten one's own -- Worked::kit)
        float x = 0, z = 0;     // its trunk (a slot can be given another tree)
    };
    std::unordered_map<int, Open> open_;           // tree slot -> its pieces
    // THE NEAR SHRUBS, OPEN (v1.6's plant sway, 2026-10-11): within kPlantM a shrub wears its kit --
    // the still base in its slot, its pieces in the pool -- each piece on v1.6's own spring, rock
    // and flutter (sway); past kPlantOutM its whole model again, standing still, as v1.6's did
    static constexpr float kPlantM = 40.0f, kPlantOutM = 46.0f;   // (doubled with kFlutterM, 2026-10-11)
    struct ShrubOpen {
        int start = 0, n = 0, full = -1, kind = -1;
        int base = -1;              // the kit base its slot shows (the kind's, or a bitten one's own -- Worked::kit)
        float x = 0, z = 0;         // the shrub (WORLD m) -- a slot can be given another
        uint32_t seed = 0;
        std::vector<float> spr;     // per piece: the lean spring's x, z, vx, vz (voxels)
    };
    std::unordered_map<int, ShrubOpen> shrubOpen_;   // shrub slot -> its pieces
    void shrubOpenClose(World &world, double wx, double wz);
    void closeKitAt(World &world, int slot);   // a slot's open kit (a plant's or a tree's) closed now
    std::vector<std::pair<int, int>> pieceFree_;   // free runs of the pool (start, length)
    int allocPieces(int n);
    void freePieces(int start, int n);
    void buildKits(World &world, const std::vector<VoxModel> &src, const std::vector<int> &kindOf);
    // ...RESUMABLE (stepModels): one call does what fits before `out` says the frame's budget is spent; true once built
    struct KitState;
    std::shared_ptr<KitState> kit_;
    bool buildKitsStep(World &world, const std::vector<VoxModel> &src, const std::vector<int> &kindOf,
                       const std::function<bool()> &out);
    // THE MODELS GOING IN (beginModels .. stepModels): the grown models, the cursor, the counts
    struct Reg;
    std::shared_ptr<Reg> reg_;
    void flutterOpenClose(World &world, double wx, double wz);
    int kitPieces_ = 0;
    float swayClock_ = 0.0f;
    struct Active {
        int start = 0, n = 0;
        int step = 1;   // the tree layer's far regions: every step-th record drawn (thinR_), slot start + j = record j * step
    };
    // ONE LAYER of the band: its regions, the ones drawn, its own run of slots
    struct Layer {
        std::unordered_map<int64_t, std::vector<Rec>> regions;
        std::unordered_map<int64_t, Active> active;
        std::vector<std::pair<int, int>> free;   // (start, length), sorted by start
        float radius = 0.0f;
        int base = 0, slots = 0;
        int slab = 0;   // > 0: every region takes a block this long (see allocBlock)
        bool on = false;
    };
    static constexpr int kShrubL = 0, kTreeL = 1, kFlowerL = 2, kRockL = 3, kMushL = 4, kLayers = 5;
    Layer lay_[kLayers];
    // THE TREE LAYER'S FLAT INDEX (2026-11-15, the streaming core -- update's wide pass): the thinned trees' regions are
    // the whole map's, ~37,000 of them, and asking the two maps above about each one every frame was 9-15 ms of every
    // frame. A byte (it has crowns) and a step (drawn at it; -1: not drawn) a region over the square that holds them
    // all, made from the maps by wideRebuild whenever they changed outside update's pass (valid, and the sizes it was
    // made at) and kept in step by that pass (wideSet).
    struct WideIx {
        bool valid = false;
        size_t regionsN = 0, activeN = 0;
        int rx0 = 0, rz0 = 0, w = 0, h = 0;
        std::vector<uint8_t> has;
        std::vector<int32_t> step;
        // ...and the nearest region wanted and not drawn, as the pass found it for that eye (filledMap's filledR)
        bool notInValid = false;
        double notInEx = 0.0, notInEz = 0.0, notInBest = 0.0;
    };
    WideIx wideIx_;
    void wideRebuild(const Layer &L);
    void wideSet(int64_t k, int32_t st);
    static bool farTrunksInGrid();   // V2_CORE_OLD=1 (the far thinned trees' trunks in trunkGrid_, as before -- fill)
    struct NoPlace {
        int64_t i0 = 0, j0 = 0;
        int w = 0, d = 0;
        std::vector<uint8_t> m;
    };
    std::vector<NoPlace> noPlace_;   // see addNoPlace
    bool noPlaceDirty_ = false;      // ...the filled regions over one still to fill again
    std::vector<NoPlace> noPlaceGone_;   // ...and over the ones taken away (removeNoPlace), once
    bool noPlaceAt(double wx, double wz, float rM) const;   // any of a footprint rM round (wx, wz) on a dug column
    float worldSnow_ = 0.0f;           // see setWorldSnow
    bool snowPending_ = false;         // setWorldSnow stopped at its cap: plants still to turn (the app calls again)
    std::vector<char> slotPeakSnow_;   // a tree slot's pine stands in the peaks' snow (fill)
    std::vector<char> slotDesert_;
    bool city_ = false;      // a CITY place (place.h city -- New York): its own street and park trees and shrubs
    bool east_ = false;      // THE GREAT SMOKY MOUNTAINS (place name smokies, 2026-11-13): pinegen's Smokies kinds + the Rockies'
                             // spruce and fir for the peaks' red spruce and Fraser fir; no Sierra kinds
    bool yos_ = false;       // YOSEMITE (place name yosemite, 2026-11-17): its foothill + Valley kinds in speciesAt's LANDFIRE picks
    bool coast_ = false;    // the map has Big Sur's coast types (LANDFIRE 7015 redwood, 7113 / 7014 live oak, 7128 coastal
                             // scrub) -- the coast redwood, coast live oak, bay laurel and coyote brush (loadSpecies)
    bool sequoias_ = false;  // the map has a giant sequoia grove (loadSpecies: EVT 9990, tools/burn_groves.py) -- generateModels
    bool rockies_ = false;   // the map is the Rockies' (loadSpecies: its spruce-fir, no Sierra types) -- speciesAt     // ...a slot's plant or stone stands on the desert's shrub land: no snow (fill)
    // THE NORTH CASCADES (2026-11-27, user: "do everything in one go"): the map has LANDFIRE's North Pacific forest types
    // (7042 / 7174 / 7178 -- loadSpecies) -- pinegen's North Cascades kinds (pgIsPnw) and the Pacific slope's it grows for
    // other maps, its own LANDFIRE picks (speciesAt) and TreeMap's species on them (tmapSpecies). rockies_ stays as found
    // (the east slope's Engelmann spruce, subalpine fir and interior Douglas-fir are the Rockies' models)
    bool pnw_ = false;
    bool pnwEastAt(float x, float z) const;   // the cell is one of the dry east slope's types (interior Douglas-fir there)
    bool shown_[kLayers] = {true, true, true, true, true};   // see setShown
    std::string mushDir_;   // enableMushrooms: the baked scan's folder (V2_MUSHROOM_SCAN=1)
    int mushCount_[4] = {};   // variants loaded per species (loadModels), so genMushrooms picks only real ones
    // -- THE ROCKS ROUND THE EYE, for the walk (rockTopVox): a snapshot swapped whole, read with no
    //    lock from any thread (the physics' patch samples the ground on a pool); a replaced one is
    //    kept a while before it is freed, as ClipGround's near window is
    struct RockBody {
        double x = 0, z = 0;   // the instance's corner, WORLD metres
        float y = 0;           // its bottom, world y
        int kind = -1;
        uint8_t turn = 0;
        int slot = -1;         // its band slot (a carved boulder draws its own model there)
        std::shared_ptr<const std::vector<int16_t>> colTop;   // a worked one's own column tops; null: the kind's
        uint32_t rev = 0;      // the worked one's colTop revision (rockSignature)
    };
    struct RockNear {
        double cx = 0, cz = 0;   // where the eye was
        float datumY = 0;
        std::vector<RockBody> bodies;
        std::unordered_map<int64_t, std::vector<uint32_t>> grid;   // 4 m cells -> bodies
    };
    std::atomic<const RockNear *> rockNear_{nullptr};
    std::vector<std::unique_ptr<RockNear>> rockOwn_;   // the live one last; older ones kept a few rebuilds
    bool rockNearDirty_ = true;
    uint32_t rockNearGen_ = 0;
    void rebuildRockNear(const ClipGround &ground, double ex, double ez);
    void genFlowers(ClipGround &ground, int64_t k);   // a region's flowers, from the cover
    void genFlowers(ClipGround &ground, int64_t k, std::vector<Rec> &out) const;   // ...into OUT (the pool's: update)
    void genMushrooms(ClipGround &ground, int64_t k); // a region's fly agarics, under its lidar conifers
    uint8_t shrubAt(float x, float z, uint32_t hash) const;   // the species of a lidar shrub there
    uint8_t speciesAt(float x, float z, uint32_t hash, float hM = 0.0f) const;   // (hM: the crown's height -- a sequoia grove's) // the species of a lidar conifer there (pinegen's PgKind)
    // THE WEST SLOPE (2026-10-25): west of the Tahoe basin's crest -- world x under ~-13 km (Desolation's crest at ~-10 km,
    // Granite Chief's at ~-21 km), dithered over 3 km by the plant's own hash so no line is drawn -- where the ponderosa,
    // the west's Douglas-fir, the black oak and the mountain misery grow, rare to absent in the basin itself
    // THE TOWNS' GROUND IS THE FOREST ROUND IT (2026-10-25, the census): LANDFIRE's developed, road, urban and open-water
    // cells hold the trees and shrubs the naturalising filled them with from the woods beside them, so they draw the
    // nearest NATURAL type within 300 m (a ring search on the 30 m grid) -- not one fixed lake-shore mix
    static bool devCode(int c) { return c == 7292 || (c >= 7296 && c <= 7299) || (c >= 7900 && c <= 7924); }
    int naturalCode(int c, float x, float z) const;
    // (TAHOE's west slope: west of the basin's crest. Another California place is ALL of it -- the Klamath's Trinity
    //  Lake, 2026-10-28: its mixed conifer is the west slope's, ponderosa, Douglas-fir and black oak, not the basin's)
    static bool westSlope(float x, uint32_t hash) {
        return place().name != "tahoe" || x < -11500.0f - 3000.0f * float((hash >> 4) & 1023u) / 1023.0f;
    }
public:
    bool desertAt(float x, float z) const;   // sagebrush / desert scrub (LANDFIRE) at WORLD x, z -- no life there
    // HOW MUCH OF THE WOOD ROUND (WORLD x, z) IS ASPEN, 0..1 -- the share of the streamed trees within r that are aspens
    // (Kind::group kAspen), not conifers; -1 when no tree stands within r. The soundscape's needles-or-leaves mix
    float aspenShareNear(double wx, double wz, float r) const;
    bool desertLifeAt(float x, float z) const;
    bool oasisAt(float x, float z) const;    // the desert's oasis (ClipGround::kOasisEvt) at WORLD x, z   // desertAt, or a woods' pocket with desert all round -- the desert's life
private:
    int speciesCount_[64] = {};   // conifers drawn by species, at load (the log) -- 64 since Yosemite's foothills (56)
    // V2_SPECIES_CENSUS=1 (2026-10-25, user: "make sure all the trees and shrubbery are in the right place"): every lidar
    // crown's and shrub's species as the load gave it, counted by ZONE -- the desert, the west slope (westSlope), the
    // rest (the basin and its high country) -- with any west-slope-only species found outside it flagged, and the
    // commonest LANDFIRE types' species mixes; recs are the load's own (Rec: x, z, group, sp)
    template <class R> void speciesCensus(const std::vector<R> &recs, bool shrubs) const;
    // <name>.vbevt beside the .vbtrees (tools/evt2raw.py), if any
    std::vector<int16_t> evt_;
    int evtW_ = 0, evtH_ = 0;
    float evtX0_ = 0, evtZ0_ = 0, evtCell_ = 30;
    bool loadSpecies(const std::string &path);
    // <name>.vbtmap beside the .vbtrees (tools/treemap_species.py, USFS TreeMap 2023 -- 2026-11-12, user: "implement the
    // starred ones"): under every 30 m cell the FIA plot TreeMap imputed there, and each plot's measured live trees
    // (species SPCD, height, trees per acre). speciesAt draws a lidar crown h m tall from its cell's plot's trees about
    // h m tall, weighted by how many the plot holds -- only species whose model this map builds (tmKindOnMap_) -- and
    // falls back to LANDFIRE's weights where the cell has no plot or no such tree.
    struct TmTree { uint16_t spcd, hdm; float w; };
    std::vector<uint16_t> tmGrid_;
    std::vector<uint32_t> tmFirst_;
    std::vector<TmTree> tmTrees_;
    int tmW_ = 0, tmH_ = 0;
    float tmX0_ = 0, tmZ0_ = 0, tmCell_ = 30;
    uint64_t tmKindOnMap_ = 0;   // bit k: pinegen kind k has a model on this map (generatePines' own filters)
    int tmPlotAt(float x, float z) const;   // the cell's local plot number (0: none)
    bool loadTreeMap(const std::string &path);
    int tmapSpecies(int spcd) const;   // FIA SPCD -> the pinegen kind this map draws it as (-1: none)
    int tmapPick(float x, float z, uint32_t hash, float hM) const;   // -1: no plot / no tree -> LANDFIRE
    uint8_t groupAt(float x, float z, uint32_t hash) const;
    int aspens_ = 0;   // trees the map puts in an aspen stand
    int oasisTrees_ = 0, oasisShrubs_ = 0;    // ...of them the oasis's
    int desertTrees_ = 0, desertShrubs_ = 0;   // crowns and shrubs the map puts in the desert (groupAt / shrubAt)
    static int64_t key(int rx, int rz) { return int64_t(rx) << 32 | int64_t(uint32_t(rz)); }
    std::vector<World::TreeSlot> slots_;
    struct Trunk {
        float x = 0, z = 0;   // WORLD metres (the re-base does not touch them)
        float y = 0, top = 0, r = 0;   // y above the datum
    };
    std::vector<Trunk> trunks_;   // per slot, as filled
    // THE WORKED TREES (see handleForSlot): which tree each slot draws, and every tree ever hit
    struct TreeId {
        int64_t k = 0;    // its region
        int32_t i = -1;   // its index in the region (-1: no tree)
        bool operator<(const TreeId &o) const { return k != o.k ? k < o.k : i < o.i; }
    };
    std::vector<TreeId> slotTree_;   // per slot
    struct Worked {
        TreeId id;
        int kind = -1;       // kinds_ index, when first hit
        int model = -1;      // its own carved model (World), -1: the kind's
        bool felled = false;
        int slot = -1;       // where it is drawn now, -1: streamed out
        // a worked BOULDER's column tops as it is now (World::startStreamMesh); null: the kind's. Shared, because the
        // walk's snapshot (RockNear) holds it and is read off the main thread while worked_ may grow
        std::shared_ptr<const std::vector<int16_t>> colTop;
        uint32_t rev = 0;              // bumped by each new colTop (rockSignature: the ground patch re-samples)
        bool hiveOff = false;          // its top came down with the BEEHIVE on it (toppleHive): the hive is not drawn again
        bool snow = false;             // first hit wearing its SNOW-DRESSED copy (snowModel_): it is regrown so
        int snowStage = kSnowStages - 1;   // ...at the stage it wore (snowStage_)
        // ITS SAPLING (user 2026-10-14: "when knocking a tree over, and it breaks into chunks, can you plant a sapling of
        // the same tree, wait 5 minutes, and it grows back into the same tree" / "plant the sapling exactly at the location
        // the tree was at"): a felled tree planted again (fellStreamed) -- clockS() then, -1 none. Its slot draws the
        // growth stage its age has reached (growStages: the tree's own voxels, smaller), then kRegrowS on the tree itself.
        double plantS = -1.0;
        int stage = -1;                // the stage its slot draws now (-1: none drawn)
        World::TreeSlot was;           // the tree as its slot drew it, for the day it stands again
        float trunkR = 0.0f;           // ...and its trunk's radius (the collider the swing and the walk read)
        // A BITTEN PLANT's OWN SWAY KIT (World::startStreamMesh, setKit): its carved voxels on its kind's boxes -- the
        // base first, then one per Kind::pieces entry (-1: carved to nothing); empty: none (it stands still)
        std::vector<int> kit;
    };
    // ...THE GROWTH STAGES, made with the trees (generateModels): the tree's own voxels in blocks of f, the commonest colour
    // of each block -- smallest first (a ~1.2 m sapling), each the next size up; planted kPlantVox deep as the tree is
    static std::vector<VoxModel> growStages(const VoxModel &tree);
    struct GrowStage {
        int model = -1;
        int sx = 0, sz = 0;   // its footprint (World's x and z), for the corner that puts its middle on the trunk
    };
    std::vector<std::vector<GrowStage>> grow_;   // by kind
    std::vector<int> growing_;                   // handles with a sapling growing
    void addGrowStages(World &world, int kind, const std::vector<VoxModel> &stages);
    World::TreeSlot growSlot(const Worked &w, int stage) const;   // the stage's slot, its middle on the tree's
    int growStageAt(const Worked &w, double nowS) const;          // the stage its age has reached
    bool slotHolds(const Worked &w) const;                        // its slot is still its own (not streamed out)
    void regrowTree(World &world, int handle);                    // the tree stands again, as if never touched
    void growTick(World &world);                                  // once an update: the saplings' stages
    std::vector<Worked> worked_;          // by handle
    std::map<TreeId, int> workedOf_;      // tree -> handle
    std::map<TreeId, SavedWork> pendingWork_;   // loaded (restoreWork), its region not filled yet
    std::vector<int> restoreSlots_;             // slots fill found with a saved cut: regrown and cut in update
    // a fill's question: is this tree gone -- felled this session, or by the save (a hive or a web on it goes too)
    bool treeGone(const TreeId &id) const {
        const auto w = workedOf_.find(id);
        if (w != workedOf_.end()) return worked_[size_t(w->second)].felled;
        const auto p = pendingWork_.find(id);
        return p != pendingWork_.end() && p->second.felled;
    }
    // ...and is its BEEHIVE gone: its tree's, or the top it hung on came down (toppleHive)
    bool hiveGone(const TreeId &id) const {
        if (treeGone(id)) return true;
        const auto w = workedOf_.find(id);
        if (w != workedOf_.end()) return worked_[size_t(w->second)].hiveOff;
        const auto p = pendingWork_.find(id);
        return p != pendingWork_.end() && p->second.hiveOff;
    }
    // ...and the generic part of fill for a slot that has no handle: a saved one made real (true: the slot is empty)
    bool fillSaved(int slot, const TreeId &id, int kind);
    void hookWorld(World &world);
    static constexpr float kTrunkCellM = 8.0f;
    std::unordered_map<int64_t, std::vector<int>> trunkGrid_;   // world 8 m cell -> slots
    static int64_t cellKey(int cx, int cz) { return int64_t(cx) << 32 | int64_t(uint32_t(cz)); }
    double placedOX_ = 0.0, placedOZ_ = 0.0;  // the ground's origin the slots were written for
    static bool readRecs(const std::string &path, std::vector<float> *rec, std::string *err);
    // ...BY SQUARE: <path> absent and <path>.idx there (mapserve.py publish) -- the squares within kSecNearM of the stream
    // centre read now (in *rec, as one file's), the rest left to a worker (startSections) that fetches them nearest the
    // eye first and hands their records to update (secPending_), which puts them in their regions
    struct SecLayer {
        std::string dir;                              // <path>.sec, the cache's
        int sectM = 5000, densest = 0;
        double offX = 0.0, offZ = 0.0;                // the records' block metres -> world
        std::vector<std::array<int, 2>> rest;         // the squares still to come
        bool on = false;
        // A LIVE MAP'S TREES BY DISTANCE (tools/livemap.py, user 2026-11-11 "yes" to lidar LODs): a square further
        // than liveFineM() comes first from <path>.lod (its trees found off ~6x thinner lidar), and is FETCHED AGAIN
        // from <path>.sec when the eye comes within liveFineM() -- the fine one replaces it (SecGot::replace)
        std::string lodDir;                           // <path>.lod, the cache's ("" when the map has no coarse copies)
        std::vector<std::array<int, 2>> fineLater;    // squares standing on their coarse copy
    };
    SecLayer sec_[2];   // (0 the shrubs, 1 the trees)
    std::atomic<double> secX_{0.0}, secZ_{0.0};
    std::mutex secMu_;
    struct SecGot {
        int layer = 1;
        std::vector<Rec> recs;
        bool replace = false;                         // (a refined square: its old records out first)
        double x0 = 0.0, z0 = 0.0, x1 = 0.0, z1 = 0.0;  // the square, world metres
    };
    std::vector<SecGot> secPending_;
    std::future<void> secWorker_;
    std::atomic<bool> secQuit_{false};
    mutable std::shared_mutex regionsMu_;   // canopyIn (the clipmap's worker) against update's merge
    bool readSectioned(int which, const std::string &path, double offX, double offZ, std::vector<float> *rec, std::string *err);
    static double liveReachM();   // V2_LIVE_REACH_M: a live map's square reach (0: all)
    static double liveFineM();    // V2_LIVE_FINE_M: within it a live map's trees come fine (1500)
    void startSections();
    void toRecs(int which, const std::vector<float> &rec, double offX, double offZ, uint32_t salt, std::vector<Rec> *out) const;
    int allocBlock(Layer &L, int n);
    void freeBlock(Layer &L, int start, int n);
    // A FREED TREE BLOCK WAITS (2026-11-13, "they unload and load again"): its slots are emptied at once, but World goes
    // on drawing a far tree that went until the far structure's next build (World::farGhost_) -- so the block is kept
    // out of the allocator until a build has passed (World::farBuilds), or ~25 s, or the band runs out (allocBlock)
    struct Limbo { int start = 0, n = 0; uint32_t builds = 0, tick = 0; };
    std::vector<Limbo> limbo_;
    uint32_t farBuildsSeen_ = 0;
    bool limboOn_ = false;
    // the eye's speed over the ground, and whether it is a jet's (update: no flowers or mushrooms grown past 90 m/s)
    uint64_t heldFar_ = 0;        // region fills held back for the far structure's room (update), since the last line said
    uint32_t heldFarTold_ = 0;
    // WHY A REGION WAITS (user 2026-11-19, bare 256 m squares on dia50 that "do eventually load"): counted by update, said
    // every 10 s while any tree region has no trees yet -- its ground's tiles not read in, no block free in the band, the
    // far structure's room (heldFar_), or the frame's share spent
    uint64_t waitGround_ = 0, waitBand_ = 0, waitCap_ = 0;
    uint64_t waitSlice_ = 0;   // (updates whose tree fills stopped at the frame's slice -- the 11-23 floor, kTreeFloorMs)
    int coarseNear_ = 0;       // (regions within 2 x thinR_ drawn coarser than wanted -- the 11-23 refine-near order)
    int nearWant_ = 0;         // (...and with the near NEW ones -- bare -- the extra room's trigger, 11-24)
    uint64_t coarseFar_ = 0;        // new regions filled coarser for the far room (update's guard)
    uint32_t coarseFarTold_ = 0;
    int bareRegions_ = 0;   // (tree regions wanted with no trees drawn yet, this update)
    std::chrono::steady_clock::time_point waitTold_{};
    bool fastEye_ = false, eyeSeen_ = false;
    bool highEye_ = false;   // (the eye well above the ground: no new flowers or mushrooms grown -- update's kPlantHighM)
public:
    bool swayPaused() const;   // the eye is too fast for the wind's motion to be seen (sway, the grass, the seaweed)
private:
    double eyeX_ = 0.0, eyeZ_ = 0.0, eyeMps_ = 0.0;
    std::chrono::steady_clock::time_point eyeT_{};
    void giveBack(Layer &L, int start, int len);   // a block back in the allocator, merged with its neighbours
    // ...MANY AT ONCE, in one sorted merge (2026-11-13: a load's limbo_ held thousands of blocks, and each went back with a
    // vector insert into the free list -- O(n^2), the suspect in a ~70 ms "tree fill" frame)
    void giveBackMany(Layer &L, std::vector<std::pair<int, int>> &blocks);
    // (trunkOut: the trunks' grid cells handed back, not put in trunkGrid_ -- update's parallel fills merge them in order)
    void fill(ClipGround &ground, int layer, int64_t k, const Active &a, std::vector<std::pair<int64_t, int>> *trunkOut = nullptr);
    bool fillsAlone(int layer, int64_t k) const;   // no worked or saved tree in it: its fill touches only its own slots
};

// THE WOOD'S SNOW ON A MODEL OF SOMEONE ELSE'S (user 2026-10-21: "let snow land and accumulate on the blue cottage just
// like everything else"): snowDress's copy -- up to `cap` voxels of the snow's three colours on every surface the sky
// sees, an empty model when the palette has no room -- and those colours forced to mat::SNOW_0..2 for the next
// addFlyerModel, so the tracer brings it in a voxel at a time (treeSnowHidden). See ForestApp::loadBuildHouse.
VoxModel treeSnowDressed(const VoxModel &m, uint32_t seed, int cap);
void forceTreeSnowColours(World &world);

}  // namespace v2
