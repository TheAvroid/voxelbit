// ---------------------------------------------------------------------------
// app_load.cpp -- the BODIES of the ForestApp methods declared in platform/app_load.inl.
//
// The class is still declared in platform/app.h with platform/app_load.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "world/mapstream.h"
#include "platform/app_unit.h"
#include "world/world_wind.h"
#include "world/plantgen.h"   // the held wheat -- see generateWheat
#include "world/cavegen.h"    // the cave's amethyst colours, reserved early (cave::kAmethystRgb)
#include "ui/vrheadset.h"     // vr.bat's showcase glows, reserved early (vr::kSurfaceRgb)
#include "platform/discord.h" // "Playing voxelbit" on Discord, at the end of onLoad
#include "platform/crashsend.h" // the players' crash reports to the VPS, at the end of onLoad

namespace v2 {

// THE PLAYERS' FIRST LAUNCH ON A MAP STARTS IN THE CABIN (user 2026-11-26: "make sure that all players spawn in this
// cabin ... whether they are new or old ... but only on their first log in. after that remember there position"):
// %LOCALAPPDATA%\voxelbit-cabin-start.txt, a place's name a line. True when `place` is not in it yet -- and it is written
// in now (a test run -- `dryRun`, --background -- reads it and never writes), so every launch after resumes as before
bool spawnResetPending(bool dev);   // (world/app_spawn.cpp: the one-time reset -- kSpawnResetGen)
void spawnResetDone(bool dev);
// (a launch the reset is owed to -- never a headless one: the tests' scratch LOCALAPPDATA has no reset file)
static bool resetOwedAt(const Options &o) { return !o.background && o.shotPath.empty() && spawnResetPending(!o.playerSaves); }
static bool firstCabinStart(const std::string &place, bool dryRun) {
    const char *base = std::getenv("LOCALAPPDATA");
    if (!base || !*base || place.empty()) return false;
    const std::string path = std::string(base) + "\\voxelbit-cabin-start.txt";
    if (FILE *f = std::fopen(path.c_str(), "rb")) {
        char line[256];
        bool seen = false;
        while (!seen && std::fgets(line, sizeof line, f)) {
            std::string s(line);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
            seen = s == place;
        }
        std::fclose(f);
        if (seen) return false;
    }
    if (!dryRun)
        if (FILE *f = std::fopen(path.c_str(), "ab")) {
            std::fprintf(f, "%s\n", place.c_str());
            std::fclose(f);
        }
    std::printf("  spawn    the first launch on %s since the cabin came -- in it\n", place.c_str());
    return true;
}

// THE CRASH-LOOP GUARD (user 2026-11-26, the AMD friend: every launch died on frame 1-2 IN THE CABIN, and started with
// --cam-x/--cam-z 400 m away "it works"): %LOCALAPPDATA%\voxelbit-early-crash.txt is written as the spawn is chosen and
// removed once the run has lived ~10 s (saveLastPos -- earlyCrashClear, world/app_spawn.cpp). Still there at the next
// launch = the last one died before that, so this one starts in the wood instead (pickForestSpawn) rather than on the
// spot that killed it. True when it tripped; a test run (`dryRun`, --background) reads it and never writes.
bool earlyCrashArm(bool dryRun) {
    const char *base = std::getenv("LOCALAPPDATA");
    if (!base || !*base) return false;
    const std::string path = std::string(base) + "\\voxelbit-early-crash.txt";
    bool died = false;
    if (FILE *f = std::fopen(path.c_str(), "rb")) {
        died = true;
        std::fclose(f);
    }
    if (!dryRun)
        if (FILE *f = std::fopen(path.c_str(), "wb")) {
            std::fprintf(f, "the game started and has not lived 10 s yet\n");
            std::fclose(f);
        }
    if (died)
        std::printf("  spawn    the last launch died in its first seconds -- this one starts in the wood, not where it died\n");
    return died;
}

bool campfireVox(VoxModel *out);   // ui/app_room.cpp -- the campfire's base and first flame, one model
bool campfireFrames(std::vector<VoxModel> *out);   // ...and every flame frame over the base
size_t campfireFlameIsSpark(World &world, const VoxModel &mo);   // ui/app_room.cpp -- its orange = the sparks'
bool flintSteelFrames(std::vector<VoxModel> *out, bool turned = true, std::vector<std::array<float, 14>> *parts = nullptr);   // ui/app_room.cpp -- the strike, a model a frame (and its moving pieces)

// WHICH RTX GENERATION, from the adapter's name: 40 for Ada, 50 for Blackwell, 0
// when it does not say. "NVIDIA GeForce RTX 5070 Ti Laptop GPU" -> 50. The pro
// cards are the trap -- "NVIDIA RTX 5000 Ada Generation" is an ADA card despite
// the 5, and "NVIDIA RTX PRO 6000 Blackwell" is not a 60 -- so the architecture
// word, where the name has one, wins over the digits. Used for the per-card
// defaults below (user 2026-10-11); NOT tested on an RTX 50, there is not one here.
static int rtxGeneration(const std::string &name) {
    if (name.find("Blackwell") != std::string::npos) return 50;
    if (name.find("Ada") != std::string::npos) return 40;
    size_t p = name.find("RTX ");
    if (p == std::string::npos) return 0;
    p += 4;
    if (name.compare(p, 4, "PRO ") == 0) p += 4;
    size_t e = p;
    while (e < name.size() && std::isdigit(static_cast<unsigned char>(name[e]))) ++e;
    if (e - p != 4) return 0;   // "RTX A5000" (Ampere pro) and anything unparsed
    return (name[p] - '0') * 10 + (name[p + 1] - '0');
}

// THE BARE ARM, Minecraft's (user 2026-10-12: "create me a hand like in minecraft using the 2x2 arm of the player.
// this displays if there is no tool there"): the body's own right arm -- the lower and the upper 2x2 rod joined at
// the elbow voxel they share -- stood on end with the HAND AT THE TOP, where a tool's head is, so the swing punches
// with it. The rods lie along x, hand at x 0 of the forearm and the elbow at x 0 of the upper arm; rig.txt says
// which parts/NN.vox they are.
// (not static: the body's live reload rebuilds the first-person arm with it too -- app_frame.cpp)
// ...OR AS THE USER DRAWS IT (user 2026-10-13: "can you give me the hand model in the same vox file as the torso and
// head?" -> "when I say arm I meant the stand alone arm not the player models arm"): edit/head_torso.vox holds this
// arm as its own piece (tools/player_edit.py --add-hand), standing up beside the torso exactly as the hand holds it --
// the hand at the TOP -- in the box head_torso.txt's "hand x0 x1 y0 y1 z0 z1" names (cells, end excluded). What is
// drawn there, cropped, IS the arm; without that line it is the bake's, as before.
static bool editedArmVox(const std::string &dir, VoxModel *out, int *usedOut) {
    std::vector<uint8_t> txt;
    std::string err;
    if (!voxReadFile(dir + "/edit/head_torso.txt", &txt, &err) || txt.empty()) return false;
    int b[6] = {};
    bool have = false;
    {
        std::istringstream in(std::string(txt.begin(), txt.end()));
        std::string l;
        while (std::getline(in, l))
            if (std::sscanf(l.c_str(), "hand %d %d %d %d %d %d", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) == 6) have = true;
    }
    VoxModel e;
    if (!have || !PlayerBody::loadEdit(dir + "/edit/head_torso.vox", &e, &err)) return false;   // the centre object only
    const int x0 = std::max(0, b[0]), x1 = std::min(e.sx, b[1]), y0 = std::max(0, b[2]), y1 = std::min(e.sy, b[3]),
              z0 = std::max(0, b[4]), z1 = std::min(e.sz, b[5]);
    int lo[3] = {1 << 30, 1 << 30, 1 << 30}, hi[3] = {-1, -1, -1};
    for (int z = z0; z < z1; ++z)
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
                if (e.at(x, y, z)) {
                    const int c[3] = {x, y, z};
                    for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], c[a]), hi[a] = std::max(hi[a], c[a]);
                }
    if (hi[0] < 0) return false;   // drawn away: the bake's arm
    out->sx = hi[0] - lo[0] + 1, out->sy = hi[1] - lo[1] + 1, out->sz = hi[2] - lo[2] + 1;
    out->m.assign(size_t(out->sx) * size_t(out->sy) * size_t(out->sz), 0);
    int used = 0;
    for (int z = 0; z < out->sz; ++z)
        for (int y = 0; y < out->sy; ++y)
            for (int x = 0; x < out->sx; ++x) {
                const uint8_t c = e.at(x + lo[0], y + lo[1], z + lo[2]);
                if (!c) continue;
                const auto &rgba = e.pal[size_t(c) - 1];
                int k = 0;
                while (k < used && out->pal[size_t(k)] != rgba) ++k;
                if (k == used) {
                    if (used == 255) continue;
                    out->pal[size_t(used++)] = rgba;
                }
                out->m[size_t(x) + size_t(y) * out->sx + size_t(z) * out->sx * out->sy] = uint8_t(k + 1);
            }
    *usedOut = used;
    return true;
}

// the ground's chunks' earth swatch (app_actions.cpp): built before the last table top-up, its ids read after
void buildEarthSwatch(World &w, const ClipGround &clip, bool granite);
bool earthReady(World &w);

bool bareArmVox(const std::string &dir, VoxModel *out) {
    int used = 0;
    if (!editedArmVox(dir, out, &used)) {
    FILE *f = std::fopen((dir + "/rig.txt").c_str(), "r");
    if (!f) return false;
    int idx = 0, upper = -1, lower = -1;
    char line[512];
    while (std::fgets(line, sizeof line, f)) {
        char name[64];
        if (std::strncmp(line, "part ", 5) != 0 || std::sscanf(line + 5, "%63s", name) != 1) continue;   // not "parts N"
        if (std::string(name) == "upperarm_r") upper = idx;
        if (std::string(name) == "lowerarm_r") lower = idx;
        ++idx;
    }
    std::fclose(f);
    if (upper < 0 || lower < 0) return false;
    VoxModel up, lo;
    std::string err;
    char part[32];
    std::snprintf(part, sizeof part, "/parts/%02d.vox", upper);
    if (!voxLoad(dir + part, &up, &err)) return false;
    std::snprintf(part, sizeof part, "/parts/%02d.vox", lower);
    if (!voxLoad(dir + part, &lo, &err)) return false;
    if (up.sy != lo.sy || up.sz != lo.sz) return false;
    const int n = lo.sx + up.sx - 1;   // the elbow voxel is in both
    out->sx = lo.sy;
    out->sy = lo.sz;
    out->sz = n;
    out->m.assign(size_t(out->sx) * size_t(out->sy) * size_t(out->sz), 0);
    auto colour = [&](const VoxModel &src, uint8_t c) -> uint8_t {
        const auto &rgba = src.pal[size_t(c) - 1];
        for (int i = 0; i < used; ++i)
            if (out->pal[size_t(i)] == rgba) return uint8_t(i + 1);
        if (used == 255) return 0;
        out->pal[size_t(used)] = rgba;
        return uint8_t(++used);
    };
    for (int l = 0; l < n; ++l) {   // l from the hand
        const bool fore = l < lo.sx;
        const VoxModel &src = fore ? lo : up;
        const int sx = fore ? l : l - lo.sx + 1;
        for (int y = 0; y < src.sy; ++y)
            for (int z = 0; z < src.sz; ++z) {
                const uint8_t c = src.at(sx, y, z);
                if (c) out->m[size_t(y) + size_t(z) * out->sx + size_t(n - 1 - l) * out->sx * out->sy] = colour(src, c);
            }
    }
    }
    // A HANDFUL OF COLOURS, NOT A GRAIN'S WORTH (user 2026-10-12: "the players hand is missing voxels now"): the body's
    // rods wear the clothes' and skin's grain (tools/bake_player.py cloth) -- a dozen shades -- and a HELD model gets
    // only the few private entries the full palette has left that are not foliage's (three, measured): the rest came
    // back AIR and their voxels were not drawn. So the arm keeps its kArmColours commonest and every other shade takes
    // the nearest of those -- still two tones of skin and of sleeve, and nothing missing.
    // ...16 SINCE THE HAND IS DRAWN BY THE USER (2026-10-13: "I updated the textures on the hand, but its not showing"):
    // their hand has 10 shades and the cut to 4 flattened them. The hand's colours are minted EARLY (the reserve in
    // the load, before the streamed models fill the table), so every one of them is an ordinary exact entry.
    constexpr int kArmColours = 16;
    if (used > kArmColours) {
        std::vector<int> count(size_t(used) + 1, 0);
        for (uint8_t v : out->m) ++count[v];
        std::vector<int> order;
        for (int i = 1; i <= used; ++i) order.push_back(i);
        std::sort(order.begin(), order.end(), [&](int a, int b) { return count[size_t(a)] > count[size_t(b)]; });
        std::vector<uint8_t> to(size_t(used) + 1, 0);
        std::array<std::array<uint8_t, 4>, 255> pal{};
        for (int k = 0; k < kArmColours; ++k) pal[size_t(k)] = out->pal[size_t(order[size_t(k)]) - 1], to[size_t(order[size_t(k)])] = uint8_t(k + 1);
        for (int i = 1; i <= used; ++i) {
            if (to[size_t(i)]) continue;
            const auto &c = out->pal[size_t(i) - 1];
            int best = 0, bestD = 1 << 30;
            for (int k = 0; k < kArmColours; ++k) {
                const int dr = int(c[0]) - pal[size_t(k)][0], dg = int(c[1]) - pal[size_t(k)][1], db = int(c[2]) - pal[size_t(k)][2];
                const int d = dr * dr + dg * dg + db * db;
                if (d < bestD) bestD = d, best = k;
            }
            to[size_t(i)] = uint8_t(best + 1);
        }
        for (uint8_t &v : out->m)
            if (v) v = to[v];
        out->pal = pal;
    }
    return true;
}

// THE E MENU'S HAND TOOL, out of workbench.vox -- one of the ESC menu's own pieces (World::loadRoomButtons'
// kToolPiece: 0 hammer, 4 pencil). THE PENCIL (user 2026-10-12: "instead of the hammer, do the pencil when crafting
// something"): 1 x 1 x 5, standing up the haft's way, so the hammer's pose holds it. Mirrored across as the hammer was
// (user 2026-10-12: "flip the hammer around in the hand when pressing e. its backwards") -- the button faces the
// player, the hand holds it the other way round. The load's, and the live swap's (app_frame).
// ...ANY OF ITS PIECES (0 hammer, 4 pencil, 5 pliers), mirrored the same way -- the inventory's own (user 2026-10-25:
// "put the feather, pencil, hammer, clippers, and compass in the inventory")
bool workbenchPieceVox(int piece, VoxModel *out) {
    std::vector<uint8_t> raw;
    VoxScene sc;
    std::string err;
    if (!voxLoadScene(v2::asset("game/assets/stone_tools/workbench.vox"), &raw, &sc, &err) ||
        int(sc.pieces.size()) <= piece) {
        std::fprintf(stderr, "v2: workbench.vox piece %d: %s\n", piece, err.c_str());
        return false;
    }
    const VoxScene::Piece &pc = sc.pieces[size_t(piece)];
    out->sx = pc.sx, out->sy = pc.sy, out->sz = pc.sz;
    out->pal = sc.pal;
    out->m.assign(size_t(pc.sx) * size_t(pc.sy) * size_t(pc.sz), 0);
    for (size_t q = 0; q + 4 <= pc.voxelBytes; q += 4) {
        const int x = pc.voxels[q], y = pc.voxels[q + 1], z = pc.voxels[q + 2];
        if (x >= pc.sx || y >= pc.sy || z >= pc.sz) continue;
        out->m[size_t(pc.sx - 1 - x) + size_t(y) * size_t(pc.sx) + size_t(z) * size_t(pc.sx) * size_t(pc.sy)] =
            pc.voxels[q + 3];
    }
    return true;
}
bool compassVoxModels(std::vector<VoxModel> *models, std::vector<uint8_t> *seq, float pivot[3], std::string *err);   // world_arcade.cpp
bool craftHandVox(VoxModel *out) {
    std::vector<uint8_t> raw;
    VoxScene sc;
    std::string err;
    if (!voxLoadScene(v2::asset("game/assets/stone_tools/workbench.vox"), &raw, &sc, &err) || sc.pieces.size() < 5) {
        std::fprintf(stderr, "v2: pencil: workbench.vox %s -- the grown hammer\n", err.c_str());
        return false;
    }
    const VoxScene::Piece &pc = sc.pieces[4];
    out->sx = pc.sx, out->sy = pc.sy, out->sz = pc.sz;
    out->pal = sc.pal;
    out->m.assign(size_t(pc.sx) * size_t(pc.sy) * size_t(pc.sz), 0);
    for (size_t q = 0; q + 4 <= pc.voxelBytes; q += 4) {
        const int x = pc.voxels[q], y = pc.voxels[q + 1], z = pc.voxels[q + 2];
        if (x >= pc.sx || y >= pc.sy || z >= pc.sz) continue;
        out->m[size_t(pc.sx - 1 - x) + size_t(y) * size_t(pc.sx) + size_t(z) * size_t(pc.sx) * size_t(pc.sy)] =
            pc.voxels[q + 3];
    }
    std::printf("  pencil   workbench.vox piece 4, %dx%dx%d\n", pc.sx, pc.sy, pc.sz);
    return true;
}

// THE SOUND (see audioOpen_): the device, the beds, the life's calls, the footsteps, the tools -- on the task onLoad
// starts after world_.build. True when the device opened.
bool ForestApp::openAudio() {
    // (this thread's COM, as the load thread had it: the decoders and the device ask for it -- left up, the voices live on)
    ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (!audio_.open()) return false;
    // THE BIRD BED OFF (user 2026-11-23: "can you remove that background bird ambience?"): the wood's looping birdsong
    // recording is not opened -- the wind, water, night, snow and cave beds stay (scape_), and so do the life's own calls
    // (LifeVoices: a bird you see singing is still heard). V2_BIRD_BED=1: the bed as before
    static const bool kBirdBed = std::getenv("V2_BIRD_BED") != nullptr;
    if (kBirdBed) ambience_.open(audio_, opt_.sound, opt_.ambience);
    // ...and the desert's wind, where there is a desert to hear it in.
    if (world_.terrain.hasDesertMap() || (world_.terrain.forced && world_.terrain.biome == Biome::Desert))
        desertBed_.open(audio_, opt_.soundDir + "/desert_ambience.mp4", kDesertBedGain * opt_.ambience,
                        /*palindrome=*/true);
    // ...and the life's own calls (NPS recordings) -- see platform/lifesound.h
    if (lifeVoices_.open(audio_, opt_.soundDir)) lifeVoices_.setGain(opt_.sfx);
    // ...and the place's own sound: wind, water, night, swamp, snow
    if (scape_.open(audio_, opt_.soundDir, opt_.ambience, world_.terrain.hasSwampMap()) &&
        scape_.has("night"))
        lifeVoices_.dropCrickets();
    scape_.setWindOn(opt_.windOn || opt_.levelForestSound);   // (--no-wind: no wind to hear either -- fps.bat, 2026-11-09;
                                                              //  ...unless the wood's sound is asked for: its wind is half of it)
    // -- AND THE FOOTSTEPS ------------------------------------
    //
    // v1's own level, ported as it stands: 0.372, which its note
    // records as 0.496 x 0.75 after "lower the grass footsteps by
    // 25%", read as AMPLITUDE. Deliberately not levelled with the
    // rest of the SFX -- v1 says the same, and the recording arrived
    // 56 LUFS down with 20 dB of headroom, so most of the gain it has
    // is all there was.
    //
    // ...SUPERSEDED WHERE THE FOLEY IS THERE (user 2026-09-30, "high
    // quality and dynamic footsteps ... for different materials"): a
    // footfall per step from the ground underfoot -- player/footsteps.h.
    // The loop stays for a clone without sound/nature, which is not in git.
    if (!feet_.open(audio_, opt_.soundDir) &&
        steps_.open(audio_, opt_.soundDir + "/footsteps/grass.mp4", kStepGain))
        steps_.setFade(kStepFadePerSec, /*square=*/false);
    toolSfx_.open(audio_, opt_.soundDir);
    // ...AND THE FISHING REEL'S TWO LOOPS (silent until the crank turns -- see tickReelSound), each played forward then
    // back so the seam is a sample meeting itself
    if (reelIn_.open(audio_, opt_.soundDir + "/fishing/reel_in.wav", kReelGain * opt_.sfx, /*palindrome=*/true))
        reelIn_.setFade(kReelFadePerSec, /*square=*/false);
    if (reelOut_.open(audio_, opt_.soundDir + "/fishing/line_out.wav", kReelGain * opt_.sfx, /*palindrome=*/true))
        reelOut_.setFade(kReelFadePerSec, /*square=*/false);
    // ...AND THE BREATHING'S THREE (silent until the body is still, walks or runs -- see the breathing block in app_capture)
    if (breathIdle_.open(audio_, opt_.soundDir + "/player/breath_idle.wav", kBreathIdleGain * opt_.sfx))
        breathIdle_.setFade(kBreathFadePerSec, /*square=*/false);
    if (breathWalk_.open(audio_, opt_.soundDir + "/player/breath_walk.wav", kBreathWalkGain * opt_.sfx))
        breathWalk_.setFade(kBreathFadePerSec, /*square=*/false);
    if (breathRun_.open(audio_, opt_.soundDir + "/player/breath_run.wav", kBreathRunGain * opt_.sfx))
        breathRun_.setFade(kBreathFadePerSec, /*square=*/false);
    return true;
}

int gTreeDistAtLoad = -1;   // Options::treeDist as the map was loaded ([L] says when a change waits for the next load)
void ForestApp::onLoad(Falcor::RenderContext *ctx) {
    // Before anything slow, so the window is where it belongs while the
    // wood is still loading rather than jumping there afterwards.
    if (!opt_.background) restoreWindowPlacement();
    // THE PLAYERS' CRASH REPORTS (user 2026-11-25, platform/crashsend.h): what crash.log gained since the last report goes
    // to the VPS, FIRST THING (a game that dies while loading still reports) -- the players' game (--player-saves) only, never a script's run; V2_CRASH_REPORTS=0 off, =1 on anywhere
    {
        const char *cr = std::getenv("V2_CRASH_REPORTS");
        const bool on = cr ? cr[0] == '1' : (opt_.playerSaves && !opt_.background && opt_.shotPath.empty());
        if (on) {
            std::string about = "gpu       " + getDevice()->getInfo().adapterName + "\n";
            about += "map       " + opt_.clipDem.substr(opt_.clipDem.find_last_of("\\/") + 1) + "\n";
            v2::crashReportsSend(about);   // ...what an earlier run left unsent
            v2::crashReportsArm(about);    // ...and this run's, the moment it crashes (voxelbit-crash.exe)
        }
    }
    // -- A SMALL CARD LOADS LEANER (user 2026-11-02, the friend's 6 GB RTX 4050 laptop: "DEVICE REMOVED ... RESET" while
    //    loading) -- under 7.5 GB of budget, V2_LOW_VRAM and a smaller model batch (V2_FLYER_DRAIN) are set before the
    //    first model is built, so the load hands its build buffers back as it goes (World::addFlyerModel). Either set by
    //    hand is left alone (4050.bat sets them) --------------------------------------------------------------------
    {
        float use = 0.0f, budget = 0.0f;
        if (vramNow(&use, &budget) && budget > 0.5f && budget < 7.5f && !std::getenv("V2_LOW_VRAM")) {
            _putenv_s("V2_LOW_VRAM", "1");
            if (!std::getenv("V2_FLYER_DRAIN")) _putenv_s("V2_FLYER_DRAIN", "32");
        }
        std::printf("  vram     budget %.1f GB%s\n", double(budget),
                    std::getenv("V2_LOW_VRAM") ? " -- LOW: the load hands its build buffers back as it goes" : "");
        // THE TREES' DETAIL DISTANCE (Options::treeDist): set by hand (V2_TREE_DIST_X) it is left alone
        gTreeDistAtLoad = opt_.treeDist;
        if (!std::getenv("V2_TREE_DIST_X")) {
            static const float kX[4] = {1.0f, 1.0f, 1.5f, 2.0f};
            // (auto = 2x -- user 2026-11-22: "I want the 2x tree distance on by default" -- but 1x on a small card, the one
            //  that loads lean above: under 7.5 GB of budget the far trees' extra ~1 GB is not there)
            const bool lean = std::getenv("V2_LOW_VRAM") != nullptr;   // (set above under 7.5 GB, or by 4050.bat)
            const float x = opt_.treeDist == 0 ? (lean ? 1.0f : 2.0f) : kX[std::clamp(opt_.treeDist, 0, 3)];
            char b[16];
            std::snprintf(b, sizeof b, "%.2f", double(x));
            _putenv_s("V2_TREE_DIST_X", b);
            std::printf("  trees    detail distance x%.1f (%s)\n", double(x), opt_.treeDist == 0 ? "auto, by the card's budget" : "[L] -> world");
        }
    }

    // -- OUR ICON, NOT NVIDIA'S (user 2026-09-21: "change the falcor logo
    //    for the voxelbit .exe icon") ---------------------------------
    //
    //    Falcor's SampleApp::onLoad sets data/framework/nvidia.ico on
    //    every app it hosts -- fair for a sample, wrong for a game with
    //    its own name on the window. Overwritten HERE rather than patched
    //    into the Falcor tree: the checkout is vendored and every local
    //    change to it is a line in PATCHES.md that has to be reapplied,
    //    and this needs neither.
    //
    //    THROUGH asset(), so it resolves in both trees -- game/logo.ico in
    //    the repo, data/game/logo.ico in a packaged install.
    //
    //    THIS IS THE WINDOW AND TASKBAR ICON. The icon Explorer draws on
    //    voxelbit.exe itself is a Win32 resource compiled into the binary
    //    and is a separate thing; the INSTALLER already carries logo.ico
    //    (see tools/voxelbit.iss, SetupIconFile).
    if (getWindow()) {
        const std::filesystem::path ico = v2::asset("game/logo.ico");
        std::error_code ec;
        if (std::filesystem::exists(ico, ec)) getWindow()->setWindowIcon(ico);
    }

    world_.seed = opt_.r.seed;
    // THE BIOME IS SET BEFORE ANYTHING READS THE TERRAIN, and that
    // ordering is load-bearing: loadPines() asks terrain.birch() to decide
    // which species to load, and the chunk mesher is handed a COPY of the
    // terrain when it starts its workers. Set it late and half the engine
    // has already been told it is a pine wood.
    // WINTER, BEFORE THE FIRST COLUMN IS ASKED FOR. snowOn changes the
    // ground's height and its material, so it has to be set before any
    // chunk is built -- the settings toggle reloads the world for the same
    // reason. See VoxelTerrain::snowDepthAt.
    world_.terrain.snowOn = opt_.snow;
    world_.terrain.forced = opt_.birch || opt_.pineOnly || opt_.oakOnly ||
                            opt_.cherryOnly || opt_.desertOnly || opt_.arcticOnly;
    world_.terrain.biome = opt_.birch         ? Biome::Birch
                           : opt_.oakOnly     ? Biome::Oak
                           : opt_.cherryOnly  ? Biome::Cherry
                           : opt_.desertOnly  ? Biome::Desert
                           : opt_.arcticOnly  ? Biome::Arctic
                                              : Biome::Pine;
    // -- THE BLANK WORLD, unless --terrain-classic ----------------------
    // No DEM (so no cover, carve, arctic island or place names either),
    // and pinned to one wood so every biome query is a constant. A pin
    // given on the command line is kept; otherwise it is the pine.
    world_.terrain.flatWorld = !opt_.terrainClassic && !opt_.measuredWorld;
    world_.terrain.lushMeadows = opt_.lushMeadows;
    world_.terrain.sierraShrubs = opt_.sierraShrubs;
    world_.terrain.standThin = clampf(opt_.standThin, 0.0f, 1.0f);
    if (world_.terrain.flatWorld) {
        opt_.demPath.clear();
        world_.terrain.forced = true;
    }
    // THE TERRAIN IS RIPPED OUT (user 2026-10-09): the default world has no
    // ground at all -- the player flies -- until the new voxel store plugs into
    // VoxelTerrain (see `groundless`). --terrain-classic / the measured world
    // still build the old ground for now.
    world_.terrain.groundless = true;   // always: there is no terrain left to build (the old flags do nothing)

    // (NOT ON AT START any more -- user 2026-11-17: "can you remove the coords from my screen": F3 still shows them
    //  when asked, the saved setting no longer does)
    // ...save on ui.bat (user 2026-11-22: "PUT THE COMPASS on ui.bat as well"): V2_SHOW_COORDS=1 starts with the coords on,
    //  and with them the compass above them
    showCoords_ = std::getenv("V2_SHOW_COORDS") && std::getenv("V2_SHOW_COORDS")[0] == '1';
    world_.terrain.grassDensity = clampf(opt_.grass, 0.0f, 1.0f);
    world_.flowerDensity = clampf(opt_.flowers, 0.0f, 1.0f);
    world_.rockDensity = clampf(opt_.rocks, 0.0f, 1.0f);
    world_.pineconesPerTree = maxi(0, opt_.pineconesPerTree);
    world_.treeDensity = clampf(opt_.treeDensity, 0.0f, 1.0f);
    world_.oakDensity = clampf(opt_.oakDensity, 0.0f, 1.0f);
    v2::loadMark("onLoad entered");
    world_.pineDir = opt_.pines;
    world_.palProbe = opt_.palProbe;   // --pal-probe, see addFlyerModel
    world_.decorDir = opt_.decor;
    // THE CEILING IS A MEMORY CEILING, NOT A DESIGN ONE. It was 15,
    // inherited from v7 with no note saying why, and it made `--view 24`
    // silently mean 15 -- so raising the view distance appeared to cost
    // nothing because nothing had changed.
    //
    // What it costs, per `rering`'s disc and the TriPool sizing in build():
    //
    //   R   radius    chunks   TriPool
    //   12  307 m     441      310 MB
    //   15  384 m     709      477 MB
    //   24  614 m     1793     1191 MB
    //
    // The pool is allocated whole at build() and the BLAS memory that
    // scales beside it is the larger term, so this is the one setting that
    // can exhaust a 12 GB card on its own. The spill is silent and reads
    // as LOWER local VRAM, not higher -- see the memory note.
    world_.viewChunks = mini(24, maxi(1, opt_.view));
    // The far ring: 0 (or anything inside the near disc) turns it off; the
    // cell must divide a chunk, so it is snapped to 2, 4, 8 or 16.
    world_.farChunks = mini(96, maxi(0, opt_.farView));
    world_.farStep = opt_.farStep <= 2 ? 2 : opt_.farStep <= 4 ? 4 : opt_.farStep <= 8 ? 8 : 16;
    // WHERE THE DRAWN WORLD ENDS, for the haze -- see V6Params::farEdge.
    // The ring is whole chunks around the chunk you stand in, so the
    // radius every direction is guaranteed to reach is about a chunk and
    // a bit short of R chunks: the haze has to be complete by there.
    opt_.r.farEdge = (float(maxi(world_.viewChunks, world_.farChunks)) - 1.2f) * CHUNK_M;
    // ...or the horizon's, which goes on for kilometres past it (2026-10-01)
    world_.horizonM = opt_.horizonM;
    if (world_.horizonM > 0.0f) opt_.r.farEdge = maxf(opt_.r.farEdge, world_.horizonM);
    if (world_.terrain.groundless) world_.farChunks = 0, world_.horizonM = 0.0f;   // nothing far either
    if (opt_.r.aerialSigma <= 0.0f) opt_.r.farEdge = 0.0f;   // --haze 0: see the world bare
    world_.terrain.grassMinRows = maxi(1, opt_.grassMin);
    world_.terrain.grassMaxRows = maxi(opt_.grassMin, opt_.grassMax);
    // A stream of its own, so re-seeding the wood does not also reshuffle
    // every blade of grass in it -- the two are independent things to want
    // varied.
    world_.terrain.strandSeed = opt_.r.seed + 991u;

    // NO MEASURED GROUND: the pins still name their woods on the hashed map.
    if (!world_.terrain.usingDem()) pinSpawnPieces();
    world_.sky.turbidity = opt_.turbidity;
    // THE SCALES GO ON BEFORE THE BUILD, not after. setSun below is what
    // rebuilds the sky, and anything applied to these after it has run is a
    // value the GPU never sees on the offline path -- which never rebuilds
    // again because it never starts the clock.
    if (opt_.moonScaleGiven) world_.sky.moonScale = opt_.moonScale;
    if (opt_.moonKeyGiven) world_.sky.moonKeyScale = opt_.moonKey;

    // AND THE NIGHT LEVEL ON TOP OF THEM, here for the reason the comment
    // above gives: the offline path never rebuilds the sky, so a scale
    // applied after setSun is a scale the GPU never sees. What is captured
    // first is the BASE -- whatever the command line just said -- so
    // --moon-key goes on meaning "the moon at 1.0x" and this stays a master
    // over it rather than a second opinion about it.
    nightLevel_ = maxf(0.0f, opt_.nightBrightness);
    moonKeyBase_ = world_.sky.moonKeyScale;
    world_.sky.moonKeyScale = moonKeyBase_ * nightLevel_;

    // THE PHASE HAS TO BE SET HERE TOO. This is the branch the OFFLINE path
    // takes -- it never starts the clock, so applySun (where the phase
    // normally comes from) never runs and the moon would be stuck full in
    // every --out render however --moon-phase was set.
    world_.sky.setMoonPhase(opt_.moonPhase * Sky::MOON_PERIOD_DAYS);
    world_.sky.setSun(opt_.sunAz, opt_.sunEl);

    // SOMEWHERE NEW EACH TIME, but only in the viewer. --out renders one
    // frame from a named camera and the whole point of it is that the same
    // flags give the same picture, so it keeps the camera it was given.
    v2::loadMark("  terrain: points of interest");
    // THE GENERATED MODELS LOAD BESIDE THE SPAWN SEARCH -- the terrain's
    // flags are final here and the spawn is not one of their inputs. See
    // World::prefetchGenerated. Not on the paths that never build a world.
    if (!opt_.groundStats) world_.prefetchGenerated();
    if ((!opt_.outGiven || opt_.spawnPick) && !opt_.camGiven && !world_.terrain.groundless) chooseSpawn();
    v2::loadMark("  spawn chosen");
    if (opt_.groundStats) { groundStats(); skyStats(); shutdown(0); return; }

    // BEFORE THE MODELS LOAD, because the load is the only moment their
    // voxels exist and it throws them away when it is done.

    auto t0 = std::chrono::steady_clock::now();
    if (!world_.build(getDevice(), ctx)) {
        shutdown(1);
        return;
    }
    // THE SOUND, OPENED ON A TASK FROM HERE (the boot pass, 2026-10-14: 4.3 s of a real launch, every bed and call decoded
    // on the load thread) -- the world's biomes are known now (the desert's wind, the swamp's beds); collected at the
    // old place below, before anything plays. Nothing else touches the sound objects until then.
    if (opt_.soundOn && !opt_.outGiven && !opt_.background)
        audioOpen_ = std::async(std::launch::async, [this] { return openAudio(); });
    std::printf("  models   %.2f s -- %d pines, %d rocks, %d flowers, %d mushrooms, "
                "%d materials\n",
                secondsSince(t0), world_.loadedPines, world_.loadedRocks,
                world_.loadedFlowers, world_.loadedMushrooms, world_.palette.used());
    std::printf("           %.2f M unique tris in %d models at %.0f cm voxels\n",
                world_.uniqueTris / 1e6,
                world_.loadedPines + world_.loadedRocks + world_.loadedFlowers +
                    world_.loadedMushrooms,
                VOXEL_M * 100.0f);
    world_.reportVolumes();
    v2::loadMark("models: read, mesh, BLAS, upload");
    world_.reservePoolForStreaming(ctx);   // no pool growth while you walk -- see World
    v2::loadMark("  tri pool reserved for streaming");
    if (opt_.loadTrace) world_.reportLoad();

    // Fill the ring before the first frame, so nobody sees a hole in the
    // ground while the workers catch up.
    t0 = std::chrono::steady_clock::now();
    const float gy = world_.terrain.heightM(opt_.camX, opt_.camZ);
    // -- ONLY THE INNER DISC BEFORE THE FIRST FRAME (user 2026-09-28: "make
    //    the game load faster. optimize the loading in of the game") -------
    // The whole full-detail disc was meshed and built before anything was
    // drawn: 5.3 s of a 38.7 s warm boot. Its outer half is scenery 200 m
    // and more away, so it goes the far ring's way: prime kBootPrimeR
    // chunks (~200 m, about a quarter of the disc's area), then hand the
    // full radius back and let the rest stream in nearest-first over the
    // first second or two -- the mechanism [G] already uses to hold the
    // ring small while a destination loads (World::setNearRadius).
    // V2_FULL_PRIME restores the old wait, for a capture that needs it.
    constexpr int kBootPrimeR = 8;
    const bool smallPrime = std::getenv("V2_FULL_PRIME") == nullptr;
    if (smallPrime) world_.setNearRadius(kBootPrimeR, false);
    // -- ASKED FOR BELOW THE TRACER, COLLECTED BELOW THE CREATURES (user
    //    2026-09-29: "go ahead and implement everything" -- the boot-time
    //    pass) ---------------------------------------------------------
    // The prime was 4.0 s of this thread waiting while the mesher's workers
    // built the disc. From the GPU systems to the creatures -- the held
    // kit's colours and every animal's frames -- is ~4.5 s of this thread
    // that needs no chunk, so the workers build the ring BESIDE it now and
    // finishRing adopts it at the end. Nothing between the two may expect
    // a resident chunk; the collide probe moved down with the ring for
    // exactly that reason.
    //
    // NOT BEFORE THE TRACER. Asked for here first, the tracer's init --
    // shader programs, 1.4-1.8 s alone -- measured 1.4, 1.8, 2.4, 5.7 and
    // 7.3 s across five boots with the 26 workers beside it, so the ring
    // is asked for just after it (see beginPrime below the tracer).
    const Vec3 primeAt(opt_.camX, gy + opt_.eye, opt_.camZ);
    auto finishRing = [&, t0, primeAt, smallPrime]() {
    world_.finishPrime(primeAt);
    if (smallPrime) world_.setNearRadius(0, true);
    // the ring's churn and a [G] destination's detail and near far ring
    // (7 slabs measured) -- see World::reserveAsHeadroom
    world_.reserveAsHeadroom(512ull << 20);
    std::printf(
        "  world    %.2f s since it was asked for -- %zu chunks of %.1f m resident, %.1f M tris, %zu instances\n",
        secondsSince(t0), world_.chunkCount(), CHUNK_M, world_.residentTris() / 1e6,
        world_.instanceCount());
    // The hive count is only interesting in the birch wood, and printing
    // "0 hives" in the pine one would read as a fault rather than as a
    // species that does not have them.
    // TREES, not pines -- the ring can hold both species at once now, and
    // near a seam it usually does.
    // ...and the FRUIT. It matters only in the oak wood, for the reason the
    // hive count matters only in the birch one -- but it is the one number
    // that says whether the orchard pass ran at all, so it prints beside the
    // rest rather than behind a biome test.
    std::printf("           %zu trees, %zu rocks, %zu flowers, %zu mushrooms,"
                " %zu pinecones, %zu beehives, %zu fruit\n",
                world_.decorCount(0), world_.decorCount(1), world_.decorCount(2),
                world_.decorCount(3), world_.decorCount(4), world_.decorCount(5),
                world_.decorCount(6));
    // ...AND WHERE ONE OF THEM IS. A crop hangs inside a crown and is
    // 40 cm across, so "did the orchard run" is answered by the count and
    // "does it look right" only by standing under one.
    if (world_.decorCount(6)) {
        const Vec3 f = world_.firstFruit();
        std::printf("           first fruit at %.0f, %.0f, %.0f\n",
                    double(f.x), double(f.y), double(f.z));
    }
    // THE RING'S CENTRE, not pos_ -- the player is placed further down and
    // pos_ is still the origin here, which printed "0, 0" from wherever you
    // actually were. opt_ is what the world was built around.
    std::printf("           the %s wood at %.0f, %.0f%s\n",
                world_.terrain.woodName(opt_.camX, opt_.camZ), opt_.camX,
                opt_.camZ, world_.terrain.forced ? " (pinned)" : " -- T, /tp");
    std::printf("           %.0f ms of that was structure building, %.0f of %.0f MB of tri pool used\n",
                world_.buildMs(), double(world_.poolUsedBytes()) / (1024.0 * 1024.0),
                double(world_.poolBytes()) / (1024.0 * 1024.0));
    v2::loadMark("world: the resident ring");
    };

    // -- Streamline: Frame Generation and Reflex -------------------------
    //
    // preInit already ran in main(), before the device existed -- that is
    // the half that has to be early. This half needs the device, so it is
    // here, and it is what asks the driver FEATURE BY FEATURE what this
    // adapter can actually do. Anything it refuses is simply not offered in
    // the menu; a 20-series card upscales but cannot generate frames, and
    // one binary has to be correct on both.
    if (sl_.init(getDevice())) {
        // One line naming each feature, because "Streamline is up" is not
        // the useful fact -- WHICH of these this adapter actually admitted
        // to is. Frame generation is 40-series and up and needs Reflex;
        // super resolution goes back to the 20-series.
        std::printf("  stream   super res %s, frame gen %s, reflex %s\n",
                    sl_.hasSuperResolution() ? "yes" : "no",
                    sl_.hasFrameGeneration() ? "yes" : "no",
                    sl_.hasReflex() ? "yes" : "no");
        // THE PER-FEATURE ANSWERS, which the summary above cannot carry.
        // Streamline distinguishes "this GPU cannot" from "this driver
        // cannot" from "this SDK ships no plugin for it", and only the
        // numeric refusal tells them apart -- which matters the moment you
        // ask whether something like frame warp is reachable at all.
        std::fputs(sl_.featureReport().c_str(), stdout);
    } else if (!opt_.outGiven) {
        std::printf("  stream   unavailable: %s\n", sl_.status().c_str());
    }
    std::fflush(stdout);
    v2::loadMark("  streamline");

    // RTX NEURAL SHADING, ASKED BEFORE THE TRACER IS BUILT.
    //
    // The order here is load-bearing, and it was not at first. The radiance
    // cache lives INSIDE the trace shader, and cooperative vectors do not
    // exist on a D3D12 target below Shader Model 6.10. A tracer compiled
    // without knowing the answer does not quietly lose the cache -- the
    // whole shader fails to compile and the engine dies at startup on an
    // error that mentions nothing about neural anything. So the capability
    // is established first and the tracer is told. See gpu/neural.h.
    //
    // ...AND NOT ON VULKAN (the Vulkan backend for cloud play, 2026-10-17): there the driver offers
    // cooperative vectors (VK_NV_cooperative_vector) that D3D12 on the same card does not (no SM 6.10),
    // so a --vulkan run would trace a different program -- the V2_NRC variant nothing has ever been
    // played on. The two backends render the same picture; V2_VK_NEURAL=1 lets it in for a test.
    const bool neuralAllowed =
        getDevice()->getType() == Falcor::Device::Type::D3D12 || std::getenv("V2_VK_NEURAL") != nullptr;
    if (!neuralAllowed)
        std::printf("  neural   off on Vulkan (as on D3D12 without SM 6.10; V2_VK_NEURAL=1 tries it)\n");
    else if (neural_.init(getDevice()))
        std::printf("  neural   %s\n", neural_.status().c_str());

    else
        std::printf("  neural   unavailable: %s\n", neural_.status().c_str());

    std::fflush(stdout);
    v2::loadMark("  neural shading");

    sharc_.voxelKey = !opt_.sharcHashGrid;
    sharc_.statsOn = opt_.sharcStats;
    if (opt_.sharcStale > 0) sharc_.staleFrames = uint32_t(opt_.sharcStale);
    sharc_.setCapacity(uint32_t(maxi(0, opt_.sharcEntries)));
#if V2_HAS_NRCSDK
    // NVIDIA'S CACHE, AND IT HAS TO COME BEFORE tracer_.init.
    //
    // Whether this is on decides which PROGRAMS the tracer compiles: the
    // NRC buffers only exist in a build that defined V2_NRCSDK. Bring it up
    // afterwards and the host binds five resources the shader never
    // declared -- "No member named 'gNrcQueryPathInfo' found", at the first
    // dispatch rather than at startup.
    if (opt_.nrcSdk) {
        nrcSdk_.enabled = true;
        nrcSdk_.debugMode = opt_.nrcSdkDebug;
        nrcSdk_.maxRadiance = opt_.nrcSdkRadiance;
        if (nrcSdk_.init(getDevice()))
            std::printf("  nrc sdk  %s\n", nrcSdk_.status().c_str());
        else
            std::printf("  nrc sdk  unavailable: %s\n", nrcSdk_.status().c_str());
        std::fflush(stdout);
        if (nrcSdk_.available()) tracer_.setNrcSdk(&nrcSdk_);
        tracer_.nrcSdkResolveDebug = (opt_.nrcSdkDebug == 99);
    }
#endif

    tracer_.init(getDevice(), &world_, neural_.available(), !opt_.sharcHashGrid,
                 !opt_.nrcFreqEncoding);
    // (THE CUMULUS CLOUDS AT EVERY START -- user 2026-12-06: "make sure the cumulus clouds are on by default in voxelbit":
    //  [L]'s "blocky clouds" / [J] flip them for the session only; the saved switch is no longer applied at launch)
    v2::loadMark("  tracer init");
    // THE STREAMED GROUND (world/clipground.h): the DEM and cover read whole,
    // every level built round the spawn, then streamed as the eye moves
    if (opt_.clipOn) {
        std::string cerr;
        // THE MAP STREAMED (world/mapstream.h, user 2026-10-28: "make sure this is being streamed"): its small files into
        // the disk cache, its ground left on the server and read a tile at a time -- the engine pointed at the cache
        if (opt_.mapUrl.empty())
            if (const char *e = std::getenv("V2_MAP_URL")) opt_.mapUrl = e;
        if (!opt_.mapUrl.empty()) {
            std::string local, merr;
            if (mapstream::prepare(opt_.mapUrl, &local, &merr)) opt_.clipDem = local;
            else std::printf("  map      NOT STREAMED: %s -- the installed map instead%c", merr.c_str(), 10);
        }
        std::string cov = opt_.clipDem;
        if (cov.size() > 6 && cov.compare(cov.size() - 6, 6, ".vbdem") == 0) cov.replace(cov.size() - 6, 6, ".vbcov");
        loadPlace(opt_.clipDem);   // (world/place.h: its snow line, desert, home -- before any ground is built)
        // THE NEW WATER'S BEDS before any ground is built (Options::newWater; water.bat's V2_NEW_WATER=1 holds it on)
        if (const char *e = std::getenv("V2_NEW_WATER"); e && std::atoi(e) != 0) opt_.newWater = true;
        ClipGround::setPondTerraces(opt_.newWater, false);
        if (clip_.load(opt_.clipDem, cov, &cerr)) {
            v2::loadMark("  clip: DEM + cover read");
            if (!opt_.camGiven) opt_.camX = opt_.camZ = 0.0f;   // the middle of the data
            // --random-spawn, unless a place was named (blink's restart-in-place resumes
            // you with --cam-x/--cam-z; kebler.bat names its own)
            // ...and otherwise (the launchers' --forest-spawn) WHERE THE LAST SESSION LEFT YOU, or -- the very first
            // session on this map -- THE FIRST SESSION'S SPAWN (user 2026-10-13: "spawn at 541 1030 1203 facing north
            // west. this is the default spawn point on the very first session ... from then on, if the player dies
            // ... its a random spawnpoint"); a death rolls a spot deep in the wood (pickForestSpawn, app_actions)
            if (!opt_.camGiven) {
                // (a developer launch too, since 2026-10-25: "rememer my position when I leave the game" -- its own file;
                //  the very first, or with none, home)
                // ...NO LONGER: A DEVELOPER LAUNCH IS AT /home, every one (user 2026-10-31: "when the player spawns in,
                // make the exact spawn point the same as when the player types /home" -> "Always /home") -- see HomeSpot.
                // The players' build still resumes, below.
                // ...AND EVERY PLAYER'S FIRST LAUNCH ON A MAP IS TOO, new or old (user 2026-11-26: "make sure that all
                // players spawn in this cabin" -- "whether they are new or old" -- "but only on their first log in. after
                // that remember there position when they leave"): voxelbit-cabin-start.txt lists the maps a player has
                // already been started in the cabin on; a map not in it starts there (and is written in), every launch
                // after resumes where the last one left off, as before
                // (the crash-loop guard first: a launch that died in its first seconds is not sent back there -- above)
                const bool diedEarly = opt_.playerSaves && earlyCrashArm(opt_.background);
                // (...EARTH.BAT RESUMES WHERE YOU LEFT IT -- user 2026-11-29: "remember my position on earth.bat": with
                //  V2_RESUME_POS=1 a developer's launch takes its map's line of voxelbit-lastpos-dev.txt, as the players'
                //  build does; /home only with no line. Every other launcher keeps 10-31's "every dev spawn = /home")
                const bool resumeDev = [] {
                    const char *e = std::getenv("V2_RESUME_POS");
                    return e && std::atoi(e) != 0;
                }();
                // (...THE ONE-TIME RESET FIRST -- user 2026-12-02: "clear everyones inventory and spawn them in the cabin":
                //  a launch that has not had kSpawnResetGen yet starts at /home, the cabin, whatever it saved; its kit is
                //  emptied below. Never a headless run's)
                if (resetOwedAt(opt_)) {
                    if (!pickHomeSpawn()) pickForestSpawn();
                } else if (!opt_.playerSaves && resumeDev && resumeLastPos()) {
                } else if (!opt_.playerSaves && pickHomeSpawn()) {
                } else if (diedEarly) {
                    pickForestSpawn();
                } else if (opt_.playerSaves && firstCabinStart(place().name, opt_.background) && pickHomeSpawn()) {
                } else if (opt_.randomSpawn) {
                    // (...but a place's OWN home on its very first launch -- user 2026-10-29, the Maroon Bells: "that
                    //  intial view is so important": the launchers' --forest-spawn dropped a new map's first session in
                    //  a random wood, not on the view its home was fitted to)
                    // (...or the home YOU set -- /sethome, user 2026-10-30)
                    if (!resumeLastPos() && !((place().home || setHome().on) && pickFirstSpawn(/*exact=*/true))) pickRandomSpawn();
                } else if (!resumeLastPos()) {
                    // (the players' build: the shipped cabin, since 2026-11-01 -- "I dont see a cabin on spawn")
                    if (!(opt_.playerSaves && pickHomeSpawn()) && !pickFirstSpawn(/*exact=*/true)) pickForestSpawn();
                }
            }
            // V2_SPAWN_AIR=<m>: a TEST knob -- start that high over the ground instead
            if (const char *e = std::getenv("V2_SPAWN_AIR")) spawnAir_ = float(std::atof(e));
            const Vec3 eye(opt_.camX, clip_.topAt(opt_.camX, opt_.camZ) + spawnAir_, opt_.camZ);
            // THE TREES: the strip's lidar crowns (x, z in the DEM's sample grid, so
            // world = file - (w - 1) / 2, the DEM being centred on 0), by region -- their
            // records read BEFORE the clipmap's first build (2026-10-11): the coarse levels
            // stand the far forest up from the same crowns (ClipGround::canopyOf)
            bool treesLoaded = false;
            {
                std::string tp = opt_.clipDem, terr;
                if (tp.size() > 6 && tp.compare(tp.size() - 6, 6, ".vbdem") == 0) tp.replace(tp.size() - 6, 6, ".vbtrees");
                const double ox = -0.5 * (double(clip_.demTiles().w0) - 1.0), oz = -0.5 * (double(clip_.demTiles().h0) - 1.0);
                // ...AND THE LIDAR SHRUBS beside them (<name>.vbshrubs), first: their
                // slots lead the band (TreeStream::loadShrubs)
                trees_.enableFlowers();   // v1.6's flowers: their slots lead the band
                trees_.setStreamCenter(double(opt_.camX) + clip_.originX, double(opt_.camZ) + clip_.originZ);   // (a streamed map: its squares round the spawn first)
                if (!std::getenv("V2_NO_TREES") && !std::getenv("V2_NO_SHRUBS")) {
                    std::string sp = tp, serr;
                    sp.replace(sp.size() - 8, 8, ".vbshrubs");
                    if (!trees_.loadShrubs(sp, ox, oz, &serr)) std::printf("  shrubs   OFF: %s\n", serr.c_str());
                }
                if (!std::getenv("V2_NO_TREES") && trees_.load(tp, ox, oz, &terr)) {
                    treesLoaded = true;
                    // ...AND THE BOULDERS AS BODIES (tools/rock2boulders: <name>.vbboulders, already in
                    // world metres) -- ClipGround then raises only the outcrops (see bodyTopVox)
                    if (ClipGround::bouldersOn()) {
                        std::string bp = tp, berr;
                        bp.replace(bp.size() - 8, 8, ".vbboulders");
                        if (std::filesystem::exists(bp) && trees_.loadRocks(bp, &berr)) {
                            clip_.bodyTopVox = [this](double wx, double wz) { return trees_.rockTopVox(wx, wz); };
                            // ...A COLUMN ANY CORNER OF WHICH A BOULDER COVERS: the lidar's boulders stand off the 10 cm grid,
                            // so a column whose middle missed the stone still reached 5 cm into it -- and a floor box there
                            // held a rock's cut-off top 3 cm up (/rockcut, 27 boxes into it)
                            clip_.walkBaseVox = [this](double wx, double wz) { return trees_.rockBaseVox(wx, wz, /*workedOnly=*/true); };
                            clip_.bodyBaseVox = [this](double wx, double wz) {
                                constexpr double e = 0.049;
                                return std::min(std::min(trees_.rockBaseVox(wx - e, wz - e), trees_.rockBaseVox(wx + e, wz - e)),
                                                std::min(trees_.rockBaseVox(wx - e, wz + e), trees_.rockBaseVox(wx + e, wz + e)));
                            };
                        } else if (!berr.empty())
                            std::printf("  rocks    bodies OFF: %s\n", berr.c_str());
                    }
                    // ...AND THE FLY AGARICS under the conifers (their slots end the band: after the rocks)
                    // ...AND v1.6's BEEHIVES in their layer, on the aspens and a few tall conifers (the bees' homes)
                    // (neither in a songbirds' place -- the Grand Canyon is no pine wood, user 2026-10-30 "take all of the
                    //  pine forest life out of the canyons" -> "go for it": the mushrooms; its bees are already gone)
                    if (!place().songbirdsOnly && !place().sonoranLife) {   // (nor in the Superstitions: no mushrooms, no hives)
                        trees_.enableMushrooms(v2::asset("game/assets/foilage/amanita"));
                        trees_.enableHives(v2::asset("game/assets/decoration/beehive.vox"));
                    }
                    trees_.enableCarrots(v2::asset("game/assets/culinary/carrot.vox"));   // (user 2026-10-20: patches of 3-7)
                    trees_.enableVeg(TreeStream::kVegOnion, v2::asset("game/assets/culinary/onion.vox"));   // ...and onions
                    // ...AND SPIDER WEBS on a few trees, the user's spider on each hub (the way to get string)
                    trees_.enableWebs(v2::asset("game/assets/life/spider.vox"));
                    // EVERY MODEL GROWN ON A WORKER FROM HERE (the 3D loading screen pass, user 2026-10-14): the
                    // pines, aspens, shrubs, boulders, flowers, mushrooms, the hive and the web grow while the
                    // ground's levels build below -- loadModels puts them in the world further down, unchanged
                    {   // (no peak in the snow: no peak-snow copies of the trees -- TreeStream::noPeakSnow)
                        const float top = clip_.ok ? clip_.mapMaxAsl() : 1e9f;
                        trees_.noPeakSnow = top < place().snowLineAsl - 150.0f;
                        std::printf("  trees    the map's highest ground %.0f m, the snow line %.0f m -- %s\n", double(top),
                                    double(place().snowLineAsl), trees_.noPeakSnow ? "no peak-snow tree copies" : "peak-snow copies grown");
                    }
                    treeGen_ = std::async(std::launch::async, [this] { return trees_.generateModels(); });
                    clip_.canopyCrowns = [this](double x0, double z0, double x1, double z1, std::vector<CanopyCrown> *out) {
                        trees_.canopyIn(x0, z0, x1, z1, out);
                    };
                    // THE CROWNS' COVER FOR THE FLOOR (the ecological floor, 2026-11-17): litter under the lidar's crowns,
                    // a meadow's floor in the open -- every map whose crowns are all here (TreeStream's own far-ground
                    // cover is the same test: none for a map streamed in sections)
                    if (trees_.coverW_ > 0) clip_.buildCrownCover();
                } else if (!terr.empty()) {
                    std::printf("  trees    OFF: %s\n", terr.c_str());
                }
            }
            v2::loadMark("  trees / shrubs / rocks: index files");
            // the first build already as [L]'s WORLD box has it (grass blades, the lakes)
            clip_.showStrands = opt_.showGrass, clip_.showWater = opt_.showWater;
            // (beginStart + finishStart -- run back to back: overlapping the levels with the trees' models below was
            // measured 2026-10-14 and LOST 0.3 s, both wanting every core)
            clip_.beginStart(getDevice(), eye);
            clip_.finishStart(ctx);
            v2::loadMark("  clip: levels built");
            tracer_.ground = &clip_;
            tracer_.graniteSoil = opt_.graniteSoil;   // --granite (Lake Tahoe)
            // THE GROUND MESH (world/groundmesh.h): V2_NO_GMESH=1 leaves every ray on the columns
            gmesh_.dropLakes = !opt_.showWater;   // [L]'s WORLD box: a drained lake's mesh under its bed
            gmesh_.drainedDepth = [this](const DemTiles::View &v, double x0, double z0, double x1, double z1) {
                return clip_.drainedDepthOver(v, x0, z0, x1, z1);   // ...as deep as the columns dig it
            };
            if (!std::getenv("V2_NO_GMESH") && gmesh_.init(getDevice(), ctx, clip_.demTilesForMesh()))
                tracer_.groundMeshVerts = gmesh_.verts;
            // WHAT THE PLAYER DIGS (step 6, in memory only): World::dig -> the clipmap's
            // edit layer, which tells the ground mesh to redo the tiles over it
            world_.groundDig = [this](const Vec3 &p, int r) { return clip_.dig(p, r); };
            world_.groundTill = [this](const Vec3 &p, int r) { return clip_.till(p, r); };     // the hoe
            world_.groundPlant = [this](const Vec3 &p, int r, bool keep) { return clip_.plant(p, r, keep); };   // ...and the seeds
            world_.groundTillRevert = [this](std::vector<Vec3> *seeds) {   // ...and turned earth growing back, its grass too
                static std::vector<uint64_t> keys;
                keys.clear();
                clip_.tillRevert(seeds, &keys);
                if (!keys.empty()) trees_.grassRestore(keys);
            };
            clip_.onEdit = [this](double x0, double z0, double x1, double z1) { gmesh_.invalidate(x0, z0, x1, z1); };
            gmesh_.editLow = [this](double x0, double z0, double x1, double z1) { return clip_.editLowM(x0, z0, x1, z1); };
            gmesh_.shoreLow = [this](double x0, double z0, double x1, double z1) { return clip_.shoreLowM(x0, z0, x1, z1); };
            // THE DOME: the data's middle (world 0, 0), at its lowest ground
            if (opt_.domeRadius > 0.0f) {
                domeWX_ = 0.0;
                domeWY_ = double(clip_.demTiles().plainM);
                domeWZ_ = 0.0;
                // hexagons ~R/15 across (user 2026-10-10: "double the size of the dome
                // hexagons" -- they were R/30), so the far wall reads as a net, not a sheet
                tracer_.domeStyle.x = std::max(80.0f, opt_.domeRadius / 15.0f);
                std::printf("  dome     %.0f m radius round world (0, %.0f, 0), hexagons %.0f m\n", double(opt_.domeRadius),
                            domeWY_, double(tracer_.domeStyle.x));
            }
            // ...AND IT IS SOLID: every height question the walk, the rounds and the
            // arrows ask goes to it (VoxelTerrain::groundTopVox)
            world_.terrain.groundTopVox = [this](int i, int j) { return clip_.topVox(i, j); };
            // ...and a loose body's: the same less the boulders' tops (the bodies' windows hold the boulders)
            if (!std::getenv("V2_WINDOW_NO_ROCKS")) {   // (the old way, for /chiptest's A/B)
                world_.terrain.bodyGroundTopVox = [this](int i, int j) { return clip_.bareTopVox(i, j); };
                // ...and the floors the walk has that the world does not -- the mushrooms (ForestApp::bodyFloorSolids)
                world_.terrain.bodyFloorSolids = [this](const Vec3 &c, float r, std::vector<Solid> *out) { bodyFloorSolids(c, r, out); };
                world_.terrain.boulderBaseNear = [this](int i, int j, int rVox) {
                    if (!trees_.ok) return INT_MAX;
                    return trees_.rockBaseNear(clip_.originX + (double(i) + 0.5) * VOXEL_M, clip_.originZ + (double(j) + 0.5) * VOXEL_M,
                                               (double(rVox) + 0.5) * VOXEL_M);
                };
                world_.terrain.underBoulder = [this](int i, int j) {   // (any corner: see clip_.bodyBaseVox)
                    return trees_.ok && clip_.bodyBaseVox &&
                           clip_.bodyBaseVox(clip_.originX + (double(i) + 0.5) * VOXEL_M, clip_.originZ + (double(j) + 0.5) * VOXEL_M) != INT_MAX;
                };
            }
            world_.terrain.lakeTopVox = [this](int i, int j) {
                const int v = clip_.lakeTopVox(i, j);
                return v == ClipGround::kNoLake ? VoxelTerrain::kNoWaterVox : v;
            };
            // THE SPARK, EMBER, SMOKE AND GLOW COLOURS BEFORE ANY STREAMED MODEL (user 2026-10-11:
            // "you seemed to have changed the spark voxel property. restore them"): the reservation
            // below (see World::reserveBehaviourMaterials -- "minting them HERE, before the band, is
            // what fixes it") ran AFTER TreeStream's models, and once the wood grew 58 procedural
            // mushrooms the palette was full by then -- the reservation came back 237/242/191/238,
            // smoke sharing an id deep in the wood, where at 19:11 it was 245/246/247/248. Reserved
            // here, first, nothing streamed can take them; the later call is then skipped.
            if (treesLoaded && v2::World::exactModels()) {
                const std::array<uint8_t, 4> behEarly[] = {
                    {v2::kSparkCand[4][0], v2::kSparkCand[4][1], v2::kSparkCand[4][2], 255},
                    {v2::kSparkRedCand[4][0], v2::kSparkRedCand[4][1], v2::kSparkRedCand[4][2], 255},
                    {v2::kSmokeCand[4][0], v2::kSmokeCand[4][1], v2::kSmokeCand[4][2], 255},
                    {v2::kGlowRgb[0], v2::kGlowRgb[1], v2::kGlowRgb[2], 255},
                    {v2::kNightEyeGreenRgb[0], v2::kNightEyeGreenRgb[1], v2::kNightEyeGreenRgb[2], 255},   // the night eyes
                    {v2::kAfterburnerBlueRgb[0], v2::kAfterburnerBlueRgb[1], v2::kAfterburnerBlueRgb[2], 255},   // the jet's afterburner
                    {v2::kCarGlassRgb[0], v2::kCarGlassRgb[1], v2::kCarGlassRgb[2], 255},   // the car's windows
                    {v2::kCarFrontLightRgb[0], v2::kCarFrontLightRgb[1], v2::kCarFrontLightRgb[2], 255},   // the car's front lights
                    {v2::kCarTailLightRgb[0], v2::kCarTailLightRgb[1], v2::kCarTailLightRgb[2], 255},      // ...and its tail lights
                {v2::kBloodRgb[0], v2::kBloodRgb[1], v2::kBloodRgb[2], 255},                           // the blood (no light)
                {v2::kFlameOrangeRgb[0], v2::kFlameOrangeRgb[1], v2::kFlameOrangeRgb[2], 255},             // the campfire flame's orange
                {v2::kFlameDarkOrangeRgb[0], v2::kFlameDarkOrangeRgb[1], v2::kFlameDarkOrangeRgb[2], 255},     // ...and its dark orange top
                };
                world_.reserveBehaviourMaterials(behEarly, 12);
                std::printf("  reserve  spark %u  ember %u  smoke %u  glow %u  (exact minting, before the streamed models)\n",
                            unsigned(world_.behaviourMtl(0)), unsigned(world_.behaviourMtl(1)),
                            unsigned(world_.behaviourMtl(2)), unsigned(world_.behaviourMtl(3)));
            }
            // ...AND THE FIRST-PERSON HAND'S COLOURS (user 2026-10-12: "the hand is still missing voxels ... missing
            // the cyan voxels"): a held model gets almost no private room in a full palette and its sleeve's cyans
            // came back AIR -- so the bare arm's handful (bareArmVox caps them) are minted HERE, exactly as
            // addHeldVox will ask for them, before the streamed models fill the table
            if (treesLoaded) {
                VoxModel arm;
                if (bareArmVox(asset("game/assets/player"), &arm)) {
                    std::vector<uint8_t> seen(256, 0);
                    for (uint8_t v : arm.m) seen[v] = 1;
                    int n = 0;
                    for (int e = 1; e < 256; ++e)
                        if (seen[size_t(e)] && world_.palette.forModelColor(arm.pal[size_t(e) - 1], /*conifer=*/false,
                                                                            /*exact=*/true, 0, false) != v2::mat::AIR)
                            ++n;
                    std::printf("  reserve  %d colour(s) for the first-person hand\n", n);
                }
                // ...AND THE HELD COMPASS'S (2026-10-25: the Sierra's new trees and shrubs filled the table and five
                // needles came back with a colour AIR -- "PALETTE FULL" at load): its needles and gold, the same way
                std::vector<VoxModel> cm;
                std::vector<uint8_t> seq;
                float pivot[3] = {};
                std::string cerr2;
                if (compassVoxModels(&cm, &seq, pivot, &cerr2)) {
                    std::vector<uint8_t> seen(256, 0);
                    for (const VoxModel &m : cm)
                        for (uint8_t v : m.m) seen[v] = 1;
                    int n = 0;
                    for (int e = 1; e < 256; ++e)
                        if (seen[size_t(e)] && world_.palette.forModelColor(cm[0].pal[size_t(e) - 1], /*conifer=*/false,
                                                                            /*exact=*/true, 0, false) != v2::mat::AIR)
                            ++n;
                    std::printf("  reserve  %d colour(s) for the held compass\n", n);
                }
                // ...AND THE FLINT AND STEEL'S (2026-10-26), for the compass's reason
                std::vector<VoxModel> ff;
                if (flintSteelFrames(&ff) && !ff.empty()) {
                    std::vector<uint8_t> seen(256, 0);
                    for (const VoxModel &m : ff)
                        for (uint8_t v : m.m) seen[v] = 1;
                    int n = 0;
                    for (int e = 1; e < 256; ++e)
                        if (seen[size_t(e)] && world_.palette.forModelColor(ff[0].pal[size_t(e) - 1], /*conifer=*/false,
                                                                            /*exact=*/true, 0, false) != v2::mat::AIR)
                            ++n;
                    std::printf("  reserve  %d colour(s) for the flint and steel\n", n);
                }
                // ...AND THE CAVE'S POLISHED AMETHYST (2026-10-27): its three colours get entries of their own at the cave's
                // load (ForestApp::loadCaves) -- by which time the wood had filled the table ("0 of 3")
                if (!opt_.playerBuild && opt_.clipDem.find("tahoe") != std::string::npos) {
                    int n = 0;
                    for (const auto &c : cave::kAmethystRgb)
                        n += world_.palette.forModelColor({c[0], c[1], c[2], 255}, /*conifer=*/false, /*exact=*/true, 0, false) != v2::mat::AIR;
                    for (int k = 1; k < 3; ++k)   // (and the diamond ore's two gem colours, 2026-10-28)
                        n += world_.palette.forModelColor({cave::kDiamondRgb[k][0], cave::kDiamondRgb[k][1], cave::kDiamondRgb[k][2], 255},
                                                          /*conifer=*/false, /*exact=*/true, 0, false) != v2::mat::AIR;
                    std::printf("  reserve  %d colour(s) for the cave's amethyst and diamonds\n", n);
                }
            }
            // ...AND THE DIAMONDS' CYAN GLOW, every launch (user 2026-10-28: "make the squares emmisve cyan like the
            // diamonds" -- the menus' empty squares wear it too): minted at the cave's load it found the table full
            // ("no palette room") and the diamonds' tips stayed plain; here there is still room (diamondGlowMtl)
            std::printf("  reserve  the diamonds' cyan glow: %u\n", unsigned(diamondGlowMtl()));
            v2::loadMark("  ground mesh, reserves");
            // ...their models, and the first regions round the eye on the streamed ground
            if (treesLoaded) {
                TreeStream::ModelGen gen = treeGen_.valid() ? treeGen_.get() : trees_.generateModels();
                v2::loadMark("    trees: the grown models in hand (waited for the worker)");
                // THE 3D FINISH (see bootLoading_): the models a few milliseconds a frame, behind the voxel loading bar
                // over the spawn -- OFF since the video loading screen (user 2026-10-14: "just use the video on the
                // desktop as the loading screen"): the splash plays it until every model is in. V2_BOOT3D=1 brings it back.
                const char *b3 = std::getenv("V2_BOOT3D");
                const bool boot3d = b3 && std::atoi(b3) != 0;
                if (boot3d) {
                    trees_.beginModels(world_, std::move(gen));
                    bootLoading_ = true;
                } else {
                    // THE CAVES' GLOWS MINTED FIRST (user 2026-11-29: "theres 2 shadows of the person" -- "I think its a
                    // seashell"): the shader lights a hit by its MATERIAL ID alone, and a model's private table reuses the
                    // shared ids that are not lights (privateModelEntry skips setNoShare's). The amethyst's violet and the
                    // diamonds' cyan were minted when the caves first set up -- AFTER the wood's models had their private
                    // ids -- so the purple seashell's private id became the amethyst's light: it glowed on the beach and
                    // threw a second shadow of you. Minted here, before any model, they are lights every table steps round
                    if (!caveAmethystMtl_) {
                        const uint8_t aid = world_.palette.forModelColor(
                            {cave::kAmethystGlowRgb[0], cave::kAmethystGlowRgb[1], cave::kAmethystGlowRgb[2], 255}, false, true);
                        if (aid != mat::AIR && tracer_.addEmitter(aid, Vec3(1.6f, 0.75f, 3.2f))) {
                            world_.noteHeldMtl(aid);
                            world_.palette.setNoShare(aid);
                            world_.uploadMaterials();
                            caveAmethystMtl_ = aid;
                        }
                    }
                    diamondGlowMtl();
                    trees_.loadModels(world_, std::move(gen));
                    trees_.reserveSnowRoom(world_);   // (the snow's copies' triangles, kept now -- no growth when it snows)
                    v2::loadMark("  tree models + kits");
                    trees_.update(clip_, eye, world_);
                }
                // ...and in every body's physics window (World::appendStreamTreeBoxes)
                // ...AND THE BOULDERS, BY THE SAME RULE (user 2026-10-13: "the chunking mechanics should be
                // consistent across the entire game. for example, the chunks when hit by hand, just fall through"):
                // a chip off a rock fell through the rock -- its window held the trunks and the ground, no stone
                v2::loadMark("  first regions");
                world_.streamTrees.solidsNear = [this](const Vec3 &c, float reach, std::vector<Solid> *out) {
                    trees_.trunksNear(clip_.originX + c.x, clip_.originZ + c.z, reach, clip_.originX, clip_.originZ,
                                      clip_.datumY, out);
                    static const bool noRocks = std::getenv("V2_WINDOW_NO_ROCKS") != nullptr;   // the old way, for an A/B (/chiptest)
                    if (!noRocks)
                        trees_.rocksNear(clip_.originX + double(c.x), clip_.originZ + double(c.z), reach, clip_.originX,
                                         clip_.originZ, clip_.datumY, out);
                };
                // ...AND THE BUSHES AND MUSHROOMS (user 2026-10-19: "the chunking system should be the same across the game")
                world_.streamTrees.plantsNear = [this](const Vec3 &c, float reach, std::vector<Solid> *out) {
                    static const bool noPlants = std::getenv("V2_WINDOW_NO_PLANTS") != nullptr;   // the old way, for an A/B
                    if (!noPlants)
                        trees_.shrubsNear(clip_.originX + double(c.x), clip_.originZ + double(c.z), reach, clip_.originX, clip_.originZ, out);
                };
            }
            clip_.finishStart(ctx);   // (idempotent: the levels in, if the trees' branch did not already)
            // THE HAZE ENDS WHERE THE GROUND DOES -- the clipmap's coarsest level,
            // 26 km out -- not where the old chunk ring did (~276 m): from 600 m
            // up that faded every hillside past the ring into the sky colour
            if (opt_.r.aerialSigma > 0.0f)
                opt_.r.farEdge = std::max(opt_.r.farEdge, 0.5f * float(ClipGround::kN) * ClipGround::cellM(ClipGround::kLevels - 1));
            // ...AND COLORADO-CLEAR AIR (2026-10-10): 1e-4 a metre was tuned for v1.6's
            // 768 m views and washed a 10 km valley 63% to sky; 3e-5 is ~130 km of
            // visibility -- ridges crisp at 10 km, softening by 30, as high dry air is
            if (opt_.r.aerialSigma > 0.0f) opt_.r.aerialSigma = 3.0e-5f;
            // THE BARE GROUND'S OWN COLOURS. A cover with an 8-colour ramp is geobake's
            // PHOTOGRAPH palette (2026-10-10) -- canopy greens and display-bright tans --
            // which the shader leans each column toward itself; under it the soil and the
            // stone keep natural Rockies colours, granite greys and soil browns, at the
            // brightness real ground has (the photo palette as the stone drew it near white)
            if (clip_.rampCount == 8) {
                static const uint8_t kRockies[30] = {0x6b, 0x56, 0x40, 0x5c, 0x4a, 0x38, 0x7a, 0x64, 0x50, 0x4e, 0x3f, 0x30,
                                                     0x8a, 0x88, 0x80, 0x7a, 0x78, 0x72, 0x9a, 0x96, 0x8c, 0x6e, 0x6c, 0x66,
                                                     0xa0, 0x9c, 0x92, 0x5e, 0x5c, 0x58};
                world_.palette.fillBareGround(kRockies, 10);
            } else {
                world_.palette.fillBareGround(clip_.ramp, clip_.rampCount);
            }
            world_.uploadMaterials();
        } else {
            std::printf("  clip     OFF: %s\n", cerr.c_str());
        }
    }
    v2::loadMark("terrain, DEM and cover");
    // THE RING, ASKED FOR NOW -- see finishRing above for why here.
    world_.beginPrime(primeAt);
    v2::loadMark("world: the ring asked for (built beside what follows)");
    makeCrosshair();
    makeVitalsPasses();   // the two bars and the death curtain
    v2::loadMark("screen passes built");

    // A denoiser that takes the program down when a driver is old is worse
    // than no denoiser, so this is allowed to fail and say so. Everything
    // below carries on with the accumulator.
    // THE DLSS MODE PER CARD (user 2026-10-11: "ultra performance by default for
    // 4000 series cards. for 5000 series card, default it to performance"): an
    // RTX 50 or newer opens in Performance, everything else stays on the Options
    // default, Ultra Performance. A --dlss or a saved [Y] pick is left as given.
    const int rtxGen = rtxGeneration(getDevice()->getInfo().adapterName);
    if (!opt_.dlssQualityGiven && rtxGen >= 50) {
        opt_.dlssQuality = DlssQuality::Performance;
        std::printf("  dlss     RTX %d-series: performance by default\n", rtxGen);
    }
    // AMD FSR IN ITS PLACE (render/fsr.h -- the RX 7600 version, user 2026-11-07, and the one game for both cards):
    // --fsr asks for it even on an RTX; otherwise it is what a card without Ray Reconstruction gets (below).
    const bool wantedReconstruction = opt_.dlss && !opt_.outGiven;
    if (opt_.fsr == 1) opt_.dlss = false;
    if (opt_.dlss && !opt_.outGiven) {
        if (dlss_.init(getDevice(), Falcor::getRuntimeDirectory())) {
            std::printf("  dlss     ray reconstruction ready, %s\n",
                        dlssQualityName(opt_.dlssQuality));
        } else {
            std::printf("  dlss     unavailable: %s\n"
                        "           falling back to %s\n",
                        dlss_.status().c_str(), opt_.fsr == 0 ? "accumulation" : "AMD FSR");
            opt_.dlss = false;
        }
        std::fflush(stdout);
    }
    if (wantedReconstruction && !opt_.dlss && opt_.fsr != 0) {
        useFsr_ = fsr_.init(getDevice(), Falcor::getRuntimeDirectory());
        if (useFsr_)
            std::printf("  fsr      %s, %s (an upscaler, not a denoiser)\n", fsr_.status().c_str(),
                        dlssQualityName(opt_.dlssQuality));
        else
            std::printf("  fsr      unavailable: %s\n           falling back to accumulation\n", fsr_.status().c_str());
        std::fflush(stdout);
    }
    // AMD FRAME GENERATION, when main() got AMD's swap chain made (fsrfg -- render/fsr.h)
    if (fsrfg::swapchainReady()) {
        const Falcor::uint2 win{getWindow() ? getWindow()->getClientAreaSize().x : 1920u,
                                getWindow() ? getWindow()->getClientAreaSize().y : 1080u};
        if (fsrfg::init(getDevice(), win))
            std::printf("  fsr fg   %s (2x while [Y]'s frame generation is on)\n", fsrfg::status().c_str());
        else
            std::printf("  fsr fg   unavailable: %s\n", fsrfg::status().c_str());
        std::fflush(stdout);
    }

    // WHICH STREAMLINE MODULES ACTUALLY LOADED. The interposer reports
    // itself available long before its plugins are in memory, so this is
    // the difference between "Streamline is up" and "the thing that
    // generates frames is up".
    if (opt_.stats)
        std::printf("%s", Streamline::moduleReport().c_str());

    // FRAME GENERATION HAS TO BE PRIMED HERE, and leaving it out is why the
    // tagging never ran: the per-frame block is guarded on
    // frameGeneration() != Off, and nothing else ever moved it off Off, so
    // the guard was false forever and DLSS-G reported "nothing tagged yet"
    // while cheerfully claiming to be available.
    //
    // The sizes are a guess at this point -- the tracer has not been sized,
    // and under DLSS the traced size is the SDK's choice -- so the frame
    // loop re-applies them the first time the real ones are known.
    // 4x WHERE THE CARD CAN (user 2026-10-04: "4x on 5000 series cards"):
    // asked of DLSS-G, not of the adapter's name -- maxGeneratedFrames is 3
    // on an RTX 50 (multi-frame generation) and 1 on an RTX 40. Only the
    // default is raised; an --fg on the command line is left as given.
    // ...OR THE ADAPTER'S NAME SAYS RTX 50 (2026-10-11, user: "make sure 5000 series
    // cards utilize 4x frame gen by default"). The DLSS-G query is the better witness
    // but it is asked here, before the first present, and never seen on a real RTX
    // 50 -- if it comes back short there, the name still gets 4x. A 4x DLSS-G cannot
    // do is clamped by DLSS-G, not refused (seen on the 4070 with --fg 4x) -- and
    // should one ever be refused, the default steps back to 2x below rather than
    // leaving frame generation off.
    // ...THE DEFAULT IS 3x NOW (user 2026-10-30, see Options::frameGen), and DLSS-G's own witness only counts on a card
    // whose name does not say: this PC's RTX 4070 reports 6x through the MFG Unlock addon, and stays on 3x.
    // ...AND 6x SINCE 2026-11-14 (user: "make 6x frame gen the default"): nothing raised any more -- the 4x raise for an
    // RTX 50 would now LOWER it; DLSS-G clamps 6x to what the card does, and a refused default still steps back to 2x
    const bool fgDefault = !opt_.frameGenGiven && opt_.frameGen == FrameGen::On6x;
    // ...BUT 2x ON YOSEMITE UNDER 12 GB (user 2026-11-18: "game crashed" -- the place switch to Yosemite died on its first
    // present inside DLSS-G's own model DLL, a read of 0x18 / 0x98: a null pointer in NVIDIA's code, the same fault as on
    // 11-15 and 11-17. Yosemite already runs over the 4070's ~9.8 GB budget (fg-off-when-vram-over-budget), and 6x asks
    // DLSS-G for the most frame buffers. The default only -- an --fg given is kept; V2_FG_FULL=1 keeps 6x there too)
    {
        const bool yosemite = opt_.clipDem.find("yos") != std::string::npos;
        float vramUse = 0.0f, vramGB = 0.0f;
        vramNow(&vramUse, &vramGB);
        if (fgDefault && yosemite && vramGB > 0.0f && vramGB < 12.0f && !std::getenv("V2_FG_FULL")) {
            opt_.frameGen = FrameGen::On2x;
            std::printf("  sl       frame generation 2x on this map (%.1f GB of video memory -- Yosemite asks more of it)\n",
                        double(vramGB));
        }
    }
    if (opt_.frameGen != FrameGen::Off) {
        if (sl_.hasFrameGeneration()) {
            const uint2 out{uint32_t(opt_.r.width), uint32_t(opt_.r.height)};
            bool ok = sl_.setFrameGeneration(opt_.frameGen, out, out);
            if (!ok && fgDefault) {
                std::printf("  sl       %s refused (%s) -- back to 2x\n", frameGenName(opt_.frameGen), sl_.status().c_str());
                opt_.frameGen = FrameGen::On2x;
                ok = sl_.setFrameGeneration(opt_.frameGen, out, out);
            }
            if (ok)
                std::printf("  sl       frame generation %s\n",
                            frameGenName(opt_.frameGen));
            else
                std::printf("  sl       frame generation refused: %s\n",
                            sl_.status().c_str());
        } else {
            std::printf("  sl       frame generation asked for but unavailable\n");
        }
        std::fflush(stdout);
    }

    // RTX MEGA GEOMETRY, asked of the driver rather than guessed from the
    // adapter name.
    // THE SELF TEST IS OPT-IN, and that is not caution for its own sake:
    // it currently REMOVES THE DEVICE. The capability query is sound and
    // costs nothing, so it still runs; actually issuing a cluster build is
    // behind --cluster-test until the descriptor bug is found. An engine
    // that cannot start is worse than one without clusters.
    clusters_.setBisect(opt_.clusterTest);
    if (clusters_.init(getDevice()) && (!opt_.clusterTest || clusters_.selfTest(ctx)))
        std::printf("  clusters %s%s\n", clusters_.status().c_str(),
                    opt_.clusterTest ? " -- self test passed" : " (build path untested)");
    else
        std::printf("  clusters unavailable: %s\n", clusters_.status().c_str());
    // -- WHAT CARD THIS IS, AND WHETHER IT HAS THE ROOM ------------------
    //
    // (user 2026-09-17: "when booting up the game, can you detect for the
    //  gpu that the player has if you dont already do this already.")
    //
    // MOSTLY, ALREADY, AND IN MORE DETAIL THAN A NAME. main.cpp prints the
    // adapter and its API before this report starts, and the eight lines
    // above it are the real answer to "what can this machine do": DLSS
    // super resolution, frame generation and Reflex, SM 6.10 and
    // cooperative vectors for the neural path, cluster operations, the
    // PhysX solver, CUDA interop and RTXGI. Each says available or says WHY
    // not, which is the part a name cannot tell you.
    //
    // WHAT WAS MISSING IS THE MEMORY, and on this engine that is the number
    // that decides whether it runs. v2 holds ~7 GB of VRAM with the world
    // resident -- 114 MB of model volumes, a 67 M triangle ring and its
    // structures -- so a card's capacity is not a detail, and Falcor's
    // Device::Info carries only a name. DXGI has it, and the native handle
    // is already reached for two lines up in clusters.h for NVAPI.
    //
    // REPORTED, NOT ENFORCED. The minimum spec is a 4070 and this does not
    // refuse to start on anything -- a number in the log is what makes a
    // report from a machine nobody here owns readable.
    {
        ID3D12Device *d3d = getDevice()->getNativeHandle().as<ID3D12Device *>();
        IDXGIFactory4 *fac = nullptr;
        IDXGIAdapter3 *ad3 = nullptr;
        DXGI_QUERY_VIDEO_MEMORY_INFO vm{};
        bool got = false;
        if (d3d && SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), (void **)&fac))) {
            IDXGIAdapter1 *ad1 = nullptr;
            const LUID luid = d3d->GetAdapterLuid();
            if (SUCCEEDED(fac->EnumAdapterByLuid(luid, __uuidof(IDXGIAdapter1),
                                                 (void **)&ad1)) && ad1) {
                if (SUCCEEDED(ad1->QueryInterface(__uuidof(IDXGIAdapter3), (void **)&ad3)) &&
                    ad3) {
                    got = SUCCEEDED(ad3->QueryVideoMemoryInfo(
                        0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vm));
                    ad3->Release();
                }
                ad1->Release();
            }
            fac->Release();
        }
        if (got)
            std::printf("  gpu      %s -- %.1f GB of video memory, %.1f GB in use\n",
                        getDevice()->getInfo().adapterName.c_str(),
                        double(vm.Budget) / (1024.0 * 1024.0 * 1024.0),
                        double(vm.CurrentUsage) / (1024.0 * 1024.0 * 1024.0));
        else
            std::printf("  gpu      %s -- video memory unreported by DXGI\n",
                        getDevice()->getInfo().adapterName.c_str());
    }
    if (opt_.clusterTest)
        std::printf("           bisect: %s\n", clusters_.bisectNote().c_str());
        std::printf("           build:  %s\n", clusters_.buildNote().c_str());
    std::fflush(stdout);

    // PHYSX 5. Beside collide.h rather than instead of it -- see
    // physics/physics.h for why the hand-written collision stays.
    if (physics_.init())
        std::printf("  physx    %s\n", physics_.status().c_str());
    else
        std::printf("  physx    unavailable: %s\n", physics_.status().c_str());
    // THE WATERLINE, for buoyancy (core/physrules.h): wood floats.
    physics_.waterY = [this](float x, float z) { return world_.terrain.waterSurfaceAt(x, z); };
    // ...ON THE CLIP GROUND, ITS LAKES AND RIVERS (user 2026-11-15: "floating ... objects float based on material density"):
    // VoxelTerrain::waterSurfaceAt is a stub there -- no water anywhere, so nothing ever floated on a baked map. The water's
    // top is the clip ground's own (lakeTopVox), and a river's current carries what floats (ClipGround::riverFlowAt)
    // (asked when it is: the clip ground may come up after this)
    physics_.waterY = [this](float x, float z) {
        if (!clip_.ok) return world_.terrain.waterSurfaceAt(x, z);
        const int lt = clip_.lakeTopVox(int(std::floor(x / ClipGround::kCell0)), int(std::floor(z / ClipGround::kCell0)));
        if (lt == ClipGround::kNoLake || !clip_.showWater) return -1.0e30f;
        return clip_.datumY + float(lt + 1) * ClipGround::kCell0;
    };
    physics_.waterFlow = [this](float x, float z, float *vx, float *vz) {
        if (!clip_.ok) return false;
        return clip_.riverFlowAt(double(x) + clip_.originX, double(z) + clip_.originZ, vx, vz);
    };
    std::fflush(stdout);

    // CUDA, and whether it really shares memory with the renderer.
    if (cuda_.init(getDevice()))
        std::printf("  cuda     %s\n", cuda_.status().c_str());
    else
        std::printf("  cuda     unavailable: %s\n", cuda_.status().c_str());
    std::fflush(stdout);

    // VOLUMETRIC FOG, replacing the analytic height fog entirely.
    if (opt_.fogAnisoGiven) volfog_.anisotropy = opt_.fogAniso;
    if (opt_.fogAmbientGiven) volfog_.ambient = opt_.fogAmbient;
    if (opt_.fogSkyUnderGiven) volfog_.skyShadow = opt_.fogSkyUnder;
    if (opt_.flareGiven) tracer_.flare = opt_.flare;
    tracer_.blueNoise = opt_.blueNoise;
    tracer_.post().autoExposure = opt_.autoExposure;
    tracer_.post().bloom = opt_.bloom;
    if (opt_.bloomThresholdGiven) tracer_.post().bloomThreshold = opt_.bloomThreshold;
    if (opt_.expKeyGiven) tracer_.post().expKey = opt_.expKey;
    if (opt_.expMinGiven) tracer_.post().expMin = opt_.expMin;
    if (opt_.expMaxGiven) tracer_.post().expMax = opt_.expMax;
    if (volfog_.init(getDevice())) {
        tracer_.setVolFog(&volfog_);
        // THE FOREST SUNBEAMS (V2_FOREST_RAYS=1 -- water.bat, user 2026-12-04, bitclient's sun rays: "how can we get these
        // kind of sun rays in voxelbit?" -> "apply those 4 bulletpoints to water.bat"). Off, nothing here changes:
        //   1. the march: fine even steps over the first V2_RAYS_NEAR (22) m, the usual geometric ones past (volFog 3);
        //   2. the air: V2_RAYS_FOG (0.010 /m) of forest air in the near cascade, measured from the player -- the world's
        //      haze is a datum at sea level, nothing on a map 400 m up -- under a canopy only, faded out at the box's sides;
        //   3. finer near cells: cell0 V2_RAYS_CELL (0.35 m, was 0.75) -- 45 x 17 x 45 m -- its middle V2_RAYS_LIFT (4) m
        //      above the eye, so the shafts are caught on their way down;
        //   (4. no screen-space rays: the shadow ray per cell IS the shaft.) The phase lobe V2_RAYS_ANISO (0.45, forward:
        //      the beams brighten toward the sun -- the slider's own value wins when --fog-aniso is given).
        if (const char *e = std::getenv("V2_FOREST_RAYS"); e && std::atoi(e) != 0) {
            const auto envF = [](const char *n, float d) {
                const char *v = std::getenv(n);
                return v && *v ? float(std::atof(v)) : d;
            };
            tracer_.forestRays = true;
            tracer_.forestRaysNearM = std::clamp(envF("V2_RAYS_NEAR", 22.0f), 2.0f, 60.0f);
            volfog_.raysDensity = std::max(0.0f, envF("V2_RAYS_FOG", 0.010f));
            volfog_.cell0 = std::clamp(envF("V2_RAYS_CELL", 0.35f), 0.1f, 0.75f);
            volfog_.raysLift = envF("V2_RAYS_LIFT", 4.0f);
            if (!opt_.fogAnisoGiven) volfog_.anisotropy = std::clamp(envF("V2_RAYS_ANISO", 0.45f), 0.0f, 0.9f);
            std::printf("  fog      forest sunbeams ON: march fine to %.0f m, air %.4f/m under canopy, near cells %.2f m, "
                        "lift %.1f m, aniso %.2f\n", double(tracer_.forestRaysNearM), double(volfog_.raysDensity),
                        double(volfog_.cell0), double(volfog_.raysLift), double(volfog_.anisotropy));
        }
        std::printf("  fog      volumetric, %s\n", volfog_.status().c_str());
        // THE SWAMP'S GROUND MIST, lying on its floodplain: the 30th
        // percentile of the block's ground on a 50 m grid is the low flats,
        // where the water stands (the bluff is the top of the spread).
        if (const auto *sb = world_.terrain.joinBlock("swamp")) {
            std::vector<float> hs;
            for (float x = sb->x0 + 25.0f; x < sb->x1; x += 50.0f)
                for (float z = -2975.0f; z < 3000.0f; z += 50.0f) hs.push_back(world_.terrain.heightM(x, z));
            if (!hs.empty()) {
                std::nth_element(hs.begin(), hs.begin() + hs.size() * 3 / 10, hs.end());
                const float y = hs[hs.size() * 3 / 10];
                volfog_.setMist(sb->x1, y);
                std::printf("  fog      swamp mist on the water at y %.1f, west of x %.0f\n", double(y), double(sb->x1));
            }
        }
    } else {
        std::printf("  fog      unavailable: %s\n", volfog_.status().c_str());
    }

    // THE CLOUD DECK. Sky.slang is Preetham -- a closed-form clear-sky
    // model with no volume in it anywhere -- so clouds cannot live in the
    // sky function and need a medium of their own. Ported from the WebGPU
    // game in src/render/wgsl/cloudgen.js; see Clouds.slang.
    if (opt_.cloudCutGiven) clouds_.cut = opt_.cloudCut;
    if (opt_.cloudVarGiven) clouds_.regVar = opt_.cloudVar;
    if (opt_.cloudSunGiven) clouds_.sunStrength = opt_.cloudSun;
    if (opt_.cloudMoonKeyGiven) clouds_.moonStrength = opt_.cloudMoonKey;
    // THE MOON SCALES ARE NOT RE-APPLIED HERE, and they used to be. Setting
    // the same value twice from the same flag cannot be seen, so the second
    // copy survived as a no-op -- but it stops being one the moment
    // anything sits between the two, and the night level now does. Left in
    // place it would quietly undo the multiplier on the viewer path while
    // leaving it standing on the offline one, which is the worst of both.
    if (clouds_.init(getDevice())) {
        tracer_.setClouds(&clouds_);
        std::printf("  clouds   %s\n", clouds_.status().c_str());
    } else {
        std::printf("  clouds   unavailable: %s\n", clouds_.status().c_str());
    }
    // THE WAVE SPECTRUM (render/waterwaves.h). Handed over even if its shader
    // failed: the tiles exist, hold no waves, and keep the binding valid.
    {
        const bool ok = waves_.init(getDevice());
        tracer_.setWaves(&waves_);
        std::printf("  waves    %s%s\n", ok ? "" : "unavailable: ", waves_.status().c_str());
    }
    // THE LAKE AS REAL WATER (render/watersim.h): its textures always exist
    {
        const bool ok = sim_.init(getDevice());
        tracer_.setWaterSim(&sim_);
        std::printf("  watersim %s%s\n", ok ? "" : "unavailable: ", sim_.status().c_str());
    }
    // THE POND'S RIPPLES (render/ripplesim.h -- Crest's dynamic waves; water.bat's V2_RIPPLES=1): made only when asked
    if (const char *e = std::getenv("V2_RIPPLES"); e && std::atoi(e) != 0) {
        const bool ok = ripple_.init(getDevice());
        std::printf("  ripples  %s%s\n", ok ? "" : "unavailable: ", ripple_.status().c_str());
    }
    // BLACKWATER EVERYWHERE (V2_BLACKWATER=1 -- water.bat's beaver pond, user 2026-11-28: "We're going for realism"): every
    // water's medium the swamp's tannin-stained tea brown (TraceWater waterMediumAt -- the bed gone within a metre, the
    // trees and sky in it as in a dark mirror) instead of the clear mountain lake's turquoise: the cypress swamp's seam put
    // past the map's east edge, so all of it lies west of it
    if (const char *e = std::getenv("V2_BLACKWATER"); e && std::atoi(e) != 0) {
        opt_.r.swampWaterX = 1.0e9f;
        std::printf("  water    blackwater everywhere (V2_BLACKWATER): tannin-stained, the bed gone within a metre\n");
    }
    // WATER v3 (render/oceanfft.h, render/watergrid.h): the textures always
    // exist, so the trace's bindings hold even if a shader did not compile
    {
        const bool oo = ocean_.init(getDevice());
        const bool go = grid_.init(getDevice());
        tracer_.setOcean(&ocean_, &grid_);
        std::printf("  ocean    %s%s\n", oo ? "" : "unavailable: ", ocean_.status().c_str());
        std::printf("  wgrid    %s%s\n", go ? "" : "unavailable: ", grid_.status().c_str());
    }
    std::fflush(stdout);


    // THE ATMOSPHERE, and the tracer is told about it either way. Its
    // textures exist even when its shaders did not compile -- see the note
    // on the ordering in Atmosphere::init -- precisely so that the binding
    // in tracer.h can be unconditional and cannot itself be what breaks.
    const bool atmoOk = atmo_.init(getDevice());
    atmo_.enabled = opt_.atmosphere && atmoOk;
    if (opt_.nightFloorGiven) atmo_.nightFloor = opt_.nightFloor;
    // The floor's base, captured after its flag for the same reason the
    // moon's was: --night-floor names the level at 1.0x and the night level
    // scales what it names. No invalidate needed, unlike the menu row that
    // writes these same two fields -- nothing has been built from it yet,
    // the sky-view table is baked on the first update.
    nightFloorBase_ = atmo_.nightFloor;
    atmo_.nightFloor = nightFloorBase_ * nightLevel_;
    tracer_.setAtmosphere(&atmo_);
    std::printf("  sky      %s\n",
                !atmoOk ? atmo_.status().c_str()
                        : (atmo_.enabled
                               ? "Hillaire scattering -- Rayleigh, Mie, ozone"
                               : "Preetham fit (--no-atmosphere); Hillaire tables ready"));
    std::fflush(stdout);

    // THE RADIANCE CACHE, only where the hardware can actually run it.
    // Cooperative vectors are the whole mechanism, so this follows neural_
    // exactly -- there is no fallback path and pretending otherwise would
    // just move the failure later.
    if (neural_.available()) {
        nrc_.enabled = opt_.nrc;
        nrc_.training = !opt_.nrcFrozen;
        if (opt_.nrcLr > 0.0f) nrc_.learningRate = opt_.nrcLr;
        if (nrc_.init(getDevice(), kNrcMaxSamples, !opt_.nrcFreqEncoding))
            { std::printf("  cache    neural radiance cache ready (%u weights, %s)\n",
                          NrcLayout::kElems,
                          opt_.nrcFreqEncoding ? "frequency encoding"
                                               : "voxel features");
              if (!opt_.nrcLoad.empty()) {
                  std::string why;
                  if (nrc_.loadWeights(opt_.nrcLoad, &why))
                      std::printf("  cache    loaded %s -- %u batches already trained\n",
                                  opt_.nrcLoad.c_str(), nrc_.batches());
                  else
                      std::printf("  cache    could NOT load %s: %s\n",
                                  opt_.nrcLoad.c_str(), why.c_str());
              }
              tracer_.setNrc(&nrc_); }
        else
            std::printf("  cache    unavailable: %s\n", nrc_.status().c_str());
        std::fflush(stdout);
    }

    // RESAMPLED INDIRECT. The reservoirs and both resampling passes have
    // been in the tree since Phase C, and until now nothing constructed
    // one: tracer_.setRestir() was never called, so restir_ stayed null,
    // restirMode was always 0 and the passes never ran. Off unless asked
    // for, because it is a different noise character rather than a strict
    // improvement -- see --restir.
    restir_.enabled = opt_.restir;
    restir_.world = !opt_.noRestirWorld;
    restir_.worldMaxM = opt_.restirWorldM;
    if (restir_.init(getDevice())) {
        std::printf("  restir   %s%s\n", opt_.restir ? "on" : "available (--restir)",
                    restir_.world ? ", world-space reservoirs" : "");
        tracer_.setRestir(&restir_);
    } else {
        std::printf("  restir   unavailable: %s\n", restir_.status().c_str());
    }
    std::fflush(stdout);

    // THE IRRADIANCE PROBES. On by default wherever they can run, because
    // what they fix is not a nicety: under a canopy the indirect term is
    // most of the light there is, and a path tracer finds it only by
    // surviving roulette long enough to bounce its way back out to the sky.
    //
    // D3D12 only -- RTXGI's D3D12 backend is what v2 links -- so on Vulkan
    // this reports why and the cache mode drops to none.
    if (ddgi_.init(getDevice(), Falcor::getRuntimeDirectory() / "shaders" / "v1")) {
        tracer_.setDdgi(&ddgi_);
        std::printf("  probes   DDGI, %d probes x %d rays a frame\n", ddgi_.numProbes(),
                    ddgi_.raysPerProbe());
    } else {
        std::printf("  probes   unavailable: %s\n", ddgi_.status().c_str());
        // FALL THROUGH TO SHaRC RATHER THAN TO NOTHING. The probes are
        // D3D12-only, and the Vulkan path is exactly the one that has
        // already lost DLSS, Streamline and Ray Reconstruction -- so it is
        // the path that can least afford to lose the indirect fill as well.
        if (opt_.r.giMode == 1) opt_.r.giMode = 2;
    }
    std::fflush(stdout);

    // THE HASH CACHE. Shader-only and backend-agnostic, so it comes up
    // wherever its headers were staged. It is the fallback above, and it can
    // also be asked for outright with --gi 2 on D3D12, where the two are a
    // real choice: probes interpolate and never have holes, the hash map is
    // exact where it has samples and empty where it does not.
    if (sharc_.init(getDevice())) {
        tracer_.setSharc(&sharc_);
        std::printf("  hash gi  SHaRC, %s\n", sharc_.status().c_str());
    } else {
        std::printf("  hash gi  unavailable: %s\n", sharc_.status().c_str());
        if (opt_.r.giMode == 2) opt_.r.giMode = 0;
    }
    std::fflush(stdout);

    tracer_.setQuality(opt_.dlssQuality);

    // -- THE KIT CLAIMS ITS COLOURS HERE, NOT WHERE IT LOADS -------------
    //
    // "the bow is broken, missing voxels" (user 2026-09-14). The palette
    // read 255 of 255 -- FULL on a plain start and the fourteen refused
    // calls were the bow's fourteen frames, each one distinct colour short.
    // The held kit loads LAST of everything in this function and colours are
    // served first-come, so it is the kit that goes without.
    //
    // THE SAME MOVE prewarmRoom MAKES, and for the same reason, three
    // hundred lines earlier than it because the queue in front of the tools
    // is now the whole flyer band. HeldItem::prewarmColors carries the
    // measurement and the argument; it takes colours only, so the models
    // themselves still load below where the pool and the structures exist.
    //
    v2::loadMark("gpu systems (dlss, physx, cuda, fog, clouds, sky, restir, sharc)");
    // HERE and not above: deriveGroundFromTrees has run, and the note on
    // the flyer band below explains what registering ahead of it does.
    if (opt_.axeOn) {
        // EVERYTHING THE KIT HOLDS, and the four that were missing from
        // this list are why it had to grow: the hoe, the wheat, the seeds
        // and the STEAK all load in the same block as the axe, a few
        // hundred lines below, by which time the flyer band has taken the
        // colours. Measured the moment the steak was added -- "PALETTE
        // FULL, 2 of its colours came back AIR", which is precisely the
        // silent failure this reservation exists to prevent and which the
        // bow had already been through once.
        // -- DO NOT PREWARM THE BEHAVIOUR COLOURS HERE. IT BREAKS THEM. --
        //
        // Tried 2026-09-20 and REVERTED. The idea was to register the
        // spark, ember, smoke and glow colours before the flyer band, so
        // that Particles::load and Critters could still find them once the
        // table was full. It registered cleanly -- "4 of 4" -- and it
        // BROKE ALL FIVE: sparks went `materials 0/0/0`, tears and the
        // firefly's glow to material 0, where before they were 252/253/254.
        //
        // Measured both ways on one build: with the prewarm and the OLD
        // tolerance restored the materials were still 0, which is what
        // proves the prewarm and not the minting policy did it.
        //
        // The reason is Particles::one, which wants a material NOTHING
        // ELSE IS WEARING -- every one of those reports ends "1 is
        // private". Pre-minting the exact colour puts a second entry in
        // range of the candidate it was going to choose, so the candidate
        // stops being private and is rejected; with every candidate
        // rejected it returns mat::AIR. See [[v2-private-material]], which
        // says the same thing from the other direction: "exact"
        // registration does not give you a private material, and the
        // failure is pixel-for-pixel silent.
        //
        // -- AND UNDER EXACT MINTING, THE BEHAVIOUR COLOURS FIRST -------
        //
        // Only under exact minting. See World::reserveBehaviourMaterials
        // for why it fixes the particles there and BREAKS them here under
        // the old tolerance -- both measured, both `materials 0/0/0`, from
        // opposite causes. The block comment above this one is the record
        // of doing it unconditionally and regretting it.
        // (already done before the streamed models, when there are any -- see behEarly above)
        if (v2::World::exactModels() && world_.behaviourMtl(0) == 0) {
            // -- THE LAST CANDIDATE, NOT THE FIRST ----------------------
            //
            // (user 2026-09-20: "the sparks are the wrong color. they need
            //  to be more yellow. dont change the color but fetch the old
            //  color".)
            //
            // MINE, AND THIS IS THE OLD COLOUR FETCHED RATHER THAN A NEW
            // ONE PICKED. `Particles::one` starts from `cand[n - 1]` and
            // only moves off it if the search finds something else free --
            // so the LAST entry is the authored default and always was.
            // Reserving cand[0] quietly moved the spark from {255,202,96}
            // to {255,208,112}: eight more blue, which is exactly the
            // yellow going out of it.
            //
            // kSparkRgb / kSparkRedRgb / kSmokeRgb are NOT the right source
            // either -- they are the repaint-FROM values, not what one()
            // chooses. The candidate table is the only honest one.
            static_assert(sizeof(v2::kSparkCand) / sizeof(v2::kSparkCand[0]) == 5,
                          "the spark candidate table changed length -- the default is its LAST "
                          "entry, see Particles::one");
            const std::array<uint8_t, 4> beh[] = {
                {v2::kSparkCand[4][0], v2::kSparkCand[4][1], v2::kSparkCand[4][2], 255},
                {v2::kSparkRedCand[4][0], v2::kSparkRedCand[4][1], v2::kSparkRedCand[4][2], 255},
                {v2::kSmokeCand[4][0], v2::kSmokeCand[4][1], v2::kSmokeCand[4][2], 255},
                {v2::kGlowRgb[0], v2::kGlowRgb[1], v2::kGlowRgb[2], 255},
                {v2::kNightEyeGreenRgb[0], v2::kNightEyeGreenRgb[1], v2::kNightEyeGreenRgb[2], 255},   // the night eyes
                {v2::kAfterburnerBlueRgb[0], v2::kAfterburnerBlueRgb[1], v2::kAfterburnerBlueRgb[2], 255},   // the jet's afterburner
                {v2::kCarGlassRgb[0], v2::kCarGlassRgb[1], v2::kCarGlassRgb[2], 255},   // the car's windows
                {v2::kCarFrontLightRgb[0], v2::kCarFrontLightRgb[1], v2::kCarFrontLightRgb[2], 255},   // the car's front lights
                {v2::kCarTailLightRgb[0], v2::kCarTailLightRgb[1], v2::kCarTailLightRgb[2], 255},      // ...and its tail lights
                {v2::kBloodRgb[0], v2::kBloodRgb[1], v2::kBloodRgb[2], 255},                           // the blood (no light)
                {v2::kFlameOrangeRgb[0], v2::kFlameOrangeRgb[1], v2::kFlameOrangeRgb[2], 255},             // the campfire flame's orange
                {v2::kFlameDarkOrangeRgb[0], v2::kFlameDarkOrangeRgb[1], v2::kFlameDarkOrangeRgb[2], 255},     // ...and its dark orange top
            };
            world_.reserveBehaviourMaterials(beh, 12);
            std::printf("  reserve  spark %u  ember %u  smoke %u  glow %u  "
                        "(exact minting)\n",
                        unsigned(world_.behaviourMtl(0)), unsigned(world_.behaviourMtl(1)),
                        unsigned(world_.behaviourMtl(2)), unsigned(world_.behaviourMtl(3)));
        }
        // ...AND THE VR SHOWCASE'S TWO GLOWS (vr.bat: the headset's LED and the lamp over it): minted HERE, while the table
        // has room -- after the load it refuses a new exact colour ("REFUSED by the palette"), and an emitter must be a
        // shared id. buildDeckVr finds them by their exact colours.
        if (deckVr()) {
            int n = 0;
            for (const int s : {vr::kLed, vr::kLime})
                n += world_.palette.forModelColor(vr::kSurfaceRgb[size_t(s) - 1], /*conifer=*/false, /*exact=*/true, 0, false) !=
                     v2::mat::AIR;
            std::printf("  reserve  %d glow colour(s) for the vr showcase\n", n);
        }
        // ...AND REDSTONE.BAT'S TWO (the lit wire's red, the lit bulb's glass): the same argument -- by buildRedstone the
        // table refuses them ("wire lit material 0") -- and kept from every model's private table (setNoShare), or a
        // private slot of the same number glows with them (ui/app_redstone.cpp)
        if (redstoneOn()) {
            int n = 0;
            for (const auto &c : redstoneGlowRgb()) {
                const uint8_t id = world_.palette.forModelColor(c, /*conifer=*/false, /*exact=*/true, 0, false);
                if (id == v2::mat::AIR) continue;
                world_.noteHeldMtl(id);
                world_.palette.setNoShare(id);
                ++n;
            }
            std::printf("  reserve  %d glow colour(s) for the redstone deck\n", n);
        }

        const int took = HeldItem::prewarmColors(
            world_,
            // THE SEEDS ARE IN THIS LIST AND THE WHEAT IS NOT, which is
            // not an oversight. What a late loader needs is not to be
            // BIG, it is to be UNSHAREABLE: the hoe is stone greys and the
            // wheat is tans, and both snap onto colours the wood already
            // owns for nothing. The seeds are three vivid greens that
            // nothing in a pine forest is within sixteen of, so they mint
            // three new entries or they go without -- measured, one of the
            // three came back AIR and the model lost a voxel.
            // ...AND THE RIFLE IS IN IT TOO, on the seeds' argument rather
            // than the hoe's. Its eleven shades are seven near-blacks
            // (43..64), three light greys and one red, registered EXACTLY
            // like the rest of the kit -- so none of them snaps onto a
            // colour the wood already owns, and all eleven mint or all
            // eleven go without. A gun that loads minutes after start-up
            // on [O] would be asking last; this is what stops that.
            // ...AND THE PISTOL, ON THE SEEDS' ARGUMENT AGAIN -- ten of its
            // thirteen shades are new, a seven-step grey ramp and three
            // browns that nothing in a pine forest is near, so they are
            // minted early or they are not minted at all. THE RELOAD
            // FRAMES ARE IN THE LIST TOO, which no other entry needs: four
            // of them carry two shades the rest pose does not have, and a
            // colour first asked for by frame 04 is a colour asked for
            // after the whole world has had its turn.
            kitPrewarm(),
            opt_.bow);
        std::printf("  held     reserved %d palette entries for the kit, %d of %d now used\n",
                    took, world_.palette.used(), int(mat::COUNT));
        std::fflush(stdout);
    }
    v2::loadMark("held kit");


    // -- and what is in the air (render/butterflies.h) -------------------
    //
    // AFTER the world, and it has to be: the models go into the same
    // palette, the same triangle pool and the same structures every rock
    // does, and none of those exist until the world has built them. It is
    // also after deriveGroundFromTrees for a subtler reason -- that samples
    // the entries the TREES minted to decide what a hillside is made of,
    // and a butterfly registered ahead of it would be a candidate for soil.
    //
    // AND BEFORE THE OFFLINE BRANCH, which is where this differs from the
    // axe below it. A viewmodel has no business in a landscape render and
    // is deliberately never loaded for one; a butterfly is part of the
    // wood, and an --out picture of this place without them would be a
    // picture of a different place. renderOffline ticks the flock itself,
    // because it runs none of the per-frame systems that would otherwise.
    if (opt_.butterflies > 0) {
        flock_.wanted = mini(opt_.butterflies, kButterflySlots);
        world_.beginFlyerBatch();   // one GPU wait for every creature -- see World
        flock_.init(world_, opt_.butterflyDir);
        v2::loadMark("  life: butterflies");
        // The songbirds share the band -- see kButterflySlots -- so they
        // are loaded here, beside the flock, and for the same reason: the
        // flyer models have to exist before anything is built.
        // the owl's eyes are the sparks' own voxel (songgen::kOwlEyeGlowRgb) -- behaviourMtl(0) is the spark's id
        world_.forceModelColour(songgen::kOwlEyeGlowRgb[0], songgen::kOwlEyeGlowRgb[1], songgen::kOwlEyeGlowRgb[2],
                                world_.behaviourMtl(0));
        birds_.init(world_, opt_.birdDir);
        v2::loadMark("  life: birds");
        // ...and the lake, which shares the band for the same reason and
        // has to be registered in the same window. See render/lake.h.
        lake_.load(world_, opt_.birdDir, opt_.decor);
        v2::loadMark("  life: lake");
        // THE WIND -- NVIDIA Flow on its own thread and Vulkan device; the ground
        // it blows over is read from the terrain (read-only, from that thread)
        if (opt_.windOn) {
            const VoxelTerrain *vt = &world_.terrain;
            windField().start([vt](float x, float z) { return vt->heightM(x, z); });
        }
        flock2_.load(world_, opt_.birdDir);
        v2::loadMark("  life: songbird flock");
        // ...and the bald eagles over the birch (ai/eagles.h, 2026-09-30)
        // (over a lake on the streamed map: its surface, not its bed -- lifeAirFloorM, user 2026-10-31)
        eagles_.ground = [this](float x, float z) { return clip_.ok ? lifeAirFloorM(x, z) : world_.terrain.heightM(x, z); };
        // (the streamed map has no birch: there they soar anywhere -- user 2026-10-12, "import the ... eagles")
        eagles_.wood = [this](float x, float z) {
            return uint8_t(world_.terrain.woodBit(x, z) | (clip_.ok ? uint8_t(kWoodBirch) : uint8_t(0)));
        };
        eagles_.rigDir = v2::asset("game/assets/life/eagle");   // (the baked bald eagle -- tools/bake_eagle.py; ai/eagles.h)
        eagles_.load(world_);
        // ...and the Grand Canyon's ravens beside them (Eagles::ravens) and its flies, each on its own (ai/flies.h), user
        // 2026-10-30 -- only there (and in a map with the canyon inside it: shown only in its square, app_frame)
        if (place().songbirdsOnly || place().canyon) {
            ravens_.ground = eagles_.ground;
            ravens_.wood = eagles_.wood;
            ravens_.ravens = true;
            ravens_.load(world_);
            flies_.ground = [this](float x, float z) { return lifeGroundM(x, z); };
            flies_.load(world_);
        } else if (place().sonoranLife) {   // (the Superstitions: the canyon's flies, no ravens -- user 2026-11-23)
            flies_.ground = [this](float x, float z) { return lifeGroundM(x, z); };
            flies_.load(world_);
        }
        // ...and the player's own body, for F5's third person (player/playerbody.h, 2026-10-12)
        // A TEARDOWN CHARACTER by default (user 2026-10-12: "find the player model in the teardown files. then import it
        // into the game"): Sven Lagom out of the user's own Teardown install, 5 cm voxels, rigid limbs on Rocketbox's
        // clips (tools/bake_player_td.py) -- game/assets/playertd, LOCAL ONLY (gitignored, not packaged), so a build
        // without it falls back to the 10 cm Quaternius man in game/assets/player. Kept: V2_PLAYER_10CM=1 that one,
        // V2_PLAYER_5CM=1 the 5 cm Rocketbox man on the grid, V2_PLAYER_1CM=1 the 1 cm rigid one.
        {
            const auto envOn = [](const char *n) {
                const char *e = std::getenv(n);
                return e && *e && *e != '0';
            };
            // ...THE ORIGINAL STEVE AGAIN by default (user 2026-10-12: "bring back the original steve from today"): the
            // 10 cm Quaternius man, game/assets/player; V2_PLAYER_TD=1 the Teardown one reskinned as Steve
            const char *dir = envOn("V2_PLAYER_TD")  ? "game/assets/playertd"
                            : envOn("V2_PLAYER_5CM") ? "game/assets/player5cm"
                            : envOn("V2_PLAYER_1CM") ? "game/assets/player1cm"
                                                     : nullptr;
            if (!dir || !playerBody_.load(world_, asset(dir))) playerBody_.load(world_, asset("game/assets/player"));
        }
        // ...AND THE BOT'S (player/app_bot.cpp): the same man as baked, in his cyan tee -- loaded now with every other
        // flyer model, drawn only once /bot summons him
        botBody_.asBot();
        if (!botBody_.load(world_, asset("game/assets/player"))) std::printf("v2: the bot's body did not load -- /bot is off\n");
        // ...AND THE ZOMBIES' (player/app_zombie.cpp, user 2026-11-13): the same man again, his colours turned rotten
        // (PlayerBody::asZombie) -- loaded now with every other flyer model, each zombie wearing a copy
        zombieBody_.asZombie();
        {   // HIS EYES GLOW (PlayerBody::kZombieEyeRgb): their colour minted its own id, kept from every other model and made
            // an emitter -- the sparks' hot orange, twice as bright (user 2026-11-13: "make the zombies eyes glow. they are
            // not glowing": on the spark's own id they were lit at the spark's level, lost in the day on the white floor).
            // Sent there while he loads (forceModelColour), then off the list again. No room: the spark's own id.
            const size_t forcedWas = world_.forcedColour_.size();
            const std::array<uint8_t, 4> eye = {PlayerBody::kZombieEyeRgb[0], PlayerBody::kZombieEyeRgb[1], PlayerBody::kZombieEyeRgb[2], 255};
            uint8_t eyeId = world_.palette.forModelColor(eye, /*conifer=*/false, /*exact=*/true);
            if (eyeId != mat::AIR && tracer_.addEmitter(eyeId, Vec3(PlayerBody::kZombieEyeEmit[0], PlayerBody::kZombieEyeEmit[1],
                                                                    PlayerBody::kZombieEyeEmit[2]))) {
                world_.noteHeldMtl(eyeId);
                world_.palette.setNoShare(eyeId);
                world_.uploadMaterials();
                std::printf("  zombie   eyes: their own glow, material %u\n", unsigned(eyeId));
            } else {
                eyeId = world_.behaviourMtl(0);
                std::printf("  zombie   eyes: no %s -- the sparks' own glow\n", eyeId == mat::AIR ? "palette room" : "emitter slot");
            }
            if (eyeId != mat::AIR) world_.forceModelColour(eye[0], eye[1], eye[2], eyeId);
            if (!zombieBody_.load(world_, asset("game/assets/player"))) std::printf("v2: the zombie's body did not load -- /zombie is off\n");
            world_.forcedColour_.resize(forcedWas);
        }
        // ...and his words (player/botbrain.h): an open model, loaded the first time you talk to him -- Qwen3 4B (Apache
        // 2.0; user 2026-10-30: "make the model smarter") when it is there, else the first, Qwen2.5 1.5B
        // (not in the players' build, user 2026-10-31: "dont include the bot in the player.bat" -- the body stays
        //  registered so the flyer band's models keep their order, but it is never summoned)
        if (!opt_.playerBuild) {
            const std::string smart = asset("engine/assets/llm/qwen3-4b-instruct-2507-q4_k_m.gguf");
            botBrain_.setModel(GetFileAttributesA(smart.c_str()) != INVALID_FILE_ATTRIBUTES
                                   ? smart
                                   : asset("engine/assets/llm/qwen2.5-1.5b-instruct-q4_k_m.gguf"));
        }
        // ...and the bunnies, in the same window and for the same reason:
        // every flyer-band model has to be registered before anything is
        // built. opt_.birdDir is assets/life, which is where they live.
        // the streamed world bears only its own kinds: the rest are not grown (see setStreamKinds)
        if (clip_.ok) {
            // (a place with 'life songbirds' -- the Grand Canyon -- bears the chipmunk, the cobra and the green gecko
            //  alone, on any of its ground: user 2026-10-30, "take all of the pine forest life out of the canyons. besides
            //  the song birds" -> "keep the chipmunk" -> "put the cobra in the grand canyon, as well as the green lizard.
            //  none from my vox files" -- both are grown, gen_cobra and gen_greengecko; + user 2026-10-30, "put the scorpion
            //  in the desert. not from vox files" -- the grown one too, gen_scorpion, reptilegen.h's red desert hairy scorpion)
            if (place().songbirdsOnly) {
                bunnies_.setOnlyKinds({kMarchChipmunk, kMarchCobra, kMarchGreenGecko, kMarchScorpion});
                bunnies_.anyWood = true;
            } else if (place().sonoranLife) {
                // THE SUPERSTITIONS' OWN, AND NOTHING ELSE (user 2026-11-23: "the only life should be: 1. scorpion 2. cobra
                // snake 3. desert gecko. 4. camel and baby 5. flies") -- on any of its ground, no rabbits; the flies are
                // the canyon's (app_frame: canyonLife), every bird, bee, butterfly and lake creature off (sonoranOnly)
                bunnies_.setOnlyKinds({kMarchScorpion, kMarchCobra, kMarchGecko, kMarchCamel, kMarchCamelCalf});
                bunnies_.anyWood = true;
            } else {
                bunnies_.setStreamKinds();
                // (the Grand Canyon inside the map: its green gecko grown too -- the frame swaps the set at its edge)
                if (place().canyon) bunnies_.addKinds({kMarchGreenGecko});
                // (...and Antarctica's, the island prototype's: grown now, born only in its square)
                if (place().arctic) bunnies_.addKinds({kMarchPenguin, kMarchPenguinChick, kMarchPolarBear, kMarchWalrus});
            }
        }
        bunnies_.load(world_, opt_.birdDir + "/bunny");
        v2::loadMark("  life: bunnies");
        v2::loadMark("  life: the player's body");
        bees_.load(world_, opt_.birdDir);
        v2::loadMark("  life: bees");
        // ...AND THE ANT, THE FLY, THE LADYBUG AND THE FROG. After the
        // bees for the reason everything here is ordered: the palette is
        // served first-come (see World::prewarmRoom), and these four are
        // the smallest claim in the program -- between them they ask for
        // about thirty entries, most of which the nearest-match snap
        // resolves onto colours the wood already owns.
        // -- THE PARTICLES GO FIRST NOW, AND THE FIREFLY FOLLOWS THEM --
        //
        // (user 2026-09-17: "have the lightning bug at night share the same
        //  lit voxel as the spark voxel.")
        //
        // THE ORDER IS THE WHOLE OF HOW THAT IS POSSIBLE. The spark's
        // colour is a PRIVATE TINT chosen at runtime -- `one()` walks
        // candidates and then sweeps until it finds a colour nothing else
        // is near -- so it is not a constant anybody can write down, and
        // the firefly can only repaint onto it AFTER it exists.
        //
        // The old order was the other way round and its reason still holds
        // and is still served: the particles want private materials, and a
        // private material is one with nothing near it, so they should ask
        // last. They still do, of everything that competes with them --
        // the firefly no longer claims a lamp of its own, so there is
        // nothing left here for them to lose a colour to. It costs one
        // fewer palette entry than before.
        if (opt_.smokeIor > 0.0f) particles_.setSmokeIor(opt_.smokeIor);
        particles_.load(world_, &tracer_);
        gas_.load(world_);
        v2::loadMark("  life: particles");
        critters_.load(world_, opt_.birdDir, particles_.ready() ? particles_.sparkRgb()
                                                                : nullptr,
                       particles_.sparkMtl());
        // ...AND THE RIFLE'S ROUNDS ARE THE SPARK'S VOXEL. Borrowed rather
        // than loaded -- see Bullets::useModel and the header's note on why
        // a tracer round wants exactly the spark's private emissive
        // material and nothing of its own.
        v2::loadMark("  life: critters");
        // THE FROG ON THE ASSET EDITOR'S DECK -- see Bunnies::setFrogStrip.
        bunnies_.setFrogStrip(critters_.frogHopFrames());
        // ...AND THE BONSAI BESIDE IT -- see kStripBonsai for why it is
        // read out of source/ and not game/assets.
        // NO LONGER LOADED (2026-10-04): the deck holds the toucan alone
        // (assetedit.h kEditSubjects), so the bonsai was registered for
        // nothing -- bunnies_.loadBonsai(world_, asset("source/bonsai"));
        // THE USER'S TOUCAN ON THE DECK -- see Bunnies::setToucanStrip -- and
        // the bake the deck exports, which every perched toucan reads.
        bunnies_.setToucanStrip(birds_.toucanPerchFrames());
        static_assert(sizeof(BunnyBake) == 6 * sizeof(int), "the toucan's bake rows are six ints");
        birds_.setToucanBake(reinterpret_cast<const int(*)[6]>(kToucanPerchBake), kToucanPerchFrames);
        bunnies_.setNoPenguins(false)   /* Svalbard has them now -- by request, not by nature (2026-09-29) */;   // Lyngen is the Arctic: no penguins there
        bullets_.useModel(particles_.sparkModel());
        // ...and the override, if one was given. After load(), which is
        // what registers the material the emitter is keyed on.
        if (opt_.sparkR >= 0.0f)
            particles_.setSparkEmit(tracer_, Vec3(opt_.sparkR, opt_.sparkG, opt_.sparkB));

        // -- AND WHETHER THE PALETTE SURVIVED ALL OF THAT ---------------
        //
        // The table has mat::COUNT entries and forModelColor returns AIR
        // when it is full, so a model registered past the ceiling simply
        // stops being drawn with no error anywhere. Palette::overflowed()
        // counted exactly that for weeks with nothing calling it, and the
        // first anybody knew was "the tools are broke".
        //
        // HERE, NOT AFTER THE TOOLS, WHICH IS WHERE IT USED TO SIT. That
        // was right while the held kit was the last thing to register a
        // colour; it PREWARMS at the front of the queue now (see the note
        // over HeldItem::prewarmColors), and this band -- butterflies,
        // birds, six fish, ducks, the flock, the rabbits, four marchers and
        // the bees -- is what loads last. A report that stops counting
        // before the last loader is a report that cannot see the overflow
        // it exists for, and that is exactly what it did: "the newly
        // imported life is missing voxels" with a clean-looking log.
        //
        // Printed unconditionally, and on the OFFLINE path too. It used to
        // sit inside the held-model branch, which --out deliberately does
        // not take, so a headless render could not see the number at all.
        // -- AND NOW THE ARCADE'S OWN TABLE, WHICH HAS TO BE LAST --------
        //
        // (user 2026-09-18: "cant you give me seperate tables? one palete
        // table for the sandbox world and one for the arcade with the fps
        // maps".)
        //
        // AFTER EVERY LOADER IN THE PROGRAM, and that is not tidiness. The
        // arcade allocates its own 255 entries TOP-DOWN from 254, and the
        // one thing it may not reuse is an id that carries BEHAVIOUR in
        // the wood, because `h.mtl` is a raw uint8 and none of the tests
        // that read it can be told which table is in force. Three sets
        // qualify and all three are recorded through World::noteHeldMtl:
        //
        //   * the HELD KIT -- you carry it through [O] (prewarmColors).
        //   * the PARTICLE materials -- spark, ember red and smoke are in
        //     V6Params::emitters, and an arcade colour that lands on one
        //     of those ids GLOWS. That is not a guess; see the note in
        //     Particles::load for the cliff face it lit up.
        //   * the firefly's glow, for the same reason.
        //
        // The first of those is known at line 631 and the other two are
        // not known until here, which is what decides the position of this
        // call. Being last costs the arcade nothing -- it is not competing
        // with anybody for entries any more, which is the whole point of
        // it having a table.
        world_.endFlyerBatch();   // every creature's structure, compacted in one wait
        v2::loadMark("  life: structures compacted");
        world_.prepareLevelPalette();
        v2::loadMark("  life: the arcade's palette (the level)");

        // -- ...AND A TABLE FOR EVERY MODEL THAT LOADED AFTER THE WORLD --
        //
        // The second of exactly two calls: World::build makes the first,
        // before a chunk is adopted, because a decor instance takes its
        // offset once and keeps it. This one catches the held kit and the
        // whole flyer band, which load hundreds of lines below the world
        // and whose instances are rewritten every frame anyway.
        //
        // NOT THE LAST CALL, AND THE COMMENT THAT SAID SO WAS WRONG.
        // The held kit's tools and all three foods load hundreds of lines
        // below this, in this same function, so this pass cannot be the
        // one that catches them -- see the top-up at the end of onLoad,
        // and what claiming otherwise cost ("when I eat the steak, the
        // voxels turn green"). This call exists for the band and the kit's
        // PREWARM; the one at the end exists for everything after.
        world_.assignModelTables();
        v2::loadMark("  life: model tables");

        {
            const int used = world_.palette.used();
            const int lost = world_.palette.overflowedColors();
            const int calls = world_.palette.overflowed();
            std::printf("  palette  %d of %d entries used%s\n", used, int(mat::COUNT),
                        lost ? "  -- FULL" : "");
            // WHAT THE PER-MODEL TABLES COST, printed next to what they
            // are for. They are copies of the wood's today, so this is the
            // headroom that is about to exist rather than headroom that
            // does -- see World::assignModelTables.
            {
                const uint32_t nt = world_.modelTableCount();
                std::printf("  tables   %u per-model + the wood + the arcade  "
                            "(%.1f MB of material table)\n",
                            nt, double((2u + nt) * uint32_t(mat::COUNT)) * 32.0 /
                                    (1024.0 * 1024.0));
                // HOW MANY COLOURS THE PRIVATE TABLES ACTUALLY RESCUED.
                // This is the number the "PALETTE FULL" line above is
                // about: each one is a colour the wood refused, which
                // used to be worn as the nearest shade the wood owned
                // and is now the authored one. See
                // World::privateModelEntry.
                std::printf("  private  %d colour(s) the wood refused, minted into "
                            "the model's own table instead of snapped\n",
                            world_.privateEntryCount());
                std::printf("  private  %d of them reached the buffer, across %d "
                            "model(s) with a table of their own\n",
                            world_.privateLaidCount(), world_.privateModelCount());
                std::printf("  private  %lld voxel(s) in the art wear one\n",
                            world_.privateVoxelCount());
                // THE OAK SPLIT, COUNTED. 0 seen means the range test never
                // matched (the index is reduced -- see makeInstance); seen
                // but 0 dark means the hash is wrong. Different bugs.
                if (world_.oakSeenCount())
                    std::printf("  oaks     %lld placed, %lld of them the dark variant "
                                "(%.0f%%)\n",
                                world_.oakSeenCount(), world_.oakDarkCount(),
                                100.0 * double(world_.oakDarkCount()) /
                                    double(world_.oakSeenCount()));
                // ...AND HOW MANY SURVIVED INTO THE TLAS ARRAY. 0 here while
                // the line above is not means makeInstance wrote a field that
                // never reached the buffer the shader actually reads.
                std::printf("  oaks     %lld flagged instance(s) reached the TLAS\n",
                            world_.tlasTreeFlaggedCount());
            }
            if (lost)
                // -- WHAT THIS LINE USED TO SAY WAS WRONG TWICE OVER ----------
                //
                // It said the colours "render as AIR". They have not for
                // some time: Palette::forModelColor SNAPS on overflow --
                // nearestModelColor(c, 1 << 15) -- precisely so a refused
                // colour is a wrong shade you can SEE rather than a voxel
                // you cannot. Believing this line cost a wrong diagnosis on
                // 2026-09-20: it reads like missing geometry and it is not.
                //
                // And since the per-model tables landed it is wrong again:
                // a model with a table of its own TAKES the colour instead
                // of snapping, so some of these are not losses at all.
                //
                // `lost` is DISTINCT colours the wood refused; `calls` is
                // how many times it was asked. They are different numbers
                // and printing them as one was half the confusion.
                std::fprintf(stderr,
                             "v2: PALETTE FULL -- the wood refused %d distinct "
                             "colour(s) across %d call(s); %d of those were taken "
                             "into the model's OWN table instead. Any that were "
                             "not are drawn as the nearest shade the wood owns, "
                             "NOT as AIR. Models are served in load order.\n",
                             lost, calls, world_.privateEntryCount());
        }
        edit_.attach(&bunnies_);

        std::fflush(stdout);
    }

    // THE OFFLINE PATH NEVER STARTS THE CLOCK, and the order here is the
    // whole reason why.
    //
    // --sun-az and --sun-el place the sun directly. The day/night clock
    // places it too, from a time of day -- and its azimuth is
    // `azimuthBase + (tday - 0.5) * 180`, so at any hour but noon the two
    // disagree. Running applySun() before this branch overwrote the sun the
    // flags asked for with the sun the default hour implies: 18.4 degrees
    // of azimuth away, which moved every shadow in the frame and made a
    // matched comparison against the OptiX engine impossible.
    //
    v2::loadMark("creatures (butterflies, birds, lake, critters)");
    // THE RING, COLLECTED -- see beginPrime above. Before anything below,
    // every one of which may walk, collide or render.
    finishRing();
    // AFTER the ring is resident, because a collider only exists once the
    // chunk that owns it has been adopted.
    if (opt_.collideProbe) { collideProbe(); shutdown(0); return; }
    // The clock is a VIEWER concept. Offline renders one frame at one sun,
    // named on the command line and reproducible from it.
    if (opt_.checkDemod) {
        checkDemodulation(ctx);
        shutdown(0);
        return;
    }
    if (opt_.fellTest) {
        runFellTest();
        shutdown(0);
        return;
    }
    if (opt_.floatTest) {
        runFloatTest();
        shutdown(0);
        return;
    }
    if (opt_.digTest) {
        runDigTest();
        shutdown(0);
        return;
    }
    if (opt_.clipTest) {
        // The clock, for the same reason --locate-test sets it: the
        // fireflies do not exist before dark, so a check run at noon
        // silently skips a population.
        clock_.tday = opt_.timeOfDay;
        clock_.cycleSpeed = opt_.cycleSpeed;
        clock_.azimuthBase = opt_.sunAz;
        // ...AND THEN PUT IT IN THE SKY, WHICH IS THE HALF THAT WAS
        // MISSING. Setting clock_.tday is not setting the sun: applySun is
        // what carries the clock into world_.sky, it lives two hundred
        // lines BELOW this branch (deliberately -- see the note over the
        // offline path), and isNight() asks the SKY.
        //
        // So every headless diagnostic has run in daylight whatever --time
        // said, and --locate-test has been reporting "firefly -- NONE, AND
        // IT SHOULD BE HERE" at eleven at night ever since the fireflies
        // were added. The clock line above was added to fix exactly that
        // and fixed half of it; the report it was meant to silence went on
        // printing, and was read as a known quirk.
        applySun(true);
        runClipTest();
        shutdown(0);
        return;
    }
    v2::loadMark("life loaded and published");
    if (opt_.aimTest) {
        clock_.tday = opt_.timeOfDay;
        clock_.cycleSpeed = opt_.cycleSpeed;
        clock_.azimuthBase = opt_.sunAz;
        applySun(true);
        runAimTest();
        shutdown(0);
        return;
    }
    if (opt_.biteTest) {
        // The same clock/sun pair every headless diagnostic needs -- see
        // the note above, which is about the half of it that was missing
        // for months.
        clock_.tday = opt_.timeOfDay;
        clock_.cycleSpeed = opt_.cycleSpeed;
        clock_.azimuthBase = opt_.sunAz;
        applySun(true);
        runBiteTest();
        shutdown(0);
        return;
    }
    if (opt_.hopTest > 0) {
        // The clock first, like the locate test below -- see its note.
        clock_.tday = opt_.timeOfDay;
        clock_.cycleSpeed = opt_.cycleSpeed;
        runHopTest();
        shutdown(0);
        return;
    }
    if (opt_.locateTest) {
        // -- THE CLOCK FIRST, AND IT WAS NOT --------------------------
        //
        // clock_.tday is set eighty lines BELOW this, with the rest of the
        // viewer's state, so every headless diagnostic ran at the default
        // hour whatever --time said. It did not matter until a population
        // existed that only comes out after dark: --locate-test --time 23
        // surveyed a wood at noon and reported "firefly - NONE, AND IT
        // SHOULD BE HERE", which is the survey being asked the wrong
        // question rather than the firefly being missing.
        //
        // The same trap as --water-flags a few lines up, and the same rule
        // settles it: anything the command line sets about the WORLD
        // belongs above the diagnostics that measure the world.
        clock_.tday = opt_.timeOfDay;
        clock_.cycleSpeed = opt_.cycleSpeed;
        clock_.azimuthBase = opt_.sunAz;
        applySun(true);   // see the note in the --clip-test branch above
        runLocateTest();
        shutdown(0);
        return;
    }

    // -- THE WATER TERMS, BEFORE ANYTHING CAN RENDER ---------------------
    //
    // ABOVE THE OFFLINE RETURN, and that placement is the whole point.
    // These two lines used to sit two hundred lines further down, past the
    // `if (opt_.outGiven) { ...; shutdown(0); return; }` below -- so
    // --water-flags reached the interactive path and NOT the offline one.
    // Measured: `--out --water-flags 0` against `--water-flags 511` differed
    // by exactly zero pixels. Every scripted A/B of a water term taken that
    // way was comparing an image with itself and reporting no change, which
    // is indistinguishable from a term that does nothing.
    //
    // The same trap as the waterY note in the block below, one flag later.
    // Anything the command line sets for the RENDERER belongs above that
    // return; only what it sets for the player belongs after it.
    //
    // The panel is seeded from the same number so --water-flags and the
    // checkboxes cannot disagree about what is on.
    for (int b = 0; b < 12; ++b) waterTerm_[b] = (opt_.waterFlags >> b) & 1u;
    tracer_.waterFlags = opt_.waterFlags;
    smoothWater_ = opt_.smoothWater;   // --smooth-water ([\] swaps it live)
    // THE WATERS: --water's pick, else the smooth FFT's flag (WaveWorks started here only when asked for -- setWaterMode)
    setWaterMode(opt_.waterMode >= 0 ? opt_.waterMode : (opt_.smoothWater ? 1 : 0));
    // ...and THE NEW WATER over all of it when it is on ([L] -> water): its terms, its FFT sea, its colour, beds, ripples
    if (opt_.newWater) applyNewWater(false);
    // -- AND THE WAVE HEIGHT, WHICH ONLY THE OFFLINE PATH WAS SETTING ----
    //
    // (user 2026-09-18: "you turned off the waves. turn them back on.")
    //
    // `tracer_.waterWaveGain = opt_.waves` existed, twenty lines down,
    // inside the `if (opt_.outGiven)` block -- so --waves reached the
    // --out renders and NOTHING ELSE. An interactive session never
    // assigned it at all and ran on tracer.h's initialiser, which is 0.
    // The water in the game has been flat since the term was added, and no
    // value of --waves could have changed that.
    //
    // This is the third thing to be caught by exactly the note above it:
    // anything the command line sets for the RENDERER belongs above the
    // offline return, or it only ever reaches half the program. ONCE, not
    // per frame -- the [L] panel's slider writes the same field, and a
    // per-frame assignment would overwrite it between the drag and the
    // next draw, which looks like a slider that does not work.
    tracer_.waterWaveGain = opt_.waves;

    if (opt_.outGiven) {
        tracer_.setDemodulate(opt_.demodulate);
        // THE OFFLINE PATH SETS THE WATER ITSELF, because it never runs
        // onFrameRender -- see the note over renderOffline. Without this
        // every --out render had waterY at its "no water anywhere" default
        // and waterTime at zero: a submerged camera got no absorption and
        // the waves stood still. Every verification render taken before
        // this was quietly lying about both.
        tracer_.waterY = world_.terrain.waterSurfaceAt(pos_.x, pos_.z);
        tracer_.waterTime = 0.0f;
        renderOffline(ctx);
        shutdown(0);
        return;
    }

    player_.walk = opt_.speed;
    player_.fly = opt_.startFly;
    player_.eye = opt_.eye;
    held_.sway = opt_.handSway;
    // PLACED FIRST, THEN NUDGED (2026-09-28). nudgeOutOfSolids asks about
    // player_.pos, and before this line that is the default -- the world
    // origin. Once the desert join put a Boundary Waters lake there, every
    // spawn was "blocked" (wet), stepped clear of the ORIGIN, and written
    // back over camX: the player opened beside x 0, z 0 wherever the spawn
    // had been chosen.
    if (world_.terrain.groundless && clip_.ok) {
        // THE STREAMED GROUND: standing on it, walking (F flies) -- unless a
        // test asked for the air (V2_SPAWN_AIR)
        if (std::getenv("V2_SPAWN_AIR")) {
            player_.fly = true;
            player_.pos = Vec3(opt_.camX, clip_.topAt(opt_.camX, opt_.camZ) + spawnAir_, opt_.camZ);
        } else if (resumeFly_) {
            // FLYING WHEN HE LEFT (resumeLastPos): back in the air, as high as he was -- never
            // under the ground there
            player_.fly = true;
            player_.pos = Vec3(opt_.camX, std::max(resumeY_, clip_.topAt(opt_.camX, opt_.camZ) + 1.0f), opt_.camZ);
        } else {
            player_.fly = false;
            player_.placeOnGround(walkWorld(), opt_.camX, opt_.camZ);
        }
    } else if (world_.terrain.groundless) {
        // NO GROUND: in the air, flying, kSpawnAirM up
        player_.fly = true;
        player_.pos = Vec3(opt_.camX, (clip_.ok ? clip_.topAt(opt_.camX, opt_.camZ) : 0.0f) + spawnAir_, opt_.camZ);
    } else {
        player_.placeOnGround(walkWorld(), opt_.camX, opt_.camZ);
        nudgeOutOfSolids();
    }
    pos_ = player_.eyePosition();
    yaw_ = opt_.yaw;
    pitch_ = opt_.pitch;
    fov_ = opt_.fov;
    sunAz_ = opt_.sunAz;
    sunEl_ = opt_.sunEl;
    clock_.tday = opt_.timeOfDay;
    clock_.cycleSpeed = opt_.cycleSpeed;
    clock_.azimuthBase = opt_.sunAz;
    applySun(true);

    // The profiler is off by default and costs a pair of timestamps per
    // scope when it is on, so it is turned on only for a measured run.
    if (opt_.profile && getDevice()->getProfiler()) getDevice()->getProfiler()->setEnabled(true);

    if (opt_.menuAtStart) setMenuOpen(true);
    if (opt_.waterPanelAtStart) setWaterPanelOpen(true);
    // -- THE PAUSE BUTTONS ARE LOADED NOW, WHETHER OR NOT ANYONE OPENS
    // THEM ------------------------------------------------------------
    //
    // They used to be loaded on the first ESC, which made the pause menu
    // the last thing in the program to ask the palette for a colour -- and
    // the palette runs out. See World::prewarmRoom for the measurement and
    // for what the user actually saw. HERE rather than three lines later
    // because the held tools below are the next in the queue and they were
    // the LAST thing to break this way.
    v2::loadMark("  tail: placement, sun");
    // ...AS ONE BATCH (the boot pass, 2026-10-14: 1.44 s): the buttons, the voxel slider and the compass's 124 frames
    // each built, submitted, WAITED for and compacted its own structure -- one GPU round trip a model. The batch
    // compacts them in one drain and uploads the materials once, as the life's and the trees' batches do.
    world_.beginFlyerBatch();
    world_.prewarmRoom();
    world_.endFlyerBatch();
    v2::loadMark("  tail: room prewarmed");
    // --room IS NOT OPENED HERE. The panel is pinned in front of the EYE
    // when it opens, and the eye does not reach its final place until the
    // chunk under the player has streamed and placeOnGround has run -- one
    // frame later, in onFrameRender. Opened here it would hang at whatever
    // height the player was at before the ground was found, which is a
    // photograph of a bug rather than of the menu. See the settle block.
    // THE EDITOR, FROM THE COMMAND LINE. The same path U takes, so a shot
    // of the stage is a shot of the thing the key opens rather than of a
    // second arrangement that could drift from it.
    if (opt_.stageAtStart) {
        world_.stageCaveSlots = deck1cm();   // (1cm.bat: the tree's blocks are in the cave slots -- see publishDeck1cm)
        world_.stageDark = deckVr();         // (vr.bat's showcase: the deck as the dark studio floor -- see World::stageDark)
        world_.setStage(true);
        standOnDeck();
        stageSubject();
        if (opt_.gizmoAtStart) edit_.pick(opt_.gizmoAtStart);
    }
    // --level IS NOT DISPATCHED HERE, and it used to be. See the block
    // below the held kit: standInLevel puts a rifle in the player's hands
    // now, and the kit those hands reach into does not exist this early.

    // The recorder compiles its conversion shader here rather than on the
    // first R: a first take that spent 300 ms in the shader compiler would
    // start by recording a hitch.
    recorder_.init(getDevice());
    streamer_.init(getDevice(), &recorder_.converter());   // (the live stream borrows the recorder's NV12 pass)
    v2::loadMark("  tail: recorder");
    // The editor that opens when a take ends borrows the recorder's NV12
    // pass for its export, and names what it writes the way takes are
    // named, into the same folder. audio_ is not open yet; the editor asks
    // it whether it is ready each time it plays.
    videoEdit_.init(getDevice(), &recorder_.converter(), &audio_, [this](const char *ext) {
        return std::string(ext) == "png" ? outputPath("v2_frame_%03d.png", &frameIndex_)
                                         : outputPath("v2_edit_%03d.mp4", &editIndex_);
    });

    // The bed is decoded and started HERE, silently, and then only its
    // volume ever moves -- render/audio.h says why it is not started on
    // entering a wood instead.
    //
    // NOT UNDER --out AND NOT UNDER --background. An offline render has
    // no listener and would only be a five-second decode added to every
    // frame job; and a --background instance is one you are meant to be
    // able to forget is running, which a forest singing out of a
    // minimised window rather defeats.
    // ONE DEVICE, AND THE BED AND THE TOOLS SHARE IT. See vb::AudioDevice
    // for why two mastering voices would be two entries in the system
    // mixer for one game.
    //
    // The gate is unchanged and now covers both: no audio under --out,
    // which has no listener and would only add a decode to every frame
    // job, and none under --background, which is an instance you are meant
    // to be able to forget is running. A scripted --swing-hold run in the
    // background would otherwise chop away audibly in a minimised window.
    // ...OPENED ON A TASK SINCE THE WORLD WAS BUILT (openAudio, launched in onLoad after world_.build -- the boot pass
    // 2026-10-14: decoding every bed and call here was 4.3 s of a real launch's load); collected here
    if (audioOpen_.valid() && audioOpen_.get()) {
        // -- AND THE WHOLE MIX AT ONCE, THROUGH THE ONE PATH ----------
        //
        // This was `toolSfx_.setGain(opt_.sfx)` and the other two gains
        // were passed to open() above. applyVolumes folds in the master
        // (Options::volume, unity at start-up, so nothing here changes
        // level) and -- the part that was NOT true before -- puts the
        // footsteps on the SFX bus. One call now owns every gain, so the
        // sound card cannot get out of step with the boot.
        applyVolumes();
        // ...AND THE RECORDER GETS THE SAME MIX THE PLAYER HEARS. The tap
        // sits on the mastering voice, so what R keeps is the game's own
        // output after every gain -- and nothing from any other program.
        recorder_.useAudio(audio_.ring(), [this](bool on) { audio_.armTap(on); });
        // ...and the live stream the same mix, from its own ring (platform/streamer.h)
        streamer_.useAudio(audio_.streamRing(), [this](bool on) { audio_.armStreamTap(on); });
    }

    // -- the axe ---------------------------------------------------------
    //
    // AFTER world_.build, and it has to be: the model goes into the same
    // palette, the same triangle pool and the same acceleration structures
    // every rock does, and none of those exist until the world has built
    // them. World::loadHeldModel does all of it and re-uploads the material
    // table for the handful of entries the tool adds.
    v2::loadMark("  tail: audio");
    if (opt_.axeOn) {
        // ONE MATERIAL UPLOAD FOR THE WHOLE KIT, not one per held frame --
        // see World::beginMaterialBatch. Closed just before the report
        // below that reads what reached the buffer.
        world_.beginMaterialBatch();
        // THE STARTING KIT, IN HOTBAR ORDER. The JS engine's giveStartKit
        // for 2026-08-31 is "spawn me with an axe and a pick", axe first --
        // and first is what the hand opens with. The wheel cycles them.
        //
        // THE PICK STARTS ON THE AXE'S BAKE, which is that engine's own
        // note on the row: same haft, same swing, so the pose that was
        // tuned for one is the right place to begin the other. Tune it live
        // and use the menu's copy row to bring the numbers back here.
        //
        // AND EACH DECLARES WHAT IT TAKES. That is the only thing left in
        // v2 that tells an axe from a pick -- nothing can be carved here,
        // so the material a tool is for survives purely as what it SOUNDS
        // like against wood and against stone. See Takes in
        // render/helditem.h, and toolsound.h for the rule it feeds.
        //
        // THE OFFSETS ARE THE OLD ONES CARRIED OUT TO REAL SCALE. Each is
        // the world point the old pose actually put the tool at, times the
        // factor its voxels grew by -- 100 mm over the 11.0 mm a tool voxel
        // used to measure. An object N times the size at N times the
        // distance projects to the same place, so the framing that was
        // tuned by eye survives the change of units exactly; what changed
        // is that the axe is now a 90 cm axe rather than a 10 cm one.
        held_.add(world_, "stone axe", opt_.axe,
                  HeldPose{8.799f, -0.910f, 8.730f, 0.040f, -1.420f, 1.580f, 1.000f},
                  Takes::Wood);
        held_.add(world_, "stone pick", opt_.pick,
                  HeldPose{8.512f, -0.910f, 8.730f, 0.040f, -1.420f, 1.580f, 1.003f},
                  Takes::Stone);
        // ...AND THE SHOVEL, THIRD (user 2026-09-10). Same haft, same
        // swing, so it starts on the PICK's bake for the reason the pick
        // starts on the axe's -- the pose that was tuned for one is the
        // right place to begin the next. Tune it live and use the menu's
        // copy row to bring the numbers back here.
        //
        // THIRD RATHER THAN LAST, and neither end was free: slot zero is
        // what the world opens with and that is the axe's by the
        // giveStartKit rule, and the last slot is the empty hand, which was
        // asked for as the thing the wheel reaches after everything else.
        // Between the pick and the bow is where the hand tools already are.
        //
        // AND IT TAKES SOIL, which is the whole of what makes it a shovel:
        // the loose ground gives to it and stone does not, exactly as wood
        // gives to the axe. See Takes and isSoilMat.
        //
        // ...EXCEPT FOR THE ROLL, AND THE MODEL IS WHY. The axe and the
        // pick are authored 5x1x9 and 7x1x9 -- long up the Z axis, one
        // voxel THIN IN Y, so the head lies in the model's XZ plane. The
        // shovel is 1x3x10: long up Z like the others, but thin in X, with
        // its blade in the YZ plane. It is the same tool turned a quarter
        // turn in the file it was drawn in.
        //
        // Roll is the innermost rotation -- R = Rx(pitch).Ry(yaw).Rz(roll),
        // so Rz acts on the model's own axes before anything else -- which
        // makes it exactly the angle that undoes that. 1.580 - pi/2 puts
        // the shovel's wide axis where the axe's wide axis already sits,
        // so the blade faces across the frame instead of edge-on to it.
        //
        // THIS IS A STARTING POINT AND NOT A FINISHED ANSWER, like every
        // pose on this row: a viewmodel is judged by eye. Tune it live in
        // the settings menu (Y) and use the copy row to bring the numbers
        // back here.
        held_.add(world_, "stone shovel", opt_.shovel,
                  // ...AND HALF A TURN ON THE ROLL (user 2026-09-13: "flip the
                  // shovel 180 degrees vertically so that the stone is facing
                  // upwards like the other tools"). Roll is the innermost
                  // rotation and turns the model about its own long axis, so
                  // pi is exactly a vertical flip -- the blade that hung under
                  // the haft now sits on top of it, where the axe head and the
                  // pick head already are. 0.009 + pi.
                  // ...AND HALF A TURN ON THE PITCH (user 2026-09-13: "flip the
                  // shovel 180 degrees vertically so that the stone is facing
                  // upwards like the other tools"). -1.420 + pi = 1.722.
                  //
                  // THE PITCH, NOT THE ROLL, and the difference is worth a
                  // line because the roll was the obvious guess and it is
                  // wrong. Roll is the innermost rotation, so it turns the
                  // model about its OWN axis -- which spins a shovel on the
                  // spot and leaves the blade exactly where it was; measured,
                  // it changed 2% of the frame. Pitch is the outermost, so it
                  // is the one that acts in the view's own frame, and half a
                  // turn there is what "flip it vertically" means to somebody
                  // looking at the screen.
                  HeldPose{8.512f, -0.910f, 8.730f, 0.040f, 1.722f, 0.009f, 1.003f},
                  Takes::Soil);
        // ...AND THE HOE, FOURTH (user 2026-09-14: "import the hoe from
        // v1"). Same haft as the shovel and the same flip, so it starts on
        // the SHOVEL's bake for the reason the shovel started on the
        // pick's: these three are one shape of tool and a pose tuned for
        // one of them frames the others. Its head is a blade set across the
        // haft rather than along it, which the quarter turn on the roll is
        // for.
        // ...AND HALF A TURN ON THE PITCH (user 2026-09-14: "flip the hoe
        // vertically 180 degrees so that the stone is facing upwards like
        // the rest of the tools"). 1.722 - pi = -1.420, which is the axe's
        // and the pick's own pitch -- so the hoe was the odd one out by
        // exactly the flip the SHOVEL had needed, inherited along with the
        // shovel's bake it started from.
        //
        // THE PITCH, NOT THE ROLL, and the shovel's note is why: roll is
        // the innermost rotation and spins the model about its own long
        // axis, which turns a hoe on the spot and leaves the blade where it
        // was. Pitch is the outermost, so it acts in the VIEW's frame, and
        // half a turn there is what "flip it vertically" means to somebody
        // looking at the screen.
        // ...AND THREE QUARTERS OF A TURN ON THE ROLL, arrived at in two
        // asks: a quarter (2026-09-14, "change the hoes roll by 90
        // degrees") to 1.580, then a half on top of that ("now rotate the
        // hoe roll by 180 degrees") to 4.722.
        //
        // BOTH WRITTEN AS ONE NUMBER rather than as 1.580 + kPi, because a
        // pose row is a BAKE -- seven literals somebody read off the panel
        // and pasted -- and an expression in the middle of one is a value
        // you cannot copy back out. See the copy-pose row in the settings
        // menu, which hands over exactly this form.
        //
        // The head ends up under the haft rather than over it, which is not
        // where the axe and the pick carry theirs. That is the ask; a hoe
        // is swung with the blade turned down.
        held_.add(world_, "stone hoe", opt_.hoe,
                  HeldPose{8.512f, -0.910f, 8.730f, 0.040f, -1.420f, 4.722f, 1.003f},
                  Takes::Earth);
        // THE BOW'S OWN BAKE, from the JS engine's PICK_DEFS for
        // 2026-08-04. It is not the tool family's pose: a bow is held
        // upright across the hand, further out and turned a quarter turn
        // (pitch 1.57) so the limbs stand across the frame rather than
        // along it, and its art is much longer than a hand tool, which is
        // what the larger scale is for.
        // THE BOW'S OWN, carried out by ITS factor -- 100 mm over the
        // 14.6 mm its voxels used to measure, which is not the tools'
        // 9.09 because its scale was not theirs. That difference is the
        // whole bug being fixed here: two hand items on two different
        // voxel sizes. They are on one now, and each keeps the framing it
        // was tuned to.
        held_.addBow(world_, "bow", opt_.bow,
                     HeldPose{12.000f, -1.320f, 6.990f, 0.010f, 1.570f, -0.060f, 1.593f});
        // ...AND A FOURTH SLOT WITH NOTHING IN IT (user 2026-09-07). LAST
        // rather than first, so the wheel reaches it after the bow and the
        // game still opens with the axe in hand -- putting it at slot zero
        // would have changed what you start holding, which was not asked
        // for.
        // -- WHAT THE WHEAT PAYS OUT, AS TWO KIT SLOTS -----------------
        //
        // (user 2026-09-14: "have them drop out of the tall grass (wheat).
        // one a piece ... then the player can absorb the items.")
        //
        // THEY ARE CARRIED ITEMS, NOT A COUNTER. Everything an absorbed
        // drop needs already exists for the axe -- the walk-over pickup,
        // the flight into the chest, the sound, the hand -- and all of it
        // is addressed by a KIT INDEX. Giving wheat a tally of its own
        // would mean a second inventory with none of that, and a pickup
        // path that forks on which of the two kinds of thing you walked
        // over. So a stalk of wheat is a thing you hold, like a pick.
        //
        // AND THEY START OUT OF THE WHEEL. `carried` is false until one is
        // picked up, which is the same state a dropped axe is in -- see
        // HeldItem::take. So the kit still opens on the axe and still
        // scrolls axe / pick / shovel / bow / hand until you have cut some.
        //
        // They TAKE nothing: swinging a stalk of wheat at a rock knocks and
        // moves no voxels, which is what Takes::Nothing already means.
        // ITS OWN POSE, GIVEN RATHER THAN DERIVED (user 2026-09-14). The
        // first number is how far out from the eye the item sits and the
        // stalk wants 11.570 against the tools' 8.799 -- wheat is a long
        // thin thing held up, not a haft gripped at the middle.
        // -- ...AND NOW IT IS GONE FROM THE KIT (user 2026-10-17: "remove the hand held wheat from the game that you
        //    created"): a crumbled crop pays wheat VOXELS (Debris::wheat), and the bread is made of those -- the held
        //    stalk had nothing left to be for. wheatTool_ stays -1; every reader of it already copes (a wild tuft's cut
        //    drops only its seed). The notes and the call below are kept, switched off, for the day it comes back.
        static constexpr bool kHeldWheat = false;
        wheatTool_ = kHeldWheat ? held_.count() : -1;
        // -- ...AND IT KEEPS ALL FOUR OF ITS CREAMS NOW ----------------
        //
        // (user 2026-09-21: "the hand held wheat is still not authoring
        //  the right colors. reload the hand held wheat color palete".)
        //
        // IT WAS FOLDING THEM ON PURPOSE. kRampMergeTol 24 collapsed the
        // wheat's four creams -- 255,243,149 down to 255,238,127, 22.6
        // apart end to end -- into ONE, so the ear was a flat cream and a
        // red rather than the gradient the artist drew. The reasoning is
        // in that constant's own note and it was sound at the time: the
        // wood's table was 250 of 255 full and those three entries were
        // the cheapest thing in it to give up.
        //
        // THAT BUDGET NO LONGER EXISTS. Per-object palettes landed after
        // it -- a colour the wood cannot fit is minted into the MODEL's
        // own table by privateModelEntry, and the held path takes that
        // route like everything else (4,677 private entries across 376
        // models at last count). So the four creams cost the wood nothing
        // it has to find: they either fit or they go private.
        //
        // THE STEAK KEEPS ITS OWN FOLD. Its note is about marbling a
        // player cannot distinguish, which is a different argument from
        // this one and still holds.
        // -- THE WHEAT IS GROWN NOW (user 2026-09-29: "can you replace my
        //    wheat and procedural generate wheat instead. make the tips at the
        //    top bent") -- plantgen's plWheat, four nodding ears; the hand-made
        //    decoration/wheat.vox (opt_.wheat) loads with V2_WHEAT_VOX=1.
        if (kHeldWheat && !(std::getenv("V2_WHEAT_VOX")
                  ? held_.add(world_, "wheat", opt_.wheat,
                              HeldPose{11.570f, -0.910f, 8.730f, 0.040f, -1.420f, 1.580f, 1.000f},
                              Takes::Nothing)
                  : held_.addVox(world_, "wheat", generateWheat(opt_.r.seed), "gen_wheat",
                                 HeldPose{11.570f, -0.910f, 8.730f, 0.040f, -1.420f, 1.580f, 1.000f},
                                 Takes::Nothing)))
            wheatTool_ = -1;
        seedsTool_ = held_.count();
        if (!held_.add(world_, "seeds", opt_.seeds,
                       HeldPose{8.799f, -0.910f, 8.730f, 0.040f, -1.420f, 1.580f, 1.000f}))
            seedsTool_ = -1;
        // THE STICK AND THE PINE SAPLING (user 2026-11-29: "add a stick to the crafting recipe.. only when the wood voxel is
        // selected. a stick from our vox files. has a leaf on it" + "create me a sapling vox file. an existing sapling that
        // you make for the pine trees. have it be craftable with foilage voxels"): decoration/stick_2.vox (a twig with its
        // leaf) and decoration/sapling.vox (tools/make_sapling.py: TreeStream::growStages' first stage of a pine); both pile
        // up (HeldItem::stacks). Poses: the seeds' and the wheat's, a start for a bake
        // (THE HELD STICK GONE -- user 2026-12-03: "remove the hand held sticks from the game"; its pose was
        //  HeldPose{9.592f, -1.633f, 9.092f, -2.736f, 0.727f, 1.859f, 1.000f}, decoration/stick_1.vox)
        held_.add(world_, "sapling", asset("game/assets/decoration/sapling.vox"),
                  HeldPose{11.570f, -0.910f, 8.730f, 0.040f, -1.420f, 1.580f, 1.000f});
        // ...AND THE STEAK, on the same terms as the other two: a thing
        // you hold, stowed until a kill puts one in your hands. Its pose is
        // the seeds' -- a slab held out in front -- rather than the wheat's
        // long-thin one, and it is a starting point for a bake rather than
        // a tuned number.
        steakTool_ = held_.count();
        // -- ...AND ITS COLOURS EXACTLY, LIKE THE REST OF THE KIT ----
        //
        // (user 2026-09-15: "fix the raw steaks color pallette".)
        //
        // IT WAS ALLOWED TO SHARE FOR ONE DAY and sharing is what was wrong
        // with it. The meat is nine colours in two smooth ramps -- five
        // reds twelve apart and four pinks -- and a snap at kModelMatch
        // merges every neighbouring pair: MEASURED, nine authored colours
        // collapse to FIVE. The ramp becomes bands, and worse, the merge is
        // against the WHOLE table rather than within the model, so a
        // steak's red can land on a colour the wood already owns.
        //
        // That was done because the table was full. It is not any more --
        // the seed ramp and the particles settled it at 243 of 255 -- so
        // the steak takes its nine, like the axe takes its fourteen, and
        // the start-up line prints the total so the day it stops fitting is
        // a number rather than a surprise.
        //
        // THE POSE IS THE USER'S BAKE (2026-09-15), not a guess.
        // -- ...AND IT IS FOOD, SO IT IS A BITE STRIP -------------------
        //
        // (user 2026-09-17: "import the eating mechanics from v1 onto all
        //  of the food.")
        //
        // `addFood` rather than `add`, which is the whole change: the steak
        // becomes kEatFrames models of itself being eaten instead of one,
        // and frame 0 is the steak, so nothing about how it looks in the
        // hand moves. Its merge tolerance rides along -- see the note above
        // on why the meat's nine colours must not be snapped.
        // ...THE "raw" PIECE OF IT (user 2026-10-15: base.vox now holds "raw" and "cooked" side by side -- composed whole
        // they lay on top of each other); a file without the names loads whole, as before
        if (!held_.addFood(world_, "steak", opt_.steak + "#raw",
                           // Re-baked 2026-09-19 off the [K] card.
                           HeldPose{8.799f, -1.624f, 8.730f, 0.628f, 0.750f, 1.920f, 1.000f},
                           HeldItem::kSteakMergeTol))
            steakTool_ = -1;
        // ...AND COOKED: a raw steak left 10 s on a campfire comes off it as this (ui/app_room.cpp tickCampfires), the
        // file's "cooked" piece, held and eaten as the raw one is
        cookedSteakTool_ = held_.count();
        // ITS FIVE BROWNS EXACT (user 2026-10-15: "check the color pallete of the cooked steak. it looks off"): they
        // step 6-7 apart, so the raw steak's kSteakMergeTol 12 folded them to four and snapped one to a lighter,
        // oranger shade (150,100,77 -> 162,114,79); what the wood has no room for goes in its own table
        if (!held_.addFood(world_, "cooked steak", opt_.steak + "#cooked",
                           HeldPose{8.799f, -1.624f, 8.730f, 0.628f, 0.750f, 1.920f, 1.000f}, 0))
            cookedSteakTool_ = -1;
        // ...AND BREAD (user 2026-10-17: "wheat voxels can be turned into bread on the e menu. find bread in the vox
        // files" -> "use the base file in the bread file for the asset"): the piece named "base" in the user's
        // source/wip/culinary/bread.vox -- the loaf; the slice and the jar beside it are not loaded. Food, held and eaten
        // as the steak is (its pose a starting point)
        breadTool_ = held_.count();
        if (!held_.addFood(world_, "bread", asset("source/wip/culinary/bread.vox") + "#base",
                           // THE USER'S BAKE (2026-10-17, off the [K] card)
                           HeldPose{8.799f, -1.624f, 8.730f, -1.317f, 1.022f, 1.920f, 1.000f}, 0))
            breadTool_ = -1;
        // ...AND ON THE GROUND IT LIES ON ITS BELLY, as on the E menu (user 2026-10-17: "adjust the levitating bread on the
        // terrain to match the orientation of the bread in the e menu") -- the loaf a quarter turned about its length,
        // floated by every drop of it (Drops::setDropModel)
        if (breadTool_ >= 0) {
            VoxModel src;
            std::string berr;
            if (voxLoadRef(asset("source/wip/culinary/bread.vox") + "#base", &src, &berr)) {
                int dsx = 0, dsy = 0, dsz = 0;
                const int dm = world_.addHeldVox(voxQuarterAboutX(src), "bread (lying)", &dsx, &dsy, &dsz, 0);
                if (dm >= 0) drops_.setDropModel(breadTool_, dm, dsx, dsy, dsz);
            }
        }
        // -- THE APPLE AND THE ORANGE, WHICH ARE THE SAME TWO MODELS -----
        //
        // (user 2026-09-17: "import the apple/oranges pick up mechanic. so
        //  they need to be a handheld now.")
        //
        // THE FILES ARE THE ONES HANGING IN THE TREES. The browser engine
        // makes the same choice and says why: frame 0 of eating an apple
        // IS an apple, so one model for "in your hand" and "in the crown"
        // means the two can never disagree about what an apple looks like.
        // They are 4x3x5 and 3x3x5 -- a 40 cm fruit at the kit's 1 voxel =
        // 10 cm, which is the same scale the wheat and the seeds are on.
        //
        // STOWED, LIKE THE WHEAT AND THE STEAK. Loaded at start-up so the
        // colours are served first-come (a model that waits for a pickup
        // renders as AIR -- see the note over the rifle), and out of the
        // wheel until one is actually picked.
        //
        // THE POSE IS THE SEEDS', which is the kit's "a small thing held
        // out in front" bake rather than the wheat's long-thin one. A
        // starting point for a bake, said as one.
        // -- THE ARROW, AS A THING YOU CAN PICK BACK UP -------------
        //
        // Its own kit slot on the wheat's terms. The model is already
        // loaded for the bow's strip, but a STRIP FRAME IS NOT A TOOL and
        // cannot be carried -- so this is a second registration of the same
        // file, which costs no palette because held colours are served to
        // an EXACT key the first one already took.
        arrowTool_ = held_.count();
        if (!held_.add(world_, "arrow", opt_.arrow,
                       // THE USER'S BAKE, 2026-09-20, off the [I] card. The three
                       // that moved are the arrow's own rotation -- it sat with
                       // the shaft across the view rather than along it.
                       HeldPose{8.799f, -0.910f, 8.730f, -1.606f, -1.326f, 1.641f, 1.000f},
                       Takes::Nothing))
            arrowTool_ = -1;
        // THE USER'S BAKE, off the [K] card. It drops the fruit 67 cm in
        // the hand's own units from the seeds' starting pose -- the note
        // above called that pose "a starting point for a bake, said as
        // one", and this is the bake. ONE POSE FOR BOTH: an apple and an
        // orange are 4x3x5 and 3x3x5 of the same kit scale, so a pose that
        // sits one correctly sits the other (user: "apply these new
        // positions for the apple as well since they are the same shape").
        //
        // RE-BAKED 2026-09-19: roll 1.580 -> 1.231, the user's own card
        // again ("apple { 8.799, -1.577, 8.730, 0.040, -1.420, 1.231,
        // 1.000 }. apply this to the orange too"). A fifth of a radian
        // about the shaft and nothing else moves -- the fruit turns in the
        // hand, it does not change where the hand is.
        appleTool_ = held_.count();
        if (!held_.addFood(world_, "apple", opt_.apple,
                           HeldPose{8.799f, -1.577f, 8.730f, 0.040f, -1.420f, 1.231f, 1.000f}))
            appleTool_ = -1;
        // THE CARROT (user 2026-10-20: "have it where when the player left clicks the carrot, the player picks it
        // up"): the whole carrot, root and all, as a food -- what a patch's carrot is pulled up as (pickCarrot). Held as
        // the apple is.
        carrotTool_ = held_.count();
        if (!held_.addFood(world_, "carrot", v2::asset("game/assets/culinary/carrot.vox"),
                           HeldPose{8.799f, -1.577f, 8.730f, 0.040f, -1.420f, 1.231f, 1.000f}))
            carrotTool_ = -1;
        onionTool_ = held_.count();   // ...AND THE ONION, likewise
        if (!held_.addFood(world_, "onion", v2::asset("game/assets/culinary/onion.vox"),
                           HeldPose{8.799f, -1.577f, 8.730f, 0.040f, -1.420f, 1.231f, 1.000f}))
            onionTool_ = -1;
        orangeTool_ = held_.count();
        if (!held_.addFood(world_, "orange", opt_.orange,
                           HeldPose{8.799f, -1.577f, 8.730f, 0.040f, -1.420f, 1.231f, 1.000f}))
            orangeTool_ = -1;
        // -- THE ASSAULT RIFLE, ON THE WHEAT'S TERMS AND FOR A NEW REASON -
        //
        // (user 2026-09-17: "spawn the player in with an assault rifle when
        // spawning into the o. dont let the player have the gun in the
        // regular sandbox yet.")
        //
        // THE MECHANISM IS ALREADY HERE. A kit slot that is loaded but not
        // in the wheel is exactly what the wheat, the seeds and the steak
        // are, and `stow` is the whole of how they do it -- so the gun is a
        // fourth one of those and needs nothing new. What is new is WHO
        // takes it out of the wheel again: those three are given by picking
        // one up in the world, and this one is given by a DOOR. See
        // standInLevel and leaveLevel.
        //
        // LOADED AT START-UP EVEN THOUGH IT IS NOT CARRIED, which is the
        // whole point of putting it here and not behind the keypress. The
        // note over opt_.rifle has the argument: colours are served
        // first-come, [O] happens minutes later, and a model that asks then
        // is a model that renders as air. This is the same reasoning that
        // moved the pause room to the front and that broke the stone tools
        // when it was got wrong.
        //
        // -- THE POSE, DERIVED FROM THE TRANSFORM RATHER THAN GUESSED ----
        //
        // A GUN POINTS WHERE YOU ARE LOOKING, and nothing else in this kit
        // does, so none of the bakes above is a starting point. The first
        // cut borrowed the axe's row with the roll taken off and put a 1.1 m
        // rifle STANDING ON END half a metre from the eye -- a wall of dark
        // blocks filling a third of the frame, which is not a thing you
        // recognise as a mistuned pose.
        //
        // So it is worked out from HeldItem::instanceFor instead. That
        // function maps the pose's three axes onto the model's, and the
        // mapping is not the identity -- the model's HEIGHT takes `az` and
        // its DEPTH takes `ay`, which is the swap scene/vox.h's header
        // warns about. Written out at yaw 0:
        //
        //     ax = ( cr,  sr.cp,  sr.sp )   -> the model's WIDTH  (sx = 3)
        //     az = (  0,   -sp,     cp   )  -> the model's HEIGHT (sy = 4)
        //     ay = (-sr,  cr.cp,  cr.sp )   -> the model's DEPTH  (sz = 11)
        //
        // and camera space is x right, y up, z forward. This gun is long
        // down its DEPTH, so what is wanted is ay = +-(0, 0, 1) with az
        // still (0, 1, 0). Pitch = -pi/2 gives sp = -1, cp = 0 and settles
        // the second of those on its own -- az = (0, 1, 0) with no roll
        // term in it at all, so the gun is upright whatever the roll does.
        // What is left is
        //
        //     ay = (-sr, 0, -cr)        the barrel
        //     ax = ( cr, -sr,  0)       the width
        //
        // -- AND THE ROLL IS THEREFORE A 180 DEGREE TURN, NOT A TWIST -----
        //
        // (user 2026-09-17: "flip the assault rifle around 180 degrees. the
        // point that is facing the player is now facing away from the
        // player.")
        //
        // With the pitch above, roll only ever takes sr = 0, and the two
        // ends of it are a pair:
        //
        //     roll = pi   ->  ay = (0, 0,  1)   barrel AWAY, ax = (-1,0,0)
        //     roll = 0    ->  ay = (0, 0, -1)   barrel TOWARD YOU, ax = (1,0,0)
        //
        // Both flip together, az does not move, and the determinant is
        // unchanged -- so this is a rotation about the VERTICAL axis and
        // not a mirror, which is exactly the half turn that was asked for.
        // It shipped at pi and the muzzle was pointing back at the player;
        // it is 0 now.
        //
        // Worth saying because it is the one rotation here that is NOT
        // guessable from the number: a roll of zero reads as "no roll", and
        // on this pose it is the half turn.
        //
        // THE OFFSET IS THE CENTRE OF THE BOX, in world voxels from the eye
        // -- so the 11-voxel barrel runs from 0.35 m to 1.45 m in front of
        // you, clear of the near plane at one end and not poking into the
        // scenery at the other. Right and down by a hand's width, which is
        // where a viewmodel sits.
        //
        // IT IS STILL A BAKE WAITING TO HAPPEN. Tune it live and use the
        // settings menu's copy-pose row to bring the numbers back here,
        // exactly as the hoe and the steak were baked.
        //
        // AND ITS RAMP SURVIVES AT kGunMergeTol -- see mergeTolFor, which
        // carries the measurement: eight entries of eleven, worst voxel
        // 3/255 out, against the five-entry fold that was reported as "the
        // guns color pallete is off". The tolerance passed here MUST match
        // what mergeTolFor answers for this path or the reservation claims
        // entries the load never asks for.
        //
        // THE POSE IS THE USER'S BAKE (2026-09-17), off the live panel.
        //
        // -- ...AND WHERE IT GOES WHEN THE RIGHT BUTTON IS DOWN ---------
        //
        // Centred on x, up to just under the eye line, and a little closer
        // in. The rotations are the hip pose's untouched -- a gun that is
        // already pointing where you are looking does not need to turn to
        // be aimed, it only needs to come up -- so the ease has nothing to
        // do but travel, and no angle in it can wrap the wrong way round.
        //
        // y = -1.6 rather than 0: the model is 4 voxels tall and the pose
        // names the CENTRE of its box, so this puts the top of the receiver
        // about level with the eye and the barrel just under the crosshair,
        // which is where a sight picture sits.
        // THE USER'S BAKE (2026-09-17), read off the [K] sights card.
        // -- BOTH POSES SIT ONE VOXEL LOWER THAN THE BAKE DID ----------
        //
        // The user's two bakes are y = -3.500 (hip) and y = -2.600
        // (sights), read off the [K] cards on 2026-09-17, and what is
        // written below is each of them MINUS ONE.
        //
        // THE MODEL GREW A MAGAZINE WELL UNDER IT. The rifle is now a
        // strip -- the rest pose plus the nine reload frames -- and a
        // strip's frames share one box (HeldItem::addGun). The tallest
        // frame is 6 voxels where the rest pose is 4, so the shared box is
        // two rows deeper than the gun, and those rows go UNDERNEATH it
        // because that is where the frames line up (see HeldItem::fitStrip,
        // which measures it rather than assuming it).
        //
        // A pose names the CENTRE of the box and the corner is derived from
        // it -- centre less half the box down each axis -- so a box two
        // rows taller puts its centre one row lower relative to the gun,
        // and the gun would ride one voxel (10 cm at scale 1) UP the screen
        // for nothing. Subtracting one from y is exactly that, cancelled.
        //
        // So these are still the user's numbers. If the strip is ever
        // re-authored so the tallest frame is not 6, this arithmetic moves
        // with it -- the rest pose alone cannot tell you what the box is.
        static const HeldPose kRifleAds{0.000f, -3.600f, 8.000f,
                                        0.000f, -1.571f, 0.000f, 1.000f};
        rifleTool_ = held_.count();
        if (!held_.addGun(world_, "assault rifle", opt_.rifle, opt_.rifleReload,
                          HeldPose{7.248f, -4.500f, 9.135f, 0.000f, -1.571f, 0.000f, 1.000f},
                          HeldItem::kGunMergeTol, &kRifleAds))
            rifleTool_ = -1;
        // -- THE PISTOL, ONE SLOT ABOVE THE RIFLE -----------------------
        //
        // (user 2026-09-18: "import the pistol asset into the fps mode. put
        // it in the inventory, when the player scrolls up it selects it.")
        //
        // ORDER IS THE ASK, AGAIN. The wheel is cycle(+1) on scroll up, so
        // "scroll up and it selects the pistol" means the very next slot
        // after the rifle and nothing else will do. That sentence used to
        // belong to the bulb below, which has not been handed to the player
        // in the level since "remove the lightbulb from the hand on the fps
        // map" -- so nothing is between these two that is ever in the wheel
        // at the same time as the gun.
        //
        // THE POSE IS A FIRST BAKE AND IT IS DERIVED, not eye-tuned: the
        // rifle's own bake, moved by the difference between the two models.
        // The pistol's shared box is 5 x 5 x 8 against the rifle's 3 x 6 x
        // 11, and the three terms follow from that --
        //
        //   x  the gun body sits at the HIGH-x end of its box (the magazine
        //      comes in from the low side during the reload -- see
        //      fitStrip), so the box centre is a voxel left of the body:
        //      7.248 - 1 = 6.25.
        //   y  the rifle's body sits at the TOP of its box, one voxel above
        //      its centre; the pistol fills its box, so it needs that voxel
        //      back: -4.5 + 1 = -3.5.
        //   z  THE RIFLE'S OWN DEPTH, 9.135, AND THAT IS THE ANSWER TO "IS
        //      IT THE SAME VOXEL SIZE" (user 2026-09-18: "can you make sure
        //      the pistol is the same voxel size as the assault rifle").
        //
        //      IT ALWAYS WAS, in the only sense the pose can express it:
        //      `scale` is 1.000 on both, and HeldItem::xform builds the
        //      instance from `pose.scale * VOXEL_M`, so one model voxel is
        //      one world voxel -- 10 cm -- for both guns and for every
        //      other thing in the kit.
        //
        //      WHAT WAS DIFFERENT WAS THE DISTANCE, and on screen that is
        //      indistinguishable from a scale. The first cut put the pistol
        //      at 7.600 so its grip sat where the rifle's stock does; 15 cm
        //      nearer the eye is 20% more angle per voxel, so the same-sized
        //      voxels drew bigger. Held at the rifle's own depth they
        //      measure the same, which is what was asked. The pistol is
        //      SHORTER, so its muzzle now stops 30 cm short of where the
        //      rifle's does -- that is the gun being a different gun rather
        //      than a different size.
        //
        // Tune it live on [K] and use the copy-pose row, exactly as the
        // rifle's and the hoe's were baked.
        // SHIPPED AT THE USER'S OWN BAKE (2026-09-18, off the [K] card):
        // {-1.000f, -2.933f, 8.000f}. Both terms moved off the derived
        // number -- the sight sits LEFT of the pistol's centreline where
        // the rifle's is on it, and a third of a voxel lower.
        static const HeldPose kPistolAds{-1.000f, -2.933f, 8.000f,
                                         0.000f, -1.571f, 0.000f, 1.000f};
        pistolTool_ = held_.count();
        // -- ...AND IT LOADS LIKE A REVOLVER ---------------------------
        //
        // (user 2026-09-18: "its a standard revolver with 6 rounds".)
        //
        // The last two arguments are the whole of it: ONE TURN of the strip
        // takes kPistolReloadMs and loads ONE round, so the gun plays it
        // once per empty chamber. The rifle takes the defaults -- 1800 ms,
        // and 0 meaning "this turn loads the magazine".
        if (!held_.addGun(world_, "pistol", opt_.pistol, opt_.pistolReload,
                          HeldPose{6.250f, -3.500f, 9.135f, 0.000f, -1.571f, 0.000f, 1.000f},
                          HeldItem::kGunMergeTol, &kPistolAds, kPistolReloadMs,
                          /*reloadRounds=*/1))
            pistolTool_ = -1;
        // -- THE HUNTING RIFLE, THE WOOD'S OWN GUN ----------------------
        //
        // (user 2026-09-29: "load in the hunting rifle into the sandbox ...
        // the hunting rifle should share similar mechanics to the assault
        // rifle in the arcade mode. make the rifle kill all of life in 1
        // hit.")
        //
        // THE ASSAULT RIFLE'S GUN IN EVERY RESPECT BUT THREE: five rounds,
        // a bolt's 1.1 s between them (see kHuntMag / kHuntIntervalMs), and
        // its own reload strip. Same trigger, recoil, climb, tracer, muzzle,
        // [R] and badge. THE POSE IS DERIVED from the assault rifle's bake:
        // the model is 4 x 5 x 14 against 3 x 4 x 11, so its box centre is
        // a voxel and a half further out to keep the stock where the other
        // gun's is, and half a voxel higher for the box being shallower.
        // Tune it on [K] and bake it back here like the others.
        static const HeldPose kHuntAds{-0.558f, 0.113f, 14.330f, 0.000f, -1.571f, 0.000f, 1.000f};   // the user's bake, 2026-09-29 (second)
        huntTool_ = held_.count();
        if (!held_.addGun(world_, "hunting rifle", opt_.huntRifle, opt_.huntRifleReload,
                          HeldPose{7.248f, -0.066f, 15.266f, 0.000f, -1.571f, 0.000f, 1.000f},   // the user's bake, 2026-09-29
                          HeldItem::kGunMergeTol, &kHuntAds, kReloadMs, 0,
                          // THE BOLT, WORKED AFTER EVERY SHOT (user 2026-09-29: "the 2
                          // silver voxels ... need to come backwards after the fire has
                          // shot") -- fire/00..16 over 1 s, inside the 1.1 s between rounds
                          opt_.huntRifleFire, 1000.0f))
            huntTool_ = -1;
        // -- THE BULB, RIGHT AFTER THE RIFLE ---------------------------
        //
        // ORDER WAS THE ASK HERE TOO, AND IT HAS BEEN SUPERSEDED. "put a
        // bulb in my hand when I scroll up from the assault rifle" made
        // this the very next slot after the gun; the lamp was then taken
        // out of the wheel in the level altogether ("remove the lightbulb
        // from the hand on the fps map"), and the slot above the rifle is
        // the PISTOL now. The two never share a wheel, so neither sentence
        // is broken by the other.
        //
        // A LEVEL TOOL, like the rifle: stowed at start-up, handed over by
        // the door, taken back on the way out. It edits nothing in the wood
        // and there is nothing in the wood for it to edit.
        bulbTool_ = held_.count();
        if (!held_.add(world_, "lightbulb", opt_.bulb,
                       HeldPose{7.248f, -3.500f, 9.135f, 0.000f, -1.420f, 0.000f, 1.000f},
                       Takes::Nothing))
            bulbTool_ = -1;
        if (wheatTool_ >= 0) held_.stow(wheatTool_);
        if (seedsTool_ >= 0) held_.stow(seedsTool_);
        if (steakTool_ >= 0) held_.stow(steakTool_);
        if (cookedSteakTool_ >= 0) held_.stow(cookedSteakTool_);
        if (breadTool_ >= 0) held_.stow(breadTool_);
        // ...AND THE FRUIT, for the wheat's reason: loaded so the colours
        // are served, out of the wheel until one is picked.
        if (arrowTool_ >= 0) held_.stow(arrowTool_);
        if (appleTool_ >= 0) held_.stow(appleTool_);
        if (orangeTool_ >= 0) held_.stow(orangeTool_);
        // ...AND THE GUN IS STOWED WITH THEM, which is what keeps it out of
        // the sandbox. Nothing in the wood can give it back -- there is no
        // pickup for it and no recipe -- so the only route to `carried` is
        // the level door.
        if (rifleTool_ >= 0) held_.stow(rifleTool_);
        // ...AND THE PISTOL WITH IT, for the same reason and by the same
        // door: it is the level's, and nothing in the wood can hand it over.
        if (pistolTool_ >= 0) held_.stow(pistolTool_);
        if (bulbTool_ >= 0) held_.stow(bulbTool_);

        held_.addEmpty("empty hand");
        // ...WITH THE BODY'S ARM IN IT (see bareArmVox): low in the right of the view, reaching in and up toward the
        // middle, the shoulder off the bottom corner -- Minecraft's. The 10 cm man's arm, at 10 cm, whichever body
        // is worn. A starting point, judged by eye: tune it live (Y) and copy the row back here.
        {
            VoxModel arm;
            int sx = 0, sy = 0, sz = 0, m = -1;
            if (bareArmVox(asset("game/assets/player"), &arm)) m = world_.addHeldVox(arm, "bare arm", &sx, &sy, &sz);
            if (m >= 0) held_.setBare(held_.count() - 1, m, sx, sy, sz, kBareArmPose);
            if (m >= 0) std::printf("  arm      bare arm in the empty hand (slot %d)\n", held_.count() - 1);
            else std::printf("  arm      NO bare arm (player parts missing)\n");
        }
        // THE FEATHER, the crafting grid's (user 2026-10-12: "when pressing e, have the feather appear in the right
        // hand"): after the empty hand, so no tool's index moves; stowed with the rest below, handed over and
        // taken back by setCraftOpen. Low in the right of the view, turned a little edge-on (its 5 x 5 voxels
        // face-on at the lightbulb's pose were a white slab across the bottom middle).
        // ...THE HAMMER SINCE (user 2026-10-12: "instead of the feather in hand on the e menu, put the hammer in
        // the right hand"): a stone hammer grown like the stone tools -- 5 x 9 x 1, a wooden haft, a lashed stone
        // head -- on the stone axe's pose (featherTool_ keeps its name: the E menu's hand tool)
        featherTool_ = held_.count();
        {
            VoxModel hm;
            hm.sx = 5, hm.sy = 1, hm.sz = 9;
            hm.m.assign(size_t(hm.sx * hm.sy * hm.sz), 0);
            hm.pal[0] = {126, 88, 54, 255};    // the haft
            hm.pal[1] = {104, 72, 44, 255};    // ...its grain
            hm.pal[2] = {150, 150, 154, 255};  // the head's stone
            hm.pal[3] = {120, 120, 126, 255};  // ...its shade
            hm.pal[4] = {96, 96, 102, 255};    // ...its dark edge
            hm.pal[5] = {70, 50, 34, 255};     // the lashing
            auto at = [&](int x, int z) -> uint8_t & { return hm.m[size_t(x + z * hm.sx)]; };
            for (int z = 0; z < 7; ++z) at(2, z) = uint8_t(z % 3 == 2 ? 2 : 1);
            for (int x = 0; x < 5; ++x) at(x, 7) = uint8_t(x == 0 || x == 4 ? 5 : 3), at(x, 8) = uint8_t(x == 0 || x == 4 ? 4 : 3);
            at(2, 6) = 6;   // the lashing under the head
            // ...THE ESC MENU'S OWN HAMMER since (user 2026-10-12: "the hammer in the hand when pressing e is not the
            // right hammer. it should be the hammer located in the esc menu"), and ITS PENCIL since -- see
            // craftHandVox; the grown hammer above only if the file will not read
            // ...AND THE HAMMER AGAIN (user 2026-10-28: "when pressing x for crafting, place a hammer in the right hand as
            // before"): the workbench's piece 0, mirrored as the pencil was, on the same pose (the pencil had the hammer's)
            {
                VoxModel wm;
                if (workbenchPieceVox(0, &wm)) hm = std::move(wm);
            }
            if (!held_.addVox(world_, "hammer", hm, "hammer (workbench.vox)",
                                HeldPose{12.515f, -4.625f, 8.730f, 0.040f, -1.809f, 1.658f, 1.000f}, Takes::Nothing)) featherTool_ = -1;   // (the user's bake 2026-10-30, off the [K] card)
        }
        // THE INVENTORY'S HAND, THE FEATHER (user 2026-10-28: "when pressing e for inventory, place the feather"): a
        // feather of the menu's own on the carried feather's pose -- giving and stowing the one you carry would change
        // what you carry. Before the kit's feather, so a lookup by name that keeps the last match finds that one
        invHandTool_ = held_.count();
        if (!held_.add(world_, "feather", opt_.feather, HeldPose{8.799f, -2.768f, 8.730f, 0.040f, -1.459f, -0.093f, 1.000f},
                       Takes::Nothing))
            invHandTool_ = -1;
        // THE CAMPFIRE, a thing to carry once made (user 2026-10-13: "put the campfire in the e menu") -- stowed at
        // start like every tool; the E menu hands it over (ui/app_room.cpp: campfireVox, kCraftables)
        {
            // ...BURNING IN THE HAND TOO (user 2026-10-15: "make sure that the campfire is animated in the hand, and also
            // glowing in the hand"): every flame frame, looped at the placed one's pace, the flame the sparks' voxel
            std::vector<VoxModel> cf;
            if (campfireFrames(&cf) && !cf.empty()) {
                const size_t forcedWas = world_.forcedColour_.size();
                for (const VoxModel &f : cf) campfireFlameIsSpark(world_, f);   // (its flame glows in the hand too)
                const int t = held_.count();
                if (held_.addVox(world_, "campfire", cf[0], "campfire (decoration/campfire.vox)",
                                 HeldPose{0.408f, -2.857f, 8.429f, -0.021f, -1.453f, -0.043f, 1.000f}, Takes::Nothing) &&   // (the user's pose 2026-12-07)
                    !held_.addLoopFrames(world_, t, cf, "campfire", float(kCampFrameMs)))
                    std::printf("  campfire: the hand's flame frames did not load -- it is held still%c", 10);
                world_.forcedColour_.resize(forcedWas);
            }
        }
        loadRod();      // the fishing rod and the stone spear (user 2026-10-24) -- see rodTool_
        loadTorch();    // the left hand's torch (user 2026-10-12) -- see torchModels_
        loadBarrels();  // the barrels [1] and [2] set down (user 2026-11-02) -- see barrels_
        // THE OAR (user 2026-11-28: "find my ore.vox file and add it to the player model and inventory"): the user's
        // source/wip/technology/ore.vox is a canoe paddle -- an 18-voxel shaft with a 3-wide blade at one end, light wood
        // -- held as the spear is (a long haft up its z; in F5 in the body's fist), and kept: kitTool hands it over at the
        // start and on every respawn (by name -- no member of its own, so a live reload keeps ForestApp's layout)
        // (...IN THE CANOE'S CEDAR -- user 2026-11-29: "can you retexture my ore to match the color and texture of the canoe":
        //  game/assets/vehicles/oar_cedar.vox, the same 28 voxels in the hull's own shades (canoe_body.vox's, by how often
        //  the hull uses each), its grain running along the shaft like the hull's planks, the blade's edges the gunwale's
        //  dark. The user's ore.vox is left as it was)
        held_.add(world_, "oar", asset("game/assets/vehicles/oar_cedar.vox"),
                  HeldPose{8.799f, -0.910f, 8.730f, 0.040f, -1.420f, 1.580f, 1.000f}, Takes::Nothing);
        // THE ESC MENU'S THINGS, TO CARRY (user 2026-10-25: "put the feather, pencil, hammer, clippers, and compass in
        // the inventory"): the feather's own .vox, the workbench's pencil, hammer and pliers (the menu's buttons), and
        // the compass's first frame with its gold -- stowed with the rest below, the opening kit hands them over
        // (giveRodKit). The hammer and the feather are second ones: featherTool_'s and invHandTool_'s are the menus' own hands.
        {
            const HeldPose flat{8.799f, -0.910f, 8.730f, 0.040f, -1.809f, 1.658f, 1.000f};   // (the menu pencil's)
            const HeldPose held{8.799f, -0.910f, 8.730f, 0.040f, -1.420f, 1.580f, 1.000f};   // (the spear's)
            // (the feather's own, the user's bake off the [K] card, 2026-10-26)
            held_.add(world_, "feather", opt_.feather, HeldPose{8.799f, -2.768f, 8.730f, 0.040f, -1.459f, -0.093f, 1.000f},
                      Takes::Nothing);
            static const char *const kPiece[3] = {"pencil", "hammer", "clippers"};
            static const int kPieceAt[3] = {4, 0, 5};
            for (int k = 0; k < 3; ++k) {
                VoxModel vm;
                if (workbenchPieceVox(kPieceAt[k], &vm))
                    held_.addVox(world_, kPiece[k], vm, std::string(kPiece[k]) + " (workbench.vox)", flat, Takes::Nothing);
            }
            std::vector<VoxModel> cm;
            std::vector<uint8_t> seq;
            float pivot[3] = {};
            std::string err;
            // (the user's bake, 2026-10-25)
            const HeldPose compassPose{9.659f, -3.511f, 8.730f, -0.311f, -2.879f, 3.142f, 1.000f};
            if (compassVoxModels(&cm, &seq, pivot, &err) && !seq.empty()) {
                compassTool_ = held_.count();
                if (!held_.addVox(world_, "compass", cm[seq[0]], "compass (compass.vox)", compassPose, Takes::Nothing))
                    compassTool_ = -1;
            }
            // ...AND EVERY NEEDLE, WITH WHERE ITS RED END POINTS (see compassModels_): the red voxels' middle less the
            // dial's, across the file's x/y -- only a needle boxed as the first is (or the hand's pose would jump)
            for (size_t k = 0; compassTool_ >= 0 && k < cm.size(); ++k) {
                const VoxModel &mo = cm[k];
                double rx = 0.0, ry = 0.0;
                int rn = 0;
                for (int z = 0; z < mo.sz; ++z)
                    for (int y = 0; y < mo.sy; ++y)
                        for (int x = 0; x < mo.sx; ++x) {
                            const uint8_t c = mo.at(x, y, z);
                            if (!c) continue;
                            const auto &p = mo.pal[size_t(c - 1)];   // (entry c is pal[c - 1])
                            if (p[0] > 150 && p[1] < 100 && p[2] < 100) rx += x + 0.5, ry += y + 0.5, ++rn;
                        }
                if (!rn) continue;
                int sx = 0, sy = 0, sz = 0;
                const int md = world_.addHeldVox(mo, "compass needle " + std::to_string(k), &sx, &sy, &sz, 0);
                const Tool &ct = held_.tool(compassTool_);
                if (md < 0 || sx != ct.sx || sy != ct.sy || sz != ct.sz) continue;
                compassModels_.push_back(md);
                compassRed_.push_back({float(rx / rn) - pivot[0], float(ry / rn) - pivot[1]});
            }
            std::printf("  compass  %d needles that point north in the hand\n", int(compassModels_.size()));
            // THE FLINT AND STEEL (user 2026-10-26) -- see flintFrames_: every frame a held model in one box, the orange
            // spark the sparks' own voxel ("apply the spark voxel properties to the orange voxel in the file")
            std::vector<VoxModel> ff;
            if (flintSteelFrames(&ff, true, &flintParts_) && !ff.empty()) {
                const size_t forcedWas = world_.forcedColour_.size();
                for (const VoxModel &f : ff) campfireFlameIsSpark(world_, f);
                flintTool_ = held_.count();
                // (the user's bake, 2026-10-26; moved right 7.058 -> 8.916, the user's again 2026-12-03)
                const HeldPose flintPose{8.916f, -3.511f, 9.454f, -0.128f, 1.667f, 1.936f, 1.000f};   // (yaw/pitch the user's again, 12-03 late)
                if (!held_.addVox(world_, "flint and steel", ff[0], "flint and steel (technology/flint_steel.vox)", flintPose, Takes::Nothing))
                    flintTool_ = -1;
                for (size_t k = 0; flintTool_ >= 0 && k < ff.size(); ++k) {
                    int sx = 0, sy = 0, sz = 0;
                    const int md = world_.addHeldVox(ff[k], "flint and steel " + std::to_string(k), &sx, &sy, &sz, 0);
                    const Tool &ft = held_.tool(flintTool_);
                    if (md < 0 || sx != ft.sx || sy != ft.sy || sz != ft.sz) break;
                    flintFrames_.push_back(md);
                }
                // ...AND ON THE GROUND THE RIGHT WAY UP (user 2026-12-03: "when dropping the flint and steel on the ground, its
                // upside down"): the hand's frames are TURNED (flintSteelFrames: x and the file's z run backward, for the
                // hand's bake), and a drop floated that model -- so every drop of it floats the unturned rest frame, the
                // showcase's (Drops::setDropModel, as the bread's lying loaf)
                if (flintTool_ >= 0) {
                    std::vector<VoxModel> uf;
                    if (flintSteelFrames(&uf, false) && !uf.empty()) {
                        int dsx = 0, dsy = 0, dsz = 0;
                        const int dm = world_.addHeldVox(uf[0], "flint and steel (lying)", &dsx, &dsy, &dsz, 0);
                        if (dm >= 0) drops_.setDropModel(flintTool_, dm, dsx, dsy, dsz);
                    }
                }
                world_.forcedColour_.resize(forcedWas);
                // THE STRIKE, BY THE WHITE PIECE (user 2026-10-26: "time the sparks correctly to the timing of the white
                // piece on the flint and steel"): its voxels' middle on each frame (object space: x, height, depth), and
                // the frame it is furthest from where it starts -- the end of its stroke across the steel (frame 3 of the
                // file's 8). The sparks fly from it there and only there; the file's own spark is gone (flintSteelFrames).
                std::vector<std::array<float, 4>> white;
                for (const VoxModel &f : ff) {
                    double sx = 0.0, sy = 0.0, sz = 0.0;
                    int n = 0;
                    for (int z = 0; z < f.sz; ++z)
                        for (int y = 0; y < f.sy; ++y)
                            for (int x = 0; x < f.sx; ++x) {
                                const uint8_t v = f.at(x, y, z);
                                if (!v) continue;
                                const auto &c = f.pal[size_t(v) - 1];
                                if (c[0] > 240 && c[1] > 240 && c[2] > 240) sx += x + 0.5, sy += z + 0.5, sz += y + 0.5, ++n;
                            }
                    white.push_back(n ? std::array<float, 4>{float(sx / n), float(sy / n), float(sz / n), 1.0f}
                                      : std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f});
                }
                int strike = -1;
                float far2 = 0.0f;
                for (size_t k = 1; k < white.size(); ++k) {
                    if (white[k][3] < 0.5f || white[0][3] < 0.5f) continue;
                    const float dx = white[k][0] - white[0][0], dy = white[k][1] - white[0][1], dz = white[k][2] - white[0][2];
                    if (dx * dx + dy * dy + dz * dz > far2 + 1e-3f) far2 = dx * dx + dy * dy + dz * dz, strike = int(k);
                }
                flintSparkAt_.assign(ff.size(), std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f});
                if (strike >= 0) flintSparkAt_[size_t(strike)] = white[size_t(strike)];
                std::printf("  flint    flint and steel, %d strike frames (right button)\n", int(flintFrames_.size()));
            }
        }
        if (!freshEachLaunch()) loadVoxMem();   // the voxel memory, as it was left (see saveVoxMem)
        loadCraftItems();   // ...and the crafting showcase's models, off the tools just loaded
        loadTrophy();       // ...and the discovery's trophy (ui/app_hud.cpp)
        loadCampfires();    // ...and a placed campfire's flame frames (ui/app_room.cpp)
        loadBuildHouse();   // ...and [B]'s cottage, run.bat's only (--build-mode, player/app_actions.cpp)
        loadBridges();      // ...and the map's road bridges (<map>.vbbridges, world/app_bridge.cpp)
        loadNightEyes();    // ...and the life's glowing eyes after dark (ui/app_room.cpp)
        loadCrops();        // ...and the wheat a seed grows into (ui/app_room.cpp)
        loadEggs();         // ...and the hens' eggs (ui/app_room.cpp)
        loadHearts();       // ...and a deer couple's hearts (ui/app_room.cpp)
        if (!freshEachLaunch()) loadWorld();   // ...and the world as you left it: the digs, the worked trees, the campfires (world/app_spawn.cpp)
        loadCaves();        // ...and the caves, after the saved digs (they take the ground from under themselves -- world/app_cave.cpp)
        if (caves_.empty()) loadCaveLife();   // ...their life's models now, behind the loading screen, not mid-flight
        caveResume();       // ...and a launch that left off inside one, put back in it (not on the hillside over it)
        houseResume();      // ...and one that left off up in a placed cabin, on its floor (not at its foot)
        // -- THE WOOD'S KIT IS THE AXE AND THE HUNTING RIFLE, AND NOTHING
        //    ELSE (user 2026-09-29: "remove all the tools in hand except
        //    the axe. so just axe and rifle") --------------------------
        // Everything else stays LOADED -- its colours are served and a
        // pickup (a steak, an apple, wheat) can still hand one over -- but
        // it starts out of the wheel. The empty hand goes too.
        // -- ...AND NOW NOTHING AT ALL (user 2026-10-13: "have the player now spawn with nothing in inventory. only
        //    the hand should be showing on first spawn"): every tool starts stowed, the bare arm's slot in the hand.
        //    (A respawn still hands back the axe and rifle -- kitTool, the user's rule of 2026-09-30.)
        // -- ...EXCEPT THE HUNTING RIFLE (user 2026-10-13: "actually spawn the player with the hunting rifle again"):
        //    the hand in front, the rifle one slot over in the wheel.
        // -- ...AND NOT EVEN THAT (user 2026-10-13, later: "remove the rifle from the players inventory by default"):
        //    the bare arm alone. (A respawn's kit is kitTool's, unchanged.)
        const bool toolNamed = opt_.tool != 0;   // (--tool N: a test's own hand -- see the rod kit below)
        {
            int bareSlot = -1;
            for (int i = 0; i < held_.count(); ++i)
                if (held_.tool(i).bare >= 0) bareSlot = i;
            for (int i = 0; i < held_.count(); ++i)
                if (held_.tool(i).bare < 0) held_.stow(i);   // (the bare arm alone stays)
            if (opt_.tool == 0 && bareSlot >= 0) opt_.tool = bareSlot;
            // ...but a tool a test names with --tool is handed back, or
            // every harness that opens with the bow or the hoe holds air
            else if (opt_.tool > 0 && opt_.tool < held_.count()) held_.give(opt_.tool);
        }
        held_.select(opt_.tool);
        // -- ...AND ON earth.bat THE AXE AND THE HUNTING RIFLE (user 2026-11-14: "in the players inventory.... spawn an
        //    axe and a hunting rifle. only accessible when the user exits a vehcile"): --start-kit puts the wood's kit
        //    (kitTool's two -- what a respawn hands back anyway) in the wheel, the bare hand still in front. You spawn in
        //    the plane (--spawn-plane), where nothing comes to hand and X / E open nothing (openShowcase) -- out of it,
        //    they are there
        if (opt_.startKit && !toolNamed && !resetOwedAt(opt_))   // (the reset's launch: nothing -- kSpawnResetGen)
            for (int i = 0; i < held_.count(); ++i)
                if (kitTool(i)) held_.give(i);
        // (--kit NAMES -- physics.bat: the kit said in the log, and its FIRST tool in the hand -- a sandbox opens ready to
        //  swing, user 2026-11-26: "spawn the player with an axe and hunting rifle")
        if (!opt_.kitNames.empty() && !toolNamed) {
            std::string said;
            int first = -1;
            for (int i = 0; i < held_.count(); ++i)
                if (kitTool(i)) {
                    said += (said.empty() ? "" : ", ") + std::string(held_.tool(i).name ? held_.tool(i).name : "?");
                    const std::string nm = held_.tool(i).name ? held_.tool(i).name : "";
                    const size_t c = opt_.kitNames.find(',');
                    std::string head = opt_.kitNames.substr(0, c);
                    for (char &ch : head) if (ch == '_') ch = ' ';
                    if (nm == head) first = i;
                }
            if (first >= 0) opt_.tool = first, held_.select(first);
            std::printf("  kit      --kit: %s%s\n", said.empty() ? "NOTHING matched " : said.c_str(),
                        said.empty() ? opt_.kitNames.c_str() : (first >= 0 ? " (the first in hand)" : ""));
        }
        // -- ...AND ON run.bat AND developer.bat, THE FISHING ROD (user 2026-10-24: "on run.bat the player should spawn
        //    with a rod and nothing else" + "make sure all of this works on developer.bat as well"): the rod in the
        //    hand, the spear beside it (asked for in the same breath) -- unless a test named its own --tool
        if (rodKit() && !toolNamed) giveRodKit();
        // (...OR ON A FRESH DEVELOPER'S LAUNCH WITH V2_RESUME_KIT=1 -- earth.bat, user 2026-11-29: "remember whats in my inventory")
        static const bool kResumeKit = std::getenv("V2_RESUME_KIT") && std::atoi(std::getenv("V2_RESUME_KIT")) != 0;
        if (resetOwedAt(opt_)) {
            // (THE ONE-TIME RESET: the saved kit NOT loaded -- the bare hand alone, as above -- and saved so on the next
            //  ~10 s tick; this machine has had it from here on)
            spawnResetDone(!opt_.playerSaves);
        } else if (!freshEachLaunch() || kResumeKit) {
            loadInventory();   // ...and the kit as you left it (world/app_spawn.cpp), over the wood's opening kit
        }
        else if (!toolNamed && rodKit()) resumeHeldTool();   // ...or, on a fresh kit, the tool you left holding (not with
                                                             //  nothing to start with -- user 2026-10-31: "spawn me with nothing")
        // -- AND *NOW* EVERY MODEL HAS A TABLE. THE EARLIER CALL DOES NOT. --
        //
        // (user 2026-09-20: "when I eat the steak, the voxels turn green".)
        //
        // THAT WAS THIS. The call up beside prepareLevelPalette carries a
        // comment claiming it runs "after every loader in the program" and it
        // is WRONG: the held kit's tools and all three FOODS load hundreds of
        // lines below it, in this same function. Every model born after it
        // kept matBase 0, so World::uploadMaterials' layPrivate -- which skips
        // matBase == 0 -- never uploaded their private entries. The voxels
        // still carry those private ids, so the shader resolved them against
        // the WOOD's table instead of the model's own and drew whatever the
        // wood happens to keep at 250 and 251. On the steak that is a green.
        //
        // A BITE FRAME IS ITS OWN MODEL -- HeldItem::addFood calls addHeldVox
        // once per frame -- which is why it showed on EATING and not on
        // holding: the first frame shared the wood's entries and the later
        // ones had to mint.
        //
        // IT IS IDEMPOTENT, so this is a top-up rather than a rebuild, and it
        // stays a SECOND call rather than replacing the first: that one has to
        // happen before a chunk is adopted, for the reason
        // World::assignModelTables gives about decor.
        // THE GROUND'S CHUNKS IN THE GROUND'S OWN COLOURS (user 2026-10-18 -- see buildEarthSwatch, app_actions.cpp):
        // the swatch is added before this top-up so it gets its table here, and its ids are read right after
        if (clip_.ok) buildEarthSwatch(world_, clip_, opt_.graniteSoil);
        {
            const uint32_t was = world_.modelTableCount();
            const uint32_t now = world_.assignModelTables();
            if (clip_.ok && !earthReady(world_)) std::printf("  earth    NO swatch table -- the ground's chunks keep the palette's colours\n");
            // WHICH TABLE EACH HELD MODEL ENDED UP WITH. A 0 here is the
            // held-wheat bug: the entry is minted correctly and then read
            // out of the wood's table instead. See World::heldMatBase.
            if (std::getenv("V2_HELD_LOOK"))
                for (int hi = 0; hi < world_.heldModelCount(); ++hi)
                    std::printf("           held model %2d  matBase %6u  %zu private%s\n",
                                hi, world_.heldMatBase(hi), world_.heldPrivCount(hi),
                                (world_.heldMatBase(hi) == 0u &&
                                 world_.heldPrivCount(hi) > 0)
                                    ? "   <== NO TABLE, private colours lost"
                                    : "");
            if (now != was)
                std::printf("  tables   %u more for the loaders that run after the first pass "
                            "(%u total)\n", now - was, now);
            // -- AND WHAT THE KIT ITSELF MINTED ------------------------
            //
            // (user 2026-09-20: "eating the steak is causing green voxels
            //  to show".)
            //
            // The `private` lines above are printed BEFORE the kit loads,
            // so they have never once said whether a TOOL or a FOOD minted
            // a private colour. A held model with private entries and a
            // matBase of 0 reads them out of the wood's table, and the
            // wood's 250/251 is where the green came from last time.
            world_.endMaterialBatch();   // the kit's one upload -- privateLaid is counted in it
            std::printf("  private  %d colour(s) total after the kit, %d reached the buffer "
                        "across %d model(s)\n",
                        world_.privateEntryCount(), world_.privateLaidCount(),
                        world_.privateModelCount());
        }


        // AFTER THE WHOLE KIT, because it matches on NAME and needs every
        // slot to have one. See stackBakes.
        applyStackBakes();

        // -- AND WHETHER THE PALETTE SURVIVED ALL OF THAT ---------------
        //
        // AFTER THE TOOLS, WHICH IS THE WHOLE POINT OF WHERE IT SITS. The
        // table has mat::COUNT entries and forModelColor returns **AIR**
        // when it is full, so a model registered past the ceiling simply
        // stops being drawn with no error anywhere.
        //
        // Palette::overflowed() has counted exactly this since the table
        // was written and NOTHING HAS EVER CALLED IT. The first anybody
        // knew was "the tools are broke" -- every stone head in the game
        // had quietly become air, because the held items are the LAST thing
        // to ask for colours and there were not enough left.
        //
        // Printed unconditionally, not only on overflow: a warning at the
        // cliff edge tells you when it is already too late, and a number
        // that creeps up tells you which model was the one that could not
        // fit. 251 of 255 with the tools still to come is the reading that
        // would have caught this before it shipped.
        // AND IT LEADS WITH THE DISTINCT COUNT, not the call count. This
        // line used to say "14 colours could not be registered" and then,
        // after the held kit was moved to the front of the queue, "240" --
        // which reads as twenty times worse and is the SAME ONE COLOUR,
        // re-asked by every model in the flyer band. See
        // Palette::overflowedColors. The call count is kept beside it
        // because it does say something real: how widely that colour is
        // wanted, and therefore how many models show the hole.
        arrows_.init(world_, opt_.arrow);
        arrows_.log = opt_.swingLog;
        world_.carveLog = opt_.swingLog;
        // WHERE THE NOCKED ARROW STARTS. Asked for rather than applied:
        // the request is served on the first frame, beside the streamer,
        // which is the one place in this engine a structure may be built --
        // see the note there, and the one on the settings rows.
        arrowWant_ = opt_.arrowNudge;
        arrowDirty_ = (opt_.arrowNudge.across || opt_.arrowNudge.along ||
                       opt_.arrowNudge.up);
    }


    // -- NUKETOWN, FROM THE COMMAND LINE -- the same path [O] takes ------
    //
    // AND IT RUNS DOWN HERE FOR THE WHEAT CHECK'S REASON, which is written
    // out below and was paid for once already. standInLevel gives the
    // player the assault rifle, and the rifle is a KIT SLOT -- so dispatched
    // two hundred lines up, beside --stage where this used to live,
    // `rifleTool_` is still -1 and the gun is silently not handed over. The
    // key never had this problem because a keypress cannot happen before
    // start-up has finished; the FLAG can, and --level is the only way to
    // photograph this level, so the flag being a faithful copy of the key
    // is the whole of what makes it useful.
    //
    // It cost a render to find and the symptom named nothing: the map came
    // up correctly, the log said the gun had loaded with all of its
    // colours, and the player's hands were empty.
    //
    // AND IT SAVES THE WOOD FIRST, which the key does and this would
    // otherwise skip: woodPos_ starts at the origin, so arriving here by
    // flag and then pressing O to leave would have dropped the player at
    // (0, 0, 0) -- underground, four kilometres from the spawn. There is
    // nowhere better to go back to than wherever the wood had put them by
    // now, which is exactly what the key would have recorded.
    v2::loadMark("  tail: held items and the rest");
    if (!opt_.levelMapAtStart.empty()) {
        if (const World::LevelMap *m = world_.findLevelMap(opt_.levelMapAtStart)) {
            if (!enterLevelAt(*m)) std::fprintf(stderr, "v2: --level-map: no arcade to travel to\n");
            // --yaw / --pitch / --eye / --fly still aim the shot after the
            // arrival picked its own facing -- a map photographed from one
            // fixed angle is a map checked from one side.
            if (opt_.yawGiven) {
                yaw_ = opt_.yaw;
                pitch_ = opt_.pitch;
            }
            if (opt_.startFly) {
                player_.fly = true;
                player_.pos.y += opt_.eye > 2.0f ? opt_.eye : 0.0f;
            }
            pos_ = player_.eyePosition();
        } else {
            std::fprintf(stderr, "v2: --level-map: no map called %s\n", opt_.levelMapAtStart.c_str());
        }
    }
    if (opt_.levelAtStart) {
        woodPos_ = player_.pos;
        woodYaw_ = yaw_;
        woodPitch_ = pitch_;
        woodFly_ = player_.fly;
        if (world_.setLevel(true)) standInLevel();
        else std::fprintf(stderr, "v2: --level: no arcade.vox to travel to\n");
        // -- ...AND THEN TURN THE WHEEL, IF ASKED ----------------------
        //
        // (user 2026-09-18: "when the player scrolls up it selects it".)
        //
        // THE ONLY WAY TO PHOTOGRAPH A SCROLL. The wheel is driven by a
        // mouse event, so what is in the hand after one turn of it cannot
        // be reached from the command line at all -- and "one above the
        // rifle" is a claim about slot ORDER that a picture is the only
        // honest test of. --tool cannot do this: it is applied when the kit
        // is built and standInLevel selects the rifle after it.
        //
        // THROUGH cycle() ITSELF, not through select(), which is the point:
        // cycle skips whatever is not being carried, and that skipping is
        // exactly what makes the pistol rather than the stowed lamp the
        // thing one turn up from the gun.
        for (int s = 0; s < opt_.scroll; ++s) held_.cycle(1);
        if (opt_.scroll > 0) {
            std::printf("v2: scrolled up %d -- holding %s\n", opt_.scroll, held_.name());
            std::fflush(stdout);
        }
    }

    // -- THE SHOOTER'S KIT ON A TERRAIN MAP (--fps-kit -- user 2026-11-08, fps.bat: "spawn him with the assault rifle in
    //    the main hand and the pistol in the secondary") ---------------------------------------------------------------
    // standInLevel's own hand-over, without the level: every slot stowed, the rifle given AND selected (give() alone
    // does not move a hand that holds something), loaded; the pistol given, not selected -- one scroll up -- loaded.
    if (opt_.fpsKit && !world_.levelOn()) {
        for (int i = 0; i < held_.count(); ++i) held_.stow(i);
        if (rifleTool_ >= 0) {
            held_.give(rifleTool_);
            held_.select(rifleTool_);
            rifleAmmo_ = kRifleMag;
            held_.cancelReload();
        }
        if (pistolTool_ >= 0) {
            held_.give(pistolTool_);
            pistolAmmo_ = kPistolMag;
        }
        std::printf("v2: --fps-kit -- holding %s, the pistol one scroll up\n", held_.name());
        std::fflush(stdout);
    }

    // -- AND THE WHEAT CHECK, WHICH RUNS DOWN HERE AND NOT UP THERE ----
    //
    // Every other headless diagnostic dispatches two hundred lines above
    // this, before the world has a kit -- and that is right for them: they
    // measure terrain and populations, and returning early is what keeps
    // them off the render path. This one swings a tool at a plant and pays
    // into two KIT SLOTS, so it cannot run until those exist.
    //
    // IT COST A BUILD TO FIND, and the symptom named nothing: the test
    // printed "wheat slot -1, seeds slot -1" and no loader error anywhere,
    // because the loader had not been called yet. The same trap as the
    // clock in --clip-test, one file further on.
    if (opt_.hoeTest) {
        clock_.tday = opt_.timeOfDay;
        clock_.cycleSpeed = opt_.cycleSpeed;
        clock_.azimuthBase = opt_.sunAz;
        applySun(true);
        runHoeTest();
        shutdown(0);
        return;
    }
    // BESIDE THE HOE TEST AND FOR ITS REASON: this one needs the kit --
    // there is no gun to hold until the loader has run.
    if (opt_.recTest) {
        runRecTest();
        shutdown(0);
        return;
    }
    if (opt_.soilTest) {
        runSoilTest();
        shutdown(0);
        return;
    }
    if (opt_.duckTest) {
        clock_.tday = opt_.timeOfDay;
        applySun(true);
        runDuckTest();
        shutdown(0);
        return;
    }
    if (opt_.lbugTest) {
        clock_.tday = opt_.timeOfDay;
        applySun(true);
        runLbugTest();
        shutdown(0);
        return;
    }
    if (opt_.killTest) {
        clock_.tday = opt_.timeOfDay;
        applySun(true);
        runKillTest();
        shutdown(0);
        return;
    }
    if (opt_.shaftTest) {
        runShaftTest();
        shutdown(0);
        return;
    }
    if (opt_.foodTest) {
        runFoodTest();
        shutdown(0);
        return;
    }
    if (opt_.floatSweep) {
        runFloatSweep();
        shutdown(0);
        return;
    }
    if (opt_.ripTest) {
        runRipTest();
        shutdown(0);
        return;
    }
    if (opt_.glideTest) {
        runGlideTest();
        shutdown(0);
        return;
    }
    if (opt_.chipHoldTest) {
        runChipHoldTest();
        shutdown(0);
        return;
    }
    if (opt_.levelResetTest) {
        runLevelResetTest();
        shutdown(0);
        return;
    }
    if (opt_.poleTest) {
        runPoleTest();
        shutdown(0);
        return;
    }
    if (opt_.floatAudit) {
        runFloatAudit();
        shutdown(0);
        return;
    }
    if (opt_.wheatTest) {
        clock_.tday = opt_.timeOfDay;
        clock_.cycleSpeed = opt_.cycleSpeed;
        clock_.azimuthBase = opt_.sunAz;
        applySun(true);
        runWheatTest();
        shutdown(0);
        return;
    }
    // LAST OF THE HEADLESS RUNS, and it has to be: everything above this
    // line can still mint a colour, and a plate that stops counting before
    // the last loader is the same mistake the palette report made for
    // weeks. See runPaletteVox.
    if (opt_.paletteVox) {
        runPaletteVox();
        shutdown(0);
        return;
    }

    v2::loadMark("onLoad done (held items, room, level, ...)");
    // "PLAYING VOXELBIT" ON DISCORD (user 2026-11-24, platform/discord.h): the place this launch is on, by its --places
    // name ("north cascades" -> "North Cascades"); not for a script's run (--background, --warm-shaders, --shot, --out)
    if (!opt_.background && opt_.shotPath.empty() && !opt_.settingsSkipped) {
        // (the same map: compared as app_locate.cpp's samePlaceFile does -- earth.bat's %VBROOT% path vs the args')
        auto same = [](const std::string &a, const std::string &b) {
            std::error_code ea, eb;
            const auto pa = std::filesystem::weakly_canonical(std::filesystem::path(a), ea);
            const auto pb = std::filesystem::weakly_canonical(std::filesystem::path(b), eb);
            if (!ea && !eb) return _wcsicmp(pa.wstring().c_str(), pb.wstring().c_str()) == 0;
            return _stricmp(a.c_str(), b.c_str()) == 0;
        };
        std::string place;
        for (const PlaceItem &p : placeList())
            if (same(p.dem, opt_.clipDem)) place = p.name;
        bool up = true;
        for (char &c : place) {
            if (up && c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
            up = (c == ' ' || c == '-');
        }
        v2::discordPresence(place, "Exploring");
    }
    deck1cmBooted_ = true;   // (the 1 cm deck's tree comes in on the first frame -- see deck1cmBooted_)
    printHelp();
    lastTime_ = std::chrono::steady_clock::now();
}

// THE ADAPTER'S LUID, on either backend (2026-10-17): D3D12 asks the device; Vulkan has no ID3D12Device,
// but slang-gfx read the same LUID off VkPhysicalDeviceIDProperties when it picked the GPU, and Falcor
// keeps it. DXGI then reports the budget for that card either way -- which is what the VRAM shed and the
// headroom guard run on, so without this a --vulkan run never handed memory back before running out.
bool ForestApp::adapterLuid(LUID *out) {
    if (ID3D12Device *d3d = getDevice()->getNativeHandle().as<ID3D12Device *>()) {
        *out = d3d->GetAdapterLuid();
        return true;
    }
    const Falcor::AdapterLUID &l = getDevice()->getInfo().adapterLUID;
    if (!l.isValid()) return false;
    static_assert(sizeof(LUID) <= sizeof(l.luid), "LUID size");
    std::memcpy(out, l.luid.data(), sizeof(LUID));
    return true;
}

bool ForestApp::vramNow(float *use, float *budget) {
    if (!vramAd_) {
        LUID luid{};
        if (!adapterLuid(&luid)) return false;
        IDXGIFactory4 *fac = nullptr;
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), (void **)&fac))) return false;
        IDXGIAdapter1 *ad1 = nullptr;
        if (SUCCEEDED(fac->EnumAdapterByLuid(luid, __uuidof(IDXGIAdapter1), (void **)&ad1)) && ad1) {
            ad1->QueryInterface(__uuidof(IDXGIAdapter3), (void **)&vramAd_);
            ad1->Release();
        }
        fac->Release();
        if (!vramAd_) return false;
    }
    DXGI_QUERY_VIDEO_MEMORY_INFO vm{};
    if (FAILED(vramAd_->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vm))) return false;
    *use = float(double(vm.CurrentUsage) / (1024.0 * 1024.0 * 1024.0));
    *budget = float(double(vm.Budget) / (1024.0 * 1024.0 * 1024.0));
    return true;
}

double ForestApp::vramGB(bool budget) {
    // THE CACHED ADAPTER FIRST (user 2026-12-01's live hitch watch: "ambience, crumbs" 60-136 ms frames, all of it the
    // bridges' "built ones" with nothing added -- tickBridges asks vramUsedGB + vramBudgetGB every 20 frames, and each made
    // a DXGI factory and found the adapter again, which can stall for a frame and more). vramNow keeps the adapter
    if (float use = 0.0f, bud = 0.0f; vramNow(&use, &bud)) return double(budget ? bud : use);
    LUID luid{};
    IDXGIFactory4 *fac = nullptr;
    double gb = -1.0;
    if (adapterLuid(&luid) && SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), (void **)&fac))) {
        IDXGIAdapter1 *ad1 = nullptr;
        if (SUCCEEDED(fac->EnumAdapterByLuid(luid, __uuidof(IDXGIAdapter1), (void **)&ad1)) &&
            ad1) {
            IDXGIAdapter3 *ad3 = nullptr;
            DXGI_QUERY_VIDEO_MEMORY_INFO vm{};
            if (SUCCEEDED(ad1->QueryInterface(__uuidof(IDXGIAdapter3), (void **)&ad3)) && ad3) {
                if (SUCCEEDED(ad3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vm)))
                    gb = double(budget ? vm.Budget : vm.CurrentUsage) / (1024.0 * 1024.0 * 1024.0);
                ad3->Release();
            }
            ad1->Release();
        }
        fac->Release();
    }
    return gb;
}

void ForestApp::drainInfoQueue() {
    if (!getDevice()->getDesc().enableDebugLayer || infoPrinted_ >= 200) return;
    ID3D12Device *dev = getDevice()->getNativeHandle().as<ID3D12Device *>();
    ID3D12InfoQueue *q = nullptr;
    if (!dev || FAILED(dev->QueryInterface(IID_PPV_ARGS(&q))) || !q) return;
    const UINT64 n = q->GetNumStoredMessages();
    std::vector<char> buf;
    for (UINT64 i = 0; i < n && infoPrinted_ < 200; ++i) {
        SIZE_T len = 0;
        if (FAILED(q->GetMessage(i, nullptr, &len)) || len == 0) continue;
        buf.resize(len);
        D3D12_MESSAGE *m = reinterpret_cast<D3D12_MESSAGE *>(buf.data());
        if (FAILED(q->GetMessage(i, m, &len))) continue;
        if (m->Severity > D3D12_MESSAGE_SEVERITY_WARNING) continue;
        std::printf("  d3d12    %s  %s\n",
                    m->Severity <= D3D12_MESSAGE_SEVERITY_ERROR ? "ERROR" : "warning",
                    m->pDescription);
        ++infoPrinted_;
    }
    q->ClearStoredMessages();
    q->Release();
    std::fflush(stdout);
}

}  // namespace v2
