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
#include "ui/holotext.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <utility>
#include <array>
#include <unordered_map>
#include <filesystem>
#include <system_error>
#include <climits>
#include <cstring>

namespace v2 {

bool campfireVox(VoxModel *out);   // ui/app_room.cpp -- the campfire's base and first flame, one model (the bench's campfire)
bool campfireLogsVox(VoxModel *out);   // ui/app_room.cpp -- its logs alone, no flame (the bench's campfire since 2026-12-07)
int benchCampFlame(double nowMs, int *sx, int *sy, int *sz);   // ui/app_room.cpp -- its logs + Flow's flame (-1: none yet)
bool bareArmVox(const std::string &dir, VoxModel *out);   // platform/app_load.cpp -- the empty hand's arm
const std::vector<uint8_t> *heldModelVoxels(int index, int *sx, int *sy, int *sz);   // world/world_held.cpp -- as meshed (null: made before it kept them)
extern Vec3 gViewPos, gViewDir;   // the camera as last drawn (platform/app_frame.cpp) -- the hand's mask is cast from it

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

// THE BENCH (/bench, user 2026-11-29: "let me spawn in the workbench with /bench"): game/assets/decoration/bench.vox
// (tools/make_benches.py roubo10 -- the walnut Roubo at 10 cm, the blueprint and workbench.vox's hammer, red pliers and
// wrench on its top at their own size) set down 1 m ahead of you on the lowest ground under its footprint, a quarter turn
// at a time, its vise side to you. Off a level only: drawn in the map editor's top slots (free off a level) and stood on /
// walked into through the editor's own hitbox (editBuildCollider, editSolids). Kept for the session, not saved; the
// oldest goes past kBenchMax. File statics, so a blink reload takes it (the class is untouched)
int gBenchAsk = 0;   // (ui/app_console.cpp's /bench: 1 set one down, 2 take every one away)
bool gBarrelColsOff = false;   // (ui/app_room.cpp tickBarrels: true while a barrel finds its own foot -- see barrelCols)
namespace {
constexpr int kBenchMax = 8;
struct BenchSpot {
    double wx = 0.0, wz = 0.0;   // the floor under its middle, WORLD metres across (an origin re-base moves nothing)
    float y = 0.0f;              // ...and its height (local, as the barrels')
    float yaw = 0.0f;
    bool on = false;
};
BenchSpot gBenchSpots[kBenchMax];
int gBenchNext = 0;
// THE CABIN'S OWN BENCH (user 2026-12-02: "make the bench with the axe inside the cabin, the crafting bench instead"): a
// spot flagged here is a fire lookout's -- set where its table stood (tickEditor, from houses_), never saved, never taken
// away by a new /bench or E bench, never carried off. (A flag of its own, not a BenchSpot field: blink refuses a file-static
// struct that changes size)
bool gCabinBenchM[kBenchMax] = {};
double gCabinBenchCheckMs = -1e12;
// where it stands in the lookout's voxels (cabin.vox, the engine's order: x, y UP, z): the table's place against the north
// wall -- x 49..64, z 23..30 -- the bench (21 x 8 today) centred along it, its back where the table's was (z 23), its corner
// on the 10 cm grid and kept inside the room (x 23..68), on the floor (its top voxel 210). Turned as /bench turns one for a
// player standing in the room (+z)
// (...ONE VOXEL OUT FROM THE WALL -- user 2026-12-02, a picture from the room facing the balcony door: "move the crafting
//  table to the right one voxel": its back 24, not the table's 23)
constexpr int kCabinTableMidX2 = 49 + 65, kCabinTableBackZ = 24, kCabinRoomX0 = 23, kCabinRoomX1 = 69;
constexpr float kCabinBenchY = 211.0f;
}   // namespace
extern bool gBuildOutline;   // (render/tracer.cpp: the build hologram as a wire outline)
bool craftCostOf(const std::string &tool, int kind[3], uint64_t bits[3]);   // (ui/app_room.cpp: kCraftables' recipe)
namespace {
int gBenchShown = kBenchMax;   // (every slot hidden on the first draw: a blink reload resets these statics, not the drawn slots)
int gBenchModel = -1, gBenchSx = 0, gBenchSy = 0, gBenchSz = 0;
bool gBenchTried = false, gBenchDirty = false;
std::filesystem::file_time_type gBenchStamp{};   // (bench.vox's write time when it was loaded -- an edit reloads it)
double gBenchCheckMs = -1e12;
// THE SETTLE (user 2026-11-29, v2_edit_006: "the object is noisy" -- "this noise has been an issue in the past with the
// cabin and was fixed"): an instance's motion is `at - wasAt` taken ONLY when it is published, so a prop published once
// reads as having jumped there for ever and Ray Reconstruction throws its history away every frame -- the cabin's
// 10-30 shimmer. Published once more the frame after every change (and after an origin re-base), its motion reads 0
int gBenchSettle = 0;
double gBenchOx = 1e300, gBenchOz = 1e300;
// THE PENCIL (user 2026-11-29: "when right clicking on the work bench, make the pencil levitate"): bench.vox's pencil drawn
// as its own prop on every bench (the slots under the benches'), a right click on a bench lifts it (benchRightClick) --
// it rises half a metre over 0.9 s and hangs there, bobbing and turning a little; a second right click sets it back down
int gPencilModel = -1, gPencilSx = 0, gPencilSy = 0, gPencilSz = 0;
int gPencilAt[3] = {0, 0, 0};   // (its corner in the bench's grid, FILE axes: x across, y along, z up)
// ...ITS LEAD DOWN AS IT RISES (user 2026-11-29: "have the pencil rotate with the led facing down when the player clicks on
// it"): which way its lead points at rest, FILE axes -- the darkest voxel's end of its long axis (found at load)
int gPencilLead[3] = {1, 0, 0};
float gPencilLift[kBenchMax] = {};
bool gPencilUp[kBenchMax] = {};
bool gPencilShown[kBenchMax] = {};
int gPencilSettle = 0;
double gPencilT = 0.0;
// (the pencil's levitation OFF -- user 2026-11-29: "remove the pencil levitating mechanic (keep it in code though)"; true
//  brings the right click's lift back. The pencil is still drawn as its own piece, at rest)
constexpr bool kPencilLevitates = false;
// THE STONE PICKAXE OVER THE BLUEPRINT (user 2026-11-29: "when right clicking have the stone pickaxe appear above the blue
// print"): stone_tools/stone_pick.vox at its own size, upright, its face to the bench's front -- a right click on a bench
// brings it up out of the blueprint to hang over it, bobbing and swaying a little; a second right click takes it back down
// into the print and away. Drawn in the slots under the pencils'
int gPickModel = -1, gPickSx = 0, gPickSy = 0, gPickSz = 0;
bool gPickTried = false;
float gPrintAt[3] = {-1.0f, -1.0f, -1.0f};   // (the blueprint's middle across and along, and its top -- bench grid, FILE axes)
float gPickLift[kBenchMax] = {};
bool gPickUp[kBenchMax] = {};
bool gPickShown[kBenchMax] = {};
int gPickSettle = 0;
// ...BUILT VOXEL BY VOXEL (user 2026-11-29: "instead of having the pickaxe rise from the bottom. have it have an assemble
// animation voxel by voxel"): each of its voxels a 1-voxel model of its colour, flown one after another up off the
// blueprint to its place in the hanging pickaxe -- the handle first, the head last -- and once all are home the whole
// model takes over and starts its bob and sway. The second right click is the same played backwards: it comes apart
// head first, each voxel flown back down into the print. gPickTau: the bench's place in that, 0 (in the print) .. the
// build's length + kPickEase (built, swaying in full). One bench at a time is built: the voxel slots are shared
struct PickVox {
    int x = 0, y = 0, z = 0;   // its place in stone_pick.vox (FILE axes)
    int model = -1;            // its colour's 1-voxel model
};
std::vector<PickVox> gPickVox;
float gPickTau[kBenchMax] = {};
float gPickSpin[kBenchMax] = {};   // (its turn about the vertical, radians)
int gPickVoxShown = 0;        // (voxel slots drawn last frame)
double gPickT = 0.0;          // (the pickaxes' own running clock: the bob and the sway)
constexpr float kPickStep = 0.06f, kPickFly = 0.38f, kPickEase = 0.5f;
constexpr int kPickVoxSlots = 400;   // (140 -> 400: the bench's sapling is pinegen slot 268, the sapling Engelmann spruce -- 370 voxels)   // (40 until 2026-11-29, user: "the sapling builds half way then then stop, where it builds the other half instantly": every voxel of a tool its own slot in flight -- the sapling has 104) -- (the voxel slots: under the pickaxes', kEditSlots has the room off a level)
// THE WHEEL GOES THROUGH THE TOOLS (user 2026-11-29: "letr me scroll to the axe with the scroll wheel"): with a tool hanging
// over a bench, the wheel on that bench takes it apart and builds the next (benchWheel) -- the stone pickaxe, the stone
// axe, round. Each its own file at its own size, its voxels as the pickaxe's (gPickVox is item 0's, kept for the old reads)
// ...EVERY STONE TOOL AND THE BOW (user 2026-11-29: "add in the rest of the stone tools + the bow"): the bow is its file's
// "base" piece -- the bow at rest, an arrow nocked (voxLoadRef's "#name"). A tool authored with its face along y (the
// shovel, the knife, the bow) is turned a quarter at load so every one shows its face to the bench's front
// A FIXED CAPACITY, NOT ITS COUNT (user 2026-12-03: "can you make it compile undre blink" -- the stick back on the bench):
// every per-tool array below is kBenchToolCap long whatever is on the list, so a new tool changes no array's size and a
// running game takes it on a blink reload (as kCraftables' kCraftCap, 2026-11-20). kBenchTools counts the tools listed
constexpr int kBenchToolCap = 24;
// TEN AGAIN (user 2026-12-03: "remove the campfire from the crafting bench"): the campfire was eleventh that morning (and
// the stick before it, for an hour) -- the loader still knows a "campfire" entry (campfireVox: campfire.vox is a scene of
// pieces) should one come back
// THE STICK ELEVENTH AGAIN (user 2026-12-03: "ok I updated stick_1... have it cost 25KB" -> "I dont see it in game"): the
// user's new stick_1.vox, 25 kb of wood (kCraftables' "stick")
// TEN AGAIN, 2ND TIME (user 2026-12-03, as its Flow flame went on it: "remove the campfire from the crafting bench"): the
// "campfire" entry stays eleventh in the lists below, past the count (benchCampFlame's flame for it stays, unused)
// THE CAMPFIRE BACK ON THE BENCH (user 2026-12-07: "take the campfire.vox object and make it craftable with just wood on the
// crafting bench"): eleventh again -- campfire.vox, kCraftables' "campfire" row (100 kb of wood, nothing else)
constexpr int kBenchTools = 11;
static_assert(kBenchTools <= kBenchToolCap, "the bench's list is full -- raise kBenchToolCap (a restart, once)");
//   (10: + the fishing rod, tenth -- user 2026-11-29: "add the fishing rod to the crafting menu. wood and string" + "and stone")
// (was 9:   // (the stick tenth and the spruce sapling eleventh came off -- user 2026-11-29: "remove the sapling from the crafting bench", "remove the stick from earth.bat and water.bat")
// (the steak eighth -- user 2026-11-29: "... so it can craft the steak"; the seeds ninth -- "with the foilage voxels be able to craft the seeds")
const char *const kBenchToolFileX[kBenchToolCap] = {
    "game/assets/stone_tools/stone_pick.vox",  "game/assets/stone_tools/stone_axe.vox",   "game/assets/stone_tools/stone_hoe.vox",
    "game/assets/stone_tools/stone_shovel.vox", "game/assets/stone_tools/stone_knife.vox", "game/assets/stone_tools/stone_spear.vox",
    "game/assets/stone_tools/bow_arrow/bow/base.vox#base", "game/assets/food/meat/steak/base.vox#raw", "game/assets/decoration/seeds.vox",
    "game/assets/stone_tools/fishing_rod.vox", "campfire"};   // (THE CAMPFIRE ELEVENTH IN THE STICK'S PLACE -- user 2026-12-03: "remove the hand held sticks ... replacing it with this campfire")   // (the campfire eleventh for a while on 2026-12-03 -- see kBenchTools; was, sapling.vox off since 2026-11-29)   // (+ "game/assets/decoration/sapling.vox" until 2026-11-29)   // (stick_1: the one leaf -- user 2026-11-29)
const char *const kBenchToolNameX[kBenchToolCap] = {"stone pickaxe", "stone axe", "stone hoe", "stone shovel", "stone knife", "stone spear", "bow",
                                                  "steak", "seeds", "fishing rod", "log"};   // ("log" -- user 2026-12-07: "call it log instead of campfire")
int gToolModelX[kBenchToolCap] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    gToolSxX[kBenchToolCap] = {}, gToolSyX[kBenchToolCap] = {}, gToolSzX[kBenchToolCap] = {};
std::vector<PickVox> gToolVoxX[kBenchToolCap];
// ITS TURN ABOUT ITS OWN WEIGHT (user 2026-11-29: "I need you to center the objects better. the hoe and bow dont look
// centered when rotating"): each tool's voxels' middle across and along (FILE axes, voxels from its corner) -- the spin's
// axis, over the print's middle; the box's middle was off for a hoe's blade to one side, a bow's nocked arrow
float gToolCxX[kBenchToolCap] = {}, gToolCyX[kBenchToolCap] = {};
bool gToolTurnedX[kBenchToolCap] = {};
long long gToolFileStamp[kBenchToolCap] = {};   // (each tool file's last-saved stamp, 0 not yet looked at -- tickEditor's 1 s check)
// THE HAMMER AND THE BLUEPRINT, FOUND (user 2026-11-29: "when hovering the mouse over the blueprint or hammer, have a white
// outline around the object" + "when clicking on the hammer, can you display all of the main voxels in the world"):
// their voxels in the bench's grid (FILE axes, from its corner) -- the hammer the piece on the top with grey AND brown in
// it, the print its blue voxels -- and the ring round each (gRingVol, the flyer's layout), drawn by the build hologram
// (see-through, after the denoiser) while the crosshair is on it
struct BenchPart {
    std::vector<int> vox;        // x | y << 8 | z << 16 (each 0..255)
    int lo[3] = {0, 0, 0}, hi[3] = {-1, -1, -1};
};
BenchPart gHammerPart, gPrintPart;
// THE HAMMER AND THE BLUEPRINT HOP WHEN YOU LOOK AT THEM (user 2026-12-02: "do the same bounce animation for the hammer and blue
// print. the bounce animation you just gave to the barrel"): each a piece of its own now -- the bench drawn without them
// (gBenchBodyModel; its collider keeps the whole bench, gBenchModel), each part its own model (gPartModel, its box gPartDim,
// file x / y along / z up) in the slots under the prices'. The crosshair coming onto one (gHoverBench / gHoverPart) starts the
// barrel's hop -- up kPartHopM and back over kPartHopMs, stretched going up, squat landing (ui/app_room.cpp gBarrelHop)
int gBenchBodyModel = -1, gPartModel[2] = {-1, -1}, gPartDim[2][3] = {};
constexpr double kPartHopMs = 320.0;
constexpr float kPartHopM = 0.08f;
int gPartHoverWas = -1;                  // (bench * 2 + part under the crosshair last frame, -1 none)
int gPartHop = -1;                       // (bench * 2 + part hopping)
double gPartHopT0 = -1e9;
int gPartSettle = 0;                     // (frames of drawing left after a hop or a redraw)
bool gPartShown[16] = {};                // (bench * 2 + part drawn last -- kBenchMax <= 8)
float gHoverDistM = 1e9f;                // (how far the hovered part is -- the hop's reach, kHopReachM)
// THE PENCIL HOPS WITH THE PRINT, ON ITS OWN (user 2026-12-02: "when the player hovers over the blueprint and it bounces, make the
// pencil bounce with it" + "but have it bounce seperate from the blue print"): the print's hop starts the pencil's, a beat later,
// a little higher and quicker -- its own hop, drawn in its own slot (gPencilModel)
// (REFINED -- user 2026-12-02: "the pencil clips through the blueprint, prevent that, and refine the animation, but its really
//  close": its foot is never under the print's top as the print rises and stretches (it rides it up, then is tossed on
//  higher); a thrown thing's arc (a parabola, was a sine); a small turn about the upright while it is in the air; and a
//  little second bounce as it lands, kPencilSettleMs -- the pencil block's hop)
constexpr double kPencilHopDelayMs = 60.0, kPencilHopMs = 300.0, kPencilSettleMs = 120.0;
constexpr float kPencilHopM = 0.11f, kPencilSettleM = 0.016f, kPencilTwist = 0.17f;
int gPencilHop = -1;                     // (the bench whose pencil hops)
double gPencilHopT0 = -1e9;
// ONCE PER LOOK (as the barrel's, ui/app_room.cpp kBarrelRehopMs -- user 2026-12-02 "the barrel was very glitchy and noisy"):
// the crosshair flicking off and on a part hops it again only after it has been off it this long; the reach lets go a
// little further out than it takes hold
// (450 -> 120 ms -- user 2026-12-02: "if I hover on the barrel too soon, it wont play the bounce animation"; one still in the air
//  is not started over)
constexpr double kPartRehopMs = 120.0;
constexpr float kHopReachOffM = 3.4f;
int gPartLatch = -1;
double gPartLatchMs = -1e9;
// ...ONLY WITHIN REACH (user 2026-12-02: "only have the players reach only so far.... when triggering the barrel bounce among the
// hammer and blurprint. there should be a limit in the reach"): 3 m from the eye -- the barrels' hop too (ui/app_room.cpp)
constexpr float kHopReachM = 3.0f;
std::vector<uint8_t> gRingVol[2];   // (0 the hammer's ring, 1 the print's -- ids in the bench's table, flyer layout)
int gBenchTopZ = 0;                 // (the bench top's row, FILE z)
int gHoverBench = -1, gHoverPart = -1;
// THE FLOATING TOOL'S POSE, kept for its wire (user 2026-11-29: "install the white wire frame around the item the cursor is
// pointing at"): each bench's whole tool as last published -- its box's middle and turned axes; gToolWireOn while shown
Vec3 gToolWireMid[kBenchMax], gToolWireR[kBenchMax], gToolWireIn[kBenchMax];
bool gToolWireOn[kBenchMax] = {};   // (what the crosshair is on: a bench and 0 the hammer / 1 the print)
int gRingSent = -1;                 // (which ring the hologram holds)
// ...AND THE VOXELS OF THE WORLD OVER THE BENCH (the hammer's left click): wood, stone, string, dirt, sand and foliage,
// a 2 x 2 x 2 cube each in kVoxKindRgb's colour, risen in a row over the bench, bobbing and turning; the click again
// puts them away
// (...AND MEAT, SEVENTH -- user 2026-11-29: "can you add meat bits to the line up so it can craft the steak")
constexpr int kKindN = 7;
// (bench i's hammer (r 0) / blueprint (r 1) slot -- as the pieces' draw counts it -- so its red can follow the bench's)
static int benchPartSlot(int i, int r) { return kEditSlot0 + kEditSlots - 1 - (5 * kBenchMax + kPickVoxSlots + 1 + kKindN) - (i * 2 + r); }
constexpr int kKindShowM[kKindN] = {kVkWood, kVkStone, kVkString, kVkDirt, kVkSand, kVkLeaves, kVkMeat};
// ...10 cm EACH (user 2026-11-29: "make sure the voxels are 10cm"), IN A COLUMN ON THE LEFT WITH THEIR NAMES AND HOW MUCH
// YOU HAVE ("make them aligned to the left with their names and how much you have"): one voxel a kind, the six stacked,
// each with "<name> <bits>" to its right -- the words written after the other players' tags clear their slots
// (benchLabels, from app_frame), in those slots, while no other player is about
int gKindCubeM[kKindN] = {-1, -1, -1, -1, -1, -1, -1};
// ...BUT NOT DIRT OR SAND ON THE HAMMER'S COLUMN (user 2026-11-29: "remove dirt, and sand from the voxel list"): their cubes
// stay made (a price can still show one), the column skips them -- not drawn, not clicked, not picked -- and closes up
constexpr bool kKindInColumn[kKindN] = {true, true, true, false, false, true, true};
constexpr int kKindColumnN = 5;
static_assert(3 * kBenchMax + kPickVoxSlots + 1 + kKindN + 2 * kBenchMax <= kEditSlots, "the bench's slots: under kEditSlots");
struct BenchLabel {
    std::string text;
    Vec3 left{0.0f, 0.0f, 0.0f}, right{1.0f, 0.0f, 0.0f}, up{0.0f, 1.0f, 0.0f};
};
std::vector<BenchLabel> gBenchLabels;
std::vector<bool> gBenchLabelSel;   // (each row's voxel picked -- index for index with gBenchLabels)
// THE TOOL'S PRICE BESIDE IT (user 2026-11-29: "have the voxel requirement to the left of the tool. if the player doesnt
// have enough voxels, the tool will blink red"): the crafting menu's own recipe (craftCostOf, kCraftables) -- a 10 cm
// voxel of each kind it costs, the bits beside it (Jost, drawEditorHud; red where you hold too few), the block on the
// left of the tool as you look at it; short of any of it, the tool flashes the struck red twice a second
struct ReqLabel {
    std::string text;
    Vec3 left{0.0f, 0.0f, 0.0f};
    bool red = false;
};
std::vector<ReqLabel> gReqLabels;
std::vector<float> gReqAlpha;   // (each label's fade, 0..1 -- index for index with gReqLabels)
std::vector<size_t> gReqChars;  // (...and how many of its letters are typed so far)
// (...and the way its line runs -- FIXED IN SPACE, user 2026-11-29: "when I move this text adjusts to my screen... keep it
//  fixed in space": the bench's own front-facing right, not the camera's; index for index with gReqLabels)
std::vector<Vec3> gReqPr;
// (...ON YOUR RIGHT, WHICHEVER SIDE YOU STAND -- user 2026-11-29, the words over each other from the bench's back: "its supposed
//  to be on the right side": the bench's axis, flipped to the side that is the player's right; flips only past +-0.25 so it
//  holds still side-on. 1 / -1 a bench)
float gReqSideM[kBenchMax] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
// (can the kit pay for bench tool `it` -- its recipe against the voxels held; `pay`: and take them. A tool with no recipe
//  costs nothing)
// (a bench tool's recipe by its kit name: the crafting menu's -- and the KNIFE, which has none there, at the stone tools'
//  price, the pick's (user 2026-11-29: "the knife doesnt display any voxels on the left. fix it"))
bool benchCost(const char *held, int kind[3], uint64_t bits[3]) {
    if (craftCostOf(held, kind, bits)) {
        // (THE BENCH'S BOW CARRIES ITS ARROW, AND THE ARROW A STONE HEAD -- user 2026-11-29: "if I select stone, string, and
        //  wood, then only the bow and arrow should appear": the bench's bow (bow/base.vox#base, an arrow nocked) costs the
        //  tools' 250 bits of stone besides its wood and string; the crafting menu's bow is as it was)
        if (std::string(held) == "bow")
            for (int j = 0; j < 3; ++j)
                if (kind[j] < 0) {
                    kind[j] = kVkStone, bits[j] = 250u;
                    break;
                }
        return true;
    }
    return std::string(held) == "stone knife" && craftCostOf("stone pick", kind, bits);
}
bool benchCanPay(World &world, const char *held, bool pay) {
    int kind[3] = {-1, -1, -1};
    uint64_t bits[3] = {0u, 0u, 0u};
    if (!benchCost(held, kind, bits)) return true;
    for (int j = 0; j < 3; ++j)
        if (kind[j] >= 0 && world.voxMem(kind[j]) < bits[j]) return false;
    if (pay)
        for (int j = 0; j < 3; ++j)
            if (kind[j] >= 0) world.takeVox(kind[j], bits[j]);
    return true;
}
int gReqCubesShown = 0;
std::string benchBits(uint64_t n) {   // (the crafting menu's bitsLabel, no space: "12.3kb")
    static const char *kUnit[7] = {"b", "kb", "mb", "gb", "tb", "pb", "eb"};
    if (n < 1000u) return std::to_string(n) + "b";
    double v = double(n);
    int u = 0;
    while (v >= 1000.0 && u < 6) v /= 1000.0, ++u;
    char buf[24];
    // (ONE PLACE PAST THE POINT AT MOST -- user 2026-11-29: "remove the third decimal ... it should only go one past the
    //  decimal": "7.50kb" -> "7.5kb")
    std::snprintf(buf, sizeof buf, v < 100.0 ? "%.1f%s" : "%.0f%s", v, kUnit[u]);
    // (...AND NONE WHEN IT IS NOUGHT -- user 2026-11-29: "if its 0 remove the decimal": "25.0kb" -> "25kb")
    if (v < 100.0 && std::lround(v * 10.0) % 10 == 0) std::snprintf(buf, sizeof buf, "%.0f%s", std::round(v), kUnit[u]);
    return buf;
}
int gKindModel[6] = {-1, -1, -1, -1, -1, -1};
int gKindsBench = -1;               // (the bench showing them)
bool gKindsUp = false, gKindsShown = false;
// (THE PICKS LET GO WITH THE COLUMN -- user 2026-12-03: "when closing the hammer ui, deselect whatever voxels are selected":
//  whatever put it away -- the hammer again, walking off, the bench carried -- or the column moving to another bench, the
//  bench it was over forgets its picks. Checked once a frame in tickEditor, against these)
int gKindsWasBench = -1;
bool gKindsWasUp = false;
float gKindsTau = 0.0f;
float gKindsHold = 0.0f;   // (seconds the column has stood all the way out -- its last rows' words type on it)
   // (turned a quarter at load: its x the file's y, its depth the file's -x)
int gTakeHeld = -1;                   // (the kit's slot the tool in flight becomes as it lands)
// LEFT CLICK TAKES IT (user 2026-11-29: "when the player does left click, it gets the item from the bench into the
// inventory"): a built tool under the crosshair -- benchLeftClick asks, tickEditor gives it (held_.give, the crafting
// menu's way) and flies it from the bench to you over kTakeMs, in its own slot; the bench is bare again
const char *const kBenchToolHeldX[kBenchToolCap] = {"stone pick", "stone axe", "stone hoe", "stone shovel", "stone knife", "stone spear", "bow",
                                                  "steak", "seeds", "fishing rod", "campfire"};
int gTakeAsk = -1;              // (the bench a left click asked to take from)
int gTakeTool = -1;             // (the tool on its way to you, -1 none)
double gTakeT0 = -1e12;
Vec3 gTakeFrom{0.0f, 0.0f, 0.0f}, gTakeR{1.0f, 0.0f, 0.0f}, gTakeIn{0.0f, 0.0f, 1.0f};
bool gTakeShown = false;
constexpr double kTakeMs = 450.0;
int gPickItem[kBenchMax] = {};   // (the tool a bench shows, or is building / taking apart)
int gPickNext[kBenchMax] = {};   // (the tool the wheel asked for: the one shown comes apart, then this one is built)
// ONE BUILD'S TIME, HOWEVER MANY VOXELS (user 2026-12-03: "can you speed up the campfire build out on the bench to match the
// speed of the other tools since theres more voxels"): a tool of more than kPickRefVox voxels sends them closer together,
// so it is built in a kPickRefVox tool's time (the tools are 3-29 voxels, ~2 s; the campfire's 99 took 6.3 s)
constexpr int kPickRefVox = 30;
float pickStepOf(int item) {
    const int n = int(gToolVoxX[std::clamp(item, 0, kBenchTools - 1)].size());
    return n > kPickRefVox ? kPickStep * float(kPickRefVox - 1) / float(n - 1) : kPickStep;
}
float pickBuildLen(int item) {
    return float(std::max(0, int(gToolVoxX[std::clamp(item, 0, kBenchTools - 1)].size()) - 1)) * pickStepOf(item) + kPickFly;
}

// A .vox WITH ITS ROTATIONS (user 2026-11-29: the edited bench.vox stands the pliers up with MagicaVoxel's rotate, and
// voxLoad honours only translations -- the pliers lay flat on the ground in front of the bench): voxLoad for the palette
// and the plain file, then, when any nTRN carries "_r", the pieces composed again here, each voxel turned by its node's
// 3x3 (the _r byte: bits 0-1 row 0's column, 2-3 row 1's, bits 4/5/6 the rows' signs) about its model's middle (size/2,
// the integer half voxLoad's translations use) and moved by the summed "_t"
// ...AND THE PENCIL LIFTED OUT (user 2026-11-29: "when right clicking on the work bench, make the pencil levitate"): the
// piece wearing the pencil's pink eraser is left out of the bench and handed back alone in `pencil` (sx 0: none), with
// its corner's place in the bench's grid (file axes) in `pencilAt`
// ...and THE BLUEPRINT found: `printAt` its blue voxels' middle across and along and the top of them (all -1: none)
bool benchLoadVox(const std::string &path, VoxModel *out, std::string *err, VoxModel *pencil, int pencilAt[3], float printAt[3],
                  BenchPart *hammer, BenchPart *print, int *topZ) {
    *hammer = BenchPart{}, *print = BenchPart{};
    *topZ = 0;
    printAt[0] = printAt[1] = printAt[2] = -1.0f;
    pencil->sx = pencil->sy = pencil->sz = 0;
    pencil->m.clear();
    if (!voxLoad(path, out, err)) return false;
    std::vector<uint8_t> raw;
    if (!voxReadFile(path, &raw, err) || raw.size() < 8) return true;
    struct Mdl { int sx = 0, sy = 0, sz = 0; const uint8_t *v = nullptr; size_t n = 0; };
    struct Node {
        int kind = 0;   // 0 nTRN, 1 nGRP, 2 nSHP
        std::vector<int> kids;
        int r[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        int t[3] = {0, 0, 0};
    };
    std::vector<Mdl> mdls;
    std::vector<std::pair<int, Node>> nodes;
    bool rotated = false;
    const size_t N = raw.size();
    // (a DICT: its pairs, or false when it runs off the chunk)
    const auto dict = [&](size_t &o, size_t end, std::string *t, std::string *r) -> bool {
        if (o + 4 > end) return false;
        const int n = i32le(raw.data(), o);
        o += 4;
        for (int i = 0; i < n; ++i) {
            std::string kv[2];
            for (int h = 0; h < 2; ++h) {
                if (o + 4 > end) return false;
                const int len = i32le(raw.data(), o);
                o += 4;
                if (len < 0 || o + size_t(len) > end) return false;
                kv[h].assign(reinterpret_cast<const char *>(raw.data()) + o, size_t(len));
                o += size_t(len);
            }
            if (t && kv[0] == "_t") *t = kv[1];
            if (r && kv[0] == "_r") *r = kv[1];
        }
        return true;
    };
    int sx = 0, sy = 0, sz = 0;
    size_t o = 8;
    while (o + 12 <= N) {
        const uint8_t *id = raw.data() + o;
        const size_t content = size_t(std::max(0, i32le(raw.data(), o + 4)));
        const size_t children = size_t(std::max(0, i32le(raw.data(), o + 8)));
        const size_t body = o + 12, end = body + content;
        if (end > N) break;
        if (std::memcmp(id, "MAIN", 4) == 0) {
            o = end;
            continue;
        }
        if (std::memcmp(id, "SIZE", 4) == 0 && content >= 12) {
            sx = i32le(raw.data(), body), sy = i32le(raw.data(), body + 4), sz = i32le(raw.data(), body + 8);
        } else if (std::memcmp(id, "XYZI", 4) == 0 && content >= 4) {
            Mdl m;
            m.sx = sx, m.sy = sy, m.sz = sz;
            m.n = size_t(std::max(0, i32le(raw.data(), body)));
            m.v = raw.data() + body + 4;
            if (4 + m.n * 4 <= content) mdls.push_back(m);
        } else if (std::memcmp(id, "nTRN", 4) == 0 || std::memcmp(id, "nGRP", 4) == 0 || std::memcmp(id, "nSHP", 4) == 0) {
            Node nd;
            size_t q = body;
            const int nid = q + 4 <= end ? i32le(raw.data(), q) : -1;
            q += 4;
            bool ok = nid >= 0 && dict(q, end, nullptr, nullptr);
            if (ok && id[1] == 'T') {
                nd.kind = 0;
                if (q + 16 > end) ok = false;
                if (ok) {
                    nd.kids.push_back(i32le(raw.data(), q));
                    const int frames = i32le(raw.data(), q + 12);
                    q += 16;
                    std::string t, r;
                    if (frames > 0) ok = dict(q, end, &t, &r);   // (frame 0's)
                    int v[3];
                    if (ok && std::sscanf(t.c_str(), "%d %d %d", &v[0], &v[1], &v[2]) == 3) nd.t[0] = v[0], nd.t[1] = v[1], nd.t[2] = v[2];
                    if (ok && !r.empty()) {
                        const int b = std::atoi(r.c_str());
                        const int c0 = b & 3, c1 = (b >> 2) & 3, c2 = 3 - c0 - c1;
                        if (c0 != c1 && c0 < 3 && c1 < 3 && c2 >= 0 && c2 < 3) {
                            const int col[3] = {c0, c1, c2};
                            for (int i = 0; i < 3; ++i)
                                for (int j = 0; j < 3; ++j) nd.r[i][j] = j == col[i] ? ((b >> (4 + i)) & 1 ? -1 : 1) : 0;
                            if (b != 4) rotated = true;   // (4: the identity's byte)
                        }
                    }
                }
            } else if (ok && id[1] == 'G') {
                nd.kind = 1;
                const int n = q + 4 <= end ? i32le(raw.data(), q) : 0;
                q += 4;
                for (int i = 0; i < n && q + 4 <= end; ++i, q += 4) nd.kids.push_back(i32le(raw.data(), q));
            } else if (ok) {
                nd.kind = 2;
                const int n = q + 4 <= end ? i32le(raw.data(), q) : 0;
                q += 4;
                for (int i = 0; i < n && ok && q + 4 <= end; ++i) {
                    nd.kids.push_back(i32le(raw.data(), q));
                    q += 4;
                    ok = dict(q, end, nullptr, nullptr);
                }
            }
            if (ok) nodes.push_back({nid, nd});
        }
        o = end + children;
    }
    (void)rotated;   // (composed here whatever its turns: the pencil is a piece of its own)
    if (mdls.size() < 2) return true;   // (voxLoad's own reading is the whole answer)
    // (the eraser: a pink -- red high, blue high, green well under red)
    const auto pinkEntry = [&](uint8_t c) {
        if (!c) return false;
        const auto &q = out->pal[size_t(c) - 1];
        return q[0] > 200 && q[2] > 160 && int(q[0]) - int(q[1]) > 40;
    };
    struct Vx { int x, y, z; uint8_t c; bool pen; };
    std::vector<Vx> vx;
    struct Frame { int id; int r[3][3]; int t[3]; };
    std::vector<Frame> stack;
    stack.push_back({0, {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {0, 0, 0}});
    int guard = 0;
    while (!stack.empty() && ++guard < 4096) {
        const Frame f = stack.back();
        stack.pop_back();
        const Node *nd = nullptr;
        for (const auto &p : nodes)
            if (p.first == f.id) nd = &p.second;
        if (!nd) continue;
        if (nd->kind == 0) {   // R' = R * Rn, T' = R * tn + T
            Frame g{nd->kids.empty() ? -1 : nd->kids[0], {}, {}};
            for (int i = 0; i < 3; ++i) {
                g.t[i] = f.t[i];
                for (int j = 0; j < 3; ++j) {
                    g.r[i][j] = 0;
                    for (int k = 0; k < 3; ++k) g.r[i][j] += f.r[i][k] * nd->r[k][j];
                    g.t[i] += f.r[i][j] * nd->t[j];
                }
            }
            stack.push_back(g);
        } else if (nd->kind == 1) {
            for (int k : nd->kids) {
                Frame g = f;
                g.id = k;
                stack.push_back(g);
            }
        } else {
            for (int m : nd->kids) {
                if (m < 0 || m >= int(mdls.size())) continue;
                const Mdl &md = mdls[size_t(m)];
                const int h[3] = {md.sx / 2, md.sy / 2, md.sz / 2};
                bool pen = false;   // (a small piece with the eraser on it)
                for (size_t q = 0; q < md.n && md.n <= 12; ++q) pen = pen || pinkEntry(md.v[q * 4 + 3]);
                for (size_t q = 0; q < md.n; ++q) {
                    const uint8_t *p = md.v + q * 4;
                    const int rel[3] = {int(p[0]) - h[0], int(p[1]) - h[1], int(p[2]) - h[2]};
                    int w[3];
                    for (int i = 0; i < 3; ++i) w[i] = f.t[i] + f.r[i][0] * rel[0] + f.r[i][1] * rel[1] + f.r[i][2] * rel[2];
                    vx.push_back({w[0], w[1], w[2], p[3], pen});
                }
            }
        }
    }
    if (vx.empty()) return true;
    int lo[3] = {INT_MAX, INT_MAX, INT_MAX}, hi[3] = {INT_MIN, INT_MIN, INT_MIN};
    for (const Vx &v : vx) {
        lo[0] = std::min(lo[0], v.x), lo[1] = std::min(lo[1], v.y), lo[2] = std::min(lo[2], v.z);
        hi[0] = std::max(hi[0], v.x), hi[1] = std::max(hi[1], v.y), hi[2] = std::max(hi[2], v.z);
    }
    out->sx = hi[0] - lo[0] + 1, out->sy = hi[1] - lo[1] + 1, out->sz = hi[2] - lo[2] + 1;
    out->m.assign(size_t(out->sx) * size_t(out->sy) * size_t(out->sz), 0);
    int plo[3] = {INT_MAX, INT_MAX, INT_MAX}, phi[3] = {INT_MIN, INT_MIN, INT_MIN};
    for (const Vx &v : vx) {
        if (v.pen) {
            plo[0] = std::min(plo[0], v.x), plo[1] = std::min(plo[1], v.y), plo[2] = std::min(plo[2], v.z);
            phi[0] = std::max(phi[0], v.x), phi[1] = std::max(phi[1], v.y), phi[2] = std::max(phi[2], v.z);
            continue;   // (not in the bench: drawn on its own)
        }
        out->m[size_t(v.x - lo[0]) + size_t(v.y - lo[1]) * size_t(out->sx) + size_t(v.z - lo[2]) * size_t(out->sx) * size_t(out->sy)] = v.c;
    }
    {   // (THE HAMMER AND THE PRINT -- see BenchPart: the top's row the fullest; the pieces over it, 8-connected)
        const auto key = [&](int x, int y, int z) { return (x - lo[0]) | ((y - lo[1]) << 8) | ((z - lo[2]) << 16); };
        std::vector<int> rowN(size_t(out->sz), 0);
        for (const Vx &v : vx) ++rowN[size_t(v.z - lo[2])];
        int top = 0;
        for (int z = 0; z < out->sz; ++z)
            if (rowN[size_t(z)] > rowN[size_t(top)]) top = z;
        *topZ = top;
        const auto colourOf = [&](uint8_t c) { return out->pal[size_t(c) - 1]; };
        const auto isBlue = [&](uint8_t c) { const auto q = colourOf(c); return int(q[2]) > int(q[0]) + 60 && q[2] > 120; };
        const auto isGrey = [&](uint8_t c) {
            const auto q = colourOf(c);
            return std::abs(int(q[0]) - int(q[1])) < 14 && std::abs(int(q[1]) - int(q[2])) < 14 && q[0] > 60;
        };
        const auto isBrown = [&](uint8_t c) {
            const auto q = colourOf(c);
            return int(q[0]) > int(q[1]) && int(q[1]) > int(q[2]) && int(q[0]) - int(q[2]) >= 35;
        };
        std::unordered_map<int, uint8_t> above;
        for (const Vx &v : vx)
            if (!v.pen && v.z - lo[2] > top) above[key(v.x, v.y, v.z)] = v.c;
        std::unordered_map<int, bool> seen;
        size_t bestN = 0;
        for (const auto &kv : above) {
            if (seen.count(kv.first)) continue;
            std::vector<int> comp, st{kv.first};
            seen[kv.first] = true;
            bool grey = false, brown = false, blue = false;
            while (!st.empty()) {
                const int k = st.back();
                st.pop_back();
                comp.push_back(k);
                const uint8_t c = above[k];
                grey = grey || isGrey(c), brown = brown || isBrown(c), blue = blue || isBlue(c);
                const int x = k & 255, y = (k >> 8) & 255, z = k >> 16;
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            if ((dx | dy | dz) == 0 || x + dx < 0 || y + dy < 0) continue;
                            const int q = (x + dx) | ((y + dy) << 8) | ((z + dz) << 16);
                            if (above.count(q) && !seen.count(q)) seen[q] = true, st.push_back(q);
                        }
            }
            if (grey && brown && !blue && comp.size() > bestN) {
                bestN = comp.size();
                hammer->vox = comp;
            }
        }
        // (THE WHOLE SHEET, ITS INK TOO -- user 2026-11-29: "remove the outline box within the blue print": the white ink
        //  voxels were holes in a blue-only part, and the wire framed each one; now every voxel inside the blue's box)
        int qlo[3] = {INT_MAX, INT_MAX, INT_MAX}, qhi[3] = {INT_MIN, INT_MIN, INT_MIN};
        for (const Vx &v : vx)
            if (!v.pen && isBlue(v.c)) {
                const int c3[3] = {v.x, v.y, v.z};
                for (int i = 0; i < 3; ++i) qlo[i] = std::min(qlo[i], c3[i]), qhi[i] = std::max(qhi[i], c3[i]);
            }
        if (qlo[0] != INT_MAX)
            for (const Vx &v : vx)
                if (!v.pen && v.x >= qlo[0] && v.x <= qhi[0] && v.y >= qlo[1] && v.y <= qhi[1] && v.z >= qlo[2] && v.z <= qhi[2])
                    print->vox.push_back(key(v.x, v.y, v.z));
        for (BenchPart *bp : {hammer, print})
            for (int k : bp->vox) {
                const int c[3] = {k & 255, (k >> 8) & 255, k >> 16};
                for (int i = 0; i < 3; ++i) {
                    if (bp->hi[i] < bp->lo[i]) bp->lo[i] = bp->hi[i] = c[i];
                    bp->lo[i] = std::min(bp->lo[i], c[i]), bp->hi[i] = std::max(bp->hi[i], c[i]);
                }
            }
        std::printf("v2: bench -- the top at row %d; the hammer %zu voxels, the blueprint %zu\n", top, hammer->vox.size(),
                    print->vox.size()), std::fflush(stdout);
    }
    {   // (the blueprint: the blue voxels -- blue well over red, and bright)
        int blo[3] = {INT_MAX, INT_MAX, INT_MAX}, bhi[3] = {INT_MIN, INT_MIN, INT_MIN};
        for (const Vx &v : vx) {
            if (v.pen || !v.c) continue;
            const auto &q = out->pal[size_t(v.c) - 1];
            if (!(int(q[2]) > int(q[0]) + 60 && q[2] > 120)) continue;
            blo[0] = std::min(blo[0], v.x), blo[1] = std::min(blo[1], v.y), blo[2] = std::min(blo[2], v.z);
            bhi[0] = std::max(bhi[0], v.x), bhi[1] = std::max(bhi[1], v.y), bhi[2] = std::max(bhi[2], v.z);
        }
        if (blo[0] != INT_MAX) {
            printAt[0] = 0.5f * float(blo[0] + bhi[0] + 1) - float(lo[0]);
            printAt[1] = 0.5f * float(blo[1] + bhi[1] + 1) - float(lo[1]);
            printAt[2] = float(bhi[2] + 1 - lo[2]);
        }
    }
    if (plo[0] != INT_MAX) {
        pencil->sx = phi[0] - plo[0] + 1, pencil->sy = phi[1] - plo[1] + 1, pencil->sz = phi[2] - plo[2] + 1;
        pencil->pal = out->pal;
        pencil->m.assign(size_t(pencil->sx) * size_t(pencil->sy) * size_t(pencil->sz), 0);
        for (const Vx &v : vx)
            if (v.pen)
                pencil->m[size_t(v.x - plo[0]) + size_t(v.y - plo[1]) * size_t(pencil->sx) +
                          size_t(v.z - plo[2]) * size_t(pencil->sx) * size_t(pencil->sy)] = v.c;
        for (int i = 0; i < 3; ++i) pencilAt[i] = plo[i] - lo[i];
        std::printf("v2: bench -- the pencil is its own piece: %d x %d x %d at (%d, %d, %d) in the bench\n", pencil->sx, pencil->sy,
                    pencil->sz, pencilAt[0], pencilAt[1], pencilAt[2]), std::fflush(stdout);
    }
    std::printf("v2: bench -- %s composed (its rotations honoured): %d x %d x %d, %zu voxels\n", path.c_str(), out->sx, out->sy, out->sz,
                vx.size()), std::fflush(stdout);
    return true;
}
// (the hitboxes: one a bench, never moved in memory -- a Solid handed out this frame points into its voxels)
template <class C> C *benchCols() {
    static C cols[kBenchMax];
    return cols;
}
// ...AND THE BARRELS' (user 2026-12-02: "give the barrel a hitbox"): one a placed barrel, its own voxels, walked into and
// stood on as a bench is (editSolids) -- built in tickEditor's off-level pass as they are set down or move
constexpr int kBarrelColMax = 32;   // (kBarrelSlots: the most barrels drawn)
template <class C> C *barrelCols() {
    static C cols[kBarrelColMax];
    return cols;
}
}   // namespace

// THE HAMMER PICKS THE VOXELS, THE BLUEPRINT SHOWS WHAT THEY MAKE (user 2026-11-29: "from the hammer, the player can
// select which voxels they want... the bench remembers, then when they go to select the blue print.... any tools that can
// be crafted using those materials will show"): a left click on a voxel of the hammer's column (or its words) picks it
// or lets it go -- gKindSelM, a bench each, kept; the blueprint's right click then builds only a tool whose whole recipe
// is among the picked kinds (benchToolFits), the wheel steps only through those; none: a word to say so
namespace {
bool gKindSelM[kBenchMax][kKindN] = {};
Vec3 gKindRowAtM[kKindN];                 // (where each row's voxel hangs this frame -- the tick writes it)
Vec3 gKindRowPr{1.0f, 0.0f, 0.0f};  // (...and the page's right, level)
Vec3 gKindCubeR{1.0f, 0.0f, 0.0f}, gKindCubeIn{0.0f, 0.0f, 1.0f};   // (the voxels' own axes -- square to the bench)
bool gKindRowsLive = false;         // (the column is up and still: its rows can be clicked)
std::string gBenchSay;              // (a word for the parrot -- the tick says it: these clicks have no app to hand)
// THE BENCH'S 8-BIT SOUNDS (user 2026-11-29: "can you add sounds from the 8 bit file to the crafting bench.. only in
// water.bat for now"): source/audio/8bit's Retro UI cues as game/sound/bench_*.wav, each at -34 LUFS (kBenchCueBase) --
// the column opening / closing, a voxel picked / let go, a tool building / coming apart, the wheel's switch, a tool into
// the hand, a refusal. Asked for by the clicks (gBenchSfx, a bit each), played by the tick; only where V2_BENCH_SFX is set
// (water.bat), elsewhere the bench keeps the sounds it had
enum : unsigned { kSfxOpen = 1u, kSfxClose = 2u, kSfxPick = 4u, kSfxUnpick = 8u, kSfxBuild = 16u, kSfxApart = 32u,
                  kSfxSwitch = 64u, kSfxTake = 128u, kSfxDeny = 256u };
unsigned gBenchSfx = 0u;
int gBenchCue[9] = {-2, -2, -2, -2, -2, -2, -2, -2, -2};
const char *const kBenchCueFile[9] = {"bench_open", "bench_close", "bench_pick", "bench_unpick", "bench_build",
                                      "bench_apart", "bench_switch", "bench_take", "bench_deny"};
const float kBenchCueBase[9] = {0.385f, 0.359f, 0.32f, 0.309f, 0.26f, 0.302f, 0.32f, 0.251f, 0.55f};
bool benchSfxOn() {
    static const bool on = std::getenv("V2_BENCH_SFX") != nullptr;
    return on;
}
bool benchToolFits(int bench, int it) {
    int kind[3] = {-1, -1, -1};
    uint64_t bits[3] = {0u, 0u, 0u};
    if (bench < 0 || !benchCost(kBenchToolHeldX[it], kind, bits)) return false;
    bool any = false;
    bool uses[kKindN] = {};
    for (int j = 0; j < 3; ++j) {
        if (kind[j] < 0) continue;
        int ci = -1;
        for (int q = 0; q < kKindN; ++q)
            if (kKindShowM[q] == kind[j]) ci = q;
        if (ci < 0 || !gKindSelM[bench][ci]) return false;
        uses[ci] = true;
        any = true;
    }
    // ...AND EVERY PICKED VOXEL USED (user 2026-11-29: "only shows items that have only those voxels. for example. if I
    // select stone, string, and wood, then only the bow and arrow should appear, since a stone pickaxe does not have
    // string"): the recipe's kinds are exactly the picked ones -- none it lacks, none left over
    for (int q = 0; q < kKindN; ++q)
        if (gKindSelM[bench][q] && !uses[q]) return false;
    return any;
}
// (the next tool from `from` that fits, `step` a way round; -1 none)
int benchNextFit(int bench, int from, int step) {
    for (int k = 0; k < kBenchTools; ++k) {
        const int it = ((from + step * k) % kBenchTools + kBenchTools) % kBenchTools;
        if (benchToolFits(bench, it)) return it;
    }
    return -1;
}
}   // namespace

// SHIFT + LEFT CLICK HELD CARRIES A BENCH (user 2026-11-29: "let me move the bench by holding shift and hold left click"):
// the bench under the crosshair is taken (benchShiftGrab, the left button's press with Shift); while the button stays down
// it slides over the ground the grab's distance ahead of you, standing on the lowest ground under it, its tool and words
// going with it; let go, it is set down there -- on a 10 cm line, its hitbox built again
namespace {
int gBenchGrab = -1;          // (the bench carried, -1 none)
bool gBenchGrabFresh = false; // (the grab's first frame: its distance is measured then)
float gBenchGrabDist = 2.0f;  // (how far ahead it rides, level metres)
// E HANDS YOU A BENCH TO PUT DOWN (user 2026-11-29: "remove the ui on e. (keep in code). when the player presses e, have him
// have the crafting bench to place down. then left click to place, just like how it already does when shifting and
// dragging the bench" -- "put it on water and earth.bat"): E (benchPlaceKey) makes a bench and carries it as the Shift
// drag does -- turned its back to you, following the crosshair over the ground -- until a left click (benchPlaceClick)
// sets it down; E again takes it away
bool gBenchPlacing = false;   // (the carried bench is E's, not yet put down)
bool gBenchPlaceClick = false;
}   // namespace
void benchPlaceKey() {
    gBenchAsk = gBenchPlacing ? 4 : 3;   // (3: make one and carry it; 4: the one being placed, away)
}
bool benchPlaceClick() {
    if (!gBenchPlacing) return false;
    gBenchPlaceClick = true;
    return true;
}
// (is world point `p` -- local metres -- inside a standing bench's box, a few cm round it? the swing's wood thump asks)
bool benchHolds(const Vec3 &p) {
    if (gBenchModel < 0 || gBenchOx > 1e299) return false;
    const Vec3 up(0.0f, 1.0f, 0.0f);
    for (int i = 0; i < kBenchMax; ++i) {
        const BenchSpot &b = gBenchSpots[i];
        if (!b.on) continue;
        const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
        const Vec3 c(float(b.wx - gBenchOx), b.y + 0.5f * float(gBenchSy) * VOXEL_M, float(b.wz - gBenchOz));
        const Vec3 d = p - c;
        if (std::fabs(dot(d, right)) <= 0.5f * float(gBenchSx) * VOXEL_M + 0.06f && std::fabs(d.y) <= 0.5f * float(gBenchSy) * VOXEL_M + 0.06f &&
            std::fabs(dot(d, into)) <= 0.5f * float(gBenchSz) * VOXEL_M + 0.06f)
            return true;
    }
    return false;
}
bool benchShiftGrab(const Vec3 &eye, const Vec3 &dir) {
    if (gBenchModel < 0 || gBenchOx > 1e299) return false;
    const Vec3 up(0.0f, 1.0f, 0.0f);
    int best = -1;
    float bestT = 5.0f;
    for (int i = 0; i < kBenchMax; ++i) {
        const BenchSpot &b = gBenchSpots[i];
        if (!b.on) continue;
        const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
        const Vec3 c(float(b.wx - gBenchOx), b.y + 0.5f * float(gBenchSy) * VOXEL_M, float(b.wz - gBenchOz));
        const Vec3 ax[3] = {right, up, into};
        const float half[3] = {0.5f * float(gBenchSx) * VOXEL_M, 0.5f * float(gBenchSy) * VOXEL_M, 0.5f * float(gBenchSz) * VOXEL_M};
        const float t = rayBox(eye, dir, c, ax, half, bestT);
        if (t >= 0.0f && t < bestT) bestT = t, best = i;
    }
    if (best < 0) return false;
    if (gCabinBenchM[best]) return false;   // (the cabin's bench stays where it is -- see gCabinBenchM)
    gBenchGrab = best, gBenchGrabFresh = true;
    std::printf("v2: bench -- shift + left click: bench %d taken up\n", best), std::fflush(stdout);
    return true;
}

// A CLICK OFF THE BENCH PUTS ITS THINGS AWAY (user 2026-11-29: "implement where if the user clicks off the bench, it closes
// the bench ui's"): a left or right click whose ray meets no bench -- its tool comes apart into the print, its voxels'
// column sinks; the click goes on to the hand as it would
// ...NOT WHEN IT PUT SOMETHING AWAY (user 2026-12-02: "when Im in the ui's and I hit outside the ui, dont make the player
// hit"): true when anything was up -- that click is spent closing it (no swing, no right click's own thing); a click with
// nothing up goes on to the hand as before
bool benchCloseUis() {
    bool closed = false;
    for (int i = 0; i < kBenchMax; ++i)
        if (gPickUp[i]) {
            gPickUp[i] = false;
            gPickTau[i] = std::min(gPickTau[i], pickBuildLen(gPickItem[i]));
            gBenchSfx |= kSfxApart;
            closed = true;
        }
    if (gKindsUp) gKindsUp = false, gBenchSfx |= kSfxClose, closed = true;
    return closed;
}

// A ROW OF THE HAMMER'S COLUMN UNDER THE CROSSHAIR: its voxel picked, or let go -- true: the click was that. On EITHER
// button (user 2026-12-07: "when I click on the hammer in the crating menu, and try to select a voxel, its not selcting":
// the pick was the right button's alone, and a left click on the column counted as a click off the bench -- it put the
// column away)
static bool benchRowPick(const Vec3 &eye, const Vec3 &dir) {
    if (gKindRowsLive && gKindsBench >= 0) {
        const Vec3 up(0.0f, 1.0f, 0.0f), pin = cross(gKindRowPr, up);
        int hit = -1;
        // THE ROW NEAREST THE CLICK, ON THE COLUMN'S OWN PLANE (user 2026-12-08: "can you work on the hit detection when selecting
        // voxels in the crafting bench: sometimes it doesnt register that I clicked it"): each row was a thin box (7 cm up and
        // down of a voxel 15 cm from the next, 40 cm across) -- a click between two rows or out on the name missed, and a missed
        // click counted as one off the bench: the column went away unsaid (the log: "shown" three times running). Now the ray
        // meets the column's plane (the rows stand in it, facing you) and the row whose middle is nearest up and down takes
        // it -- each row half the 15 cm to its neighbours, across from the name's start (~75 cm left) to past its number;
        // a click near the column but on no row is spent there (nothing changes, the column stays)
        bool nearColumn = false;
        {
            const float den = dot(dir, pin);
            float bestDy = 1e9f;
            for (int k = 0; k < kKindN && std::fabs(den) > 1e-4f; ++k) {
                if (!kKindInColumn[k]) continue;   // (dirt, sand: not on the column)
                const Vec3 c = gKindRowAtM[k];     // (the voxel and its words -- the name on its left, the number on its right)
                if (c.y < -1.0e5f) continue;       // (not out of the hammer yet)
                const float t = dot(c - eye, pin) / den;
                if (t < 0.0f || t > 6.0f) continue;
                const Vec3 p = eye + dir * t - c;
                const float dx = dot(p, gKindRowPr), dy = p.y;
                if (dx < -0.85f || dx > 0.5f) continue;
                if (std::fabs(dy) < 0.25f) nearColumn = true;
                if (std::fabs(dy) <= 0.085f && std::fabs(dy) < bestDy) bestDy = std::fabs(dy), hit = k;
            }
        }
        if (hit < 0 && nearColumn) return true;   // (close to it, on no row: spent here -- not a click off the bench)
        if (hit >= 0) {
            gKindSelM[gKindsBench][hit] = !gKindSelM[gKindsBench][hit];
            gBenchSfx |= gKindSelM[gKindsBench][hit] ? kSfxPick : kSfxUnpick;
            std::printf("v2: bench -- the hammer: %s %s\n", voxKindName(kKindShowM[hit]), gKindSelM[gKindsBench][hit] ? "picked" : "let go"),
                std::fflush(stdout);
            // THE MIDDLE FOLLOWS THE PICK (user 2026-11-29: "when I select voxels on the left side, it automatically updates
            // the objects in the middle that can be crafted"): the tool up keeps its place while the picked voxels still make
            // it; else the next that they make builds at once (raised if none was up, as the wheel's switch); nothing they make
            // -- the tool comes apart
            {
                const int bb = gKindsBench;
                const int cur = std::clamp(gPickNext[bb], 0, kBenchTools - 1);
                const int fit = benchToolFits(bb, cur) ? cur : benchNextFit(bb, cur, 1);
                if (fit >= 0 && (!gPickUp[bb] || fit != gPickItem[bb])) {
                    // (no switch cue -- user 2026-12-08: "remove the sound effect when in the crafting bench when switching
                    //  tools. keep the bubble sound": a new tool's build pops voxel by voxel -- benchBuildPops)
                    if (!gPickUp[bb]) gBenchSfx |= kSfxBuild;
                    gPickNext[bb] = gPickItem[bb] = fit;
                    gPickTau[bb] = 0.0f;
                    gPickUp[bb] = true;
                    for (int i = 0; i < kBenchMax; ++i)   // (another bench mid-build: done at once -- the voxel slots are one bench's)
                        if (i != bb) {
                            gPickItem[i] = gPickNext[i];
                            gPickTau[i] = gPickUp[i] && gBenchSpots[i].on ? pickBuildLen(gPickItem[i]) + kPickEase : 0.0f;
                        }
                    std::printf("v2: bench -- the pick makes the %s\n", kBenchToolNameX[fit]), std::fflush(stdout);
                } else if (fit < 0 && gPickUp[bb]) {
                    gPickUp[bb] = false;
                    gPickTau[bb] = std::min(gPickTau[bb], pickBuildLen(gPickItem[bb]));
                    gBenchSfx |= kSfxApart;
                    std::printf("v2: bench -- the pick makes nothing: the tool comes apart\n"), std::fflush(stdout);
                }
            }
            return true;
        }
    }
    return false;
}

// THE RIGHT CLICK ON A BENCH (platform/app_input.cpp, before the barrels'): the bench under the crosshair within 4 m
// lifts its pencil, or sets it back down -- true: the click was the bench's
bool benchRightClick(const Vec3 &eye, const Vec3 &dir) {
    // (E'S BENCH IN HAND: THE RIGHT CLICK SETS IT DOWN -- user 2026-11-29: "after pressing e on the bench... to place it. have
    //  the user press right click to place it in"; it was the left's)
    if (benchPlaceClick()) return true;
    // (A ROW OF THE HAMMER'S COLUMN, ON THE RIGHT BUTTON -- user 2026-11-29: "select the voxels with right click"; it was the
    //  left's: its voxel picked, or let go -- and on the left too since 2026-12-07, benchRowPick)
    if (benchRowPick(eye, dir)) return true;
    // THE HAMMER, ON THE RIGHT BUTTON (user 2026-11-29: "put it on right click" -- it was the left's): the world's voxels up
    // over its bench, or put away -- see kKindShowM; before the tool's own right click
    if (gHoverPart == 0 && gHoverBench >= 0) {
        if (gKindsBench != gHoverBench) gKindsBench = gHoverBench, gKindsUp = true, gKindsTau = 0.0f;
        else gKindsUp = !gKindsUp;
        gBenchSfx |= gKindsUp ? kSfxOpen : kSfxClose;
        std::printf("v2: bench -- the hammer: the world's voxels %s\n", gKindsUp ? "shown" : "put away"), std::fflush(stdout);
        return true;
    }
    // THE TOOL ITSELF, ON THE RIGHT BUTTON (user 2026-11-29: "let me right click the item to get it. not left click" + "on the
    // bench"): the crosshair on a built tool's box (its wire -- gToolWireOn) takes it, as the left click did; anywhere else on
    // the bench the right click still raises or puts away the tool
    {
        const Vec3 up(0.0f, 1.0f, 0.0f);
        int hit = -1;
        float bestT = 4.0f;
        for (int i = 0; i < kBenchMax; ++i) {
            if (!gToolWireOn[i] || !gBenchSpots[i].on || !gPickUp[i] || gPickItem[i] != gPickNext[i] ||
                gPickTau[i] < pickBuildLen(gPickItem[i]))
                continue;
            const int it = std::clamp(gPickItem[i], 0, kBenchTools - 1);
            const Vec3 ax[3] = {gToolWireR[i], up, gToolWireIn[i]};
            const float half[3] = {0.5f * float(gToolSxX[it]) * VOXEL_M + 0.02f, 0.5f * float(gToolSyX[it]) * VOXEL_M + 0.02f,
                                   0.5f * float(gToolSzX[it]) * VOXEL_M + 0.02f};
            const float t = rayBox(eye, dir, gToolWireMid[i], ax, half, bestT);
            if (t >= 0.0f && t < bestT) bestT = t, hit = i;
        }
        if (hit >= 0) {
            gTakeAsk = hit;
            return true;
        }
    }
    if (gBenchModel < 0 || gBenchOx > 1e299) return false;
    if (kPencilLevitates ? gPencilModel < 0 : (gPickModel < 0 || gPrintAt[2] < 0.0f)) return false;
    const Vec3 up(0.0f, 1.0f, 0.0f);
    int best = -1;
    float bestT = 4.0f;
    for (int i = 0; i < kBenchMax; ++i) {
        const BenchSpot &b = gBenchSpots[i];
        if (!b.on) continue;
        const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
        const Vec3 c(float(b.wx - gBenchOx), b.y + 0.5f * float(gBenchSy) * VOXEL_M, float(b.wz - gBenchOz));
        const Vec3 ax[3] = {right, up, into};
        const float half[3] = {0.5f * float(gBenchSx) * VOXEL_M, 0.5f * float(gBenchSy) * VOXEL_M + 0.5f, 0.5f * float(gBenchSz) * VOXEL_M};
        const float t = rayBox(eye, dir, c, ax, half, bestT);
        if (t >= 0.0f && t < bestT) bestT = t, best = i;
    }
    if (best < 0) return benchCloseUis();   // (a click OFF the bench: its things put away -- and spent so, if any were up)
    if (kPencilLevitates) {
        gPencilUp[best] = !gPencilUp[best];
        std::printf("v2: bench -- right click: the pencil %s\n", gPencilUp[best] ? "levitates" : "comes back down"), std::fflush(stdout);
        return true;
    }
    if (!gPickUp[best]) {   // (going up: the first tool the picked voxels make -- none, a word instead)
        const int fit = benchNextFit(best, gPickNext[best], 1);
        if (fit < 0) {
            gBenchSay = "no voxels selected";   // (user 2026-12-08: "replace this text with, NO VOXELS SELECTED" -- was "pick the voxels with the hammer first -- nothing here is made of those")
            return true;
        }
        gPickNext[best] = gPickItem[best] = fit;
        gPickTau[best] = 0.0f;
    }
    gPickUp[best] = !gPickUp[best];
    gBenchSfx |= gPickUp[best] ? kSfxBuild : kSfxApart;
    // (PUT AWAY AT ONCE -- user 2026-11-29: "when right clicking the bench again to remove the item from floating... have it
    //  instant, theres a small delay": its clock sat kPickEase past the build and ran that half second down before a voxel
    //  left; it starts coming apart this frame now)
    if (!gPickUp[best]) gPickTau[best] = std::min(gPickTau[best], pickBuildLen(gPickItem[best]));
    for (int i = 0; i < kBenchMax; ++i)   // (another bench's pickaxe mid-build: done at once -- the voxel slots are one bench's)
        if (i != best) {
            gPickItem[i] = gPickNext[i];
            gPickTau[i] = gPickUp[i] && gBenchSpots[i].on ? pickBuildLen(gPickItem[i]) + kPickEase : 0.0f;
        }
    std::printf("v2: bench -- right click: the stone pickaxe %s\n", gPickUp[best] ? "builds itself over the blueprint" : "comes apart"),
        std::fflush(stdout);
    return true;
}

// THE WHEEL ON A BENCH (platform/app_input.cpp, before the hand's): over a bench whose tool hangs over its print, within
// 4 m, a notch takes that tool apart and builds the next (kBenchToolFileX, round) -- true: the notch was the bench's
bool benchWheel(const Vec3 &eye, const Vec3 &dir, int step) {
    if (gBenchModel < 0 || gPickModel < 0 || gBenchOx > 1e299 || step == 0) return false;
    const Vec3 up(0.0f, 1.0f, 0.0f);
    int best = -1;
    float bestT = 4.0f;
    for (int i = 0; i < kBenchMax; ++i) {
        const BenchSpot &b = gBenchSpots[i];
        if (!b.on || !gPickUp[i]) continue;
        const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
        const Vec3 c(float(b.wx - gBenchOx), b.y + 0.5f * float(gBenchSy) * VOXEL_M, float(b.wz - gBenchOz));
        const Vec3 ax[3] = {right, up, into};
        const float half[3] = {0.5f * float(gBenchSx) * VOXEL_M, 0.5f * float(gBenchSy) * VOXEL_M + 1.2f, 0.5f * float(gBenchSz) * VOXEL_M};
        const float t = rayBox(eye, dir, c, ax, half, bestT);
        if (t >= 0.0f && t < bestT) bestT = t, best = i;
    }
    if (best < 0) return false;
    {   // (only the tools the picked voxels make -- see benchToolFits)
        const int fit = benchNextFit(best, gPickNext[best] + (step > 0 ? 1 : -1), step > 0 ? 1 : -1);
        if (fit < 0 || fit == gPickNext[best]) return true;   // (nothing else fits: the notch does nothing)
        gPickNext[best] = fit;   // (no switch cue any more -- user 2026-12-08; the new build's bubble pops say it -- benchBuildPops)
    }
    // AT ONCE (user 2026-11-29: "when scrolling, it takes a second before the tool goes through the animation. have the
    // scrolling effect happen immediatly"): the shown tool is gone the moment the wheel turns and the next one's build
    // starts that frame -- it used to come apart first, ~2 s
    gPickItem[best] = gPickNext[best];
    gPickTau[best] = 0.0f;
    for (int i = 0; i < kBenchMax; ++i)   // (another bench mid-build: done at once -- the voxel slots are one bench's)
        if (i != best) {
            gPickItem[i] = gPickNext[i];
            gPickTau[i] = gPickUp[i] && gBenchSpots[i].on ? pickBuildLen(gPickItem[i]) + kPickEase : 0.0f;
        }
    std::printf("v2: bench -- the wheel: the %s next\n", kBenchToolNameX[gPickNext[best]]), std::fflush(stdout);
    return true;
}

// THE LEFT CLICK ON A BENCH (platform/app_input.cpp, before the barrels'): a bench within 4 m whose tool hangs built over
// its print -- that tool is asked for (gTakeAsk); true: the click was the bench's (no swing through it)
bool benchLeftClick(const Vec3 &eye, const Vec3 &dir) {
    // (a row of the hammer's column: picked with the left button too -- benchRowPick, 2026-12-07)
    // (the hammer's click is the RIGHT button's now -- benchRightClick)
    if (gBenchModel < 0 || gPickModel < 0 || gBenchOx > 1e299) return false;
    if (benchRowPick(eye, dir)) return true;
    const Vec3 up(0.0f, 1.0f, 0.0f);
    int best = -1;
    float bestT = 4.0f;
    for (int i = 0; i < kBenchMax; ++i) {
        const BenchSpot &b = gBenchSpots[i];
        if (!b.on) continue;
        const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
        const Vec3 c(float(b.wx - gBenchOx), b.y + 0.5f * float(gBenchSy) * VOXEL_M, float(b.wz - gBenchOz));
        const Vec3 ax[3] = {right, up, into};
        const float half[3] = {0.5f * float(gBenchSx) * VOXEL_M, 0.5f * float(gBenchSy) * VOXEL_M + 1.2f, 0.5f * float(gBenchSz) * VOXEL_M};
        const float t = rayBox(eye, dir, c, ax, half, bestT);
        if (t >= 0.0f && t < bestT) bestT = t, best = i;
    }
    if (best < 0) return benchCloseUis();   // (a click OFF the bench: its things put away -- and spent so, if any were up)
    // (THE TAKE IS THE RIGHT BUTTON'S NOW -- user 2026-11-29: "let me right click the item to get it. not left click" + "on the
    //  bench": benchRightClick; kTakeOnLeft brings the left's back)
    constexpr bool kTakeOnLeft = false;
    // (...BUT WITH ITS THINGS UP, THE LEFT CLICK ON IT IS NOT A SWING -- user 2026-12-02: "when in the UI's and clicking leftclick,
    //  the player is still hitting": the tool over the print or the hammer's column up on this bench, the click is spent here)
    if (!kTakeOnLeft) return gPickUp[best] || (gKindsUp && gKindsBench == best);
    if (best < 0 || !gPickUp[best] || gPickItem[best] != gPickNext[best] || gPickTau[best] < pickBuildLen(gPickItem[best]))
        return false;   // (no tool built over it: the click is the hand's)
    gTakeAsk = best;
    return true;
}

// THE COLUMN'S WORDS (see BenchLabel), into the other players' tag slots -- after netLabels has cleared them; not while
// another player is about (their tags are those slots). Each a line: up to two slots, left-aligned at `left`
void benchLabels(V2Holo *holo, bool alone) {
    // (THE PIXEL WORDS OFF -- user 2026-11-29: "make sure that the text is using the modern text": drawEditorHud draws
    //  them in Jost now, over the frame; kBenchHoloWords brings these back)
    constexpr bool kBenchHoloWords = false;
    if (!kBenchHoloWords || !alone || gBenchLabels.empty()) return;
    const float cellM = 0.0075f;   // (a letter ~4.5 cm tall)
    const float3 tint(4.0f, 4.0f, 4.0f);
    int slot = kHoloPeer0;
    for (const BenchLabel &lb : gBenchLabels) {
        if (slot + 1 >= kHoloPeer0 + kHoloPeers) break;
        const std::string &w = lb.text;
        const float all = float(int(w.size()) * kHoloAdvance - (kHoloAdvance - kHoloCols));
        const Vec3 mid = lb.left + lb.right * (0.5f * all * cellM);
        holoSetWord2(holo[slot], holo[slot + 1], w, float3(mid.x, mid.y, mid.z), float3(lb.right.x, lb.right.y, lb.right.z),
                     float3(lb.up.x, lb.up.y, lb.up.z), cellM, tint);
        slot += 2;
    }
}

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
    if (!world_.levelOn()) {   // (off a level: only /bench's benches -- see gBenchAsk)
        const EditCollider *bc = benchCols<EditCollider>();
        for (int i = 0; i < kBenchMax; ++i)
            if (gBenchSpots[i].on) add(bc[i]);
        if (!gBarrelColsOff) {   // (...and the barrels -- not while a barrel asks where its own foot is: app_room tickBarrels)
            const EditCollider *rc = barrelCols<EditCollider>();
            for (int i = 0; i < kBarrelColMax && i < int(barrels_.size()); ++i) add(rc[i]);
        }
        return;
    }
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

// A BENCH'S TOOL BUILDING ITSELF POPS LIKE A BUBBLE (user 2026-12-08: "add the bubble sounds to earth.bat when something gets
// built from the barrel or the crafting table"): each voxel home over the print (voxel k lands kPickFly after it leaves at
// k x pickStepOf) counts as a chunk taken -- chunkBubble (platform/app_frame.cpp) plays them, one each 45 ms at most. Only a
// build (not the taking apart), and not a jump (another bench's build done at once, a bench already up when first seen).
// Its own function, called once from tickEditor (blink: no new local types there)
extern int gChunksTaken;
static void benchBuildPops() {
    static int landedWas[kBenchMax] = {};
    static bool seen[kBenchMax] = {};
    for (int i = 0; i < kBenchMax; ++i) {
        const int it = std::clamp(gPickItem[i], 0, kBenchTools - 1);
        const int n = int(gToolVoxX[it].size());
        const float tau = gPickTau[i];
        // (as each voxel LEAVES, not as it lands -- user 2026-12-08: "can you play the bubble sound earlier, right when it
        //  starts building": voxel k sets off at k x the step, the first at once; landing was kPickFly = 0.38 s later)
        const int landed = tau <= 0.0f || n <= 0 ? 0 : std::min(n, int(tau / pickStepOf(it)) + 1);
        const bool building = gBenchSpots[i].on && gPickUp[i] && gPickItem[i] == gPickNext[i];
        if (seen[i] && building && landed > landedWas[i] && landed - landedWas[i] <= 12) gChunksTaken += landed - landedWas[i];
        landedWas[i] = landed, seen[i] = true;
    }
}

// THE CABIN'S BENCH GOES WITH ITS FLOOR (user 2026-12-13: "the barrel and crafting bench are left floating. attach them to
// the floor of the cabin. when the cabin breaks so should the barrel and the bench" -- see propGrid, app_actions.cpp): the
// floor under the cabin's bench spot gone, the bench standing there becomes a body of its own voxels where it is drawn --
// on the floor that is falling, on the cabin's clock -- and the spot is let go (not kept: the check's own "its lookout
// gone" hides it). -> true: no bench here, now or again
int spawnPropBody(World &w, Physics &ph, int model, int sx, int sy, int sz, const Vec3 &mid, const Vec3 &right, const Vec3 &into,
                  double nowMs);                                                                    // (app_actions.cpp)
bool houseFloorGone(const std::vector<uint8_t> &ids, int sx, int sy, int sz, float fx, float fy, float fz);   // (app_actions.cpp)
extern double gCabinFellMs;   // (app_actions.cpp houseCollapse: a body came off a house -- look now, not within the second)
static bool cabinBenchFalls(World &w, Physics &ph, const std::vector<uint8_t> *ids, int sx, int sy, int sz, double hwx, double hwz,
                            float hy, double wx, double wz, float y, double ox, double oz, double nowMs) {
    if (!ids || !houseFloorGone(*ids, sx, sy, sz, float((wx - hwx) / double(VOXEL_M)), (y - hy) / VOXEL_M, float((wz - hwz) / double(VOXEL_M))))
        return false;
    for (int i = 0; i < kBenchMax; ++i) {
        const BenchSpot &b = gBenchSpots[i];
        if (!gCabinBenchM[i] || !b.on || std::fabs(b.wx - wx) > 0.01 || std::fabs(b.wz - wz) > 0.01 || std::fabs(b.y - y) > 0.01f ||
            gBenchModel < 0)
            continue;
        const Vec3 up(0.0f, 1.0f, 0.0f), into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
        spawnPropBody(w, ph, gBenchModel, gBenchSx, gBenchSy, gBenchSz,
                      Vec3(float(b.wx - ox), b.y + float(gBenchSy) * VOXEL_M * 0.5f, float(b.wz - oz)), right, into, nowMs);
    }
    return true;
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
        // A RELOAD'S SWEEP (user 2026-11-29: "can you reload the crafting bench, its frozen"): a live reload that resets these
        // statics forgets the benches while their last pieces stay drawn -- frozen. Once after every reload (a new static,
        // false again then) every slot the benches use is put out, and everything still known is drawn again next frame
        {
            static bool benchSweepDone = false;
            if (!benchSweepDone) {
                benchSweepDone = true;
                const Vec3 o(0.0f, -1000.0f, 0.0f);
                const int top = kEditSlot0 + kEditSlots - 1;
                const int n = 3 * kBenchMax + kPickVoxSlots + 1 + kKindN + 2 * kBenchMax + 2 * kBenchMax;   // (benches, pencils, tools,
                for (int k = 0; k < n; ++k)                       //  voxels, the flight, the kinds, the prices, the hammers and prints)
                    world_.publishProp(top - k, false, 0, 1, 1, 1, o, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
                world_.flushFlyerInstances();
                gBenchDirty = true, gBenchShown = kBenchMax;
                for (int i = 0; i < kBenchMax; ++i) gPencilShown[i] = false, gPickShown[i] = false;
                gPickVoxShown = 0, gReqCubesShown = 0, gKindsShown = false, gTakeShown = false;
                gPencilSettle = 3, gPickSettle = 3;
                std::printf("v2: bench -- after the reload: every piece put out, %s\n",
                            gBenchModel >= 0 ? "the benches drawn again" : "the benches FORGOTTEN -- /bench to set one down again"),
                    std::fflush(stdout);
            }
        }
        // THE BENCHES (/bench -- see gBenchAsk)
        if (gBenchAsk == 2) {
            gBenchAsk = 0;
            for (int i = 0; i < kBenchMax; ++i) gBenchSpots[i].on = false, benchCols<EditCollider>()[i].ok = false;
            gBenchDirty = true;
            std::printf("v2: bench -- all taken away\n"), std::fflush(stdout);
        }
        // ITS FILE WATCHED (user 2026-11-29: "I edited the vox file... reload it in the game"): bench.vox's write time, looked
        // at once a second once it has been loaded -- an edited one is loaded again, and every bench standing is redrawn and
        // given its hitbox from it
        const std::string benchFile = asset("game/assets/decoration/bench.vox");
        const auto loadBench = [&]() {
            std::error_code ec;
            gBenchStamp = std::filesystem::last_write_time(benchFile, ec);
            VoxModel mo, pen;
            int penAt[3] = {0, 0, 0};
            float printAt[3] = {-1.0f, -1.0f, -1.0f};
            std::string err;
            BenchPart hammerPart, printPart;
            int topZ = 0;
            if (benchLoadVox(benchFile, &mo, &err, &pen, penAt, printAt, &hammerPart, &printPart, &topZ)) {
                gHammerPart = hammerPart, gPrintPart = printPart, gBenchTopZ = topZ, gRingSent = -1;
                for (int i = 0; i < 3; ++i) gPrintAt[i] = printAt[i];
                // ITS OWN COLOURS, EXACT (user 2026-11-29: "the color pallet is off" -- twice): NOTHING FORCED. Forcing each
                // colour onto the nearest the world's table holds (the barrels' / the car's way) put the walnut on a tan and
                // the blueprint on a green -- the table is full in water.bat and its nearest are other things' materials.
                // Unforced, at tolerance 0, a colour the table has exactly takes that entry and the rest go in the model's
                // OWN private table (World::privateModelEntry) -- exact, as the held hammer and pliers ("worst colour shift
                // 0/255") and the trophy are
                // ...AND ITS TABLE HANDED OUT (user 2026-11-29: "now its worse" -- green all over): the private tables are
                // given out at load, so a model added after it read its private ids out of the wood's table. The caves'
                // trap and the reloaded life's (app_frame.cpp): assignModelTables tops them up
                int sx = 0, sy = 0, sz = 0;
                world_.beginFlyerBatch();
                const int m = world_.addFlyerModel(mo, "bench", &sx, &sy, &sz, /*keepVoxels=*/true, 0, /*avoidFoliage=*/true);   // (never a leaf's entry: the cabin roof's see-through checkerboard)
                // (THE HAMMER AND THE PRINT AS PIECES OF THEIR OWN -- see gPartModel: the bench drawn without them, each its own)
                gBenchBodyModel = -1, gPartModel[0] = gPartModel[1] = -1;
                if (m >= 0 && !hammerPart.vox.empty() && !printPart.vox.empty()) {
                    VoxModel body = mo;
                    int made[2] = {-1, -1};
                    for (int r = 0; r < 2; ++r) {
                        const BenchPart &bp = r == 0 ? hammerPart : printPart;
                        VoxModel pt;
                        pt.sx = bp.hi[0] - bp.lo[0] + 1, pt.sy = bp.hi[1] - bp.lo[1] + 1, pt.sz = bp.hi[2] - bp.lo[2] + 1;
                        pt.pal = mo.pal;
                        pt.m.assign(size_t(pt.sx) * size_t(pt.sy) * size_t(pt.sz), 0);
                        for (int k : bp.vox) {
                            const int x = k & 255, y = (k >> 8) & 255, z = k >> 16;   // (file x, y along, z up)
                            if (x >= mo.sx || y >= mo.sy || z >= mo.sz) continue;
                            const size_t at = size_t(x) + size_t(y) * size_t(mo.sx) + size_t(z) * size_t(mo.sx) * size_t(mo.sy);
                            pt.m[size_t(x - bp.lo[0]) + size_t(y - bp.lo[1]) * size_t(pt.sx) + size_t(z - bp.lo[2]) * size_t(pt.sx) * size_t(pt.sy)] = mo.m[at];
                            body.m[at] = 0;
                        }
                        int a = 0, bb = 0, cc = 0;
                        made[r] = world_.addFlyerModel(pt, r == 0 ? "bench hammer" : "bench print", &a, &bb, &cc, false, 0, true);
                        gPartDim[r][0] = a, gPartDim[r][1] = bb, gPartDim[r][2] = cc;   // (flyer x, up, along)
                    }
                    int bx = 0, by = 0, bz = 0;
                    const int bm = world_.addFlyerModel(body, "bench body", &bx, &by, &bz, false, 0, true);
                    // (only all three or none: a body without its parts would leave holes; and the body's box must be the bench's)
                    if (bm >= 0 && made[0] >= 0 && made[1] >= 0 && bx == sx && by == sy && bz == sz)
                        gBenchBodyModel = bm, gPartModel[0] = made[0], gPartModel[1] = made[1];
                    std::printf("v2: bench -- hammer %d (%dx%dx%d) and print %d (%dx%dx%d) as pieces, body %d (%dx%dx%d)\n", made[0],
                                gPartDim[0][0], gPartDim[0][1], gPartDim[0][2], made[1], gPartDim[1][0], gPartDim[1][1], gPartDim[1][2], bm, bx, by, bz),
                        std::fflush(stdout);
                }
                int px = 0, py = 0, pz = 0;
                const int pm = pen.sx > 0 ? world_.addFlyerModel(pen, "bench pencil", &px, &py, &pz, /*keepVoxels=*/false, 0, true) : -1;
                if (!gPickTried) {   // (the tools over the print, once -- see kBenchToolFileX)
                    gPickTried = true;
                    for (int it = 0; it < kBenchTools; ++it) {
                        VoxModel pk;
                        std::string perr;
                        gToolModelX[it] = -1;
                        gToolVoxX[it].clear();
                        // (a "#piece" stays on the end of the path: voxLoadRef reads that piece alone)
                        const std::string ref = kBenchToolFileX[it];
                        const size_t hash = ref.find('#');
                        const std::string full = hash == std::string::npos ? asset(ref) : asset(ref.substr(0, hash)) + ref.substr(hash);
                        bool ok = ref == "campfire" ? campfireLogsVox(&pk) : voxLoadRef(full, &pk, &perr);   // (the logs alone -- user 2026-12-07: "remove the fire from the log in the crafting recipes")
                        gToolTurnedX[it] = false;
                        if (ok && pk.sy > pk.sx) {   // (its face along y: turned a quarter, y across)
                            VoxModel t;
                            t.sx = pk.sy, t.sy = pk.sx, t.sz = pk.sz;
                            t.pal = pk.pal;
                            t.m.assign(size_t(t.sx) * size_t(t.sy) * size_t(t.sz), 0);
                            for (int z = 0; z < pk.sz; ++z)
                                for (int y = 0; y < pk.sy; ++y)
                                    for (int x = 0; x < pk.sx; ++x)
                                        t.m[size_t(y) + size_t(pk.sx - 1 - x) * size_t(t.sx) + size_t(z) * size_t(t.sx) * size_t(t.sy)] =
                                            pk.at(x, y, z);   // (a quarter TURN -- x' = y, y' = sx-1-x -- not a mirror)
                            pk = std::move(t);
                            gToolTurnedX[it] = true;
                        }
                        // (NOT GLOWING -- user 2026-12-03: "dont worry about making the campfire emssive": its flame plain, so the
                        //  struck red when you are short covers it as it covers every tool; no light on the bench either)
                        if (ok) {
                            {   // (its weight's middle, across and along -- see gToolCxX)
                                double cx = 0.0, cy = 0.0;
                                int nv = 0;
                                for (int z = 0; z < pk.sz; ++z)
                                    for (int y = 0; y < pk.sy; ++y)
                                        for (int x = 0; x < pk.sx; ++x)
                                            if (pk.at(x, y, z)) cx += x + 0.5, cy += y + 0.5, ++nv;
                                gToolCxX[it] = nv ? float(cx / nv) : 0.5f * float(pk.sx);
                                gToolCyX[it] = nv ? float(cy / nv) : 0.5f * float(pk.sy);
                            }
                            gToolModelX[it] = world_.addFlyerModel(pk, std::string("bench ") + kBenchToolNameX[it], &gToolSxX[it], &gToolSyX[it],
                                                                  &gToolSzX[it], /*keepVoxels=*/false, 0, true);
                            // (its voxels, the handle's bottom first and the head last -- each colour one 1-voxel model)
                            int colourModel[256];
                            for (int &c : colourModel) c = -2;
                            for (int z = 0; z < pk.sz; ++z)
                                for (int x = 0; x < pk.sx; ++x)
                                    for (int y = 0; y < pk.sy; ++y) {
                                        const uint8_t c = pk.at(x, y, z);
                                        if (!c) continue;
                                        if (colourModel[c] == -2) {
                                            VoxModel one;
                                            one.sx = one.sy = one.sz = 1;
                                            one.m.assign(1, uint8_t(1));
                                            one.pal[0] = pk.pal[size_t(c) - 1];
                                            int a = 0, bb = 0, cc = 0;
                                            colourModel[c] = world_.addFlyerModel(one, "bench tool voxel", &a, &bb, &cc, false, 0, true);
                                        }
                                        PickVox v;
                                        v.x = x, v.y = y, v.z = z, v.model = colourModel[c];
                                        if (v.model >= 0) gToolVoxX[it].push_back(v);
                                    }
                        }
                        std::printf("v2: bench -- %s %s (%d x %d x %d, %zu voxels)%s%s\n", kBenchToolFileX[it],
                                    gToolModelX[it] >= 0 ? "loaded" : "did NOT load", gToolSxX[it], gToolSyX[it], gToolSzX[it], gToolVoxX[it].size(),
                                    perr.empty() ? "" : ": ", perr.c_str()), std::fflush(stdout);
                    }
                    gPickModel = gToolModelX[0], gPickSx = gToolSxX[0], gPickSy = gToolSyX[0], gPickSz = gToolSzX[0];
                    gPickVox = gToolVoxX[0];
                }
                world_.endFlyerBatch();
                gPencilModel = pm, gPencilSx = px, gPencilSy = py, gPencilSz = pz;
                for (int i = 0; i < 3; ++i) gPencilAt[i] = penAt[i];
                if (pen.sx > 0) {   // (the lead: the darkest voxel, at which end of the long axis)
                    const int dims[3] = {pen.sx, pen.sy, pen.sz};
                    const int ax = dims[0] >= dims[1] && dims[0] >= dims[2] ? 0 : dims[1] >= dims[2] ? 1 : 2;
                    int dark = INT_MAX, at = 0;
                    for (int z = 0; z < pen.sz; ++z)
                        for (int y = 0; y < pen.sy; ++y)
                            for (int x = 0; x < pen.sx; ++x) {
                                const uint8_t c = pen.at(x, y, z);
                                if (!c) continue;
                                const auto &q = pen.pal[size_t(c) - 1];
                                const int lum = int(q[0]) + int(q[1]) + int(q[2]);
                                if (lum < dark) dark = lum, at = ax == 0 ? x : ax == 1 ? y : z;
                            }
                    for (int i = 0; i < 3; ++i) gPencilLead[i] = 0;
                    gPencilLead[ax] = 2 * at + 1 > dims[ax] ? 1 : -1;
                }
                if (m >= 0) world_.assignModelTables();
                if (m >= 0) gBenchModel = m, gBenchSx = sx, gBenchSy = sy, gBenchSz = sz;
                if (m >= 0) {   // THE RINGS (see BenchPart): round each part's footprint, row by row, in the air beside it
                    int white = 0, bestL = -1;
                    bool used[256] = {};
                    for (uint8_t v : mo.m) used[v] = true;
                    for (int e2 = 1; e2 <= 255; ++e2) {
                        if (!used[e2]) continue;
                        const auto &q = mo.pal[size_t(e2) - 1];
                        const int l = int(q[0]) + int(q[1]) + int(q[2]) - 2 * (std::max({q[0], q[1], q[2]}) - std::min({q[0], q[1], q[2]}));
                        if (l > bestL) bestL = l, white = e2;
                    }
                    const uint8_t wid = white ? world_.flyerId(m, white) : uint8_t(0);
                    // (the flyer's layout: x across, y up -- the file's z -- and z along -- the file's y)
                    const auto solid = [&](int x, int y, int z) { return mo.at(x, y, z) != 0 || pen.sx > 0 &&
                        x - penAt[0] >= 0 && y - penAt[1] >= 0 && z - penAt[2] >= 0 && pen.at(x - penAt[0], y - penAt[1], z - penAt[2]) != 0; };
                    for (int r = 0; r < 2; ++r) {
                        const BenchPart &bp = r == 0 ? gHammerPart : gPrintPart;
                        std::vector<uint8_t> &vol = gRingVol[r];
                        vol.assign(size_t(sx) * size_t(sy) * size_t(sz), 0);
                        std::unordered_map<int, bool> in;
                        for (int k : bp.vox) in[k] = true;
                        // (THE THING ITSELF for the wire outline -- the shader finds its outer edges; the ring of
                        //  voxels round it is gone, user 2026-11-29: "make the white outline not voxels, but a thin line")
                        (void)solid;
                        for (int k : bp.vox) {
                            const int x = k & 255, y = (k >> 8) & 255, z = k >> 16;
                            if (x >= sx || y >= sz || z >= sy) continue;
                            vol[size_t(x) + size_t(y) * size_t(sx) + size_t(z) * size_t(sx) * size_t(sz)] = wid ? wid : uint8_t(1);
                        }
                    }
                    if (gKindCubeM[0] < 0) {   // THE KINDS' VOXELS, once (see kKindShowM) -- one 10 cm voxel each
                        world_.beginFlyerBatch();
                        for (int k = 0; k < kKindN; ++k) {
                            VoxModel cube;
                            cube.sx = cube.sy = cube.sz = 1;
                            cube.m.assign(1, uint8_t(1));
                            const int vk = kKindShowM[k];
                            cube.pal[0] = {kVoxKindRgb[vk][0], kVoxKindRgb[vk][1], kVoxKindRgb[vk][2], 255};
                            int a = 0, bb = 0, cc = 0;
                            gKindCubeM[k] = world_.addFlyerModel(cube, std::string("bench ") + voxKindName(vk) + " voxel", &a, &bb, &cc, false, 0, true);
                        }
                        world_.endFlyerBatch();
                        world_.assignModelTables();
                    }
                }
            }
            std::printf("v2: bench -- %s %s (%d x %d x %d)%s%s\n", benchFile.c_str(), gBenchModel >= 0 ? "loaded" : "did NOT load",
                        gBenchSx, gBenchSy, gBenchSz, err.empty() ? "" : ": ", err.c_str()), std::fflush(stdout);
        };
        // (a code change to how it loads: loaded again once, as an edit to the file would -- a new static, so 0 after a reload)
        static int benchLoaderVer = 0;
        for (int i = 0; i < kBenchMax; ++i)   // (a tool past the list -- the sapling taken off it, 2026-11-29: the first)
            if (gPickItem[i] >= kBenchTools || gPickNext[i] >= kBenchTools) gPickItem[i] = gPickNext[i] = 0, gPickUp[i] = false, gPickTau[i] = 0.0f;
        if (gTakeTool >= kBenchTools) gTakeTool = -1;
        if (benchLoaderVer != 37) {   // (37: the campfire's logs alone, no flame, 2026-12-07; 36: the campfire on again, 2026-12-07; 35: the campfire off again; 34: the campfire.vox edited; 33: the campfire in the stick's place; 32: the stick read again; 31: the stick on; 30: the campfire off; 29: the campfire plain again; 28/27: it glowed; 26: the campfire, 2026-12-03; 25: the stick)   // (19: the smaller sapling; 20: the spruce sapling, slot 268 -- tools/export_one_tree)
            benchLoaderVer = 37;   // (21: the user's edited spruce sapling, the one-leaf stick)
            if (gBenchTried) gBenchStamp = std::filesystem::file_time_type{}, gBenchCheckMs = -1e12;
            gPickTried = false;   // (and the pickaxe, its voxels with it)
        }
        // THE BENCH'S MODEL MADE BEHIND THE LOADING SCREEN (user 2026-12-01: "when pressing e for the crafting bench, theres
        // hitch" -- the first E of a session read bench.vox and built its model in that frame: "input 194 ms" twice in the
        // live hitch log). The same loadBench the first ask would run, while nobody sees the frames; asked later, it is there
        // (...ON THE FIRST FRAME THIS RUNS, not "while bootLoading_": the boot's frames never reach tickEditor -- the first
        //  try did nothing, the 09:27 E press still loaded it, 177 ms. The arrival's frame carries it, beside the band's fill)
        static bool benchPreloaded = false;
        if (!gBenchTried && !benchPreloaded) {
            benchPreloaded = true;
            gBenchTried = true;
            gBenchCheckMs = simMs_;
            loadBench();
        }
        if (gBenchTried && simMs_ - gBenchCheckMs > 1000.0) {
            gBenchCheckMs = simMs_;
            std::error_code ec;
            const auto t = std::filesystem::last_write_time(benchFile, ec);
            // ...AND ITS TOOLS' FILES (user 2026-12-03: "reload the stick again" -- the user editing stick_1.vox): one saved,
            // every tool is read again (gPickTried) with the bench -- the first look only notes each stamp (gToolFileStamp)
            bool toolSaved = false;
            for (int it = 0; it < kBenchTools; ++it) {
                const std::string ref = kBenchToolFileX[it] == std::string("campfire") ? std::string("game/assets/decoration/campfire.vox")   // (campfireVox's own file -- user 2026-12-03: "reload the campfire in aGAIN")
                                                                                       : std::string(kBenchToolFileX[it]);
                std::error_code tec;
                const auto ft = std::filesystem::last_write_time(asset(ref.substr(0, ref.find('#'))), tec);
                if (tec) continue;
                const long long st = (long long)ft.time_since_epoch().count();
                if (gToolFileStamp[it] != 0 && gToolFileStamp[it] != st) toolSaved = true;
                gToolFileStamp[it] = st;
            }
            if (toolSaved) gPickTried = false, std::printf("v2: bench -- a tool's file was saved: every tool read again%c", 10);
            if ((!ec && t != gBenchStamp) || toolSaved) {
                loadBench();
                if (gBenchModel >= 0) gBenchOx = 1e300;   // (every hitbox again, from the new voxels -- below)
            }
        }
        // THE HAMMER'S COLUMN PUT AWAY: its bench's picked voxels let go (see gKindsWasUp)
        if (gKindsWasUp && (!gKindsUp || gKindsBench != gKindsWasBench) && gKindsWasBench >= 0 && gKindsWasBench < kBenchMax) {
            bool any = false;
            for (int q = 0; q < kKindN; ++q) any = any || gKindSelM[gKindsWasBench][q], gKindSelM[gKindsWasBench][q] = false;
            if (any) std::printf("v2: bench -- the hammer put away: its picks let go%c", 10), std::fflush(stdout);
        }
        gKindsWasUp = gKindsUp, gKindsWasBench = gKindsBench;
        // (the local frame each bench is drawn and stood on in: rebuilt when the origin moves, or the model changed)
        const double box = clip_.ok ? clip_.originX : 0.0, boz = clip_.ok ? clip_.originZ : 0.0;
        const auto benchLocal = [&](const BenchSpot &b) { return Vec3(float(b.wx - box), b.y, float(b.wz - boz)); };
        if (gBenchModel >= 0 && (box != gBenchOx || boz != gBenchOz)) {
            gBenchOx = box, gBenchOz = boz;
            for (int i = 0; i < kBenchMax; ++i)
                if (gBenchSpots[i].on)
                    editBuildCollider(&benchCols<EditCollider>()[i], gBenchModel, gBenchSx, gBenchSy, gBenchSz, benchLocal(gBenchSpots[i]),
                                      gBenchSpots[i].yaw, gBenchSpots[i].y);
            gBenchDirty = true;
        }
        {   // THE BARRELS' HITBOXES (see barrelCols): each at its foot, at rest (the hop is a look, not a move), built again only
            // when one is set down, falls or the origin moves. The barrel's frame is the bench's a quarter turn on: its right
            // (sin, 0, cos) of its yaw is editFwd's of yaw + 90 degrees' right (app_room barrelAxes)
            EditCollider *rc = barrelCols<EditCollider>();
            for (int i = 0; i < kBarrelColMax; ++i) {
                EditCollider &c = rc[i];
                if (i >= int(barrels_.size())) {
                    c.ok = false, c.model = -1;
                    continue;
                }
                const PlacedBarrel &b = barrels_[size_t(i)];
                const int k = std::clamp(b.kind, 0, 1);
                const int m = barrelModel_[k];
                if (m < 0) {
                    c.ok = false;
                    continue;
                }
                const Vec3 p(float(b.wx - box), b.y - VOXEL_M, float(b.wz - boz));
                const float yaw = b.yaw + 1.5707963f;
                if (c.model == m && c.pos.x == p.x && c.pos.y == p.y && c.pos.z == p.z && c.yaw == yaw) continue;   // (as it was -- or could not be)
                editBuildCollider(&c, m, barrelSx_[k], barrelSy_[k], barrelSz_[k], p, yaw, p.y);
            }
        }
        if (gBenchAsk == 4) {   // (E again: the bench being placed, away)
            gBenchAsk = 0;
            if (gBenchPlacing && gBenchGrab >= 0) gBenchSpots[gBenchGrab].on = false, gBenchDirty = true, world_.setFlyerHurt(kEditSlot0 + kEditSlots - 1 - gBenchGrab, 0.0f), world_.setFlyerHurt(kEditSlot0 + kEditSlots - 1 - kBenchMax - gBenchGrab, 0.0f), world_.setFlyerHurt(benchPartSlot(gBenchGrab, 0), 0.0f), world_.setFlyerHurt(benchPartSlot(gBenchGrab, 1), 0.0f);   // (its red off with it, the pencil's, hammer's and print's too)
            gBenchPlacing = false, gBenchPlaceClick = false, gBenchGrab = -1;
            std::printf("v2: bench -- E: put away\n"), std::fflush(stdout);
        }
        // THE BENCHES KEPT BETWEEN LAUNCHES (user 2026-11-29: "remember the location of my bench when I log out and come
        // back"): %LOCALAPPDATA%\voxelbit-benches.txt, a line a bench -- "<map> <world x> <world z> <y> <yaw>" -- read once
        // (and again after a live reload, which forgets them -- the sweep above) for this map, and written whenever this
        // map's benches change, the other maps' lines kept. Never in a headless run
        {
            static bool benchFileRead = false;   // (a new static: a reload reads it again)
            static double benchFileCheckMs = -1e12;
            static std::string benchFileWas;
            const char *base = std::getenv("LOCALAPPDATA");
            const bool fileOk = base && *base && !opt_.background && opt_.shotPath.empty() && clip_.ok;
            std::string mapKey = opt_.clipDem;
            if (const size_t sl = mapKey.find_last_of("/\\"); sl != std::string::npos) mapKey = mapKey.substr(sl + 1);
            const std::string benchesTxt = fileOk ? std::string(base) + "\\voxelbit-benches.txt" : std::string();
            auto readAll = [&]() {
                std::string t;
                if (FILE *fp = std::fopen(benchesTxt.c_str(), "rb")) {
                    char buf[4096];
                    size_t n;
                    while ((n = std::fread(buf, 1, sizeof buf, fp)) > 0) t.append(buf, n);
                    std::fclose(fp);
                }
                return t;
            };
            if (fileOk && !benchFileRead && !mapKey.empty()) {
                benchFileRead = true;
                benchFileCheckMs = simMs_;
                const std::string t = readAll();
                int got = 0;
                size_t at = 0;
                while (at < t.size()) {
                    size_t e = t.find('\n', at);
                    if (e == std::string::npos) e = t.size();
                    char m[512] = {};
                    double x = 0.0, z = 0.0;
                    float y = 0.0f, yaw = 0.0f;
                    if (std::sscanf(t.substr(at, e - at).c_str(), "%511s %lf %lf %f %f", m, &x, &z, &y, &yaw) == 5 && mapKey == m &&
                        got < kBenchMax) {
                        gCabinBenchM[got] = false;   // (the player's: the cabin's is set again within the second)
                        BenchSpot &b = gBenchSpots[got++];
                        b.wx = x, b.wz = z, b.y = y, b.yaw = yaw, b.on = true;
                    }
                    at = e + 1;
                }
                if (got > 0) {
                    for (int i = got; i < kBenchMax; ++i) gBenchSpots[i].on = false, gCabinBenchM[i] = false;
                    gBenchNext = got % kBenchMax;
                    if (!gBenchTried) gBenchTried = true, gBenchCheckMs = simMs_, loadBench();
                    gBenchOx = 1e300;   // (their hitboxes built again -- below)
                    gBenchDirty = true;
                    std::printf("v2: bench -- %d bench%s back where you left %s (%s)\n", got, got == 1 ? "" : "es", got == 1 ? "it" : "them",
                                benchesTxt.c_str()),
                        std::fflush(stdout);
                }
                // (what the file says for this map now, so an unchanged map writes nothing)
                std::string mine;
                for (int i = 0; i < kBenchMax; ++i)
                    if (gBenchSpots[i].on && !gCabinBenchM[i]) {
                        char ln[600];
                        std::snprintf(ln, sizeof ln, "%s %.3f %.3f %.3f %.4f\n", mapKey.c_str(), gBenchSpots[i].wx, gBenchSpots[i].wz,
                                      double(gBenchSpots[i].y), double(gBenchSpots[i].yaw));
                        mine += ln;
                    }
                benchFileWas = mine;
            } else if (fileOk && benchFileRead && simMs_ - benchFileCheckMs > 1000.0) {
                benchFileCheckMs = simMs_;
                std::string mine;
                for (int i = 0; i < kBenchMax; ++i)
                    if (gBenchSpots[i].on && !gCabinBenchM[i] && !(gBenchPlacing && i == gBenchGrab)) {   // (one in hand is not set down yet; the cabin's never)
                        char ln[600];
                        std::snprintf(ln, sizeof ln, "%s %.3f %.3f %.3f %.4f\n", mapKey.c_str(), gBenchSpots[i].wx, gBenchSpots[i].wz,
                                      double(gBenchSpots[i].y), double(gBenchSpots[i].yaw));
                        mine += ln;
                    }
                if (mine != benchFileWas) {
                    std::string keep;   // (the other maps' lines)
                    const std::string t = readAll();
                    size_t at = 0;
                    while (at < t.size()) {
                        size_t e = t.find('\n', at);
                        if (e == std::string::npos) e = t.size();
                        const std::string ln = t.substr(at, e - at);
                        if (!ln.empty() && ln.rfind(mapKey + " ", 0) != 0) keep += ln + "\n";
                        at = e + 1;
                    }
                    const std::string tmp = benchesTxt + ".tmp";
                    if (FILE *fp = std::fopen(tmp.c_str(), "wb")) {
                        const std::string all = keep + mine;
                        std::fwrite(all.data(), 1, all.size(), fp);
                        std::fclose(fp);
                        std::error_code ec;
                        std::filesystem::rename(tmp, benchesTxt, ec);
                        if (ec) std::filesystem::remove(benchesTxt, ec), std::filesystem::rename(tmp, benchesTxt, ec);
                        benchFileWas = mine;
                    }
                }
            }
        }
        // THE CABIN'S BENCH (see gCabinBenchM): once a second, every fire lookout (House::kind 0) has one where its table
        // stood -- set when missing (a launch, a blink reload, /bench clear), and one whose lookout is gone taken away
        if (simMs_ - gCabinBenchCheckMs > 1000.0 || gCabinFellMs > gCabinBenchCheckMs) {   // (...or a body just came off a house)
            gCabinBenchCheckMs = simMs_;
            if (!gBenchTried) gBenchTried = true, gBenchCheckMs = simMs_, loadBench();
            bool keep[kBenchMax] = {};
            int added = 0;
            if (gBenchModel >= 0)
                for (const House &h : houses_) {
                    if (h.kind != 0) continue;
                    const int cx0 = std::clamp((kCabinTableMidX2 - gBenchSx) / 2, kCabinRoomX0, kCabinRoomX1 - gBenchSx);
                    const double wx = h.wx + (double(cx0) + 0.5 * double(gBenchSx)) * double(VOXEL_M);
                    const double wz = h.wz + (double(kCabinTableBackZ) + 0.5 * double(gBenchSz)) * double(VOXEL_M);
                    const float y = h.baseY + kCabinBenchY * VOXEL_M;
                    if (cabinBenchFalls(world_, physics_, h.hurt ? &h.hurt->ids : nullptr, houseKind(h).sx, houseKind(h).sy,
                                        houseKind(h).sz, h.wx, h.wz, h.baseY, wx, wz, y, clip_.ok ? clip_.originX : 0.0,
                                        clip_.ok ? clip_.originZ : 0.0, simMs_))
                        continue;   // (its floor went: the bench is a body now -- see cabinBenchFalls)
                    int at = -1;
                    for (int i = 0; i < kBenchMax && at < 0; ++i)
                        if (gCabinBenchM[i] && gBenchSpots[i].on && std::fabs(gBenchSpots[i].wx - wx) < 0.01 &&
                            std::fabs(gBenchSpots[i].wz - wz) < 0.01 && std::fabs(gBenchSpots[i].y - y) < 0.01f)
                            at = i;
                    if (at < 0)
                        for (int i = 0; i < kBenchMax && at < 0; ++i)
                            if (!gBenchSpots[i].on && !keep[i]) at = i;
                    if (at < 0) break;   // (every slot a bench already)
                    keep[at] = true;
                    if (gCabinBenchM[at] && gBenchSpots[at].on) continue;   // (standing already)
                    BenchSpot b;
                    b.wx = wx, b.wz = wz, b.y = y, b.yaw = 3.14159265f, b.on = true;
                    gBenchSpots[at] = b, gCabinBenchM[at] = true;
                    gPickUp[at] = false, gPickTau[at] = 0.0f, gPickSpin[at] = 0.0f, gPencilUp[at] = false, gPencilLift[at] = 0.0f;
                    ++added;
                }
            for (int i = 0; i < kBenchMax; ++i)
                if (gCabinBenchM[i] && !keep[i]) {   // (its lookout gone)
                    gCabinBenchM[i] = false, gBenchSpots[i].on = false, benchCols<EditCollider>()[i].ok = false;
                    if (gKindsBench == i) gKindsUp = false, gKindsTau = 0.0f;
                    gBenchDirty = true;
                }
            if (added > 0) {
                gBenchOx = 1e300;   // (their hitboxes -- the rebuild above, next frame)
                gBenchDirty = true;
                std::printf("v2: bench -- %d in the cabin%s, where the table stood\n", added, added == 1 ? "" : "s"), std::fflush(stdout);
                // ...AND THE TABLE'S AXE AWAY WITH THE TABLE (cabin_axe.txt commented out: from the next launch there is none):
                //  hidden now in a running game -- an axe on a table that is not there any more
                if (houseAxeModel_ >= 0 && houseAxeFly_.house < 0) {
                    for (int i = 0; i < kHouseAxeSlots; ++i)
                        world_.publishProp(kHouseAxeSlot0 + i, false, houseAxeModel_, houseAxeSx_, houseAxeSy_, houseAxeSz_, pos_,
                                           Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));
                    houseAxeModel_ = -1;
                }
            }
        }
        if (gBenchAsk == 1 || gBenchAsk == 3) {
            const bool placing = gBenchAsk == 3;
            gBenchAsk = 0;
            if (!gBenchTried) {
                gBenchTried = true;
                gBenchCheckMs = simMs_;
                loadBench();
            }
            if (gBenchModel >= 0) {
                Vec3 f = forward();
                f.y = 0.0f;
                const float fl = std::sqrt(f.x * f.x + f.z * f.z);
                f = fl > 1e-3f ? f * (1.0f / fl) : Vec3(0.0f, 0.0f, 1.0f);
                // a quarter turn, its front (the vise, the nose) the one nearest to facing you
                const int q = int(std::lround(std::atan2(-f.x, -f.z) / 1.5707963f)) & 3;
                BenchSpot b;
                // (TURNED HALF ROUND -- user 2026-11-29: "when typing in /bench rotate the bench 180 degrees": its back to you
                //  now; the same footprint, so the corner snap and the ground under it are unchanged)
                b.yaw = float((q + 2) & 3) * 1.5707963f;
                b.on = true;
                const float ex = float(q & 1 ? gBenchSz : gBenchSx) * VOXEL_M, ez = float(q & 1 ? gBenchSx : gBenchSz) * VOXEL_M;
                Vec3 p = player_.pos + f * (0.5f * float(gBenchSz) * VOXEL_M + 1.0f);
                p.x = std::floor((p.x - 0.5f * ex) / VOXEL_M + 0.5f) * VOXEL_M + 0.5f * ex;   // (its corner on a 10 cm line)
                p.z = std::floor((p.z - 0.5f * ez) / VOXEL_M + 0.5f) * VOXEL_M + 0.5f * ez;
                // ON THE LOWEST GROUND UNDER IT (nothing floats: the uphill legs sink in)
                const WalkWorld w = walkWorld();
                float y = 1e30f;
                for (int a = -1; a <= 1; ++a)
                    for (int c = -1; c <= 1; ++c)
                        y = std::min(y, walkGroundM(w, p.x + float(a) * (0.5f * ex - 0.05f), p.z + float(c) * (0.5f * ez - 0.05f)));
                p.y = std::round(y / VOXEL_M) * VOXEL_M;
                b.wx = box + double(p.x), b.wz = boz + double(p.z), b.y = p.y;
                // ONE BENCH AT A TIME (user 2026-11-29: "you can only have one at a time"): a new one -- E's or /bench's --
                // takes the one standing away, its tool, its pencil and its voxels' column with it
                for (int j = 0; j < kBenchMax; ++j) {
                    if (!gBenchSpots[j].on || gCabinBenchM[j]) continue;   // (the cabin's stays -- gCabinBenchM)
                    gBenchSpots[j].on = false;
                    benchCols<EditCollider>()[j].ok = false;
                    gPickUp[j] = false, gPickTau[j] = 0.0f, gPickSpin[j] = 0.0f;
                    gPencilUp[j] = false, gPencilLift[j] = 0.0f;
                    if (gKindsBench == j) gKindsUp = false, gKindsTau = 0.0f;
                    if (gBenchGrab == j) gBenchGrab = -1, gBenchPlacing = false, gBenchPlaceClick = false;
                }
                int i = gBenchNext;
                for (int k = 0; k < kBenchMax && gCabinBenchM[i]; ++k) i = (i + 1) % kBenchMax;   // (never the cabin's slot)
                gBenchNext = (i + 1) % kBenchMax;
                gBenchSpots[i] = b;
                gBenchDirty = true;
                if (placing) {   // (E's: carried, no hitbox, until the left click puts it down -- see gBenchPlacing)
                    benchCols<EditCollider>()[i].ok = false;
                    gBenchGrab = i, gBenchGrabFresh = false, gBenchGrabDist = 2.2f;
                    gBenchPlacing = true, gBenchPlaceClick = false;
                    std::printf("v2: bench -- E: a bench in hand, left click to set it down\n"), std::fflush(stdout);
                } else {
                    editBuildCollider(&benchCols<EditCollider>()[i], gBenchModel, gBenchSx, gBenchSy, gBenchSz, p, b.yaw, b.y);
                    std::printf("v2: bench -- set down at local (%.1f, %.1f, %.1f), turn %d\n", double(p.x), double(p.y), double(p.z), q),
                        std::fflush(stdout);
                }
            }
        }
        bool benchRedrawn = false;
        if (gBenchSettle > 0 && --gBenchSettle == 0) gBenchDirty = true, gBenchSettle = -1;   // (the settle's own publish)
        if (gBenchDirty && gBenchModel >= 0) {
            gBenchDirty = false;
            gBenchSettle = gBenchSettle == -1 ? 0 : 2;   // (a change: published again 2 frames on, as tickHouses' settle)
            const Vec3 up(0.0f, 1.0f, 0.0f);
            for (int i = 0; i < kBenchMax; ++i) {
                const BenchSpot &b = gBenchSpots[i];
                const int slot = kEditSlot0 + kEditSlots - 1 - i;   // (from the top of the editor's slots down)
                if (!b.on) {
                    if (i < gBenchShown)
                        world_.publishProp(slot, false, gBenchModel, gBenchSx, gBenchSy, gBenchSz, pos_, Vec3(1, 0, 0), up,
                                           Vec3(0, 0, 1), false);
                    continue;
                }
                const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
                // (without its hammer and print when they are pieces of their own -- gBenchBodyModel; same box)
                world_.publishProp(slot, true, gBenchBodyModel >= 0 ? gBenchBodyModel : gBenchModel, gBenchSx, gBenchSy, gBenchSz,
                                   benchLocal(b) + up * (float(gBenchSy) * VOXEL_M * 0.5f), right, up, into, false);
            }
            world_.flushFlyerInstances();
            gBenchShown = kBenchMax;
            benchRedrawn = true;
        }
        // THE PENCIL ON EACH BENCH (see gPencilModel): drawn every frame while one is lifted or moving (its motion read
        // frame to frame), then a few frames more -- the settle -- and after any redraw of the benches
        if (gPencilModel >= 0 && gBenchModel >= 0) {
            const float pdt = std::clamp(dt, 0.0f, 0.05f);
            gPencilT += double(pdt);
            bool moving = false;
            for (int i = 0; i < kBenchMax; ++i) {
                float &l = gPencilLift[i];
                const float want = (kPencilLevitates && gBenchSpots[i].on && gPencilUp[i]) ? 1.0f : 0.0f;
                l = want > l ? std::min(want, l + pdt / 0.9f) : std::max(want, l - pdt / 0.9f);
                if (l > 0.0f) moving = true;
            }
            if (gPencilHop >= 0 && simMs_ - gPencilHopT0 < kPencilHopMs + kPencilSettleMs + 40.0) moving = true;   // (its hop -- gPencilHop)
            if (gPartHop >= 0 && gPartHop % 2 == 1 && simMs_ - gPartHopT0 < kPartHopMs + 40.0) moving = true;   // (...and its print's: kept on top of it)
            if (moving) gPencilSettle = 3;
            const bool draw = moving || gPencilSettle > 0 || benchRedrawn;
            if (!moving && gPencilSettle > 0) --gPencilSettle;
            if (draw) {
                const Vec3 up(0.0f, 1.0f, 0.0f);
                for (int i = 0; i < kBenchMax; ++i) {
                    const BenchSpot &b = gBenchSpots[i];
                    const int slot = kEditSlot0 + kEditSlots - 1 - kBenchMax - i;   // (under the benches' own)
                    if (!b.on) {
                        if (gPencilShown[i])
                            world_.publishProp(slot, false, gPencilModel, gPencilSx, gPencilSy, gPencilSz, pos_, Vec3(1, 0, 0), up,
                                               Vec3(0, 0, 1), false);
                        gPencilShown[i] = false;
                        continue;
                    }
                    const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
                    const Vec3 corner = benchLocal(b) - right * (0.5f * float(gBenchSx) * VOXEL_M) - into * (0.5f * float(gBenchSz) * VOXEL_M);
                    // (its middle at rest: the file's x across, z up, y along -- the flyer's x, y, z)
                    const Vec3 rest = corner + right * ((float(gPencilAt[0]) + 0.5f * float(gPencilSx)) * VOXEL_M) +
                                      up * ((float(gPencilAt[2]) + 0.5f * float(gPencilSy)) * VOXEL_M) +
                                      into * ((float(gPencilAt[1]) + 0.5f * float(gPencilSz)) * VOXEL_M);
                    const float l = gPencilLift[i], s = l * l * (3.0f - 2.0f * l);
                    const float ph = float(gPencilT) + 1.7f * float(i);
                    // (0.45 -> 0.35 m, user 2026-11-29: "move the pencil down a voxel when levitating")
                    const float h = 0.35f * s + 0.05f * s * std::sin(2.4f * ph);
                    // STOOD ON ITS LEAD: its frame turned about the level axis across its lead's way, a quarter turn at the top
                    // (Rodrigues), the lead's end swung down to the bench -- then turned slowly about the vertical as it hangs
                    const Vec3 lead = right * float(gPencilLead[0]) + into * float(gPencilLead[1]) + up * float(gPencilLead[2]);
                    Vec3 fr[3] = {right, up, into};
                    const Vec3 down(0.0f, -1.0f, 0.0f);
                    Vec3 axis = cross(lead, down);
                    const float al = std::sqrt(dot(axis, axis));
                    if (al > 1e-3f) {
                        axis = axis * (1.0f / al);
                        const float th = 1.5707963f * s, ct = std::cos(th), st = std::sin(th);
                        for (Vec3 &v : fr) v = v * ct + cross(axis, v) * st + axis * (dot(axis, v) * (1.0f - ct));
                    }
                    const float a = 0.3f * s * std::sin(1.1f * ph);   // (a slow sway about the vertical as it hangs)
                    const float ca = std::cos(a), sa = std::sin(a);
                    for (Vec3 &v : fr) v = Vec3(v.x * ca + v.z * sa, v.y, -v.x * sa + v.z * ca);
                    // (ITS OWN HOP -- gPencilHop: tossed up on a parabola, stretched going up, squat landing, its foot kept, a
                    //  small turn about the upright in the air, then a little second bounce -- and NEVER UNDER THE PRINT: the
                    //  print's top under it, risen with its own hop and stretch, is a floor its foot rides on)
                    float ph2 = 0.0f;
                    {
                        float printTop = 0.0f;   // (how far the print's top has risen, m -- the part block's hop, the same sums)
                        if (gPartHop == i * 2 + 1 && gPartModel[1] >= 0) {
                            const float uP = float((simMs_ - gPartHopT0) / kPartHopMs);
                            if (uP >= 0.0f && uP < 1.0f) {
                                const float s1 = std::sin(3.1415927f * uP);
                                const float syP = 1.0f + 0.07f * std::cos(3.1415927f * uP) * (1.0f - uP) - 0.05f * (1.0f - s1) * uP;
                                printTop = kPartHopM * s1 + float(gPartDim[1][1]) * VOXEL_M * (syP - 1.0f);
                            }
                        }
                        // (its foot's height over the print's top at rest -- 0 when it lies on it)
                        const float gap = gPrintPart.vox.empty() ? 1e9f : float(gPencilAt[2] - (gPrintPart.lo[2] + gPartDim[1][1])) * VOXEL_M;
                        float lift = 0.0f, sy = 1.0f, twist = 0.0f;
                        if (i == gPencilHop) {
                            const float tms = float(simMs_ - gPencilHopT0);
                            const float u = tms / float(kPencilHopMs);
                            if (u >= 0.0f && u < 1.0f) {
                                const float s1 = std::sin(3.1415927f * u);
                                lift = kPencilHopM * 4.0f * u * (1.0f - u);
                                sy = 1.0f + 0.08f * std::cos(3.1415927f * u) * (1.0f - u) - 0.06f * (1.0f - s1) * u;
                                twist = kPencilTwist * s1 * (1.0f - 0.4f * u);
                            } else if (u >= 1.0f && tms < float(kPencilHopMs + kPencilSettleMs)) {
                                const float u2 = (tms - float(kPencilHopMs)) / float(kPencilSettleMs);
                                lift = kPencilSettleM * 4.0f * u2 * (1.0f - u2);
                            }
                        }
                        lift = std::max(lift, printTop - gap);
                        const float sxz = 1.0f / std::sqrt(sy), ct = std::cos(twist), st = std::sin(twist);
                        for (Vec3 &v : fr) {
                            v = Vec3(v.x * sxz, v.y * sy, v.z * sxz);
                            v = Vec3(v.x * ct + v.z * st, v.y, -v.x * st + v.z * ct);
                        }
                        ph2 = lift + 0.5f * float(gPencilSy) * VOXEL_M * (sy - 1.0f);
                    }
                    world_.publishProp(slot, true, gPencilModel, gPencilSx, gPencilSy, gPencilSz, rest + up * (h + ph2), fr[0], fr[1], fr[2], false);
                    gPencilShown[i] = true;
                }
                world_.flushFlyerInstances();
            }
        }
        // WHAT THE CROSSHAIR IS ON (see BenchPart): the hammer or the print of the nearest bench within 4 m -- their boxes
        // a voxel taller, so the thin things are easy to find
        gHoverBench = -1, gHoverPart = -1, gHoverDistM = 1e9f;
        // (THE OUTLINE AND THE HAMMER'S VOXELS OFF -- user 2026-11-29: "remove the outline and remove the hammer feature":
        //  nothing is hovered, so no wire is drawn and the hammer's click is never the hammer's; the column put away.
        //  kBenchHover brings both back)
        // (...THE HAMMER BACK -- user 2026-11-29: "bring back the hammer mechanic": the crosshair finds the hammer again and
        //  its click raises the voxels' column; the WIRE OUTLINE stays off -- kBenchOutline)
        constexpr bool kBenchHover = true;
        // (BACK -- user 2026-11-29: "bring back the white wire outlines" -- then "its a little blurry": the shader's wire is
        //  traced at the render's size and upscaled; drawEditorHud draws it now, at the screen's own -- kBenchOutline the old)
        constexpr bool kBenchOutline = false;
        if (!kBenchHover) gKindsUp = false;
        if (kBenchHover && gBenchModel >= 0 && !buildMode_ && !craftOpen_ && !menuOpen_ && !consoleOpen_) {
            const Vec3 up(0.0f, 1.0f, 0.0f), eye = player_.eyePosition(), dir = forward();
            float bestT = 4.0f;
            for (int i = 0; i < kBenchMax; ++i) {
                const BenchSpot &b = gBenchSpots[i];
                if (!b.on) continue;
                const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
                const Vec3 corner = benchLocal(b) - right * (0.5f * float(gBenchSx) * VOXEL_M) - into * (0.5f * float(gBenchSz) * VOXEL_M);
                for (int part = 0; part < 2; ++part) {
                    const BenchPart &bp = part == 0 ? gHammerPart : gPrintPart;
                    if (bp.vox.empty()) continue;
                    const Vec3 c = corner + right * (0.5f * float(bp.lo[0] + bp.hi[0] + 1) * VOXEL_M) +
                                   into * (0.5f * float(bp.lo[1] + bp.hi[1] + 1) * VOXEL_M) +
                                   up * (0.5f * float(bp.lo[2] + bp.hi[2] + 2) * VOXEL_M);
                    const Vec3 ax[3] = {right, up, into};
                    const float half[3] = {0.5f * float(bp.hi[0] - bp.lo[0] + 1) * VOXEL_M, 0.5f * float(bp.hi[2] - bp.lo[2] + 2) * VOXEL_M,
                                           0.5f * float(bp.hi[1] - bp.lo[1] + 1) * VOXEL_M};
                    const float t = rayBox(eye, dir, c, ax, half, bestT);
                    if (t >= 0.0f && t < bestT) bestT = t, gHoverBench = i, gHoverPart = part, gHoverDistM = t;
                }
                // (THE PENCIL IS THE PRINT'S -- user 2026-12-02: "make the blueprint and pencil one object persay, but the
                //  animatino seperates the 2": the crosshair on the pencil, lying on the bench, is on the print; each still hops
                //  on its own, gPencilHop)
                if (gPencilModel >= 0 && !gPrintPart.vox.empty() && gPencilLift[i] <= 0.0f) {
                    const Vec3 c = corner + right * ((float(gPencilAt[0]) + 0.5f * float(gPencilSx)) * VOXEL_M) +
                                   into * ((float(gPencilAt[1]) + 0.5f * float(gPencilSz)) * VOXEL_M) +
                                   up * ((float(gPencilAt[2]) + 0.5f * float(gPencilSy + 1)) * VOXEL_M);
                    const Vec3 ax[3] = {right, up, into};
                    const float half[3] = {0.5f * float(gPencilSx) * VOXEL_M, 0.5f * float(gPencilSy + 1) * VOXEL_M,
                                           0.5f * float(gPencilSz) * VOXEL_M};
                    const float t = rayBox(eye, dir, c, ax, half, bestT);
                    if (t >= 0.0f && t < bestT) bestT = t, gHoverBench = i, gHoverPart = 1, gHoverDistM = t;
                }
            }
        }
        // THE HAMMER AND THE PRINT, DRAWN AS PIECES (see gPartModel) -- AND THEIR HOP: the crosshair coming onto one within
        // kHopReachM starts it; drawn while it hops, a few frames after, and whenever the benches are redrawn
        {
            const float reach = gPartHoverWas >= 0 ? kHopReachOffM : kHopReachM;
            const int hov = gHoverBench >= 0 && gHoverPart >= 0 && gHoverDistM <= reach ? gHoverBench * 2 + gHoverPart : -1;
            const bool fresh = (hov != gPartLatch || simMs_ - gPartLatchMs > kPartRehopMs) &&
                               !(hov == gPartHop && simMs_ - gPartHopT0 < kPartHopMs);   // (still in the air: it finishes this one)
            if (hov >= 0) gPartLatch = hov, gPartLatchMs = simMs_;
            if (hov >= 0 && hov != gPartHoverWas && fresh) {
                gPartHop = hov, gPartHopT0 = simMs_;
                if (hov % 2 == 1) gPencilHop = hov / 2, gPencilHopT0 = simMs_ + kPencilHopDelayMs;   // (the print: its pencil too)
            }
            gPartHoverWas = hov;
            const bool hopping = gPartHop >= 0 && simMs_ - gPartHopT0 < kPartHopMs + 40.0;
            if (hopping) gPartSettle = 3;
            const bool draw = hopping || gPartSettle > 0 || benchRedrawn;
            if (!hopping && gPartSettle > 0) --gPartSettle;
            if (draw && gBenchModel >= 0) {
                const Vec3 up(0.0f, 1.0f, 0.0f);
                // (under the prices': benches, pencils, tools, the tool's voxels, the flight, the kinds, the prices -- then these)
                const int base = kEditSlot0 + kEditSlots - 1 - (5 * kBenchMax + kPickVoxSlots + 1 + kKindN);
                for (int i = 0; i < kBenchMax; ++i)
                    for (int r = 0; r < 2; ++r) {
                        const int id = i * 2 + r, slot = base - id;
                        const BenchSpot &b = gBenchSpots[i];
                        const BenchPart &bp = r == 0 ? gHammerPart : gPrintPart;
                        if (!b.on || gPartModel[r] < 0 || gBenchBodyModel < 0) {
                            if (gPartShown[id])
                                world_.publishProp(slot, false, gBenchModel, 1, 1, 1, pos_, Vec3(1, 0, 0), up, Vec3(0, 0, 1), false);
                            gPartShown[id] = false;
                            continue;
                        }
                        const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
                        const Vec3 corner = benchLocal(b) - right * (0.5f * float(gBenchSx) * VOXEL_M) - into * (0.5f * float(gBenchSz) * VOXEL_M);
                        // (the barrel's hop: up and down on a sine, a little taller going up, a little squat at each end)
                        float hop = 0.0f, sy = 1.0f;
                        if (gPartHop == id) {
                            const float u = float((simMs_ - gPartHopT0) / kPartHopMs);
                            if (u >= 0.0f && u < 1.0f) {
                                const float s1 = std::sin(3.1415927f * u);
                                hop = kPartHopM * s1;
                                sy = 1.0f + 0.07f * std::cos(3.1415927f * u) * (1.0f - u) - 0.05f * (1.0f - s1) * u;
                            }
                        }
                        const float sxz = 1.0f / std::sqrt(sy);
                        // (its foot where it sits on the bench -- file x across, y along, z up; the flyer's x, z, y)
                        const Vec3 foot = corner + right * ((float(bp.lo[0]) + 0.5f * float(gPartDim[r][0])) * VOXEL_M) +
                                          into * ((float(bp.lo[1]) + 0.5f * float(gPartDim[r][2])) * VOXEL_M) +
                                          up * (float(bp.lo[2]) * VOXEL_M + hop);
                        const Vec3 mid = foot + up * (0.5f * float(gPartDim[r][1]) * VOXEL_M * sy);
                        world_.publishProp(slot, true, gPartModel[r], gPartDim[r][0], gPartDim[r][1], gPartDim[r][2], mid, right * sxz, up * sy,
                                           into * sxz, false);
                        gPartShown[id] = true;
                    }
                world_.flushFlyerInstances();
            }
        }
        // THE WHITE OUTLINE (user 2026-11-29: "when hovering the mouse over the blueprint or hammer, have a white outline
        // around the object"): its ring of white voxels, see-through, by the build hologram -- never while [B] uses it
        if (!buildMode_) {
            if (kBenchOutline && gHoverPart >= 0 && !gRingVol[gHoverPart].empty()) {
                if (gRingSent != gHoverPart) {
                    tracer_.setBuildModel(gBenchSx, gBenchSy, gBenchSz, gRingVol[gHoverPart], world_.flyerMatBase(gBenchModel));
                    gRingSent = gHoverPart;
                    buildModelSent_ = false, buildBarrelSent_ = -1;   // (the house's / the barrel's voxels are not on the GPU now)
                }
                const BenchSpot &b = gBenchSpots[gHoverBench];
                const Vec3 up(0.0f, 1.0f, 0.0f), into = editFwd(b.yaw) * -1.0f, r = cross(up, into);
                const Vec3 c = benchLocal(b) - r * (0.5f * float(gBenchSx) * VOXEL_M) - into * (0.5f * float(gBenchSz) * VOXEL_M);
                const float sc = 1.0f / VOXEL_M;
                const float rows[12] = {r.x * sc, 0.0f, r.z * sc, -(c.x * r.x + c.z * r.z) * sc,
                                        0.0f, sc, 0.0f, -c.y * sc,
                                        into.x * sc, 0.0f, into.z * sc, -(c.x * into.x + c.z * into.z) * sc};
                tracer_.setBuildHolo(true, rows);
                gBuildOutline = true;
            } else if (gRingSent >= 0 || gBuildOutline) {
                tracer_.setBuildHolo(false, nullptr);
                gBuildOutline = false;
            }
        } else {
            gBuildOutline = false;   // ([B]'s own hologram, as it was)
        }
        // THE VOXELS OF THE WORLD (see kKindShowM): up 0.4 s, hung in a row over the bench, put away the same way
        {
            const float pdt = std::clamp(dt, 0.0f, 0.05f);
            const float want = gKindsUp && gKindsBench >= 0 && gBenchSpots[gKindsBench].on ? 1.0f : 0.0f;
            const bool moved = gKindsTau != want;
            // (BUILT OUT OF THE HAMMER, AS THE PRINT'S VOXELS ARE -- user 2026-12-03: "have the voxels here come out of the
            //  hammer the same way the voxels come out of the blue print. same for retracting": each cube flies up off the
            //  hammer's top to its row, the first at once and the next kKindStagger after, kPickFly each, eased, on an arc --
            //  the price's own motion (gReqLabels' cubes); put away, the same played backwards. gKindsTau 0..1 is that clock
            //  over its length, so every other reader of it is unchanged)
            constexpr float kKindStagger = 0.15f;
            const float kindsLen = kKindStagger * float(std::max(0, kKindColumnN - 1)) + kPickFly;
            gKindsTau = want > gKindsTau ? std::min(want, gKindsTau + pdt / kindsLen) : std::max(want, gKindsTau - pdt / kindsLen);
            // (...AND ON PAST IT, WHILE IT STANDS OUT -- user 2026-12-03: "some of the words are missing": the clock stopped at
            //  kindsLen, the moment the last cube is home, so the rows that land last never had time to type -- the meat's
            //  one letter, the foliage's "FOLIA" and neither count. gKindsHold runs on while it is all the way out)
            gKindsHold = want >= 1.0f && gKindsTau >= 1.0f ? std::min(gKindsHold + pdt, 5.0f) : 0.0f;
            const float kindsClock = gKindsTau * kindsLen + gKindsHold;
            const int base = kEditSlot0 + kEditSlots - 1 - 3 * kBenchMax - kPickVoxSlots - 1;
            const Vec3 up(0.0f, 1.0f, 0.0f);
            gBenchLabels.clear();
            gBenchLabelSel.clear();
            gKindRowsLive = false;
            if (gKindsTau > 0.0f && gKindCubeM[0] >= 0 && gKindsBench >= 0) {
                const BenchSpot &b = gBenchSpots[gKindsBench];
                const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
                const float s = gKindsTau * gKindsTau * (3.0f - 2.0f * gKindsTau);
                // (the column faces you -- the page's right is the view's, level -- on the bench's left, the words to the
                //  right of each voxel; it rises out of the top as it comes up)
                Vec3 pr = cross(forward(), up);
                const float prl = std::sqrt(dot(pr, pr));
                pr = prl > 1e-3f ? pr * (1.0f / prl) : right;
                // (OVER THE HAMMER, CENTRED -- user 2026-11-29: "center the voxels on the hammer above it": the column's
                //  voxels stand over the hammer's middle, from its top up)
                const Vec3 bcorner = benchLocal(b) - right * (0.5f * float(gBenchSx) * VOXEL_M) - into * (0.5f * float(gBenchSz) * VOXEL_M);
                const BenchPart &hp = gHammerPart;
                const Vec3 col = hp.vox.empty()
                                     ? benchLocal(b) + up * (float(gBenchTopZ + 1) * VOXEL_M)
                                     : bcorner + right * (0.5f * float(hp.lo[0] + hp.hi[0] + 1) * VOXEL_M) +
                                           into * (0.5f * float(hp.lo[1] + hp.hi[1] + 1) * VOXEL_M) + up * (float(hp.hi[2] + 1) * VOXEL_M);
                int row = 0;
                for (int k = 0; k < kKindN; ++k) {
                    if (!kKindInColumn[k]) {   // (dirt and sand: off the column -- kKindInColumn)
                        gKindSelM[gKindsBench][k] = false;
                        gKindRowAtM[k] = Vec3(0.0f, -1.0e6f, 0.0f);
                        if (gKindCubeM[k] >= 0)
                            world_.publishProp(base - k, false, gKindCubeM[k], 1, 1, 1, pos_, Vec3(1, 0, 0), up, Vec3(0, 0, 1), false);
                        continue;
                    }
                    // STILL (user 2026-11-29: "keep the voxels when clicking on the hammer to stay put when floating and stop
                    // it from rotating"): no bob, no turn -- square to the bench, where the rise leaves them
                    const Vec3 r2 = right, in2 = into;
                    const Vec3 home = col + up * (0.25f + 0.15f * float(kKindColumnN - 1 - row) + 0.3f);
                    const float e0 = std::clamp((gKindsTau * kindsLen - kKindStagger * float(row)) / kPickFly, 0.0f, 1.0f);
                    const float e = 1.0f - (1.0f - e0) * (1.0f - e0) * (1.0f - e0);   // (ease out)
                    const Vec3 from = col + up * (0.5f * VOXEL_M);                     // (off the hammer's top)
                    const Vec3 at = from * (1.0f - e) + home * e + up * (0.15f * std::sin(3.1415927f * e));
                    const float since = kindsClock - (kKindStagger * float(row) + kPickFly);   // (how long it has been home)
                    ++row;
                    (void)s;
                    if (e0 <= 0.0f) {   // (not out of the hammer yet -- or back in it)
                        gKindRowAtM[k] = Vec3(0.0f, -1.0e6f, 0.0f);
                        world_.publishProp(base - k, false, gKindCubeM[k], 1, 1, 1, pos_, Vec3(1, 0, 0), up, Vec3(0, 0, 1), false);
                        continue;
                    }
                    gKindRowAtM[k] = at, gKindRowPr = pr;
                    gKindCubeR = right, gKindCubeIn = into;   // (r2 / in2 below: the wire is drawn on these)
                    gKindRowsLive = gKindsUp;   // (clickable as they rise -- benchRowPick; was only once the whole column was out, ~1.1 s)
                    world_.publishProp(base - k, true, gKindCubeM[k], 1, 1, 1, at, r2, up, in2, false);
                    if (since > 0.0f) {   // (its words typed in once it is home, a letter every 35 ms -- the price's; rubbed out backwards)
                        BenchLabel lb;
                        lb.text = std::string(voxKindName(kKindShowM[k])) + " " + benchBits(world_.voxMem(kKindShowM[k]));
                        lb.text.resize(std::min(lb.text.size(), size_t(since / 0.035f) + 1));
                        // (THE WORDS ON THE VOXEL'S LEFT -- user 2026-11-29: "the left column, put the words on the left side":
                        //  `left` is where the line ENDS now, right-aligned by drawEditorHud)
                        lb.left = at - pr * 0.1f, lb.right = pr, lb.up = up;
                        gBenchLabels.push_back(lb);
                        gBenchLabelSel.push_back(gKindSelM[gKindsBench][k]);
                    }
                }
                gKindsShown = true;
                world_.flushFlyerInstances();
            } else if (gKindsShown || moved) {
                for (int k = 0; k < kKindN; ++k)
                    if (gKindCubeM[k] >= 0)
                        world_.publishProp(base - k, false, gKindCubeM[k], 1, 1, 1, pos_, Vec3(1, 0, 0), up, Vec3(0, 0, 1), false);
                for (int k = 0; k < 6; ++k)   // (the old 2 x 2 x 2 cubes too, from before the reload)
                    if (gKindModel[k] >= 0)
                        world_.publishProp(base - k, false, gKindModel[k], 2, 2, 2, pos_, Vec3(1, 0, 0), up, Vec3(0, 0, 1), false);
                gKindsShown = false;
                world_.flushFlyerInstances();
            }
        }
        const auto benchCue = [&](int k) {   // (see gBenchSfx)
            if (gBenchCue[k] == -2) gBenchCue[k] = toolSfx_.loadCue(opt_.soundDir + "/" + kBenchCueFile[k] + ".wav", kBenchCueBase[k], 2);
            toolSfx_.playCue(gBenchCue[k]);
        };
        const auto benchDeny = [&]() {
            if (benchSfxOn()) benchCue(8);
            else toolSfx_.craftDenied();
        };
        if (!gBenchSay.empty()) {   // (the clicks' word -- see gBenchSay)
            parrotNote_ = gBenchSay;
            parrotNoteAtMs_ = simMs_;
            benchDeny();
            gBenchSay.clear();
        }
        if (gBenchSfx) {
            if (benchSfxOn())
                for (int k = 0; k < 9; ++k)
                    if (gBenchSfx & (1u << k)) benchCue(k);
            gBenchSfx = 0u;
        }
        // LEFT CLICK TAKES THE TOOL (see gTakeAsk): into the kit, flown to you; refused if you carry one already
        if (gTakeAsk >= 0) {
            const int i = gTakeAsk;
            gTakeAsk = -1;
            const int it = gPickItem[i];
            int t = -1;
            for (int k = 0; k < held_.count(); ++k)
                if (held_.tool(k).name && std::string(held_.tool(k).name) == kBenchToolHeldX[it]) t = k;
            if (t < 0) {
                parrotNote_ = std::string("there is no ") + kBenchToolNameX[it] + " to carry yet";
                parrotNoteAtMs_ = simMs_;
                benchDeny();
            } else if (held_.tool(t).carried && !held_.stacks(t)) {
                parrotNote_ = std::string("you already have the ") + kBenchToolNameX[it];
                parrotNoteAtMs_ = simMs_;
                benchDeny();
            } else if (!benchCanPay(world_, kBenchToolHeldX[it], false)) {
                // SHORT OF ITS VOXELS, IT STAYS ON THE BENCH (user 2026-11-29: "if the player doesnt have enough voxels,
                // they cant left c lick on the item to get it"): its recipe (craftCostOf) against what you hold
                parrotNote_ = std::string("you need more voxels for the ") + kBenchToolNameX[it];
                parrotNoteAtMs_ = simMs_;
                benchDeny();
            } else if (gTakeTool < 0) {
                // ...AND TAKEN, IT IS PAID FOR (as the crafting menu's make is: its voxels out of what you hold)
                benchCanPay(world_, kBenchToolHeldX[it], true);
                // (given AS IT LANDS -- below -- so it is in the kit and in the hand at the same moment it reaches it)
                gTakeHeld = t;
                toolSfx_.uiHover();
                // (from where it hangs, as it hangs: the bench is bare at once, the tool in flight in its own slot)
                const BenchSpot &b = gBenchSpots[i];
                const Vec3 up(0.0f, 1.0f, 0.0f), into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
                const Vec3 corner = benchLocal(b) - right * (0.5f * float(gBenchSx) * VOXEL_M) - into * (0.5f * float(gBenchSz) * VOXEL_M);
                const float ca = std::cos(gPickSpin[i]), sa = std::sin(gPickSpin[i]);
                gTakeR = right * ca + into * sa, gTakeIn = into * ca - right * sa;
                gTakeFrom = corner + right * (gPrintAt[0] * VOXEL_M) + into * (gPrintAt[1] * VOXEL_M) +
                            up * (float(gPrintAt[2]) * VOXEL_M + 0.35f + 0.5f * float(gToolSyX[it]) * VOXEL_M) -
                            gTakeR * ((gToolCxX[it] - 0.5f * float(gToolSxX[it])) * VOXEL_M) -
                            gTakeIn * ((gToolCyX[it] - 0.5f * float(gToolSzX[it])) * VOXEL_M);
                gTakeTool = it, gTakeT0 = simMs_;
                // ...A PILE-UP THING STAYS ON THE BENCH (user 2026-12-07: "you only let me craft one log and then the log
                // dissapears from the bench. let me craft multiple logs at a time"): what stacks (HeldItem::stacks -- the log,
                // the seeds, the steak...) is left up, so the next left click makes another, each paid for; a one-of-a-kind
                // tool goes as before
                // ...AND BUILT AGAIN (user 2026-12-07: "have the log from the crafting menu smoothly move towards my hand, then a
                // new log builds itself with individual voxels again out of the blueprint again"): its build clock back to the
                // start -- the one taken flies off in its own slot while the next rises voxel by voxel over the print
                if (!held_.stacks(t)) gPickUp[i] = false, gPickTau[i] = 0.0f, gPickSpin[i] = 0.0f;
                else gPickTau[i] = 0.0f, gPickSpin[i] = 0.0f, gBenchSfx |= kSfxBuild;
                std::printf("v2: bench -- left click: the %s on its way to the hand\n", kBenchToolNameX[it]), std::fflush(stdout);
            }
        }
        // A SMOOTH HAND-OFF (user 2026-11-29: "when the item transitions form the bench to the players hand, have it be a
        // smooth hand off, currently it just goes into the players inventory then appears in hand"): it flies to where the
        // hand holds THAT tool -- the held pose's anchor and its three axes, HeldItem::xform's at rest (no swing, no bob) --
        // turning into the hand's frame on the way; as it lands it is given, put straight in the hand (selectNow: no drop,
        // no bounce) and the flying copy goes in the same frame
        if (gTakeTool >= 0 || gTakeShown) {
            const int slot = kEditSlot0 + kEditSlots - 1 - 3 * kBenchMax - kPickVoxSlots;
            const float u = float((simMs_ - gTakeT0) / kTakeMs);
            const int it = gTakeTool;
            if (it >= 0 && u < 1.0f && gToolModelX[it] >= 0 && gTakeHeld >= 0) {
                // (the hand's frame for that tool -- see HeldItem::xform: R = Rx(pitch) Ry(yaw) Rz(roll), in camera space;
                //  the model's width the pose's x, its height the pose's z, its depth the pose's y)
                const Tool &ht = held_.tool(gTakeHeld);
                const HeldPose &ps = ht.pose;
                const float cy = std::cos(ps.yaw), sy = std::sin(ps.yaw), cp = std::cos(ps.pitch), sp = std::sin(ps.pitch);
                const float cr = std::cos(ps.roll), sr = std::sin(ps.roll);
                const Vec3 ax(cr * cy, sr * cp + cr * sy * sp, sr * sp - cr * sy * cp);
                const Vec3 ay(-sr * cy, cr * cp - sr * sy * sp, cr * sp + sr * sy * cp);
                const Vec3 az(sy, -cy * sp, cy * cp);
                const Vec3 cu = camRight(), cv = camUp(), cw = forward();
                const auto toWorld = [&](const Vec3 &v) { return cu * v.x + cv * v.y + cw * v.z; };
                const Vec3 hx = toWorld(ax), hy = toWorld(az), hz = toWorld(ay);   // width, height, depth
                const float vox = ps.scale * VOXEL_M;
                const Vec3 anchorW = pos_ + toWorld(Vec3(ps.x, ps.y, ps.z) * VOXEL_M);
                const float a0 = ht.anchor[0] >= 0.0f ? ht.anchor[0] : 0.5f * float(ht.sx);
                const float a1 = ht.anchor[1] >= 0.0f ? ht.anchor[1] : 0.5f * float(ht.sy);
                const float a2 = ht.anchor[2] >= 0.0f ? ht.anchor[2] : 0.5f * float(ht.sz);
                const Vec3 cornerH = anchorW - (hx * a0 + hy * a1 + hz * a2) * vox;
                const Vec3 handMid = cornerH + (hx * (0.5f * float(ht.sx)) + hy * (0.5f * float(ht.sy)) + hz * (0.5f * float(ht.sz))) * vox;
                // (this copy's own axes in that frame: a turned one's width runs along the file's y, its depth back along x)
                const Vec3 toR = gToolTurnedX[it] ? hz : hx, toU = hy, toI = gToolTurnedX[it] ? hx * -1.0f : hz;
                const float e = u * u * (3.0f - 2.0f * u);
                const Vec3 at = gTakeFrom * (1.0f - e) + handMid * e + Vec3(0.0f, 0.12f * std::sin(3.1415927f * e), 0.0f);
                // (the axes blended and squared up again -- both frames are right-handed, so nothing flips on the way)
                const auto unit = [](const Vec3 &v) {
                    const float l = std::sqrt(dot(v, v));
                    return l > 1e-6f ? v * (1.0f / l) : Vec3(1.0f, 0.0f, 0.0f);
                };
                const Vec3 r = unit(gTakeR * (1.0f - e) + toR * e);
                const Vec3 up = unit(Vec3(0.0f, 1.0f, 0.0f) * (1.0f - e) + toU * e - r * dot(r, Vec3(0.0f, 1.0f, 0.0f) * (1.0f - e) + toU * e));
                const Vec3 in = cross(r, up);
                world_.publishProp(slot, true, gToolModelX[it], gToolSxX[it], gToolSyX[it], gToolSzX[it], at, r, up, in, false);
                gTakeShown = true;
            } else {
                if (it >= 0 && gTakeHeld >= 0 && u >= 1.0f) {   // ITS LANDING: in the kit and in the hand
                    held_.give(gTakeHeld);
                    held_.selectNow(gTakeHeld);
                    if (benchSfxOn()) benchCue(7);   // (the 8-bit pick-up, as it reaches the hand)
                    else toolSfx_.pickedUp();
                    std::printf("v2: bench -- the %s into the hand\n", kBenchToolNameX[it]), std::fflush(stdout);
                }
                if (gTakeShown && gPickModel >= 0)
                    world_.publishProp(slot, false, gPickModel, 1, 1, 1, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
                gTakeShown = false, gTakeTool = -1, gTakeHeld = -1;
            }
            world_.flushFlyerInstances();
        }
        // THE BENCH CARRIED (see gBenchGrab): while the left button is held it rides the grab's distance ahead, on the lowest
        // ground under its footprint (its own hitbox off meanwhile -- the ground found must not be its own top); let go,
        // it is set down on a 10 cm line and its hitbox built again
        if (gBenchGrab >= 0 && gBenchModel >= 0) {
            BenchSpot &b = gBenchSpots[gBenchGrab];
            const bool held = gBenchPlacing ? b.on && !gBenchPlaceClick
                                            : b.on && getInputState().isMouseButtonDown(Falcor::Input::MouseButton::Left) && !menuOpen_ && !craftOpen_;
            if (gBenchPlacing) {   // (E's bench keeps its back to you, a quarter turn at a time, as /bench sets one)
                Vec3 fv = forward();
                const int qv = int(std::lround(std::atan2(-fv.x, -fv.z) / 1.5707963f)) & 3;
                b.yaw = float((qv + 2) & 3) * 1.5707963f;
            }
            const int q = int(std::lround(b.yaw / 1.5707963f)) & 3;
            const float ex = float(q & 1 ? gBenchSz : gBenchSx) * VOXEL_M, ez = float(q & 1 ? gBenchSx : gBenchSz) * VOXEL_M;
            if (gBenchGrabFresh) {
                gBenchGrabFresh = false;
                const Vec3 d = benchLocal(b) - player_.pos;
                gBenchGrabDist = std::clamp(std::sqrt(d.x * d.x + d.z * d.z), 1.2f, 4.0f);
                benchCols<EditCollider>()[gBenchGrab].ok = false;
            }
            Vec3 f = forward();
            f.y = 0.0f;
            const float fl = std::sqrt(f.x * f.x + f.z * f.z);
            f = fl > 1e-3f ? f * (1.0f / fl) : Vec3(0.0f, 0.0f, 1.0f);
            Vec3 p = player_.pos + f * gBenchGrabDist;
            // WHERE E'S BENCH CAN GO (user 2026-12-01: "when in the sky and pressing e, the bench spawns way below on the
            // ground.. have the bench spawn in front of the player, but if it cant be placed have it display as a red hologram
            // like the tools that cant be crafted" + "or if something is obstructing it like a tree, have it turn red"): it
            // stands on the ground in front of you only when that ground is within reach of your feet (kBenchDropM below,
            // kBenchRiseM above), level enough under its footprint (kBenchUnevenM), and clear -- no trunk, rock or other
            // standing thing over the ground there (the solids round it, as the walk sees them). Otherwise it hangs in front
            // of you at your feet's height, red (the craft grid's red -- World::setFlyerHurt), and the left click will not set
            // it down (the craft's "no" sound)
            constexpr float kBenchDropM = 2.5f, kBenchRiseM = 1.5f, kBenchUnevenM = 0.9f;
            bool benchOk = true;
            float yLo = 1e30f, yHi = -1e30f;
            {
                const WalkWorld gw = groundWorld();
                for (int a = -1; a <= 1; ++a)
                    for (int c = -1; c <= 1; ++c) {
                        const float g = walkGroundM(gw, p.x + float(a) * (0.5f * ex - 0.05f), p.z + float(c) * (0.5f * ez - 0.05f));
                        yLo = std::min(yLo, g), yHi = std::max(yHi, g);
                    }
            }
            if (gBenchPlacing) {
                const float feet = player_.pos.y;
                if (yLo < feet - kBenchDropM || yLo > feet + kBenchRiseM || yHi - yLo > kBenchUnevenM) benchOk = false;
                if (benchOk) {
                    static std::vector<Solid> benchNear;   // ("near" is a Windows macro)
                    walkWorldRound(Vec3(p.x, yLo, p.z), 0.5f * std::max(ex, ez) + 2.0f, &benchNear);
                    for (const Solid &s : benchNear) {
                        if (s.toolOnly || s.top <= yLo + 0.25f) continue;   // (flat things, low rocks: it stands over them)
                        if (std::fabs(s.cx - p.x) < 0.5f * ex + s.hx && std::fabs(s.cz - p.z) < 0.5f * ez + s.hz) {
                            benchOk = false;
                            break;
                        }
                    }
                }
                if (gBenchPlaceClick && !benchOk) {   // (refused: it stays in hand)
                    gBenchPlaceClick = false;
                    toolSfx_.craftDenied();
                    std::printf("v2: bench -- can't be set down here (%s)\n",
                                yLo < feet - kBenchDropM ? "no ground in reach" : yLo > feet + kBenchRiseM ? "the ground is over you"
                                                         : yHi - yLo > kBenchUnevenM ? "too steep" : "something is in the way"),
                        std::fflush(stdout);
                }
            }
            const bool heldNow = gBenchPlacing ? b.on && !gBenchPlaceClick : held;
            {   // (the bench, and its PENCIL with it -- user 2026-12-01: "the pencil is still uneffected? make the pencil red as well")
                const float red = gBenchPlacing && heldNow && !benchOk ? 1.0f : 0.0f;
                world_.setFlyerHurt(kEditSlot0 + kEditSlots - 1 - gBenchGrab, red);
                world_.setFlyerHurt(kEditSlot0 + kEditSlots - 1 - kBenchMax - gBenchGrab, red);
                // (...AND ITS HAMMER AND BLUEPRINT -- user 2026-12-05: "the hammer and blueprint on the crafting bench are not
                //  turning red": pieces of their own, gPartModel, in slots of their own)
                world_.setFlyerHurt(benchPartSlot(gBenchGrab, 0), red);
                world_.setFlyerHurt(benchPartSlot(gBenchGrab, 1), red);
            }
            if (!heldNow) {   // (set down: its corner on a 10 cm line)
                p.x = std::floor((p.x - 0.5f * ex) / VOXEL_M + 0.5f) * VOXEL_M + 0.5f * ex;
                p.z = std::floor((p.z - 0.5f * ez) / VOXEL_M + 0.5f) * VOXEL_M + 0.5f * ez;
            }
            const WalkWorld w = walkWorld();
            float y = 1e30f;
            for (int a = -1; a <= 1; ++a)
                for (int c = -1; c <= 1; ++c)
                    y = std::min(y, walkGroundM(w, p.x + float(a) * (0.5f * ex - 0.05f), p.z + float(c) * (0.5f * ez - 0.05f)));
            p.y = std::round(y / VOXEL_M) * VOXEL_M;
            if (gBenchPlacing && !benchOk) p.y = std::round(player_.pos.y / VOXEL_M) * VOXEL_M;   // (in front of you, at your feet)
            b.wx = box + double(p.x), b.wz = boz + double(p.z), b.y = p.y;
            gBenchDirty = true;
            if (!heldNow) {
                editBuildCollider(&benchCols<EditCollider>()[gBenchGrab], gBenchModel, gBenchSx, gBenchSy, gBenchSz, p, b.yaw, b.y);
                std::printf("v2: bench -- set down at local (%.1f, %.1f, %.1f)\n", double(p.x), double(p.y), double(p.z)), std::fflush(stdout);
                gBenchGrab = -1;
                gBenchPlacing = false, gBenchPlaceClick = false;
            }
        }
        // OUT OF ITS RANGE, A BENCH PUTS ITS THINGS AWAY (user 2026-11-29: "if the player gets out of range with the crafting
        // table, the ui dissapears (smoothly)"): past kBenchRangeM from a bench, its tool comes apart into the print and its
        // voxels' column sinks -- their own animations, the words going with them
        {
            constexpr float kBenchRangeM = 6.0f;
            for (int i = 0; i < kBenchMax; ++i) {
                const BenchSpot &b = gBenchSpots[i];
                if (!b.on) continue;
                const Vec3 d = benchLocal(b) - player_.pos;
                if (d.x * d.x + d.z * d.z <= kBenchRangeM * kBenchRangeM) continue;
                if (gPickUp[i]) {
                    gPickUp[i] = false;
                    gPickTau[i] = std::min(gPickTau[i], pickBuildLen(gPickItem[i]));
                    gBenchSfx |= kSfxApart;
                }
                if (gKindsBench == i && gKindsUp) gKindsUp = false, gBenchSfx |= kSfxClose;
            }
        }
        // THE STONE PICKAXE OVER THE BLUEPRINT (see gPickModel, gPickVox): built voxel by voxel over the print, then whole;
        // drawn every frame while it shows or moves, then the settle's few frames
        if (gPickModel >= 0 && gBenchModel >= 0 && gPrintAt[2] >= 0.0f) {
            const float pdt = std::clamp(dt, 0.0f, 0.05f);
            gPickT += double(pdt);
            bool moving = false, any = false;
            int building = -1;
            for (int i = 0; i < kBenchMax; ++i) {
                float &tau = gPickTau[i];
                // (the wheel asked for another tool: this one comes apart, and once it is all back in the print the next
                //  one is the bench's)
                if (tau <= 0.0f && gPickItem[i] != gPickNext[i]) gPickItem[i] = gPickNext[i];
                const float T = pickBuildLen(gPickItem[i]), top = T + kPickEase;
                const bool keep = gBenchSpots[i].on && gPickUp[i] && gPickItem[i] == gPickNext[i] && gToolModelX[gPickItem[i]] >= 0;
                const float want = keep ? top : 0.0f;
                tau = want > tau ? std::min(want, tau + pdt) : std::max(want, tau - pdt);
                if (tau > 0.0f) any = true;
                if (tau != want || gPickItem[i] != gPickNext[i]) moving = true;
                if (tau > 0.0f && tau < T && building < 0) building = i;
                // THE TURN (user 2026-11-29: "have the pixk rotate 360 degrees"), through the build and the taking apart too
                // ("keep the levitating going"); from 0 each time one is built
                if (tau <= 0.0f) gPickSpin[i] = 0.0f;
                // (a turn every 8 s -- was 4, user 2026-11-29: "make the item rotate 50% slower")
                else gPickSpin[i] = std::fmod(gPickSpin[i] + pdt * 0.7853982f, 6.2831853f);
            }
            benchBuildPops();   // (each voxel home pops -- see benchBuildPops)
            if (any || moving) gPickSettle = 3;
            const bool draw = any || moving || gPickSettle > 0 || benchRedrawn || gPickVoxShown > 0;
            if (!any && !moving && gPickSettle > 0) --gPickSettle;
            if (draw) {
                const Vec3 up(0.0f, 1.0f, 0.0f);
                // (a bench's frame: its tool's middle hanging over the print -- its foot 35 cm over it, bobbing 3 cm
                //  always -- and its axes, turned by the spin)
                const auto pickPose = [&](int i, Vec3 *mid, Vec3 *r, Vec3 *in) {
                    const BenchSpot &b = gBenchSpots[i];
                    const int it = gPickItem[i];
                    const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
                    const Vec3 corner = benchLocal(b) - right * (0.5f * float(gBenchSx) * VOXEL_M) - into * (0.5f * float(gBenchSz) * VOXEL_M);
                    const float ph = float(gPickT) + 1.3f * float(i);
                    const float foot = float(gPrintAt[2]) * VOXEL_M + 0.35f + 0.03f * std::sin(2.2f * ph);
                    const float a = gPickSpin[i];
                    const float ca = std::cos(a), sa = std::sin(a);
                    *r = right * ca + into * sa, *in = into * ca - right * sa;
                    // (its weight's middle over the print's; the box's middle off it by that much, turned with it -- gToolSxX is
                    //  the file's x, gToolSzX its y)
                    const Vec3 pivot = corner + right * (gPrintAt[0] * VOXEL_M) + into * (gPrintAt[1] * VOXEL_M) +
                                       up * (foot + 0.5f * float(gToolSyX[it]) * VOXEL_M);
                    *mid = pivot - *r * ((gToolCxX[it] - 0.5f * float(gToolSxX[it])) * VOXEL_M) -
                           *in * ((gToolCyX[it] - 0.5f * float(gToolSzX[it])) * VOXEL_M);
                };
                for (int i = 0; i < kBenchMax; ++i) {   // THE WHOLE TOOL, once every voxel is home
                    const BenchSpot &b = gBenchSpots[i];
                    const int slot = kEditSlot0 + kEditSlots - 1 - 2 * kBenchMax - i;   // (under the pencils')
                    const int it = gPickItem[i];
                    const float tau = gPickTau[i];
                    if (!b.on || tau < pickBuildLen(it) || gToolModelX[it] < 0) {
                        gToolWireOn[i] = false;
                        if (gPickShown[i])
                            world_.publishProp(slot, false, gPickModel, gPickSx, gPickSy, gPickSz, pos_, Vec3(1, 0, 0), up, Vec3(0, 0, 1),
                                               false);
                        gPickShown[i] = false;
                        continue;
                    }
                    Vec3 mid, r, in;
                    pickPose(i, &mid, &r, &in);
                    // THE CAMPFIRE BURNING ON THE BENCH (user 2026-12-03: "put the fire into the campfire in the crafting
                    // bench"): its logs and NVIDIA Flow's flame (benchCampFlame -- one more fire in tickCampfires' Flow),
                    // the box's bottom on the plain one's, its logs where the plain one's are (a quarter turned back when
                    // the bench turned the file -- see gToolTurnedX)
                    int fsx = 0, fsy = 0, fsz = 0;
                    // (...NO FLAME ON IT -- user 2026-12-07: "remove the fire from the log in the crafting recipes"; kBenchFlame brings it back)
                    constexpr bool kBenchFlame = false;
                    const int fm = kBenchFlame && std::strcmp(kBenchToolFileX[it], "campfire") == 0 ? benchCampFlame(simMs_, &fsx, &fsy, &fsz) : -1;
                    if (fm >= 0) {
                        const Vec3 fr = gToolTurnedX[it] ? in * -1.0f : r, fin = gToolTurnedX[it] ? r : in;
                        const Vec3 fmid = mid + up * (0.5f * float(fsy - gToolSyX[it]) * VOXEL_M);
                        world_.publishProp(slot, true, fm, fsx, fsy, fsz, fmid, fr, up, fin, false);
                    } else
                        world_.publishProp(slot, true, gToolModelX[it], gToolSxX[it], gToolSyX[it], gToolSzX[it], mid, r, up, in, false);
                    gPickShown[i] = true;
                    gToolWireMid[i] = mid, gToolWireR[i] = r, gToolWireIn[i] = in, gToolWireOn[i] = true;
                }
                // THE VOXELS IN FLIGHT (the bench being built or taken apart): voxel k leaves at k * kPickStep and is home
                // kPickFly later -- off the print's top (scattered over it) to its place, eased, on a little arc
                int n = 0;
                if (building >= 0) {
                    const int it = gPickItem[building];
                    Vec3 mid, r, in;
                    pickPose(building, &mid, &r, &in);
                    const BenchSpot &b = gBenchSpots[building];
                    const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
                    const Vec3 corner = benchLocal(b) - right * (0.5f * float(gBenchSx) * VOXEL_M) - into * (0.5f * float(gBenchSz) * VOXEL_M);
                    const Vec3 print = corner + right * (gPrintAt[0] * VOXEL_M) + into * (gPrintAt[1] * VOXEL_M) +
                                       up * (float(gPrintAt[2]) * VOXEL_M + 0.5f * VOXEL_M);
                    const float tau = gPickTau[building];
                    const std::vector<PickVox> &vox = gToolVoxX[it];
                    const float step = pickStepOf(it);   // (kPickStep, closer for a big tool -- pickStepOf)
                    for (size_t k = 0; k < vox.size() && n < kPickVoxSlots; ++k) {
                        const float e0 = std::clamp((tau - float(k) * step) / kPickFly, 0.0f, 1.0f);
                        if (e0 <= 0.0f) continue;
                        const PickVox &v = vox[k];
                        // (its place: x across, z up, y along -- the flyer's right, up, into -- about the model's middle)
                        const Vec3 home = mid + r * ((float(v.x) + 0.5f - 0.5f * float(gToolSxX[it])) * VOXEL_M) +
                                          up * ((float(v.z) + 0.5f - 0.5f * float(gToolSyX[it])) * VOXEL_M) +
                                          in * ((float(v.y) + 0.5f - 0.5f * float(gToolSzX[it])) * VOXEL_M);
                        const float hx = std::sin(float(k) * 12.9898f + 1.0f) * 43758.5453f, hz = std::sin(float(k) * 78.233f + 2.0f) * 12345.6789f;
                        const float ox = (hx - std::floor(hx) - 0.5f) * 0.4f, oz = (hz - std::floor(hz) - 0.5f) * 0.3f;
                        const Vec3 from = print + right * ox + into * oz;
                        const float e = 1.0f - (1.0f - e0) * (1.0f - e0) * (1.0f - e0);   // (ease out)
                        const Vec3 at = from * (1.0f - e) + home * e + up * (0.12f * std::sin(3.1415927f * e));
                        world_.publishProp(kEditSlot0 + kEditSlots - 1 - 3 * kBenchMax - n, true, v.model, 1, 1, 1, at, r, up, in, false);
                        ++n;
                    }
                }
                for (int j = n; j < gPickVoxShown; ++j)
                    world_.publishProp(kEditSlot0 + kEditSlots - 1 - 3 * kBenchMax - j, false, gPickModel, 1, 1, 1, pos_, Vec3(1, 0, 0), up,
                                       Vec3(0, 0, 1), false);
                gPickVoxShown = n;
                world_.flushFlyerInstances();
            }
        }
        // THE TOOL'S PRICE (see ReqLabel): its voxels and bits on the left of each bench's tool, every frame while one is up
        gReqLabels.clear();
        gReqAlpha.clear();
        gReqChars.clear();
        gReqPr.clear();
        if (gBenchModel >= 0 && gKindCubeM[0] >= 0 && gPrintAt[2] >= 0.0f) {
            const Vec3 up(0.0f, 1.0f, 0.0f);
            // (THE PRICE FIXED IN SPACE -- user 2026-11-29: "when I move this text adjusts to my screen... keep it fixed in
            //  space": its voxels and words ran along the CAMERA's right (cross(forward, up)), so they swung round the tool as
            //  you walked; now along each bench's own right as seen from its front -- see pr below)
            const int base = kEditSlot0 + kEditSlots - 1 - 3 * kBenchMax - kPickVoxSlots - 1 - kKindN;   // (under the kinds' column)
            int nCube = 0;
            for (int i = 0; i < kBenchMax; ++i) {
                const BenchSpot &b = gBenchSpots[i];
                const int it = gPickItem[i];
                const int toolSlot = kEditSlot0 + kEditSlots - 1 - 2 * kBenchMax - i;
                int kind[3] = {-1, -1, -1};
                uint64_t bits[3] = {0u, 0u, 0u};
                const bool show = b.on && gPickTau[i] > 0.0f && gToolModelX[it] >= 0 && benchCost(kBenchToolHeldX[it], kind, bits);
                bool afford = true;
                if (show) {
                    const Vec3 into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
                    Vec3 pr = cross(into, up);   // (the page's right for one at the bench's front...)
                    {
                        const float d = dot(pr, cross(forward(), up));
                        if (d < -0.25f) gReqSideM[i] = -1.0f;
                        else if (d > 0.25f) gReqSideM[i] = 1.0f;
                    }
                    pr = pr * gReqSideM[i];   // (...or its back's -- gReqSideM)
                    const Vec3 pin = cross(pr, up);
                    const Vec3 corner = benchLocal(b) - right * (0.5f * float(gBenchSx) * VOXEL_M) - into * (0.5f * float(gBenchSz) * VOXEL_M);
                    const Vec3 mid = corner + right * (gPrintAt[0] * VOXEL_M) + into * (gPrintAt[1] * VOXEL_M) +
                                     up * (float(gPrintAt[2]) * VOXEL_M + 0.35f + 0.5f * float(gToolSyX[it]) * VOXEL_M);
                    const float halfW = 0.5f * float(std::max(gToolSxX[it], gToolSzX[it])) * VOXEL_M;   // (it turns: its widest)
                    int row = 0;
                    for (int j = 0; j < 3; ++j) {
                        if (kind[j] < 0) continue;
                        const bool enough = world_.voxMem(kind[j]) >= bits[j];
                        afford = afford && enough;
                        int ci = -1;
                        for (int q = 0; q < kKindN; ++q)
                            if (kKindShowM[q] == kind[j]) ci = q;
                        // (a voxel further out -- 0.55 -> 0.65 m, user 2026-11-29: "move the voxels on the left over one voxel")
                        // (ON THE TOOL'S RIGHT now -- user 2026-11-29: "actually list the bits on the right of the tool (the bits that come with the
                        //  tool, not the hammer bits)": the same block, mirrored to the far side)
                        // (...ONE VOXEL FURTHER RIGHT -- user 2026-11-29: "bring the voxels ... over one voxel to the right" -- "the other one")
                        // (...and back one to the left -- user 2026-11-29: "now move the right column over to the left one voxel")
                        const Vec3 home = mid + pr * (halfW + 0.65f) + up * (0.08f - 0.16f * float(row));
                        // BUILT, NOT POPPED IN (user 2026-11-29: "have the voxels have a build animation instead of instantly
                        // appearing on the left side"): on the tool's own clock (gPickTau) each flies up off the print to its
                        // place as the tool's voxels do -- the first at once, the next a little after -- eased, on an arc;
                        // taken apart, back down into it. Its bits show once it is home
                        const float e0 = std::clamp((gPickTau[i] - 0.15f * float(row)) / kPickFly, 0.0f, 1.0f);
                        const Vec3 print = corner + right * (gPrintAt[0] * VOXEL_M) + into * (gPrintAt[1] * VOXEL_M) +
                                           up * (float(gPrintAt[2]) * VOXEL_M + 0.5f * VOXEL_M) + pr * (0.12f + 0.1f * float(row));
                        const float e = 1.0f - (1.0f - e0) * (1.0f - e0) * (1.0f - e0);
                        const Vec3 at = print * (1.0f - e) + home * e + up * (0.15f * std::sin(3.1415927f * e));
                        if (e0 > 0.0f && ci >= 0 && gKindCubeM[ci] >= 0 && nCube < 2 * kBenchMax)
                            world_.publishProp(base - nCube, true, gKindCubeM[ci], 1, 1, 1, at, pr, up, pin, false), ++nCube;
                        // ...ITS WORDS TYPED IN, NOT POPPED (user 2026-11-29: "now make the text have an animation too instead
                        // of instantly appearing"): from the moment it lands, a letter every 35 ms, fading up over the first
                        // quarter second -- on the same clock, so taking the tool apart rubs them out backwards
                        const float since = gPickTau[i] - (0.15f * float(row) + kPickFly);
                        if (since > 0.0f) {
                            ReqLabel lb;
                            // (its NAME too -- user 2026-11-29: "have the voxels names next to the voxel": "stone 250b")
                            const std::string full = std::string(voxKindName(kind[j])) + " " + benchBits(bits[j]);
                            const size_t n = std::min(full.size(), size_t(since / 0.035f) + 1);
                            // (ON THE VOXEL'S LEFT -- user 2026-11-29: "put the words on the left side of voxel": `left` is
                            //  where the line ENDS, by the voxel; the whole line is kept and the typed part drawn in place)
                            lb.text = full;
                            gReqChars.push_back(n);
                            lb.left = home - pr * 0.09f;
                            lb.red = !enough;
                            gReqLabels.push_back(lb);
                            gReqPr.push_back(pr);
                            gReqAlpha.push_back(std::clamp(since / 0.25f, 0.0f, 1.0f));
                        }
                        ++row;
                    }
                }
                // (RED, AND IT STAYS RED -- user 2026-11-29: "dont have it blink red. have it stay red": the struck red, the
                //  crafting menu's own 0.02, held for as long as you are short)
                const bool on = show && !afford;
                world_.setFlyerHurt(toolSlot, on ? 0.02f : 0.0f);
            }
            for (int j = nCube; j < gReqCubesShown; ++j)
                world_.publishProp(base - j, false, gKindCubeM[0], 1, 1, 1, pos_, Vec3(1, 0, 0), up, Vec3(0, 0, 1), false);
            if (nCube > 0 || gReqCubesShown > 0) world_.flushFlyerInstances();
            gReqCubesShown = nCube;
        }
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
// THE HAND IN FRONT OF THE WORDS (user 2026-12-02, a picture of the price column's "WOOD 25KB / STRING 250B / STONE 250B"
// drawn over the stone axe in the hand: "the text is clipping through the axe. fix this"): the bench's words and wire are
// drawn flat over the frame (ImGui), so nothing in the world hides them -- not even the tool held up close. Each frame the
// tool in the hand (its voxels, where lastHeld_ put them) is laid on the screen as a coarse mask, and a letter or a wire
// edge on it is not drawn: the hand reads as in front of them, as it is
namespace {
struct HandMaskM {
    std::vector<uint8_t> c;
    int w = 0, h = 0;
    float cell = 3.0f;   // (6 -> 3 px 12-03: the hand's edge close to its true outline, the words cut only there)
    bool on = false;
};
HandMaskM gHandMaskM;
bool handMaskHits(float x0, float y0, float x1, float y1) {
    const HandMaskM &m = gHandMaskM;
    if (!m.on) return false;
    const int i0 = std::max(0, int(std::floor(x0 / m.cell))), i1 = std::min(m.w - 1, int(std::floor(x1 / m.cell)));
    const int j0 = std::max(0, int(std::floor(y0 / m.cell))), j1 = std::min(m.h - 1, int(std::floor(y1 / m.cell)));
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i)
            if (m.c[size_t(i) + size_t(j) * size_t(m.w)]) return true;
    return false;
}
// a line of text, CUT ONLY WHERE THE HAND COVERS IT (user 2026-12-03: "I think the words are dissapearing because of the
// hand held items. dont have the words dissapear, but let the hand held item get in front of it"): no letter is dropped
// whole any more -- the line is drawn in strips, one per mask row it crosses, each strip clipped to the runs of that row
// the hand leaves open (ImGui's per-glyph fine clip), so a letter half behind the axe shows its other half
void handMaskText(ImDrawList *dl, ImFont *font, float px, ImVec2 at, ImU32 col, const std::string &s) {
    if (s.empty()) return;
    const ImVec2 sz = font->CalcTextSizeA(px, 1e9f, 0.0f, s.c_str());
    const float x0 = at.x, x1 = at.x + sz.x, y0 = at.y, y1 = at.y + sz.y;
    if (!handMaskHits(x0, y0, x1, y1)) {
        dl->AddText(font, px, at, col, s.c_str());
        return;
    }
    const HandMaskM &m = gHandMaskM;
    const int j0 = int(std::floor(y0 / m.cell)), j1 = int(std::floor(y1 / m.cell));
    const int i0 = int(std::floor(x0 / m.cell)), i1 = int(std::floor(x1 / m.cell));
    auto covered = [&](int i, int j) {
        return i >= 0 && j >= 0 && i < m.w && j < m.h && m.c[size_t(i) + size_t(j) * size_t(m.w)] != 0;
    };
    for (int j = j0; j <= j1; ++j) {
        const float ry0 = std::max(y0, float(j) * m.cell), ry1 = std::min(y1, float(j + 1) * m.cell);
        if (ry1 <= ry0) continue;
        for (int i = i0; i <= i1;) {
            if (covered(i, j)) { ++i; continue; }
            int k = i;
            while (k + 1 <= i1 && !covered(k + 1, j)) ++k;
            // (a run reaching the line's ends keeps the glyphs' overhang past them)
            const ImVec4 clip(i == i0 ? x0 - 4.0f : float(i) * m.cell, ry0, k == i1 ? x1 + 4.0f : float(k + 1) * m.cell, ry1);
            dl->AddText(font, px, at, col, s.c_str(), nullptr, 0.0f, &clip);
            i = k + 1;
        }
    }
}
bool handMaskLine(const ImVec2 &a, const ImVec2 &b) {
    if (!gHandMaskM.on) return false;
    for (int k = 0; k <= 4; ++k) {
        const float t = float(k) * 0.25f, x = a.x + (b.x - a.x) * t, y = a.y + (b.y - a.y) * t;
        if (handMaskHits(x, y, x, y)) return true;
    }
    return false;
}
}   // namespace

// THE BENCH'S WORDS NOT TORN BY FRAME GENERATION (user 2026-12-07, v2_edit_026: "the text above the crafting bench are
// glitching out"): the words are drawn over the frame (ImGui), and DLSS-G -- given no UI layer (render/streamline.h) --
// interpolates them with the scene, by the motion of whatever is BEHIND them: the far trees, not the bench they hang by.
// So at x6 they doubled and smeared as the view turned. Here, before the frame is tagged, the motion vectors (and depth)
// under each word are set to its anchor's own -- where that point was last rendered frame, as the trace writes them
// (render pixels, this frame -> last) -- so the generated frames carry the words with the bench. `cam` this frame's
// camera (the traced subrect's, aw x ah); the last one kept here
static float benchHalfF(float f) {   // (float -> IEEE half bits, for the RG16F motion)
    uint32_t x;
    std::memcpy(&x, &f, 4);
    const uint32_t sign = (x >> 16) & 0x8000u;
    int e = int((x >> 23) & 0xFFu) - 127 + 15;
    uint32_t m = x & 0x7FFFFFu;
    uint16_t h;
    if (e <= 0) h = uint16_t(sign);
    else if (e >= 31) h = uint16_t(sign | 0x7C00u);
    else h = uint16_t(sign | (uint32_t(e) << 10) | (m >> 13));
    float out;
    std::memcpy(&out, &h, 2);   // (two bytes of the float hold the half -- see the caller's packing)
    return out;
}
void benchLabelMotionPatch(Falcor::RenderContext *ctx, Falcor::Texture *motion, Falcor::Texture *depth, const V6Camera &cam,
                           uint32_t aw, uint32_t ah, float cw, float ch, ImFont *font, bool hidden) {
    static V6Camera prev{};
    static bool prevOk = false;
    const V6Camera was = prev;
    const bool had = prevOk;
    prev = cam, prevOk = true;
    if (!ctx || !motion || !depth || !font || hidden || gBenchLabels.empty() || !had || aw < 8 || ah < 8 || cw < 8.0f || ch < 8.0f) return;
    if (motion->getWidth() < aw || motion->getHeight() < ah || depth->getWidth() < aw || depth->getHeight() < ah) return;
    const auto proj = [&](const V6Camera &c, const Vec3 &p, float *px, float *py, float *zc) {
        const float dx = p.x - c.pos.x, dy = p.y - c.pos.y, dz = p.z - c.pos.z;
        const float z = dx * c.w.x + dy * c.w.y + dz * c.w.z;
        if (z <= 0.05f) return false;
        const float sx = (dx * c.u.x + dy * c.u.y + dz * c.u.z) / (z * c.halfW), sy = (dx * c.v.x + dy * c.v.y + dz * c.v.z) / (z * c.halfH);
        *px = (sx + 1.0f) * 0.5f * float(aw), *py = (1.0f - sy) * 0.5f * float(ah), *zc = z;
        return true;
    };
    const float toR = float(aw) / cw;   // (the screen's pixels to the render's)
    for (const BenchLabel &lb : gBenchLabels) {
        const size_t sp = lb.text.rfind(' ');
        const std::string name = lb.text.substr(0, sp), bits = sp == std::string::npos ? std::string() : lb.text.substr(sp + 1);
        for (int part = 0; part < 2; ++part) {
            const std::string &s = part == 0 ? name : bits;
            if (s.empty()) continue;
            const Vec3 at = part == 0 ? lb.left : lb.left + lb.right * 0.2f;
            float x = 0.0f, y = 0.0f, z = 0.0f, xp = 0.0f, yp = 0.0f, zp = 0.0f;
            if (!proj(cam, at, &x, &y, &z) || !proj(was, at, &xp, &yp, &zp)) continue;
            // (its size as drawEditorHud draws it: a letter ~6.9 cm, 14..70 screen pixels)
            const float pxS = std::clamp(0.06875f / (z * cam.halfH) * 0.5f * ch, 14.0f, 70.0f);
            const float wS = font->CalcTextSizeA(pxS, 1e9f, 0.0f, s.c_str()).x + 6.0f;
            const float x0 = part == 0 ? x - wS * toR : x - 3.0f * toR, x1 = part == 0 ? x + 3.0f * toR : x + wS * toR;
            const float y0 = y - 0.75f * pxS * toR, y1 = y + 0.75f * pxS * toR;
            const int i0 = std::max(0, int(std::floor(x0))), i1 = std::min(int(aw) - 1, int(std::ceil(x1)));
            const int j0 = std::max(0, int(std::floor(y0))), j1 = std::min(int(ah) - 1, int(std::ceil(y1)));
            if (i1 < i0 || j1 < j0 || (i1 - i0 + 1) * (j1 - j0 + 1) > 200000) continue;
            const int w = i1 - i0 + 1, h = j1 - j0 + 1;
            // motion: two halves a pixel (RG16F) -- packed as uint16 pairs
            std::vector<uint16_t> mv(size_t(w) * size_t(h) * 2u);
            float hx = benchHalfF(xp - x), hy = benchHalfF(yp - y);
            uint16_t ux, uy;
            std::memcpy(&ux, &hx, 2), std::memcpy(&uy, &hy, 2);
            for (size_t q = 0; q < size_t(w) * size_t(h); ++q) mv[2 * q] = ux, mv[2 * q + 1] = uy;
            const float n = 0.05f, f = 8000.0f;   // (Tracer::kDepthNear / kDepthFar -- the trace's ndcDepth)
            const float d = z <= n ? 0.0f : std::clamp((f / (f - n)) * (1.0f - n / z), 0.0f, 1.0f);
            std::vector<float> dp(size_t(w) * size_t(h), d);
            ctx->updateSubresourceData(motion, 0, mv.data(), Falcor::uint3(uint32_t(i0), uint32_t(j0), 0), Falcor::uint3(uint32_t(w), uint32_t(h), 1));
            ctx->updateSubresourceData(depth, 0, dp.data(), Falcor::uint3(uint32_t(i0), uint32_t(j0), 0), Falcor::uint3(uint32_t(w), uint32_t(h), 1));
        }
    }
}

void ForestApp::drawEditorHud(Gui *pGui, float cw, float ch) {
    // (THE HAND'S MASK, this frame -- see HandMaskM)
    gHandMaskM.on = false;
    if (pGui && lastHeld_.show && held_.ready() && cw > 1.0f && ch > 1.0f &&
        (!gBenchLabels.empty() || !gReqLabels.empty() || gBenchModel >= 0)) {
        const Tool &t = held_.tool(held_.drawnTool());
        // (THE MODEL THE HAND DRAWS -- heldDrawModel: the flint's frame, the rod's pole, the compass's needle -- its voxels
        //  as World meshed them, in its own box from the same corner; else the tool's box and its file, below)
        int sx = t.sx, sy = t.sy, sz = t.sz;
        const std::vector<uint8_t> *drawnVox = nullptr;
        {
            int dx = 0, dy = 0, dz = 0;
            const int dm = heldDrawModel(lastHeld_.m);
            if (const std::vector<uint8_t> *dv = heldModelVoxels(dm, &dx, &dy, &dz); dv && dv->size() == size_t(dx) * size_t(dy) * size_t(dz))
                drawnVox = dv, sx = dx, sy = dy, sz = dz;
        }
        if (sx > 0 && sy > 0 && sz > 0 && size_t(sx) * size_t(sy) * size_t(sz) <= 200000u) {
            const Vec3 colX(lastHeld_.m[0], lastHeld_.m[3], lastHeld_.m[6]), colY(lastHeld_.m[1], lastHeld_.m[4], lastHeld_.m[7]),
                colZ(lastHeld_.m[2], lastHeld_.m[5], lastHeld_.m[8]);
            const Vec3 base(lastHeld_.tx, lastHeld_.ty, lastHeld_.tz);
            // (ITS VOXELS, read from its file -- user 2026-12-03, "the text is still dissapering": a held model keeps
            //  none, and this asked the FLYERS' table with a held model's index, so it always fell back to the whole box,
            //  padded, half a screen of mask round the flint and steel. Tool::path is the file, or "label (dir/x.vox)":
            //  read once a tool, kept only when its box is the model's)
            const std::vector<uint8_t> *vox = drawnVox;
            if (!vox) {
                static std::unordered_map<std::string, std::vector<uint8_t>> *cache = new std::unordered_map<std::string, std::vector<uint8_t>>();
                const bool bare = t.models.empty();   // (the empty hand: the body's arm -- bareArmVox, as app_load builds it)
                const std::string key = (bare ? std::string("<bare arm>") : t.path) + "|" + std::to_string(sx) + "x" + std::to_string(sy) + "x" + std::to_string(sz);
                auto itc = cache->find(key);
                if (itc == cache->end()) {
                    std::vector<uint8_t> occ;
                    if (bare) {
                        VoxModel arm;
                        if (bareArmVox(asset("game/assets/player"), &arm)) {
                            const VoxAsset A = toWorldWhole(arm);
                            if (A.sx == sx && A.sy == sy && A.sz == sz) {
                                occ.resize(A.a.size());
                                for (size_t q = 0; q < A.a.size(); ++q) occ[q] = A.a[q] ? 1 : 0;
                            }
                        }
                    }
                    std::string ref = bare ? std::string() : t.path;
                    const size_t lp = ref.rfind('('), rp = ref.rfind(')');
                    if (lp != std::string::npos && rp != std::string::npos && rp > lp) ref = ref.substr(lp + 1, rp - lp - 1);
                    std::vector<std::string> tries{ref};
                    if (ref.find(".vox") != std::string::npos) {
                        const size_t hash = ref.find('#');
                        const std::string file = hash == std::string::npos ? ref : ref.substr(0, hash), tail = hash == std::string::npos ? "" : ref.substr(hash);
                        tries.push_back(asset(file) + tail), tries.push_back(asset("game/assets/" + file) + tail);
                    }
                    for (const std::string &tr : tries) {
                        if (!occ.empty()) break;
                        VoxModel vm;
                        std::string err;
                        if (tr.find(".vox") == std::string::npos || !voxLoadRef(tr, &vm, &err)) continue;
                        const VoxAsset A = toWorldWhole(vm);
                        if (A.sx == sx && A.sy == sy && A.sz == sz) {
                            occ.resize(A.a.size());
                            for (size_t q = 0; q < A.a.size(); ++q) occ[q] = A.a[q] ? 1 : 0;
                            break;
                        }
                    }
                    itc = cache->emplace(key, std::move(occ)).first;
                }
                if (itc->second.size() == size_t(sx) * size_t(sy) * size_t(sz)) vox = &itc->second;
            }
            HandMaskM &m = gHandMaskM;
            m.cell = 3.0f;   // (set here: a reload keeps the old value a global started with)
            m.w = int(cw / m.cell) + 1, m.h = int(ch / m.cell) + 1;
            m.c.assign(size_t(m.w) * size_t(m.h), 0);
            // (FROM THE CAMERA AS DRAWN -- gViewPos, its bob and eye height in it -- not pos_: the tool is half a metre off,
            //  so a few cm of eye put the mask a voxel off the tool, over the column's cubes and words; 12-03)
            const Vec3 f = gViewDir;
            Vec3 r = cross(f, Vec3(0.0f, 1.0f, 0.0f));
            r = r * (1.0f / std::max(1e-4f, std::sqrt(dot(r, r))));
            const Vec3 u = cross(r, f);
            const Vec3 eyeAt = gViewPos;
            const float halfH = std::tan(0.5f * viewFov() * 3.14159265f / 180.0f), halfW = halfH * cw / std::max(1.0f, ch);
            for (int y = 0; y < sy; ++y)
                for (int z = 0; z < sz; ++z)
                    for (int x = 0; x < sx; ++x) {
                        if (vox && !(*vox)[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)]) continue;
                        // THE CUBE'S OWN OUTLINE (user 2026-12-03, "the text is still clipping through the items": a round blob
                        // a voxel left its corners bare, and the words showed on them): its 8 corners carried onto the screen,
                        // their hull, and every cell whose middle is inside it
                        float px8[8], py8[8];
                        bool behind = false;
                        for (int c = 0; c < 8; ++c) {
                            const Vec3 v = base + colX * float(x + (c & 1)) + colY * float(y + ((c >> 1) & 1)) + colZ * float(z + ((c >> 2) & 1)) - eyeAt;
                            const float d = dot(v, f);
                            if (d < 0.02f) { behind = true; break; }
                            px8[c] = 0.5f * cw * (1.0f + dot(v, r) / (d * halfW)), py8[c] = 0.5f * ch * (1.0f - dot(v, u) / (d * halfH));
                        }
                        if (behind) continue;
                        int ord[8] = {0, 1, 2, 3, 4, 5, 6, 7};   // (the hull: Andrew's monotone chain, 8 points)
                        std::sort(ord, ord + 8, [&](int a, int b) { return px8[a] < px8[b] || (px8[a] == px8[b] && py8[a] < py8[b]); });
                        int hull[16], hn = 0;
                        const auto turn = [&](int o, int a, int b) {
                            return (px8[a] - px8[o]) * (py8[b] - py8[o]) - (py8[a] - py8[o]) * (px8[b] - px8[o]);
                        };
                        for (int k = 0; k < 8; ++k) {
                            while (hn >= 2 && turn(hull[hn - 2], hull[hn - 1], ord[k]) <= 0.0f) --hn;
                            hull[hn++] = ord[k];
                        }
                        for (int k = 6, lo = hn + 1; k >= 0; --k) {
                            while (hn >= lo && turn(hull[hn - 2], hull[hn - 1], ord[k]) <= 0.0f) --hn;
                            hull[hn++] = ord[k];
                        }
                        --hn;   // (the first point again at the end)
                        if (hn < 3) continue;
                        float bx0 = 1e9f, bx1 = -1e9f, by0 = 1e9f, by1 = -1e9f;
                        for (int k = 0; k < hn; ++k)
                            bx0 = std::min(bx0, px8[hull[k]]), bx1 = std::max(bx1, px8[hull[k]]), by0 = std::min(by0, py8[hull[k]]), by1 = std::max(by1, py8[hull[k]]);
                        const int i0 = std::max(0, int(bx0 / m.cell)), i1 = std::min(m.w - 1, int(bx1 / m.cell));
                        const int j0 = std::max(0, int(by0 / m.cell)), j1 = std::min(m.h - 1, int(by1 / m.cell));
                        for (int j = j0; j <= j1; ++j)
                            for (int i = i0; i <= i1; ++i) {
                                const float cx = (float(i) + 0.5f) * m.cell, cy = (float(j) + 0.5f) * m.cell;
                                bool in = true;   // (counter-clockwise in x right, y down: every edge's turn >= 0)
                                for (int k = 0; k < hn && in; ++k) {
                                    const int a = hull[k], b = hull[(k + 1) % hn];
                                    in = (px8[b] - px8[a]) * (cy - py8[a]) - (py8[b] - py8[a]) * (cx - px8[a]) >= 0.0f;
                                }
                                if (in) m.c[size_t(i) + size_t(j) * size_t(m.w)] = 1;
                            }
                    }
            m.on = true;
        }
    }
    // /BENCH'S VOXEL COLUMN, ITS WORDS IN THE MODERN FACE (user 2026-11-29: "make sure that the text is using the modern
    // text"): each "<name> <bits>" in Jost (yFont_, the settings panel's and the T box's), white with a soft shadow,
    // its left end on the point beside its voxel carried onto the screen (the camera's own basis and fov), its size the
    // world height it stands for -- a letter ~4.5 cm -- so it shrinks as you step back
    if (pGui && yFont_ && !gBenchLabels.empty() && !menuOpen_ && !craftOpen_) {
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        const Vec3 f = forward(), r = camRight(), u = camUp();
        const float halfH = std::tan(0.5f * viewFov() * 3.14159265f / 180.0f), halfW = halfH * cw / std::max(1.0f, ch);
        for (size_t bi = 0; bi < gBenchLabels.size(); ++bi) {
            const BenchLabel &lb = gBenchLabels[bi];
            const bool picked = bi < gBenchLabelSel.size() && gBenchLabelSel[bi];
            const Vec3 v = lb.left - pos_;
            const float depth = dot(v, f);
            if (depth < 0.2f) continue;
            const float sx = 0.5f * cw * (1.0f + dot(v, r) / (depth * halfW));
            const float sy = 0.5f * ch * (1.0f - dot(v, u) / (depth * halfH));
            // (25% BIGGER -- user 2026-11-29: "make the text 25% bigger": 0.055 -> 0.069, its ceiling 56 -> 70 px)
            const float px = clampf(0.06875f / (depth * halfH) * 0.5f * ch, 14.0f, 70.0f);
            // THE NAME ON THE VOXEL'S LEFT, THE NUMBER ON ITS RIGHT (user 2026-11-29: "the left column, put the words on the left
            // side" -- "but put the numbers on the right side of the voxel"): the name right-aligned to end at `left`, the bits
            // from as far past the voxel on its other side (left + the page's right x 0.2)
            const size_t sp = lb.text.rfind(' ');
            const std::string name = lb.text.substr(0, sp), bits = sp == std::string::npos ? std::string() : lb.text.substr(sp + 1);
            const ImVec2 at(sx - yFont_->CalcTextSizeA(px, 1e9f, 0.0f, name.c_str()).x, sy - 0.5f * px);
            const ImU32 ink = picked ? IM_COL32(255, 206, 84, 250) : IM_COL32(255, 255, 255, 150);   // (PICKED GOLD -- gKindSelM)
            handMaskText(dl, yFont_, px, ImVec2(at.x + 1.5f, at.y + 1.5f), IM_COL32(0, 0, 0, 150), name);
            handMaskText(dl, yFont_, px, at, ink, name);
            if (!bits.empty()) {
                const Vec3 vb = lb.left + lb.right * 0.2f - pos_;
                const float db = std::max(0.2f, dot(vb, f));
                const ImVec2 ab(0.5f * cw * (1.0f + dot(vb, r) / (db * halfW)), 0.5f * ch * (1.0f - dot(vb, u) / (db * halfH)) - 0.5f * px);
                handMaskText(dl, yFont_, px, ImVec2(ab.x + 1.5f, ab.y + 1.5f), IM_COL32(0, 0, 0, 150), bits);
                handMaskText(dl, yFont_, px, ab, ink, bits);
            }
        }
    }
    // THE WHITE WIRE, SHARP (user 2026-11-29: "can you refine the wire outlines further... its a little blurry" + "give the
    // voxels also a white wire outlines that are selected"): drawn here, at the screen's own size and antialiased, not
    // traced at the render's and upscaled. A voxel shape's OUTER edges -- an edge with one or three of the four cells round
    // it filled, or two across a diagonal -- each only if a face it bounds is open and turned to you (so the far side's
    // edges are not drawn through it). The hovered hammer or blueprint, and every voxel picked on the hammer's column
    // (...NOT WHILE A BENCH IS CARRIED -- user 2026-12-01: "when moving the crafting bench, turn off the wire frames": E's bench in
    //  hand or one taken up with Shift, gBenchGrab, draws no outline till it is set down)
    // (...AND A PLACED BARREL'S since -- see below: drawn with no bench loaded too)
    if (pGui && !menuOpen_ && !craftOpen_ && (gBenchModel >= 0 || !barrels_.empty()) && gBenchGrab < 0) {
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        const Vec3 f = forward(), r = camRight(), u = camUp();
        const float halfH = std::tan(0.5f * viewFov() * 3.14159265f / 180.0f), halfW = halfH * cw / std::max(1.0f, ch);
        const auto proj = [&](const Vec3 &p, ImVec2 *o) {
            const Vec3 v = p - pos_;
            const float d = dot(v, f);
            if (d < 0.05f) return false;
            *o = ImVec2(0.5f * cw * (1.0f + dot(v, r) / (d * halfW)), 0.5f * ch * (1.0f - dot(v, u) / (d * halfH)));
            return true;
        };
        const ImU32 wire = IM_COL32(255, 255, 255, 235);
        const float thick = 1.6f;
        // (cells: integer voxel coords on three axes; `org` the world corner of cell (0,0,0), `ax` its three unit axes)
        const auto drawWire = [&](const std::vector<std::array<int, 3>> &cells, const Vec3 &org, const Vec3 ax[3], float vs) {
            if (cells.empty()) return;
            std::unordered_map<long long, bool> done;
            const auto key = [](int x, int y, int z) { return (long long)(x + 512) | ((long long)(y + 512) << 20) | ((long long)(z + 512) << 40); };
            // (the shape on a dense grid over its bounds -- has() and the sight test below, every frame)
            int lo[3] = {cells[0][0], cells[0][1], cells[0][2]}, hi[3] = {lo[0], lo[1], lo[2]};
            for (const auto &c : cells)
                for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], c[k]), hi[k] = std::max(hi[k], c[k]);
            const int dim[3] = {hi[0] - lo[0] + 1, hi[1] - lo[1] + 1, hi[2] - lo[2] + 1};
            std::vector<uint8_t> grid(size_t(dim[0]) * size_t(dim[1]) * size_t(dim[2]), 0);
            for (const auto &c : cells)
                grid[size_t(c[0] - lo[0]) + size_t(dim[0]) * (size_t(c[1] - lo[1]) + size_t(dim[1]) * size_t(c[2] - lo[2]))] = 1;
            const auto has = [&](int x, int y, int z) {
                x -= lo[0], y -= lo[1], z -= lo[2];
                return x >= 0 && y >= 0 && z >= 0 && x < dim[0] && y < dim[1] && z < dim[2] &&
                       grid[size_t(x) + size_t(dim[0]) * (size_t(y) + size_t(dim[1]) * size_t(z))] != 0;
            };
            // NOT THROUGH ITSELF (user 2026-12-02: "on the wireframes, dont show the wireframe through the item"): an edge on
            // a face turned to you can still be behind another part of the same shape (a stepped side's far corners, a
            // tool's head over its handle) -- from the edge's middle toward the eye, in the shape's own cells, a filled
            // one met on the way hides it
            Vec3 eyeG;   // (the eye in grid cells -- the axes are unit and square)
            {
                const Vec3 v = pos_ - org;
                eyeG = Vec3(dot(v, ax[0]) / vs, dot(v, ax[1]) / vs, dot(v, ax[2]) / vs);
            }
            const auto hidden = [&](const float m[3]) {
                const float d[3] = {eyeG.x - m[0], eyeG.y - m[1], eyeG.z - m[2]};
                const float L = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (L < 1e-4f) return false;
                for (float t = 0.03f; t < L; t += 0.2f) {
                    int q[3];
                    bool inside = true;
                    for (int k = 0; k < 3; ++k) {
                        q[k] = int(std::floor(m[k] + d[k] / L * t));
                        if (q[k] < lo[k] - 1 || q[k] > hi[k] + 1) inside = false;
                    }
                    if (!inside) return false;   // (out of its bounds: nothing more of it to pass)
                    if (has(q[0], q[1], q[2])) return true;
                }
                return false;
            };
            for (const auto &c : cells)
                for (int a = 0; a < 3; ++a) {
                    const int b = (a + 1) % 3, cc = (a + 2) % 3;
                    for (int db = 0; db <= 1; ++db)
                        for (int dc = 0; dc <= 1; ++dc) {
                            int line[3] = {c[0], c[1], c[2]};
                            line[b] += db, line[cc] += dc;   // (the edge: along a, from line to line + 1 on a)
                            const long long ek = key(line[0], line[1], line[2]) * 3 + a;
                            if (done.count(ek)) continue;
                            done[ek] = true;
                            // the four cells round it
                            bool in[2][2];
                            int n = 0;
                            for (int ib = 0; ib < 2; ++ib)
                                for (int ic = 0; ic < 2; ++ic) {
                                    int q[3] = {line[0], line[1], line[2]};
                                    q[b] += ib - 1, q[cc] += ic - 1;
                                    in[ib][ic] = has(q[0], q[1], q[2]);
                                    n += in[ib][ic] ? 1 : 0;
                                }
                            const bool diag = n == 2 && in[0][0] == in[1][1];
                            if (!(n == 1 || n == 3 || diag)) continue;
                            // its ends in the world, and is a face it bounds open and turned to you?
                            Vec3 p0 = org, p1;
                            for (int k = 0; k < 3; ++k) p0 = p0 + ax[k] * (float(line[k]) * vs);
                            p1 = p0 + ax[a] * vs;
                            const Vec3 mid = (p0 + p1) * 0.5f, toEye = pos_ - mid;
                            bool seen = false;
                            for (int ib = 0; ib < 2 && !seen; ++ib)
                                for (int ic = 0; ic < 2 && !seen; ++ic) {
                                    if (!in[ib][ic]) continue;
                                    // (this cell's faces on the edge: toward the line along b, and along c -- open if the
                                    //  cell across is empty)
                                    const float sb = ib == 0 ? 1.0f : -1.0f, sc = ic == 0 ? 1.0f : -1.0f;
                                    if (!in[1 - ib][ic] && dot(ax[b] * sb, toEye) > 0.0f) seen = true;
                                    if (!in[ib][1 - ic] && dot(ax[cc] * sc, toEye) > 0.0f) seen = true;
                                }
                            if (!seen) continue;
                            {
                                float m[3] = {float(line[0]), float(line[1]), float(line[2])};
                                m[a] += 0.5f;
                                if (hidden(m)) continue;
                            }
                            ImVec2 s0, s1;
                            if (proj(p0, &s0) && proj(p1, &s1) && !handMaskLine(s0, s1)) dl->AddLine(s0, s1, wire, thick);
                        }
                }
        };
        // the hovered hammer or blueprint
        // (...OFF -- user 2026-12-02: "do the same bounce animation for the hammer and blue print" -- as the barrel's: they hop
        //  instead, gPartHop; kPartWire brings the outline back)
        constexpr bool kPartWire = false;
        if (kPartWire && gHoverPart >= 0 && gHoverBench >= 0 && gBenchSpots[gHoverBench].on) {
            const BenchSpot &b = gBenchSpots[gHoverBench];
            const Vec3 up(0.0f, 1.0f, 0.0f), into = editFwd(b.yaw) * -1.0f, right = cross(up, into);
            const Vec3 local(float(b.wx - gBenchOx), b.y, float(b.wz - gBenchOz));
            const Vec3 corner = local - right * (0.5f * float(gBenchSx) * VOXEL_M) - into * (0.5f * float(gBenchSz) * VOXEL_M);
            const BenchPart &bp = gHoverPart == 0 ? gHammerPart : gPrintPart;
            std::vector<std::array<int, 3>> cells;
            for (int k : bp.vox) cells.push_back({k & 255, (k >> 8) & 255, k >> 16});
            const Vec3 ax[3] = {right, into, up};   // (the file's x across, y along, z up)
            drawWire(cells, corner, ax, VOXEL_M);
        }
        // THE BARREL THE CROSSHAIR IS ON (user 2026-12-02: "put the wire outline over the barrel, when the cursor is hovering
        // over it like the hammer and blue print"): within the right click's reach (openBarrel's 8 m), on its own voxels in
        // the frame tickBarrels draws it in -- its OUTSIDE: each column filled from its lowest voxel to its highest, so the
        // hollow's inner walls (barrel_1.vox is hollow since the same day) are not wired through it
        // (...OFF -- user 2026-12-02: "instead of the wire outline, have the object "bounce" in place": the barrel hops when
        //  the crosshair comes onto it -- tickBarrels, gBarrelHop; kBarrelWire brings the outline back)
        constexpr bool kBarrelWire = false;
        if (const int bi = consoleOpen_ || !kBarrelWire ? -1 : barrelUnderCrosshair(8.0f); bi >= 0) {
            const PlacedBarrel &b = barrels_[size_t(bi)];
            const int k = b.kind, sx = barrelSx_[k], sy = barrelSy_[k], sz = barrelSz_[k];
            const std::vector<uint8_t> &vol = world_.flyerVoxels(barrelModel_[k]);   // (empty for -1)
            if (sx > 0 && sy > 0 && sz > 0 && vol.size() == size_t(sx) * size_t(sy) * size_t(sz)) {
                std::vector<std::array<int, 3>> cells;
                for (int z = 0; z < sz; ++z)
                    for (int x = 0; x < sx; ++x) {
                        int lo = -1, hi = -1;
                        for (int y = 0; y < sy; ++y)
                            if (vol[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)]) hi = y, lo = lo < 0 ? y : lo;
                        // (from its SECOND layer up: the first is sunk a voxel into the floor it stands on -- tickBarrels' foot --
                        //  and the wire is drawn over everything, so it was outlined through the floor)
                        for (int y = std::max(lo, 1); y >= 0 && y <= hi; ++y) cells.push_back({x, y, z});
                    }
                const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
                const Vec3 br(std::sin(b.yaw), 0.0f, std::cos(b.yaw)), bin(-br.z, 0.0f, br.x), up(0.0f, 1.0f, 0.0f);   // (barrelAxes)
                const Vec3 mid(float(b.wx - ox), b.y + 0.5f * float(sy) * VOXEL_M - VOXEL_M, float(b.wz - oz));
                const Vec3 org = mid - br * (0.5f * float(sx) * VOXEL_M) - up * (0.5f * float(sy) * VOXEL_M) - bin * (0.5f * float(sz) * VOXEL_M);
                const Vec3 ax[3] = {br, up, bin};   // (flyer x, y up, z)
                drawWire(cells, org, ax, VOXEL_M);
            }
        }
        // THE FLOATING TOOL THE CROSSHAIR IS ON (user 2026-11-29: "install the white wire frame around the item the cursor is
        // pointing at"): its box hit within 4 m, the nearest; framed on its own voxels, turning with it
        if (!buildMode_ && !consoleOpen_) {
            const Vec3 up(0.0f, 1.0f, 0.0f), eye = player_.eyePosition(), dir = forward();
            int hit = -1;
            float bestT = 4.0f;
            for (int i = 0; i < kBenchMax; ++i) {
                if (!gToolWireOn[i] || !gBenchSpots[i].on) continue;
                const int it = std::clamp(gPickItem[i], 0, kBenchTools - 1);
                const Vec3 ax[3] = {gToolWireR[i], up, gToolWireIn[i]};
                const float half[3] = {0.5f * float(gToolSxX[it]) * VOXEL_M + 0.02f, 0.5f * float(gToolSyX[it]) * VOXEL_M + 0.02f,
                                       0.5f * float(gToolSzX[it]) * VOXEL_M + 0.02f};
                const float t = rayBox(eye, dir, gToolWireMid[i], ax, half, bestT);
                if (t >= 0.0f && t < bestT) bestT = t, hit = i;
            }
            if (hit >= 0) {
                const int it = std::clamp(gPickItem[hit], 0, kBenchTools - 1);
                const Vec3 tr = gToolWireR[hit], tin = gToolWireIn[hit];
                // (file x across = tr, file y along = tin, file z up -- as the voxels fly home, see pickPose)
                const Vec3 org = gToolWireMid[hit] - tr * (0.5f * float(gToolSxX[it]) * VOXEL_M) - up * (0.5f * float(gToolSyX[it]) * VOXEL_M) -
                                 tin * (0.5f * float(gToolSzX[it]) * VOXEL_M);
                std::vector<std::array<int, 3>> cells;
                cells.reserve(gToolVoxX[it].size());
                for (const PickVox &v : gToolVoxX[it]) cells.push_back({v.x, v.y, v.z});
                const Vec3 ax[3] = {tr, tin, up};
                drawWire(cells, org, ax, VOXEL_M);
            }
        }
        // every voxel picked on the hammer's column
        if (gKindsShown && gKindsBench >= 0 && gKindsTau > 0.0f) {
            // (ON THE VOXEL'S OWN AXES -- user 2026-11-29: "the wire frame is not on the individual voxels correctly": it
            //  was squared to the view while the voxels stand square to the bench)
            const Vec3 up(0.0f, 1.0f, 0.0f);
            const Vec3 ax[3] = {gKindCubeR, up, gKindCubeIn};
            const std::vector<std::array<int, 3>> one{{0, 0, 0}};
            for (int k = 0; k < kKindN; ++k)
                if (kKindInColumn[k] && gKindSelM[gKindsBench][k])
                    drawWire(one, gKindRowAtM[k] - (gKindCubeR + up + gKindCubeIn) * (0.5f * VOXEL_M), ax, VOXEL_M);
        }
    }
    // ...AND THE TOOL'S PRICE (see ReqLabel): the bits beside each voxel, red where you hold too few
    if (pGui && yFont_ && !gReqLabels.empty() && !menuOpen_ && !craftOpen_) {
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        const Vec3 f = forward(), r = camRight(), u = camUp();
        const float halfH = std::tan(0.5f * viewFov() * 3.14159265f / 180.0f), halfW = halfH * cw / std::max(1.0f, ch);
        for (size_t li = 0; li < gReqLabels.size(); ++li) {
            const ReqLabel &lb = gReqLabels[li];
            const float fa = li < gReqAlpha.size() ? gReqAlpha[li] : 1.0f;
            const Vec3 v = lb.left - pos_;
            const float depth = dot(v, f);
            if (depth < 0.2f) continue;
            const float sx = 0.5f * cw * (1.0f + dot(v, r) / (depth * halfW));
            const float sy = 0.5f * ch * (1.0f - dot(v, u) / (depth * halfH));
            // (THE SAME SIZE AS THE HAMMER'S COLUMN -- user 2026-11-29: "the text on the right side is smaller then the left side
            //  text. increase the size": 0.06 -> 0.06875, 11..60 -> 14..70 px)
            const float px = clampf(0.06875f / (depth * halfH) * 0.5f * ch, 14.0f, 70.0f);
            // THE NAME ON THE VOXEL'S LEFT, THE AMOUNT ON ITS RIGHT (user 2026-11-29: "put the words on the left side of voxel"
            // -- "but put the amounts on the righjt"): the name right-aligned to end at `left`, the bits from the point as far
            // past the voxel on its other side; typed in that order (gReqChars counts over "name bits")
            const size_t typedN = li < gReqChars.size() ? gReqChars[li] : lb.text.size();
            const size_t sp = lb.text.find(' ');
            const std::string nameFull = lb.text.substr(0, sp), bitsFull = sp == std::string::npos ? std::string() : lb.text.substr(sp + 1);
            const std::string name = nameFull.substr(0, std::min(typedN, nameFull.size()));
            const std::string bits = typedN > nameFull.size() + 1 ? bitsFull.substr(0, typedN - nameFull.size() - 1) : std::string();
            const float nameW = yFont_->CalcTextSizeA(px, 1e9f, 0.0f, nameFull.c_str()).x;
            const ImVec2 atName(sx - nameW, sy - 0.5f * px);
            // (the voxel's right side: `left` is 9 cm left of the voxel's middle, so 18 cm on along the page's right -- the
            //  bench's, fixed in space: gReqPr)
            Vec3 pr = cross(f, Vec3(0.0f, 1.0f, 0.0f));
            const float prl = std::sqrt(dot(pr, pr));
            pr = li < gReqPr.size() ? gReqPr[li] : prl > 1e-3f ? pr * (1.0f / prl) : r;
            const Vec3 vb = lb.left + pr * 0.18f - pos_;
            const float db = std::max(0.2f, dot(vb, f));
            const ImVec2 atBits(0.5f * cw * (1.0f + dot(vb, r) / (db * halfW)), 0.5f * ch * (1.0f - dot(vb, u) / (db * halfH)) - 0.5f * px);
            const ImU32 shade = IM_COL32(0, 0, 0, int(150.0f * fa));
            handMaskText(dl, yFont_, px, ImVec2(atName.x + 1.5f, atName.y + 1.5f), shade, name);
            handMaskText(dl, yFont_, px, atName, IM_COL32(255, 255, 255, int(240.0f * fa)), name);   // (the name white)
            if (!bits.empty()) {
                handMaskText(dl, yFont_, px, ImVec2(atBits.x + 1.5f, atBits.y + 1.5f), shade, bits);
                handMaskText(dl, yFont_, px, atBits, lb.red ? IM_COL32(255, 70, 60, int(245.0f * fa)) : IM_COL32(255, 255, 255, int(240.0f * fa)),
                             bits);   // (red when short)
            }
        }
    }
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
