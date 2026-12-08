// ---------------------------------------------------------------------------
// app_console.cpp -- the BODIES of the ForestApp methods declared in ui/app_console.inl.
//
// The class is still declared in platform/app.h with ui/app_console.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include "world/world_wind.h"
#include "world/cavegen.h"   // (/tp cave stal, /cavedig stal: the stalactites' palette entries)

#include <nlohmann/json.hpp>

#include <fstream>   // (/stream key writes stream.txt)
#include <sstream>

namespace Falcor {
FALCOR_API std::string vramLedger(double minMB);   // (Core/API/Buffer.cpp: every live buffer and texture -- /vram)
}

namespace v2 {
extern int gBenchAsk;   // (/bench -- player/app_mapedit.cpp)
void campfireSetLit(double wx, double wz, bool on);   // (/campfire lit -- ui/app_room.cpp)
std::string deleteNumberedHome(const std::string &map, std::string arg);   // (/delhome -- world/app_spawn.cpp)

// the streamed ground's spoil and material (app_actions.cpp) -- /handtest reads it as the swing does
uint8_t clipSpoil(const ClipGround &clip, const Vec3 &p, int r, std::vector<uint8_t> *vol, int *n, Vec3 *at,
                  uint32_t *matBase = nullptr);

std::vector<std::string> ForestApp::completions(const std::string &line) const {
    // Split off the token being typed. A trailing space means a NEW token,
    // which is why this cannot just take the text after the last space.
    size_t cut = line.find_last_of(' ');
    const bool firstTok = (cut == std::string::npos);
    const std::string tok = firstTok ? line : line.substr(cut + 1);
    std::vector<std::string> pool;
    if (firstTok) {
        // THE SLASH IS OPTIONAL, BECAUSE runCommand MAKES IT OPTIONAL -- it
        // strips any leading '/' before it looks at the verb, so `locate
        // longs` works and used to complete to nothing. A suggester that
        // does not accept what the parser accepts trains the user out of a
        // form that works.
        const bool slashed = tok.empty() || tok[0] == '/';
        for (const char *v : {"tp", "where", "help", "mod", "vibe", "mods", "publish", "join", "host", "leave", "name", "login", "logout", "players", "say", "stream"})
            pool.push_back(slashed ? std::string("/") + v : std::string(v));
    } else {
        std::string verb = line.substr(0, line.find(' '));
        if (!verb.empty() && verb[0] == '/') verb.erase(verb.begin());
        for (char &c : verb) c = char(tolower((unsigned char)c));
        if (verb != "tp") return {};
        pool.push_back("water");
        for (const char *d : {"n", "ne", "e", "se", "s", "sw", "w", "nw", "north", "northeast", "east", "southeast", "south",
                              "southwest", "west", "northwest"})
            pool.push_back(d);
        // FIRST, matching the order runCommand resolves them in -- a
        // completion list that ranks names differently from the parser is
        // how you end up Tab-completing to something you cannot reach.
        for (const World::LevelMap &m : world_.levelMaps()) pool.push_back(m.name);
        for (const BiomeName &bn : biomeNames()) pool.push_back(bn.name);
        if (world_.terrain.hasTropicsMap()) pool.push_back("tropics");
        for (const LifeName &ln : lifeNames()) pool.push_back(ln.name);
    }
    // CASE-INSENSITIVE, for the same reason: runCommand lowercases both the
    // verb and the argument, so LOCATE is a real command, and matching
    // case-sensitively made the ghost vanish the moment caps lock was on.
    // What gets COMMITTED is still the candidate's own spelling.
    std::string key = tok;
    for (char &c : key) c = char(tolower((unsigned char)c));
    std::vector<std::string> hit;
    for (const std::string &c : pool) {
        if (c.size() < key.size()) continue;
        bool same = true;
        for (size_t i = 0; i < key.size(); ++i)
            if (char(tolower((unsigned char)c[i])) != key[i]) { same = false; break; }
        if (same) hit.push_back(c);
    }
    return hit;
}

std::string ForestApp::commonPrefix(const std::vector<std::string> &v) {
    if (v.empty()) return std::string();
    std::string p = v[0];
    for (size_t i = 1; i < v.size(); ++i) {
        size_t k = 0;
        while (k < p.size() && k < v[i].size() && p[k] == v[i][k]) ++k;
        p.resize(k);
    }
    return p;
}

// THE LIVE STREAM's gate: never in the players' build (only the developer's PC streams), never in an automated
// launch (--background, --warm-shaders, --out) unless V2_STREAM_TEST asks
// BROKEN ON PURPOSE (user 2026-11-04: "break the streaming from working when I launch the game. keep it in code, but
// dont launch it"): kStreamDisabled shuts this gate, which every start goes through -- the launch AND /stream on, 60, 30
// and key -- so ffmpeg is never started. Set it false to bring the stream back (streamOff_ in app_window.inl then
// decides whether a launch goes live by itself).
static constexpr bool kStreamDisabled = true;

bool ForestApp::streamAllowed() const {
    if (kStreamDisabled) return false;
    if (opt_.playerSaves || opt_.warmShaders || opt_.outGiven) return false;
    if (opt_.background) {
        const char *t = std::getenv("V2_STREAM_TEST");
        return t && *t && std::string(t) != "0";
    }
    return true;
}

// /stream            where it is (live, connecting, dropped and why, or off and why)
// /stream off | on   for this run (the next launch goes live again)
// /stream 60 | 30    the screen at 60 (frame generation's frames; only while the game has the focus) | the engine at 30, the default
// /stream key <obs:...>   the Bearer token setup.sh printed -> VOXELBIT_HOME/stream.txt, and (re)start with it
std::string ForestApp::streamCommand(const std::string &arg, const std::string &rawArg) {
    using S = vb::Streamer::State;
    const size_t sp = arg.find(' ');
    const std::string sub = arg.substr(0, sp);
    if (kStreamDisabled && (sub == "on" || sub == "60" || sub == "30" || sub == "key"))
        return "stream: switched off in the code (kStreamDisabled, ui/app_console.cpp)";
    if (sub == "off") {
        streamOff_ = true;
        streamer_.stop();
        return "stream off";
    }
    if (sub == "60" || sub == "30") {
        streamCapture_ = sub == "60" ? "screen" : "engine";
        streamer_.stop();
        streamOff_ = false;
        streamTried_ = false;   // (the frame starts it again, so)
        return sub == "60" ? "stream: the screen at 60 fps (frame generation's frames) -- the engine's frame whenever the game is not in front"
                           : "stream: the engine's frame at 30 fps, the default (/stream 60: the screen)";
    }
    if (sub == "on") {
        streamOff_ = false;
        streamTried_ = false;   // (the frame starts it)
        return "going live...";
    }
    if (sub == "key") {
        std::string tok = sp == std::string::npos ? std::string() : rawArg.substr(rawArg.find(' ') + 1);
        while (!tok.empty() && tok.front() == ' ') tok.erase(tok.begin());
        while (!tok.empty() && tok.back() == ' ') tok.pop_back();
        if (tok.empty()) return "stream key: /stream key obs:<key> (the Bearer Token line setup.sh printed)";
        std::string url;   // (a second line, the address, is kept)
        {
            std::ifstream f(vb::Streamer::homeFile("stream.txt"));
            std::string first;
            if (f) std::getline(f, first), std::getline(f, url);
        }
        std::ofstream(vb::Streamer::homeFile("stream.txt")) << tok << "\n" << url << (url.empty() ? "" : "\n");
        streamer_.stop();
        streamOff_ = false;
        streamTried_ = false;
        return "stream key saved -- going live...";
    }
    const double now = nowSeconds();
    switch (streamer_.state()) {
    case S::Live: {
        const int m = int(streamer_.liveSeconds(now)) / 60, sec = int(streamer_.liveSeconds(now)) % 60;
        return "LIVE " + std::to_string(m) + ":" + (sec < 10 ? "0" : "") + std::to_string(sec) + " -- " +
               std::to_string(streamer_.width()) + "x" + std::to_string(streamer_.height()) + " to voxelbit.net (/stream off)";
    }
    case S::Starting: return "stream: " + streamer_.why();
    case S::Waiting: return "stream: " + streamer_.why();
    case S::Off: break;
    }
    if (kStreamDisabled) return "stream: switched off in the code (kStreamDisabled, ui/app_console.cpp)";
    if (streamOff_) return "stream off (parked until better internet) -- /stream on goes live";
    if (!streamAllowed()) return "stream: not in this build";
    return "stream off -- " + (streamWhy_.empty() ? std::string("/stream on") : streamWhy_);
}

// /helicopter -- DEFINED HERE, not in app_car.cpp, so a live reload of this file resolves it on its own (blink, 11-20).
// (user 2026-11-20, in ui.bat: "find me a high quality helicopter and voxelize it... let me summon it in with
// /helicopter" + "let me type /helicopter again to remove it"): the EC135 (tools/voxelize_vehicle.py ec135 ->
// game/assets/vehicles/ec135.*) PARKED 14 m in front of you, facing the way you face -- on the ground where there is ground,
// at your feet in ui.bat's empty world (no ground there to stand it on). A second /helicopter takes it away. A prop, not
// yet a vehicle: no flying, no collision. Drawn in the LAST AI vehicle's body slot (AI vehicles are off unless
// V2_AI_VEHICLES=1, and never run without ground). Shown or not is a file static (a reload of this file forgets it; the
// next /helicopter then re-places it)
// (which one -- runCommand's word after /helicopter, set just before heliToggle runs: "" the trainer, "ec135" the red
//  EC135; a file static so the class needs no new member)
static std::string gHeliPick;
std::string ForestApp::heliToggle() {
    // (A REAL VEHICLE since 2026-11-20 -- "let me right click it to use it": parked as yours, car_, the kind `heli`;
    //  a right click on it gets in (carClick), the next gets out. It was a prop in an AI vehicle's slot until then)
    if (car_.placed && carSpec_.heli()) {   // (the second /helicopter: away, you out of it first)
        if (car_.on) carExit();
        carHide();
        car_ = Car{};
        // (ITS MODELS FORGOTTEN TOO -- the next /helicopter reads the files again, so a re-voxelized one shows without a
        //  restart, 2026-11-20; the old models stay loaded, unused -- a few hundred KB a swap)
        vehicleModels_.erase(carSpec_.name);
        std::printf("v2: helicopter -- gone\n"), std::fflush(stdout);
        return "helicopter: gone";
    }
    if (world_.levelOn()) return "helicopter: not in a level";
    if (!world_.flyersLoaded()) return "helicopter: models are not loaded yet";
    CarSpec hs;
    // THE TRAINER BY DEFAULT (user 2026-11-20, a photo of the Navy's TH-57s: "find me a training helicopter"): the Bell 206
    // JetRanger in red-orange and white (tools/voxelize_vehicle.py bell206); "/helicopter ec135" the red EC135 as before
    const std::string pick = gHeliPick == "ec135" || gHeliPick == "eurocopter" || gHeliPick == "rescue" ? "ec135" : "bell206";
    const std::string vp = asset("game/assets/vehicles/" + pick + ".vehicle");
    if (!readVehicle(vp, &hs)) return "helicopter: no " + vp + " (tools/voxelize_vehicle.py " + pick + " makes it)";
    hs.name = pick;
    // (FROM A VEHICLE, STRAIGHT INTO IT -- user 2026-11-20 on earth.bat: "when typing /helicopter on earth.bat it doesnt
    //  spawn in": earth.bat starts you in the jet; /helicopter put you out of it and parked the helicopter on the ground
    //  hundreds of metres under you, out of sight. In a vehicle, you are put in the helicopter where you were, flying)
    const bool wasIn = car_.on;
    const Vec3 wasAt = car_.pos;
    if (car_.on) carExit();
    carHide();
    carSpec_ = hs;
    if (!loadVehicleModels()) {
        car_ = Car{};
        return "helicopter: its models did not load -- see the log";
    }
    const float hd = (180.0f - yaw_) * 0.0174532925f;   // (spawnVehicle's heading: it faces the way you face)
    // ...AND ON FOOT, STRAIGHT INTO IT TOO (user 2026-11-20: "when I type /helicopter make me spawn in it already instead
    // of spawning it outside of the player... it should work like the other vehicles work"): it was parked 14 m in front of
    // you to be clicked into; now it comes where you stand, you in it -- as /car and /plane put you in theirs
    Vec3 at = wasIn ? wasAt : player_.pos;
    bool air = true;
    // (ALOFT -- flying, falling, or just out of a vehicle -- it comes at YOUR height, hovering, and settles slowly if
    //  nobody gets in; on the ground it parks on the ground as before)
    if (clip_.ok) {
        const float gy = carGroundY(at.x, at.z, at.y + 3.0f, true);
        const float gyMe = carGroundY(player_.pos.x, player_.pos.z, player_.pos.y + 3.0f, true);
        const bool aloft = wasIn || player_.fly || !std::isfinite(gyMe) || player_.pos.y - gyMe > 3.0f;
        if (std::isfinite(gy) && (!aloft || at.y <= gy + 0.5f)) at.y = gy, air = false;
    }
    Car c;
    c.world = c.placed = c.tried = true;
    c.pos = at;
    c.yaw = c.velYaw = hd;
    c.velYawOk = true;
    c.air = air;
    // (aloft, its rotor already up to speed: it holds you where you were; on the ground it spools up under you, ~2.5 s)
    if (air) c.throttle = 1.0f;
    car_ = c;
    carEnter();
    std::printf("v2: helicopter -- you in it at (%.1f, %.1f, %.1f)%s\n", double(at.x), double(at.y), double(at.z),
                air ? ", hovering" : ", on the ground");
    std::fflush(stdout);
    return "helicopter: you're in it -- space up, shift down, wasd, the mouse turns; right click to get out; /helicopter again to send it away";
}


// /give <name> <n> (user 2026-12-03: "let me type /give steak 2, to give me 2 steak.. have this apply for anything that is
// stackable"): a whole number last in the name is how many -- taken off `want`, 0 when there is none
static int giveCountOff(std::string *want) {
    const size_t sp = want->find_last_of(' ');
    if (sp == std::string::npos || sp + 1 >= want->size() || want->find_first_not_of("0123456789", sp + 1) != std::string::npos) return 0;
    const int n = std::atoi(want->c_str() + sp + 1);
    *want = want->substr(0, want->find_last_not_of(' ', sp) + 1);
    return n;
}
// ...and that many of it, piled onto what you carry up to the stack's cap -- a tool that does not stack comes one
static std::string giveMany(HeldItem &held, int found, int many) {
    const std::string nm = held.tool(found).name;
    if (!held.stacks(found)) {
        if (!held.tool(found).carried) held.give(found);
        held.select(found);
        return std::string("give: ") + nm + " -- in your hand" + (many > 1 ? " (it does not stack: one)" : "");
    }
    const int had = held.tool(found).carried ? held.tool(found).stack : 0;
    for (int k = 0; k < many && held.tool(found).stack < HeldItem::kStackMax; ++k) held.give(found);
    held.select(found);
    const int now = held.tool(found).stack;
    return std::string("give: ") + std::to_string(now - had) + " " + nm + " -- " + std::to_string(now) + " in your hand" +
           (now - had < many ? " (a stack holds " + std::to_string(HeldItem::kStackMax) + ")" : "");
}

// /give <voxel kind> <amount> (user 2026-12-07: "let me type /give wood (amount) for voxels. so /give wood 1kb, for
// example"): the kind by its name (voxKindName -- wood, foliage or leaves, stone, dirt, sand, snow, plant, meat, string,
// wheat, vegetable, coal), the amount a number with b / kb / mb / gb after it or none (voxels; kb = 1000, as the recipes'
// 100 kb), 1 if left out. -1: not a voxel kind
static int voxGiveKind(const std::string &arg) {
    const std::string w = arg.substr(0, arg.find(' '));
    if (w == "leaves" || w == "leaf") return kVkLeaves;
    for (int k = 0; k < kVoxKinds; ++k)
        if (w == voxKindName(k)) return k;
    return -1;
}
static std::string giveVoxels(World &world, const std::string &arg) {
    const int k = voxGiveKind(arg);
    const size_t sp = arg.find(' ');
    std::string amt = sp == std::string::npos ? std::string("1") : arg.substr(sp + 1);
    for (char &ch : amt) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    amt.erase(std::remove(amt.begin(), amt.end(), ' '), amt.end());
    char *end = nullptr;
    const double num = std::strtod(amt.c_str(), &end);
    const std::string unit = end ? std::string(end) : std::string();
    double mul = 1.0;
    if (unit == "kb" || unit == "k") mul = 1e3;
    else if (unit == "mb" || unit == "m") mul = 1e6;
    else if (unit == "gb" || unit == "g") mul = 1e9;
    else if (!unit.empty() && unit != "b") return "give: the amount is a number with b, kb, mb or gb -- /give wood 1kb";
    if (!(num > 0.0)) return "give: the amount is a number with b, kb, mb or gb -- /give wood 1kb";
    const uint64_t n = uint64_t(std::llround(std::min(num * mul, 1e15)));
    world.giveVox(k, n);
    std::printf("v2: give -- %llu %s voxels%c", (unsigned long long)n, voxKindName(k), 10);
    std::fflush(stdout);
    return "give: " + std::to_string(n) + " " + voxKindName(k) + " voxels";
}

// /clear (user 2026-12-08: "let me type /clear to clear my inventory"): every tool and pile put away and the voxel memory
// emptied -- the empty hand stays, and in it. In helpers, not runCommand (a new block there renumbers its local structs)
static std::string clearKit(HeldItem &held, World &world) {
    int items = 0, hand = -1;
    for (int i = 0; i < held.count(); ++i) {
        const char *nm = held.tool(i).name;
        if (nm && std::string(nm) == "empty hand") { hand = i; continue; }
        if (!held.tool(i).carried) continue;
        items += held.stacks(i) ? std::max(1, held.tool(i).stack) : 1;
    }
    if (hand >= 0) held.select(hand);   // (out of the hand first, as /take does)
    for (int i = 0; i < held.count(); ++i)
        if (i != hand && held.tool(i).carried) held.stow(i);
    uint64_t vox = 0;
    for (int k = 0; k < kVoxKinds; ++k) vox += world.voxMem(k), world.setVoxMem(k, 0u);
    std::printf("v2: clear -- %d items, %llu voxels%c", items, (unsigned long long)vox, 10);
    std::fflush(stdout);
    return "clear: " + std::to_string(items) + " item(s) and " + std::to_string(vox) + " voxels gone -- inventory empty";
}

// /reset discovery: every discovery made forgotten, so each fires again -- the session's list (unlockAch's achFired_), and
// in the players' build (keep) the kept file too: %LOCALAPPDATA%oxelbit-discoveries.txt emptied, the file kept
static std::string resetDiscoveries(std::vector<std::string> &fired, bool keep) {
    const size_t had = fired.size();
    fired.clear();
    const char *base = std::getenv("LOCALAPPDATA");
    if (keep && base && *base)
        if (FILE *f = std::fopen((std::string(base) + "\\voxelbit-discoveries.txt").c_str(), "wb")) std::fclose(f);
    std::printf("v2: discoveries reset -- %zu forgotten, each fires again%c", had, 10);
    std::fflush(stdout);
    return "discoveries reset -- " + std::to_string(had) + " forgotten, each one fires again";
}

std::string ForestApp::runCommand(std::string line) {
    while (!line.empty() && (line.front() == ' ' || line.front() == '/')) line.erase(line.begin());
    while (!line.empty() && line.back() == ' ') line.pop_back();
    if (line.empty()) return std::string();

    std::string verb = line, arg;
    const size_t sp = line.find(' ');
    if (sp != std::string::npos) {
        verb = line.substr(0, sp);
        arg = line.substr(sp + 1);
        while (!arg.empty() && arg.front() == ' ') arg.erase(arg.begin());
    }
    for (char &c : verb) c = char(tolower((unsigned char)c));
    const std::string rawArg = arg;   // as typed: an API key and a player's words keep their case
    for (char &c : arg) c = char(tolower((unsigned char)c));

    // THE LIVE STREAM (2026-11-02): /stream [on|off|key <token>] -- below
    if (verb == "stream") return streamCommand(arg, rawArg);
    // THE OTHER PLAYERS (networking stage 1, 2026-11-01): /host /join /leave /name /players /say -- player/app_net.cpp
    if (verb == "host" || verb == "join" || verb == "leave" || verb == "name" || verb == "login" || verb == "logout" || verb == "players" ||
        verb == "say")
        return netCommand(verb, arg, rawArg);
    // THE WEB PANEL (2026-10-31): /web [address or words to search] -- Chromium over the game (ui/app_web.cpp)
    if (verb == "web") return webCommand(rawArg);   // (the players' build too since 2026-11-01)
    // ...AND YOUTUBE IN IT (user 2026-10-31: "can you create a youtube app within the game?"): /youtube [search words]
    if (verb == "youtube")
        return webCommand(rawArg.empty() ? std::string("https://www.youtube.com")
                                         : "https://www.youtube.com/results?search_query=" + rawArg);

    // /screenshot IS [6], typed -- the frame is written at the end of this
    // frame (tickScreenshot), game only, into the recordings folder.
    if (verb == "screenshot") {
        screenshotAsk_ = true;
        return "screenshot -- the next frame";
    }

    // /world <layer> [layer ...] -- [L]'s WORLD box switches flipped, typed (trees, shrubs, boulders,
    // flowers, grass, water, and the LIFE box's life): a headless run drives it with --cmd-at, which
    // keeps one command -- hence several layers to a line. Not saved.
    // /snow (2026-11-20, the snow's cost measured: "can you optimize the snow... it runs terrible"): the falling snow on or
    // off, as the settings' switch -- a test's hands
    if (verb == "snow") {
        snowOn_ = arg.empty() ? !snowOn_ : (arg == "on" || arg == "1");
        if (snowOn_) snowFallClock_ = snowLayClock_ = 0.0f;
        return std::string("snow: ") + (snowOn_ ? "falling" : "off");
    }
    if (verb == "world") {
        std::string said, name;
        std::istringstream in(arg);
        while (in >> name) {
            bool *sw = name == "trees" ? &opt_.showTrees : name == "shrubs" ? &opt_.showShrubs : name == "boulders" ? &opt_.showBoulders
                     : name == "flowers" ? &opt_.showFlowers : name == "grass" ? &opt_.showGrass : name == "water" ? &opt_.showWater
                     : name == "life" ? &opt_.lifeOn : name == "mushrooms" ? &opt_.showMushrooms : nullptr;
            if (!sw) return "world: trees, shrubs, boulders, flowers, mushrooms, grass, water or life";
            *sw = !*sw;
            said += (said.empty() ? "" : ", ") + name + (*sw ? " on" : " off");
        }
        return said.empty() ? std::string("world: trees, shrubs, boulders, flowers, grass, water or life") : said;
    }

    // /mushregrow -- the mushrooms regrown from the grower on the next frame, as a live reload of a new grower does
    // (TreeStream::update, kMushGenRev): the test that the regrown ones keep their colours (2026-10-12)
    // /bandbench [slots] (2026-12-02, the lossless pass): the tree band's threaded write against one thread -- World::benchBandWrite
    if (verb == "bandbench") return world_.benchBandWrite(arg.empty() ? 15000 : std::max(64, std::atoi(arg.c_str())));

    if (verb == "mushregrow") {
        _putenv_s("V2_MUSH_BUILT_REV", "0");
        return "mushregrow: the mushrooms regrow on the next frame";
    }

    // /wind -- what NVIDIA Flow says the air is doing here (world/world_wind.h)
    if (verb == "wind") {
        char windLine[256];
        windField().describe(pos_, windLine, int(sizeof windLine));
        std::printf("%s\n", windLine);
        std::fflush(stdout);
        return windLine;
    }

#if V2_LIVE
    // /restart -- Ctrl+F8, typed: rebuild, then back here (see liveRestart)
    if (verb == "restart") {
        liveRestart();
        return "restarting -- back here after the rebuild";
    }
    // (/remesh and /reloadterrain went with the terrain, 2026-10-09)
#endif

    // /respawn IS [G], typed -- the same deferred hop (load there, then go;
    // see hopTo), so a headless run can drive it with --cmd-at.
    // /discovery (2026-11-23, developer only, unlisted): the last discovery again (or "stone age") -- replayDiscovery, so its
    // words and trophy can be looked at (the modern-face words, kAchUiText in ui/app_hud.cpp)
    if (verb == "discovery" && opt_.background) {   // (user 2026-11-24: gone from earth.bat and the players' game alike -- an automated test only, opt_.background)
        replayDiscovery();
        return std::string();
    }
    if (verb == "respawn") {
        if (hopPending()) return "already loading a respawn";
        respawnToNextBiome(/*deferred=*/true);
        return hopPending() ? "respawn -- loading the destination first" : "respawned";
    }

    // /home (user 2026-10-20: "save the coords: -255 997 -634. call the teleport /home. only available for run and
    // developer.bat"): /tp to that spot, x y z as /where prints them. Never in the players' build (player.bat's
    // --player, the installed voxelbit.exe) -- there it is an unknown verb like any other
    // ...MOVED (user 2026-10-20: "save the coords -237 977 -542. facing southwest" -> "save it to /home"): the spawn's
    // home (kHomeWorldX, app_spawn.inl), kept as a WORLD point so it holds whatever the origin has re-based to; you
    // arrive facing south-west
    // ...and /home 2, the second spot (kHome2WorldX)
    // /sethome (user 2026-10-30: "let me type /sethome in the game on run.bat. dont let the player do this on
    // player.bat. then remember that for the spawn point"): here and the way you face -- saveSetHome, app_spawn.cpp
    // (/sethome N: a numbered home -- numberedHome, app_spawn.cpp; user 2026-11-30, "let me set multiple homes")
    if (verb == "sethome" && !opt_.playerBuild) return arg.empty() ? saveSetHome() : numberedHome(true, arg);
    // /delhome N (user 2026-12-01: "/delhome home 2"): a numbered home off this map -- deleteNumberedHome, app_spawn.cpp.
    // Not in the players' build, like /sethome. Deliberately NOT added to the command list (app_hud.cpp) -- unasked
    if (verb == "delhome" && !opt_.playerBuild) return deleteNumberedHome(clip_.ok ? place().name : std::string(), arg);
    // /fishing (user 2026-11-20: "save these coords: 121 718 -135 / let me type /fishing to go there"): a spot on North
    // Cascades -- the coordinates were read with the local origin re-based to world (4096, -4096), so it is kept as the
    // WORLD point (4217, -4231) and the eye 718 m over the datum, and holds wherever the origin has moved since
    if (verb == "fishing") {
        if (!arg.empty() && arg != "1" && arg != "2") return "fishing: /fishing or /fishing 2";
        if (!clip_.ok || place().name != "diablo") return "fishing: that spot is on the North Cascades map (earth.bat)";
        // ...AND /fishing 2 (user 2026-11-22: "put these coords as /fishing 2 -1334 1288 3128"): read with the origin
        // where the session began (world (0, 0) -- no re-base in that earth.log), so the world point is the same numbers
        const bool two = arg == "2";
        const double kFishWorldX = two ? -1334.0 : 4217.0, kFishWorldZ = two ? 3128.0 : -4231.0;
        const float kFishEyeY = two ? 1288.0f : 718.0f;
        const float px = float(kFishWorldX - clip_.originX), pz = float(kFishWorldZ - clip_.originZ);
        char tp[96];
        std::snprintf(tp, sizeof tp, "tp %.2f %.2f %.2f", double(px), double(kFishEyeY), double(pz));
        const std::string at = runCommand(tp);
        // ...FACING THE WATER (user 2026-11-20: "when I type /fishing let me face towards the water on spawn"): rings out
        // from the spot (2 m apart, to 400 m) until one has water in it; then every wet column from there to 40 m further
        // out, their directions averaged -- you look at the middle of the nearest water, not its first corner -- and the
        // eye tipped down to it (no more than 35 degrees). No water found (the tiles not in yet): the way you faced
        float sx = 0.0f, sz = 0.0f, wy = 0.0f;
        int wetN = 0;
        float firstR = -1.0f;
        for (float rr = 2.0f; rr <= 400.0f; rr += 2.0f) {
            if (firstR > 0.0f && rr > firstR + 40.0f) break;
            const int n = std::clamp(int(rr * 0.8f), 24, 360);
            for (int k = 0; k < n; ++k) {
                const float a = 6.2831853f * float(k) / float(n), cx = std::cos(a), cz = std::sin(a);
                bool wet = false;
                const float y = surfaceAt(px + rr * cx, pz + rr * cz, &wet);
                if (!wet) continue;
                if (firstR < 0.0f) firstR = rr;
                sx += cx, sz += cz, wy += y, ++wetN;
            }
        }
        if (wetN > 0 && sx * sx + sz * sz > 1e-6f) {
            yaw_ = std::atan2(sx, -sz) * 57.29578f;
            const float drop = kFishEyeY - wy / float(wetN), dist = std::max(1.0f, firstR + 10.0f);
            pitch_ = -std::clamp(std::atan2(drop, dist) * 57.29578f, 0.0f, 35.0f);
            return at + " -- the fishing spot, facing the water";
        }
        return at + " -- the fishing spot";
    }
    // /vram [MB] -- every live buffer and texture by name, into the log (Falcor's vramLedger, user 2026-11-22: where the
    // video memory goes, to make room for the 2x tree distance). Rows of MB or more (default 8)
    if (verb == "vram") {
        const double cut = arg.empty() ? 8.0 : std::max(0.1, std::atof(arg.c_str()));
        const std::string led = Falcor::vramLedger(cut);
        std::fputs(led.c_str(), stdout);
        // ...and how full the models' structure slabs are (v2::blasSlab), by class
        if (const AsSlabHeap *ah = world_.asHeap()) {
            static const char *kCls[AsSlabHeap::kClasses] = {"lasting", "transient", "near", "far", "grass"};
            int nCls[AsSlabHeap::kClasses] = {};
            uint64_t frCls[AsSlabHeap::kClasses] = {}, all = 0, fr = 0, pend = 0;
            for (const AsSlabHeap::Slab &sl : ah->slabs)
                if (sl.buf && sl.cls < AsSlabHeap::kClasses) {
                    ++nCls[sl.cls], frCls[sl.cls] += sl.freeBytes();
                    all += sl.size, fr += sl.freeBytes();
                }
            for (const auto &pp : ah->pending) pend += pp.len;
            std::printf("  slabs: %.0f MB in slabs, %.0f MB live, %.0f MB free (%.0f pending release), spares %zu --",
                        double(all) / 1048576.0, double(ah->live) / 1048576.0, double(fr) / 1048576.0, double(pend) / 1048576.0,
                        ah->spare.size());
            for (int k = 0; k < AsSlabHeap::kClasses; ++k)
                std::printf(" %s %d (%.0f MB free)", kCls[k], nCls[k], double(frCls[k]) / 1048576.0);
            std::printf("\n");
        }
        // ...AND WHOSE THEY ARE (user 2026-11-24: 5.2 GB of structures live, 12.5 of 10.3 GB, the game at 4 fps): every
        // live model's structure, and of it the houses' and bridges' tiles (bridges_)
        {
            uint64_t allB = 0, brB = 0;
            int allN = 0, brN = 0, brWanted = 0;
            for (int m = 0; m < world_.flyerCount(); ++m) {
                const uint64_t b = world_.flyerBlasBytes(m);
                if (b) allB += b, ++allN;
            }
            for (const Bridge &br : bridges_)
                for (const Bridge::Tile &t : br.tiles) {
                    if (t.model >= 0) brB += world_.flyerBlasBytes(t.model), ++brN;
                    if (t.want) ++brWanted;
                }
            std::printf("  models: %d live, %.0f MB of structures -- houses/bridges %d tiles built (%d wanted now), %.0f MB%c", allN,
                        double(allB) / 1048576.0, brN, brWanted, double(brB) / 1048576.0, 10);
        }
        std::fflush(stdout);
        return led.substr(0, led.find('\n')) + " -- the rest in the log";
    }
    // (THE PLAYERS' BUILD TOO since 2026-11-01, user: "let the player type /home" -- the shipped cabin, see homeSpot)
    if (verb == "home") {
        // (/home N: a numbered home -- numberedHome; /home 1 and 2 as they were unless one is set)
        if (!opt_.playerBuild && ((!arg.empty() && arg != "1" && arg != "2") || hasNumberedHome(arg))) return numberedHome(false, arg);
        const bool two = arg == "2";
        // ...THE CABIN FIRST (user 2026-10-30: "let me type /home to go to the cabin spawn"): the newest one placed here,
        // on its floor, looking out of its window (findHouseSpot); then the home you set (/sethome), the map's, home --
        // ALL IN homeSpot NOW (user 2026-10-31: every spawn goes exactly where this does, so they share the one answer)
        if (HomeSpot h; !two && homeSpot(&h)) {
            char tp[96];
            if (h.hasY)   // (its height too: tp's y is the eye, and a cabin's floor is over the ground)
                std::snprintf(tp, sizeof tp, "tp %.2f %.2f %.2f", double(h.feet.x), double(h.feet.y + player_.eyeHeight() + 0.05f),
                              double(h.feet.z));
            else
                std::snprintf(tp, sizeof tp, "tp %.2f %.2f", double(h.feet.x), double(h.feet.z));
            const std::string at = runCommand(tp);
            yaw_ = h.yaw;
            pitch_ = 0.0f;
            return at + " -- " + h.what;
        }
        // A PLACE'S OWN HOME (world/place.h -- Colorado's): onto the ground there, facing its way (both /home and /home 2)
        if (place().home && clip_.ok) {
            char tp[96];
            std::snprintf(tp, sizeof tp, "tp %.2f %.2f", place().homeX - clip_.originX, place().homeZ - clip_.originZ);
            const std::string at = runCommand(tp);
            yaw_ = place().homeYaw;
            pitch_ = 0.0f;
            return at;
        }
        const double hx = two ? kHome2WorldX : kHomeWorldX, hz = two ? kHome2WorldZ : kHomeWorldZ;
        // THE EYE WAS READ IN tahoe40's HEIGHTS (world y = metres above ITS datum, 1397.275 m ASL): a block that reaches
        // lower ground (the 100 km block, 2026-10-23) has a lower datum, so the same eye stands that much higher in it
        const double eyeY = double(two ? kHome2EyeY : kHomeEyeY) +
                            (clip_.ok ? kTahoe40DatumAsl - double(clip_.demTiles().datum) : 0.0);
        char tp[96];
        std::snprintf(tp, sizeof tp, "tp %.2f %.2f %.2f", clip_.ok ? hx - clip_.originX : (two ? -401.0 : -237.0), eyeY,
                      clip_.ok ? hz - clip_.originZ : (two ? -703.0 : -542.0));
        const std::string at = runCommand(tp);
        yaw_ = two ? kHome2Yaw : kHomeYaw;
        pitch_ = 0.0f;
        return at;
    }

    // /tp REPLACED /locate (user 2026-09-27: "replace the /locate command
    // with the /tp command. let the player /tp to specific coords"). It is
    // the same verb with one more form: numbers first, then every name
    // /locate knew, in the order it knew them.
    // /mapview -- [M]'s map view on or off (the tests drive it with --cmd-at; see setMapView)
    if (verb == "mapview") {
        setMapView(!mapView_);
        return mapView_ ? std::string("map view on") : std::string("map view off");
    }
    if (verb == "tp") {
        if (arg.empty()) return locateMenu("tp where?  x z  |  x y z  |  a name:");
        // /tp n, ne, e, se, s, sw, w, nw (and north, northeast ...) -- user 2026-12-02: "add /tp n, /tp nw, /tp s, etc, etc.
        // spawn me in the correct quadrant": the middle of that part of the map -- a side's half way from the map's middle to
        // that edge, a corner the middle of its quarter -- on the nearest dry ground within 2 km (a lake's middle is no
        // landing), facing out that way. North is -z (yaw 0), east +x (yaw 90). Tahoe keeps its own /tp east (below)
        {
            static const struct { const char *a, *b; int dx, dz; } kDirs[] = {
                {"n", "north", 0, -1}, {"ne", "northeast", 1, -1}, {"e", "east", 1, 0}, {"se", "southeast", 1, 1},
                {"s", "south", 0, 1},  {"sw", "southwest", -1, 1}, {"w", "west", -1, 0}, {"nw", "northwest", -1, -1}};
            for (const auto &dr : kDirs) {
                if (arg != dr.a && arg != dr.b) continue;
                if (!clip_.ok) break;
                if (place().name == "tahoe" && dr.dx == 1 && dr.dz == 0) break;   // (Tahoe's /tp east: the ocean coast)
                const double hw = 0.5 * clip_.mapWidthM(), hh = 0.5 * clip_.mapDepthM();
                const double tx = 0.5 * hw * double(dr.dx), tz = 0.5 * hh * double(dr.dz);
                // the nearest dry ground: rings of 16 m out to 2 km on the 8 m level
                constexpr double kReachM = 2000.0, kStepM = 16.0;
                DemTiles::View v = clip_.mapView(3, tx - kReachM, tz - kReachM, tx + kReachM, tz + kReachM);
                double lx = tx, lz = tz;
                bool found = v.cs.empty();   // (no tiles to ask: land where it is)
                for (double r = 0.0; r <= kReachM && !found; r += kStepM) {
                    const int n = r < 1.0 ? 1 : int(std::ceil(6.2831853 * r / kStepM));
                    for (int k = 0; k < n && !found; ++k) {
                        const double a = 6.2831853 * double(k) / double(n);
                        const double x = tx + r * std::cos(a), z = tz + r * std::sin(a);
                        if ((v.cover(x, z) >> 4) != 5) lx = x, lz = z, found = true;
                    }
                }
                char cmd[96];
                std::snprintf(cmd, sizeof cmd, "tp world %.1f %.1f", lx, lz);
                const std::string at = runCommand(cmd);
                yaw_ = float(std::atan2(double(dr.dx), double(-dr.dz)) * 57.29578);
                pitch_ = 0.0f;
                return at + " -- the map's " + dr.b + (found ? "" : " (all water round it)");
            }
        }
        // /tp east (user 2026-10-24: "give me a /tp east command"): the east ocean's coast (tools/tahoe_ocean.py), on land
        // 40 m from the water level with the lake's middle, facing out to sea
        if (arg == "east") {
            const std::string at = runCommand("tp world 15623 0");
            yaw_ = 90.0f;
            pitch_ = 0.0f;
            return at;
        }
        // /tp capitan (user 2026-11-17: "make a command /tp capitan and teleport the player to el capitan on the map"): on
        // the Yosemite map, El Capitan Meadow under the wall (37.72228 N 119.63604 W), looking up the face to the summit
        // 1.3 km north; "/tp capitan top" the summit itself (37.73396 N 119.63772 W, 2307 m), looking out over the valley.
        // WORLD m of yos50 (places.py yosemite: zone 11, ce 278000, cn 4178000)
        if (arg == "capitan" || arg == "el capitan" || arg == "elcap" || arg == "capitan top" || arg == "el capitan top") {
            if (place().name != "yosemite") return std::string("tp capitan: El Capitan is on the yosemite map (Esc -> places)");
            const bool top = arg.size() > 4 && arg.compare(arg.size() - 4, 4, " top") == 0;
            const std::string at = runCommand(top ? "tp world -10439.7 -1573.7" : "tp world -10328.1 -273.4");
            yaw_ = top ? 175.0f : -4.9f;   // (the meadow: up the face, north; the summit: south over the valley)
            pitch_ = top ? -12.0f : 22.0f;
            return at + (top ? " -- El Capitan's summit" : " -- El Capitan Meadow, the wall in front of you");
        }
        // /tp cave (user 2026-10-26: the first cave, world/app_cave.cpp): on the flat 5 m short of its mouth, looking in
        // ...and /tp cave in: dropped onto the chamber's floor under the hill, looking on into it
        // ...ALL OVER THE MAP NOW (user 2026-10-27, world/app_cave.cpp's sites -- one grown at a time, near you): /tp cave the
        // NEAREST site's mouth (its cave grows round you in ~10 s if it is not the one grown), /tp cave next the next nearest
        // one past the cave you are at, /tp cave <n> site n (0 the first cave)
        if (arg == "cave next" || (arg.rfind("cave ", 0) == 0 && arg.size() > 5 && std::isdigit(uint8_t(arg[5])))) {
            if (caveSites_.empty()) return std::string("tp: no cave sites on this map");
            const double px = double(player_.pos.x) + clip_.originX, pz = double(player_.pos.z) + clip_.originZ;
            int pick = -1;
            if (arg == "cave next") {
                double here = 0.0;
                const int at = caveNearestSite(px, pz, &here);
                double bd = 1e300;
                for (int i = 0; i < int(caveSites_.size()); ++i) {
                    if (i == at) continue;
                    const double d = std::hypot(caveSites_[size_t(i)].x - px, caveSites_[size_t(i)].z - pz);
                    if (d < bd) bd = d, pick = i;
                }
            } else {
                pick = std::atoi(arg.c_str() + 5);
            }
            if (pick < 0 || pick >= int(caveSites_.size())) return std::string("tp: no such cave site");
            const CaveSiteRec &s = caveSites_[size_t(pick)];
            char cmd[128];
            std::snprintf(cmd, sizeof cmd, "tp world %.1f %.1f", s.x - 5.0 * s.ux, s.z - 5.0 * s.uz);
            const std::string at = runCommand(cmd);
            yaw_ = std::atan2(s.ux, -s.uz) * 57.29578f;
            pitch_ = 0.0f;
            // ...AND IT IS THERE WHEN YOU LAND (caves 2 -- user 2026-10-28: "when I teleport to a cave, it takes a second to
            // generate... can we make it generate like everything else?"): a site that is not the one grown is grown NOW,
            // whole, as a launch beside one is (caveLoadStep's wait) -- a pause in the teleport, not ten seconds of a bare
            // hillside after it. A load already on its way is finished first (its workers hold the copy it was given)
            caveGrowNow(pick);
            return at + " -- cave site " + std::to_string(pick) + " of " + std::to_string(caveSites_.size()) +
                   (pick == caveLiveSite_ ? ", grown" : ", NOT grown");
        }
        // /tp cave top (2026-10-27, the patch over a mouth looked at): 30 m over the ground 4 m in from the mouth, straight down
        if (arg == "cave top" && !caves_.empty()) {
            const CaveLive &c = caves_.front();
            char cmd[128];
            std::snprintf(cmd, sizeof cmd, "tp world %.1f %.2f %.1f", c.mouthX + 4.0 * c.inX,
                          double(clip_.datumY) + double(c.mouthTopVox) * VOXEL_M + 30.0, c.mouthZ + 4.0 * c.inZ);
            const std::string at = runCommand(cmd);
            yaw_ = std::atan2(c.inX, -c.inZ) * 57.29578f;
            pitch_ = -89.0f;
            return at;
        }
        // /tp cave view (2026-10-28, the entrance types looked at): on the ground 16 m out from the mouth, facing it
        if (arg == "cave view" && !caves_.empty()) {
            const CaveLive &c = caves_.front();
            char cmd[128];
            std::snprintf(cmd, sizeof cmd, "tp world %.1f %.1f", c.mouthX - 16.0 * c.inX, c.mouthZ - 16.0 * c.inZ);
            const std::string at = runCommand(cmd);
            yaw_ = std::atan2(c.inX, -c.inZ) * 57.29578f;
            pitch_ = 4.0f;
            return at;
        }
        // /tp cave door, /tp cave doorout (2026-10-27, the doorway's headroom looked at): 4 m in from the mouth, dropped onto
        // its floor (the walk's cut on), facing in -- or back out at the opening
        if ((arg == "cave door" || arg == "cave doorout") && !caves_.empty()) {
            const CaveLive &c = caves_.front();
            clip_.walkCutOn = true;
            char cmd[128];
            std::snprintf(cmd, sizeof cmd, "tp world %.1f %.2f %.1f", c.mouthX + 4.0 * c.inX,
                          double(clip_.datumY) + double(c.mouthTopVox) * VOXEL_M + 1.0, c.mouthZ + 4.0 * c.inZ);
            const std::string at = runCommand(cmd);
            yaw_ = std::atan2(c.inX, -c.inZ) * 57.29578f + (arg == "cave doorout" ? 180.0f : 0.0f);
            pitch_ = 0.0f;
            return at;
        }
        if (arg == "cave" || arg == "cave in") {
            if (caves_.empty()) {
                if (caveSites_.empty() || arg == "cave in") return std::string("tp: no cave grown here (/tp cave goes to the nearest site)");
                const double px = double(player_.pos.x) + clip_.originX, pz = double(player_.pos.z) + clip_.originZ;
                return runCommand("tp cave " + std::to_string(caveNearestSite(px, pz, nullptr)));
            }
            const CaveLive &c = caves_.front();
            char cmd[128];
            if (arg == "cave in") clip_.walkCutOn = true;   // (inside: the hillside's top must not lift the landing onto it)
            if (arg == "cave in")
                std::snprintf(cmd, sizeof cmd, "tp world %.1f %.2f %.1f", c.mouthX + c.roomU * c.inX - c.roomV * c.inZ,
                              double(clip_.datumY) + double(c.mouthTopVox) * VOXEL_M + double(c.roomFloorM) + 2.2,
                              c.mouthZ + c.roomU * c.inZ + c.roomV * c.inX);
            else
                std::snprintf(cmd, sizeof cmd, "tp world %.1f %.1f", c.mouthX - 5.0 * c.inX, c.mouthZ - 5.0 * c.inZ);
            const std::string at = runCommand(cmd);
            yaw_ = std::atan2(c.inX, -c.inZ) * 57.29578f;   // (yaw 0 north, -z; 90 east)
            pitch_ = 0.0f;
            return at;
        }
        // /tp cave bat, /tp cave mouse (the cave's life, app_cave.cpp): 3 m short of the first one (toward the mouth), looking
        // at it -- a bat up at its ceiling, a mouse on the floor
        if ((arg == "cave bat" && !caveBats_.empty()) || (arg == "cave mouse" && !caveMice_.empty())) {
            const CaveLive &c = caves_.front();
            const bool bat = arg == "cave bat";
            const double tx = bat ? caveBats_.front().wx : caveMice_.front().wx, tz = bat ? caveBats_.front().wz : caveMice_.front().wz;
            const double ty = bat ? double(clip_.datumY) + double(caveBats_.front().at.y) - 0.7
                                  : double(clip_.datumY) + double(c.baseVox + caveMice_.front().yVox) * VOXEL_M + 0.4;
            const double eyeY = bat ? ty - 1.9 : ty + 1.3;
            clip_.walkCutOn = true;
            char cmd[128];
            std::snprintf(cmd, sizeof cmd, "tp world %.1f %.2f %.1f", tx - 3.0 * c.inX, eyeY, tz - 3.0 * c.inZ);
            const std::string at = runCommand(cmd);
            yaw_ = std::atan2(c.inX, -c.inZ) * 57.29578f;
            pitch_ = float(std::atan2(ty - eyeY, 3.0) * 57.29578);
            return at;
        }
        // /tp cave frog (2026-10-27, the frogs deep in): a metre and a half short of the first one, looking at it
        if (arg == "cave frog" && !caveFrogs_.empty() && !caves_.empty()) {
            const CaveFrog &fr = caveFrogs_.front();
            const CaveLive &c = caves_[size_t(fr.cave)];
            const double ty = double(clip_.datumY) + double(c.baseVox + fr.yVox) * VOXEL_M + 0.1;
            clip_.walkCutOn = true;
            char cmd[128];
            std::snprintf(cmd, sizeof cmd, "tp world %.1f %.2f %.1f", fr.wx - 1.5 * c.inX, ty + 1.6, fr.wz - 1.5 * c.inZ);
            const std::string at = runCommand(cmd);
            yaw_ = std::atan2(c.inX, -c.inZ) * 57.29578f;
            pitch_ = -45.0f;
            return at + " -- a cave frog";
        }
        // /tp cave stal (2026-10-27, the falling stalactites tested): beside a stalactite whose root a swing can reach --
        // 1 m off it on the floor under it, facing it (then "/cavedig stal")
        if (arg == "cave stal" && !caves_.empty()) {
            const CaveLive &c = caves_.front();
            auto vox = [&](int x, int y, int z) {
                return (x < 0 || y < 0 || z < 0 || x >= c.sx || y >= c.sy || z >= c.sz)
                           ? uint8_t(1) : c.vox[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz)];
            };
            for (const auto &d : c.drips) {
                int y = d[1] + 1, top = -1;
                while (y < c.sy && (vox(d[0], y, d[2]) >= cave::kStalTan && vox(d[0], y, d[2]) <= cave::kStalTanDeep)) top = y++;
                if (top < 0 || top - d[1] < 8) continue;
                int fl = d[1];
                while (fl > 0 && !vox(d[0], fl - 1, d[2])) --fl;   // (the floor under its tip)
                if (top - fl > 30) continue;                         // (its root over a swing's reach)
                static const int kOff[4][2] = {{10, 0}, {-10, 0}, {0, 10}, {0, -10}};
                for (const auto &o : kOff) {
                    const int X = d[0] + o[0], Z = d[2] + o[1];
                    bool room = vox(X, fl - 1, Z) != 0;   // (floor under the spot, air for a body over it)
                    for (int k = 0; k < 19 && room; ++k) room = vox(X, fl + k, Z) == 0;
                    if (!room) continue;
                    clip_.walkCutOn = true;
                    char cmd[128];
                    std::snprintf(cmd, sizeof cmd, "tp world %.1f %.2f %.1f", (double(c.ci0 + X) + 0.5) * VOXEL_M,
                                  double(clip_.datumY) + double(c.baseVox + fl) * VOXEL_M + 1.7, (double(c.cj0 + Z) + 0.5) * VOXEL_M);
                    const std::string at = runCommand(cmd);
                    yaw_ = std::atan2(float(-o[0]), float(o[1])) * 57.29578f;
                    pitch_ = 20.0f;
                    return at;
                }
            }
            return std::string("tp: no stalactite with a root in reach");
        }
        // /tp cave coal, /tp cave iron, /tp cave amethyst (user 2026-10-27, the ore "somewhat obvious ... not hidden away"):
        // the first such deposit on a wall, stood up to 2 m out from it in the passage's air, facing it
        // /tp cave glow (2026-10-28, the diamonds' cyan light looked at): stood on the floor 2.5 m from the first diamond
        // light (tint 2) with room, facing it
        if (arg == "cave glow" && !caves_.empty()) {
            const CaveLive &c = caves_.front();
            const size_t plane = size_t(c.sx) * size_t(c.sz);
            auto walkAt = [&](int x, int y, int z) {
                return x < 0 || y < 0 || z < 0 || x >= c.sx || y >= c.sy || z >= c.sz || c.walk[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * plane] != 0;
            };
            for (size_t li = 0; li < c.lights.size(); ++li) {
                if (li >= c.lightTint.size() || c.lightTint[li] != 2) continue;
                const auto &l = c.lights[li];
                const int lx = int(std::floor(l[0] / VOXEL_M)) - int(c.ci0), lz = int(std::floor(l[2] / VOXEL_M)) - int(c.cj0);
                const int ly = int(std::floor(l[1])) - c.baseVox;
                for (int k = 0; k < 16; ++k) {
                    const double a = 6.2831853 * k / 16.0;
                    const int sx = lx + int(std::lround(25.0 * std::sin(a))), sz = lz - int(std::lround(25.0 * std::cos(a)));
                    int y = std::min(ly + 10, c.sy - 1);
                    while (y > 0 && !walkAt(sx, y - 1, sz)) --y;
                    if (y <= 0 || ly - y > 40) continue;
                    bool room = true;
                    for (int dy = 1; dy < 20 && room; ++dy) room = !walkAt(sx, y + dy, sz);
                    if (!room) continue;
                    const double wx = (double(c.ci0 + sx) + 0.5) * VOXEL_M, wz = (double(c.cj0 + sz) + 0.5) * VOXEL_M;
                    clip_.walkCutOn = true;
                    char cmd[128];
                    std::snprintf(cmd, sizeof cmd, "tp world %.2f %.2f", wx, wz);
                    const std::string at = runCommand(cmd);
                    player_.pos.y = clip_.datumY + float(c.baseVox + y) * VOXEL_M + 0.02f;
                    player_.vy = 0.0f, player_.onGround = true;
                    pos_ = player_.eyePosition();
                    yaw_ = std::atan2(float(l[0] - wx), -float(l[2] - wz)) * 57.29578f;
                    const double lightM = l[1] * VOXEL_M, eyeM = double(c.baseVox + y) * VOXEL_M + 1.6;   // (over the datum)
                    pitch_ = std::atan2(float(lightM - eyeM), 2.5f) * 57.29578f;
                    return at + " -- facing a diamond's light";
                }
            }
            return std::string("tp: no diamond light with room by it");
        }
        if ((arg == "cave coal" || arg == "cave iron" || arg == "cave amethyst" || arg == "cave gold" || arg == "cave diamond") && !caves_.empty()) {
            const CaveLive &c = caves_.front();
            const int kind = arg == "cave coal" ? 0 : arg == "cave iron" ? 1 : arg == "cave amethyst" ? 2 : arg == "cave gold" ? 3 : 4;
            for (const auto &d : c.deposits) {
                if (d[3] != kind || d[5] != 0 || (d[4] == 0 && d[6] == 0)) continue;   // (a wall's: its air sideways)
                auto walkAt = [&](int x, int y, int z) {
                    return x < 0 || y < 0 || z < 0 || x >= c.sx || y >= c.sy || z >= c.sz ||
                           c.walk[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz)] != 0;
                };
                int out = 0;   // voxels out from the face, while the passage's air lasts (up to 3 m)
                while (out < 30 && !walkAt(d[0] + d[4] * (out + 1), d[1], d[2] + d[6] * (out + 1))) ++out;
                if (out < 12) continue;   // (too tight to stand back and look)
                out -= 3;                 // (a little short of the far wall: the body's half width)
                const double fx = (double(c.ci0 + d[0]) + 0.5) * VOXEL_M, fz = (double(c.cj0 + d[2]) + 0.5) * VOXEL_M;
                const double eyeY = double(clip_.datumY) + double(c.baseVox + d[1]) * VOXEL_M + 0.2;
                clip_.walkCutOn = true;
                char cmd[128];
                std::snprintf(cmd, sizeof cmd, "tp world %.1f %.2f %.1f", fx + double(d[4] * out) * VOXEL_M, eyeY, fz + double(d[6] * out) * VOXEL_M);
                const std::string at = runCommand(cmd);
                // (tp lands on the highest floor and only ever raises you -- under the twice-as-deep cave's second leg that
                //  was the first leg's floor over it, 2026-10-28: the feet put on the floor by the deposit instead)
                {
                    const int sxm = d[0] + d[4] * out, szm = d[2] + d[6] * out;
                    int y = std::min(d[1] + 5, c.sy - 1);
                    while (y > 0 && !walkAt(sxm, y - 1, szm)) --y;
                    player_.pos.y = clip_.datumY + float(c.baseVox + y) * VOXEL_M + 0.02f;
                    player_.vy = 0.0f;
                    player_.onGround = true;
                    pos_ = player_.eyePosition();
                }
                yaw_ = std::atan2(float(-d[4]), float(d[6])) * 57.29578f;   // (facing back along the air's way, at the face)
                pitch_ = 0.0f;
                return at;
            }
            return std::string("tp: no ") + arg.substr(5) + " on a wall with room to stand back from it";
        }
        // /tp west (user 2026-10-26: "give me coords where the new trees are located" -> "then let me tp to it with /tp
        // west"): the middle of the 70 km's biggest west-slope mixed conifer (LANDFIRE 7028, 113 km2 at ~1600 m) -- the
        // white fir, the west's Douglas-fir, incense cedar, sugar pine, ponderosa and black oak together (speciesAt)
        if (arg == "west") {
            const std::string at = runCommand("tp world -32879 16747");
            pitch_ = 0.0f;
            return at;
        }
        // ------------------------------------------ COORDINATES
        //
        // `x z` or `x y z`, commas allowed, in the numbers /where prints --
        // so a spot read off /where can be typed straight back. y is the
        // EYE, because that is what /where reports; below the ground it is
        // clamped to standing on it, above it you arrive in the air and
        // fall (or hover, if flying). Anything that does not parse as two
        // or three numbers is a name and goes on to the tables below.
        {
            std::string nums = arg;
            // `world x z` / `world x y z` (user 2026-10-24: a /tp read off a map landed 35 km past the edge -- the
            // readout's numbers are LOCAL, and the origin under them moves every 4 km you travel): WORLD metres, x
            // east and z south of the 60 km block's middle, the same wherever you stand
            bool world = false;
            if (nums.rfind("world ", 0) == 0) world = true, nums = nums.substr(6);
            for (char &c : nums)
                if (c == ',') c = ' ';
            float v[4];
            int got = 0;
            const char *cur = nums.c_str();
            bool bad = false;
            while (*cur) {
                while (*cur == ' ') ++cur;
                if (!*cur) break;
                char *end = nullptr;
                const float f = std::strtof(cur, &end);
                if (end == cur || got == 4) { bad = true; break; }
                v[got++] = f;
                cur = end;
            }
            if (!bad && (got == 2 || got == 3)) {
                const float tx = world ? float(double(v[0]) - clip_.originX) : v[0];
                const float tz = world ? float(double(got == 3 ? v[2] : v[1]) - clip_.originZ) : got == 3 ? v[2] : v[1];
                if (!std::isfinite(tx) || !std::isfinite(tz) ||
                    (got == 3 && !std::isfinite(v[1])))
                    return std::string("tp: not a number");
                // ...NEVER OFF THE MAP (user 2026-10-25: "when I tp to the oasis, the terrain dissapears along with
                // everything else" -- /tp 18610 1780 typed out east: LOCAL numbers, so the origin under them took it
                // past the block's edge, where there is no ground, no trees, nothing): refused, with the way to say it
                if (clip_.ok) {
                    const DemTiles &dt = clip_.demTiles();
                    const double wx = double(tx) + clip_.originX, wz = double(tz) + clip_.originZ;
                    if (std::abs(wx) > 0.5 * dt.w0 - 50.0 || std::abs(wz) > 0.5 * dt.h0 - 50.0) {
                        char why[192], size[96];
                        const int half = int(0.5 * dt.w0);   // (the map's own size -- it was "60 km" in words)
                        std::snprintf(size, sizeof(size), "it is %d km across, -%d .. %d", (2 * half + 500) / 1000, half, half);
                        std::snprintf(why, sizeof(why), "tp: (%.0f, %.0f) in the world is off the map -- %s", wx, wz,
                                      world ? size : "/tp world x z for world metres");
                        return std::string(why);
                    }
                }
                // IN A LEVEL, ITS OWN FLOOR (fps.bat's Tallac, 2026-11-10: teleportTo asks the wood's terrain, which a
                // level has none of, and /tp dropped the body 2 km under the map): the first floor down from y when
                // it is given (the eye -- a room under a roof is reached by typing a height under the roof), else from
                // the top of the level
                if (world_.levelOn()) {
                    const float fy = world_.levelFloorBelowM(tx, got == 3 ? v[1] : 1.0e4f, tz);
                    player_.pos = Vec3(tx, fy, tz);
                    player_.vy = 0.0f;
                    player_.onGround = true;
                    pos_ = player_.eyePosition();
                    char lb[96];
                    std::snprintf(lb, sizeof(lb), "%.1f, %.1f, %.1f (the level's floor)", pos_.x, pos_.y, pos_.z);
                    return std::string(lb);
                }
                teleportTo(tx, tz);
                if (got == 3) {
                    const float feet = v[1] - player_.eyeHeight();
                    if (feet > player_.pos.y) {
                        player_.pos.y = feet;
                        player_.vy = 0.0f;
                        player_.onGround = false;
                        pos_ = player_.eyePosition();
                    }
                }
                char buf[96];
                std::snprintf(buf, sizeof(buf), "%.0f, %.0f, %.0f", pos_.x, pos_.y, pos_.z);
                return std::string(buf);
            }
        }
        // ------------------------------------------ A MAP IN THE ARCADE
        //
        // (user 2026-09-18: "I want to be able to type /locate (map name)
        // for example.")
        //
        // FIRST, AND THAT ORDERING IS THE ONE JUDGEMENT HERE. A map name is
        // authored in the voxelizer and a biome or an animal is not, so a
        // map is the only kind of name a person can COLLIDE with by naming
        // a map "oak" -- and if they do, they meant the map. Everything
        // below this is unreachable only for a name somebody deliberately
        // made ambiguous.
        //
        // IT ALSO WALKS YOU THROUGH THE DOOR. The maps are a separate world
        // (see World::setLevel), so "take me to the canyon" from the wood
        // has to do what [O] does first -- including saving where you were,
        // or leaving by [O] later drops you at the origin, underground.
        // That is app_input.inl's note and this is the same trap.
        // THE CARROT IN THE PINES (user 2026-10-20: "then let me /tp to it") -- see tickCarrot: 3 m south of it, facing
        // it and looking down onto it, so you arrive with it in front of you rather than standing in it
        // ...THE NEAREST ONE STANDING, now there are patches of them (TreeStream::nearestVeg) -- and /tp onion
        // /tp spider (user 2026-10-21: "let me type /tp spider to go to the nearest web"): /webgo's -- stood 3 m off the
        // nearest web's face, looking at its hub
        if (arg == "spider" || arg == "spiders" || arg == "web" || arg == "webs") return runCommand("webgo 0 3");
        if (arg == "carrot" || arg == "carrots" || arg == "onion" || arg == "onions") {
            const bool onion = arg[0] == 'o';
            Vec3 c;
            if (!trees_.nearestVeg(onion ? TreeStream::kVegOnion : TreeStream::kVegCarrot, player_.pos, &c))
                return onion ? std::string("tp: no onion near enough to find yet") : std::string("tp: no carrot near enough to find yet");
            const float cx = c.x, cy = c.y, cz = c.z;
            teleportTo(cx, cz + 3.0f);
            yaw_ = 0.0f;      // (north, -z: toward it)
            pitch_ = -30.0f;  // (down onto it)
            char buf[96];
            std::snprintf(buf, sizeof(buf), "the %s -- %.0f, %.0f, %.0f", onion ? "onion" : "carrot", cx, cy, cz);
            return std::string(buf);
        }
        if (const World::LevelMap *m = world_.findLevelMap(arg)) {
            if (!enterLevelAt(*m))
                return std::string("the arcade has no geometry built -- run "
                                   "tools/voxelize_arcade.py");
            char buf[160];
            std::snprintf(buf, sizeof(buf), "%s -- %.0f x %.0f m", m->name.c_str(),
                          float(m->x1 - m->x0) * VOXEL_M, float(m->z1 - m->z0) * VOXEL_M);
            return std::string(buf);
        }
        // WATER IS NOT A BIOME, so it is not a row in that table -- it is
        // a feature of the landform inside one. Handled before the band
        // loop, and it works in a pinned world too, unlike the bands.
        if (arg == "water" || arg == "lake") {
            float wx = 0.0f, wz = 0.0f;
            if (!nearestWater(&wx, &wz))
                // NOT "the birch wood has none at all" any more: that was
                // true when birchWater was kNoWater and has not been since
                // the lakes landed. All three woods are wet now -- 5.9% of
                // the pine, 7.6% of the birch, 7.5% of the oak -- so a miss
                // here means you are between basins, not in a dry wood.
                return std::string("no water within 6 km -- lakes sit in basins, "
                                   "and you are between them; walk on or try "
                                   "/tp <wood>");
            teleportTo(wx, wz);
            char buf[160];
            std::snprintf(buf, sizeof(buf), "the shore -- %.0f, %.0f", wx, wz);
            return std::string(buf);
        }
        // THE TROPICS (2026-10-01) is a join block with no Biome of its own:
        // /tp tropics lands where the [G] menu's "tropics" does.
        if ((arg == "tropics" || arg == "tropic" || arg == "hawaii" || arg == "kualoa" || arg == "oahu") &&
            world_.terrain.hasTropicsMap() && measuredHop()) {
            respawnToBiome(int(kWoodTropics));
            return std::string("tropics -- Kualoa, windward Oahu, Hawaii");
        }
        for (const BiomeName &bn : biomeNames()) {
            if (arg != bn.name && arg != bn.alias) continue;
            // -- A PINNED WORLD STILL HAS THE WOOD IT IS PINNED TO -------
            //
            // (user 2026-09-18: "make sure /locate birch still works
            // teleporting".)
            //
            // THE REFUSAL WAS RIGHT FOR THE OTHER TWO AND WRONG FOR THIS
            // ONE, and the difference is which wood was asked for. --birch
            // pins the world to birch, so "walk to the pine" genuinely has
            // nowhere to go and saying so is the honest answer. "Walk to
            // the birch" is then a request for a wood that is under your
            // feet and everywhere else as well -- refusing it is refusing
            // to do something trivially possible, and it is what --acadia
            // would have broken: that world is pinned to birch as its
            // ORDINARY state rather than as a debugging flag, and the
            // player has ten kilometres of island to be taken across.
            // THE MEASURED FOREST'S TWO WOODS: /locate birch or /locate
            // pine goes to the nearest point well inside that wood.
            if (world_.terrain.forced && world_.terrain.hasBirchMap() &&
                (bn.biome == Biome::Birch || bn.biome == Biome::Pine)) {
                float tx = pos_.x, tz = pos_.z;
                bool found = false;
                if (bn.biome == Biome::Birch) {
                    found = world_.terrain.nearestBirch(pos_.x, pos_.z, &tx, &tz);
                } else {
                    for (int r = 60; r <= 3000 && !found; r += 60)
                        for (int a = 0; a < 16 && !found; ++a) {
                            const float px = pos_.x + float(r) * std::cos(float(a) * 0.3927f);
                            const float pz = pos_.z + float(r) * std::sin(float(a) * 0.3927f);
                            if (world_.terrain.birchMix(px, pz) < 0.1f && !wetColumnAt(px, pz)) {
                                tx = px; tz = pz; found = true;
                            }
                        }
                }
                if (!found) return std::string("no ") + bn.name + " wood found in this world";
                const float was[2] = {pos_.x, pos_.z};
                teleportTo(tx, tz, /*dryLand=*/true);
                char buf[160];
                std::snprintf(buf, sizeof(buf), "%s forest -- %.0f, %.0f, %.0f m away", bn.name, pos_.x, pos_.z,
                              std::hypot(pos_.x - was[0], pos_.z - was[1]));
                return std::string(buf);
            }
            if (world_.terrain.forced && world_.terrain.biome != bn.biome) {
                // -- AND THE REPLY HAS TO NAME A FLAG THAT EXISTS --------
                //
                // (user 2026-09-18: "/locate birch does not work. make it
                // work.")
                //
                // THE DEFAULT WORLD IS PINNED AND NOBODY TYPED A FLAG TO
                // PIN IT. `pineOnly` is TRUE by default -- "pine is the
                // whole world now", 2026-09-17 -- so the old reply told the
                // player to "restart without it" when there was no `it` on
                // their command line to remove. Correct about the world and
                // useless as an instruction, which is indistinguishable
                // from the command being broken.
                //
                // WHAT ACTUALLY PUTS THAT WOOD IN REACH is one of three
                // flags, and the right one depends on what was asked for,
                // so the reply names them rather than describing the state.
                std::string m = std::string("no ") + bn.name + " in this world -- it is " +
                                world_.terrain.woodName(pos_.x, pos_.z) +
                                " everywhere. restart with --all-woods for the three "
                                "bands, or --" + bn.name + " for a world of it";
                // The birch has a whole island of its own now.
                if (bn.biome == Biome::Birch) m += ", or --acadia";
                return m;
            }
            // -- A PINNED WORLD GOES TO A STAND, NOT TO A BAND -----------
            //
            // (user 2026-09-18: "/locate birch does not work. make it
            // work.")
            //
            // See nearestStand. The band centre is a real coordinate and in
            // a pinned world it is a meaningless one -- every x is birch,
            // so the jump lands in a wood identical to the one it left and
            // the command reads as doing nothing. This takes the player to
            // where the trees are THICK, at least kStandMinM away so the
            // arrival is somewhere else, and says how far it was.
            float tx = pos_.x, tz = pos_.z;
            if (!world_.terrain.forced) nearestPieceOf(bn.biome, &tx, &tz);
            bool stand = false;
            if (world_.terrain.forced) stand = nearestStand(&tx, &tz);
            // -- AND IT HAS TO LAND ON THE DATA --------------------------
            //
            // A band repeats every 2400 m and a DEM window is finite --
            // Acadia is 10 km -- so the nearest band centre can sit outside
            // it, where heightM holds the border sample and the ground is
            // flat for ever. That is a legal teleport onto a featureless
            // plain, and from inside the game it looks exactly like the
            // terrain failing to load.
            //
            // 200 m of margin so the arrival still has a view disc of real
            // ground around it rather than a horizon of held edge.
            // (nearestStand already clamps its own candidates.)
            const float was[2] = {pos_.x, pos_.z};
            teleportTo(tx, tz);
            char buf[200];
            // THE REPLY SAYS HOW FAR IT WENT, and that is not decoration:
            // in a world that is one wood from edge to edge, the distance
            // is the only part of the answer the player cannot see out of
            // the window.
            const float moved = std::hypot(pos_.x - was[0], pos_.z - was[1]);
            if (world_.terrain.forced)
                std::snprintf(buf, sizeof(buf), "%s forest -- %.0f, %.0f, %.0f m away%s",
                              bn.name, pos_.x, pos_.z, moved,
                              stand ? " (the thickest stand near you)"
                                    : " (the whole world is this wood)");
            else
                std::snprintf(buf, sizeof(buf), "%s forest -- %.0f, %.0f", bn.name, tx,
                              pos_.z);
            return std::string(buf);
        }
        // ---- ...AND THE LIFE ------------------------------------------
        for (const LifeName &ln : lifeNames())
            if (arg == ln.name || arg == ln.alias) return locateLife(ln);
        return locateMenu("nothing called '" + arg + "'.");
    }
    if (verb == "vram") {   // the video-memory census, in full into game.log -- see vramCensus
        return vramCensus(true);
    }
    // THE BOT (user 2026-10-30): /bot summons him or sends him away, /bot wood, /bot pause, /bot give -- player/app_bot.cpp
    // ...HIS ANSWER IS HIS OWN, over his head -- nothing in the console's corner (user 2026-10-30: "REMOVE THE BOT TEXT FROM
    // THE BOTTOM LEFT CORNER"); the log keeps it ([cmd-at] prints, botSay prints)
    // ...NOT THE PLAYERS' (user 2026-10-31: "dont include the bot in the player.bat"): /bot is no verb there
    // THE ZOMBIES (user 2026-11-13: "let me spawn in a zombie with /zombie"): /zombie one more in front of you, /zombie
    // clear every one gone -- player/app_zombie.cpp. Not the players' build (as /bot).
    if (verb == "zombie" && !opt_.playerBuild) return zombieCommand(arg);   // (/zombie again, 2026-11-19 -- "change the command to /zombie instead of /zombies")
    if (verb == "tdm" && opt_.background) return teamCommand(arg);   // (user 2026-11-24: gone from earth.bat and the players' game alike -- an automated test only, opt_.background)
    // /boom (a developer's, 2026-11-14): a missile's blast on the ground 40 m ahead -- NVIDIA Flow's fireball, seen from here
    if (verb == "boom" && opt_.background) {   // (user 2026-11-24: gone from earth.bat and the players' game alike -- an automated test only, opt_.background)
        const Vec3 f = forward();
        Vec3 at = pos_ + Vec3(f.x, 0.0f, f.z) * 40.0f;
        const float gy = carGroundY(at.x, at.z, at.y + 50.0f, true);
        if (std::isfinite(gy)) at.y = gy + 0.3f;
        missileBurst(at);
        return "boom";
    }
    // /water [waveworks|smooth|v16] -- the waters by name ([\] steps them); bare: which one is on
    if (verb == "water" && opt_.background && (arg.empty() || arg == "waveworks" || arg == "ww" || arg == "nvidia" ||
                                                  arg == "smooth" || arg == "fft" || arg == "v16" || arg == "old")) {
        if (!arg.empty()) {
            const int want = (arg == "waveworks" || arg == "ww" || arg == "nvidia") ? 2 : (arg == "smooth" || arg == "fft") ? 1 : 0;
            if (!setWaterMode(want)) return "water: waveworks would not start -- " + ww_.status();
        }
        return std::string("water: ") + (waterMode_ == 2 ? "nvidia waveworks 2 (" + ww_.status() + ")" : waterMode_ == 1 ? "smooth fft" : "v1.6");
    }
    if (verb == "bot" && !opt_.playerBuild) {
        botSay(botCommand(arg, rawArg));
        return std::string();
    }
    // /car -- THE CAR's TEST DOOR (player/app_car.cpp; a headless run has no mouse to aim and press with): "/car" in (or
    // out), "/car w" / "/car wa" / "/car s" ... hold those keys until the next, "/car stop" lets go, "/car out" out
    // THE MAP EDITOR'S HANDS, for a test (player/app_mapedit.cpp): "/edit" = [Tab]; "/edit new N" = [N]; "/edit click" /
    // "/edit rclick" = the left / right button; "/edit wheel N" = N notches; "/edit del" = [Delete]; "/edit undo" = Ctrl+Z.
    // Through the same handlers the keys and the mouse use.
    if (verb == "edit") {
        KeyboardEvent kev{};
        kev.type = KeyboardEvent::Type::KeyPressed;
        MouseEvent mev{};
        if (arg == "click" || arg == "rclick") looking_ = true;   // (a test's click is in the view, not the one that takes the pointer)
        if (arg.empty()) kev.key = Input::Key::Tab, editKey(kev);
        else if (arg.rfind("new ", 0) == 0) kev.key = Input::Key(uint32_t(Input::Key::Key0) + uint32_t(std::atoi(arg.c_str() + 4))), editKey(kev);
        else if (arg == "click" || arg == "rclick") {
            mev.type = MouseEvent::Type::ButtonDown;
            mev.button = arg == "click" ? Input::MouseButton::Left : Input::MouseButton::Right;
            editMouse(mev);
        } else if (arg.rfind("wheel ", 0) == 0) {
            mev.type = MouseEvent::Type::Wheel;
            const int n = std::atoi(arg.c_str() + 6);
            for (int i = 0; i < std::abs(n); ++i) mev.wheelDelta = Falcor::float2(0.0f, n > 0 ? 1.0f : -1.0f), editMouse(mev);
        } else if (arg == "del") kev.key = Input::Key::Del, editKey(kev);
        else if (arg == "undo") kev.key = Input::Key::Z, kev.mods = Input::ModifierFlags::Ctrl, editKey(kev);
        else if (arg == "where") {}
        else return "edit: (none) | new N | click | rclick | wheel N | del | undo";
        char at[96];   // (where you stand -- "/edit where" for a test that walks into things)
        std::snprintf(at, sizeof at, " -- you at %.2f %.2f %.2f", double(player_.pos.x), double(player_.pos.y), double(player_.pos.z));
        if (arg == "where") return std::string("edit:") + at;
        return std::string("edit: ") + (editOn_ ? "ON" : "off") + ", " + std::to_string(editObjs_.size()) + " objects, held " +
               std::to_string(editHeld_) + ", hover " + std::to_string(editHover_) + " -- " + editNote_ + at;
    }
    // /car [name] AND /plane [name] IN THE OPEN WORLD (user 2026-11-12: "let me spawn in a car with /car or a plane with
    // /plane"): a vehicle in front of you and you in it -- /car the red sports car (or /car bus), /plane the Cessna 172
    // (or /plane a320 / airliner / jet). "/car out" gets out; while you are in one, "/car w" etc. hold its keys (a test's)
    // /boat (user 2026-11-15: "let me type /boat to spawn the player in a boat... similar to how /car and /plane works"):
    // the runabout on the water in front of you (tools/boat_vox.py -> game/assets/vehicles/boat.vehicle), you at the helm
    // /rtp -- A RANDOM TELEPORT IN THE MAP YOU ARE IN (user 2026-11-23: "add a /rtp command for a random teleport in
    // whereever level they are in"): on an earth map (the DEM), a spot anywhere on it 200 m in from its edge, dry (no lake
    // or river under it -- lakeTopVox reads the cover past the near window too) and walkable (the ground within 4 m across
    // 8 m: under ~45 degrees); in an arcade / fps level, a spot on its floor at the level's ground height (a roof refused:
    // over 1.5 m above the lowest quarter of 64 samples). Up to 200 tries, then the best one found
    if (verb == "rtp") {
        uint64_t s = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) ^ 0x9E3779B97F4A7C15ull;
        const auto rnd = [&s]() {   // (splitmix64 -> [0, 1))
            uint64_t z = (s += 0x9E3779B97F4A7C15ull);
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            return double((z ^ (z >> 31)) >> 11) * (1.0 / 9007199254740992.0);
        };
        char cmd[96];
        if (world_.levelOn()) {
            const float x0 = world_.levelMinX() + 2.0f, x1 = world_.levelMaxX() - 2.0f;
            const float z0 = world_.levelMinZ() + 2.0f, z1 = world_.levelMaxZ() - 2.0f;
            if (x1 <= x0 || z1 <= z0) return std::string("rtp: this level has no room");
            const float none = World::levelOrigin().y + 0.05f;
            std::vector<float> fl;
            for (int k = 0; k < 64; ++k) {
                const float f = world_.levelFloorBelowM(float(x0 + rnd() * (x1 - x0)), 1.0e4f, float(z0 + rnd() * (z1 - z0)));
                if (f > none) fl.push_back(f);
            }
            if (fl.empty()) return std::string("rtp: no floor found in this level");
            std::nth_element(fl.begin(), fl.begin() + fl.size() / 4, fl.end());
            const float ground = fl[fl.size() / 4];
            for (int k = 0; k < 200; ++k) {
                const float x = float(x0 + rnd() * (x1 - x0)), z = float(z0 + rnd() * (z1 - z0));
                const float f = world_.levelFloorBelowM(x, 1.0e4f, z);
                if (f <= none || f > ground + 1.5f) continue;
                std::snprintf(cmd, sizeof cmd, "tp %.2f %.2f %.2f", double(x), double(f + player_.eyeHeight() + 0.05f), double(z));
                yaw_ = float(rnd() * 360.0 - 180.0);
                return "rtp: " + runCommand(cmd);
            }
            return std::string("rtp: no open floor found -- try again");
        }
        if (!clip_.ok) return std::string("rtp: only on a map or in a level");
        const DemTiles &dt = clip_.demTiles();
        const double hx = 0.5 * dt.w0 - 200.0, hz = 0.5 * dt.h0 - 200.0;
        if (hx <= 0.0 || hz <= 0.0) return std::string("rtp: this map is too small");
        double bx = 0.0, bz = 0.0, bestRise = 1.0e9;
        for (int k = 0; k < 200; ++k) {
            const double wx = (rnd() * 2.0 - 1.0) * hx, wz = (rnd() * 2.0 - 1.0) * hz;
            const double lx = wx - clip_.originX, lz = wz - clip_.originZ;
            if (clip_.lakeTopVox(int(std::floor(lx / ClipGround::kCell0)), int(std::floor(lz / ClipGround::kCell0))) !=
                ClipGround::kNoLake)
                continue;   // (water)
            const float hE = clip_.demHeightM(wx + 4.0, wz), hW = clip_.demHeightM(wx - 4.0, wz);
            const float hS = clip_.demHeightM(wx, wz + 4.0), hN = clip_.demHeightM(wx, wz - 4.0);
            const double rise = std::max(std::abs(double(hE - hW)), std::abs(double(hS - hN)));
            if (rise < bestRise) bestRise = rise, bx = wx, bz = wz;
            if (rise <= 4.0) break;   // (walkable: under ~45 degrees)
        }
        if (bestRise >= 1.0e9) return std::string("rtp: no dry ground found -- try again");
        std::snprintf(cmd, sizeof cmd, "tp world %.1f %.1f", bx, bz);
        const std::string at = runCommand(cmd);
        yaw_ = float(rnd() * 360.0 - 180.0);
        pitch_ = 0.0f;
        return "rtp: " + at;
    }
    // /smokies -- THE PLACE BY NAME (user 2026-11-21: "do you have commands like /smokies and /rockies that teleports to
    // those maps?" -> "I want you to add those commands" ... "no yellowstone"): the teleport page's own click (switchPlace:
    // saved and relaunched on that map), the --places entry found by a word of its name
    // (/cascades and /rockies REMOVED -- user 2026-11-23: "remove /rockies from the list and /cascades")
    if (verb == "smokies") {
        const char *word = "smok";
        const std::vector<PlaceItem> ps = placeList();
        for (size_t i = 0; i < ps.size(); ++i) {
            std::string n = ps[i].name;
            for (char &c : n) c = char(tolower((unsigned char)c));
            if (n.find(word) == std::string::npos) continue;
            if (switchPlace(int(i))) return "to " + ps[i].name + " -- saving and relaunching";
            std::error_code ec;   // (switchPlace refused: this map already, or one not baked yet)
            const bool here = ps[i].dem == opt_.clipDem || std::filesystem::equivalent(ps[i].dem, opt_.clipDem, ec);
            return here ? "you are in " + ps[i].name : ps[i].name + " is not baked yet";
        }
        return "/" + verb + ": not one of this launch's places";
    }
    if (verb == "boat" && !world_.levelOn()) {
        const bool keys = !arg.empty() && (arg == "stop" || arg.find_first_not_of("wasdqe-") == std::string::npos);
        if (arg == "out") {
            carScript_.clear();
            carExit();
            return "boat: out";
        }
        if (keys) {
            if (!car_.on || !carSpec_.boat()) return "boat: not in one -- /boat first";
            carScript_ = arg == "stop" ? std::string("-") : arg;
            return "boat: keys " + carScript_;
        }
        carScript_.clear();
        // THE SAILBOAT IS THE BOAT (user 2026-11-15: "find a high quality sail boat and voxelize it and replace the current
        // boat with it"): the Irwin 38 (tools/voxelize_vehicle.py sailboat); the red runabout by name, as it was
        if (arg == "runabout" || arg == "motorboat" || arg == "speedboat" || arg == "motor") return spawnVehicle("boat");
        return spawnVehicle("sailboat");
    }
    // /canoe (user 2026-11-28: "can you find me a high quality canoe and voxelize it. I want a wooden canoe" + "put it in
    // water.bat" + "summon with /canoe"): the cedar canoe (tools/voxelize_vehicle.py canoe -> game/assets/vehicles/
    // canoe.vehicle) on the water in front of you, you in it -- a boat as /boat's, its keys and "out" the same
    // /bench (user 2026-11-29: "let me spawn in the workbench with /bench"): the walnut workbench set down ahead of you,
    // its vise side to you; /bench clear takes them all away (player/app_mapedit.cpp: gBenchAsk)
    if (verb == "bench" && !world_.levelOn()) {
        gBenchAsk = (arg == "clear" || arg == "off") ? 2 : 1;
        return gBenchAsk == 2 ? std::string("bench: all taken away") : std::string("bench: set down ahead of you");
    }
    if (verb == "canoe" && !world_.levelOn()) {
        const bool keys = !arg.empty() && (arg == "stop" || arg.find_first_not_of("wasdqe-") == std::string::npos);
        if (arg == "out") {
            carScript_.clear();
            carExit();
            return "canoe: out";
        }
        if (keys) {
            if (!car_.on || !carSpec_.boat()) return "canoe: not in one -- /canoe first";
            carScript_ = arg == "stop" ? std::string("-") : arg;
            return "canoe: keys " + carScript_;
        }
        carScript_.clear();
        return spawnVehicle("canoe");
    }
    // /jet (user 2026-11-16: "make the jet on /jet and make this stunt plane on /plane"): the F-16, as /plane was -- the
    // same verb's keys and "out" ("jet w", "jet out")
    if (verb == "jet" && !world_.levelOn()) {
        if (arg.empty() || arg == "f16" || arg == "f-16") return runCommand("plane f16");
        return runCommand("plane " + arg);
    }
    // /reset discovery (user 2026-12-07: "give me a command like /reset discovery to let me get the discoveries again") --
    // resetDiscoveries, above (out of here: a new block in here renumbers runCommand's local structs and blink refuses)
    // (IN THE OLD LINE, NOT AN if OF ITS OWN: even a braceless one renumbered runCommand's local structs -- blink refused)
    // /reset (user 2026-11-20: "let me type /reset to reset the vehicle properly if its stuck") -- carReset, app_car.cpp
    if (verb == "reset" && (arg == "discovery" || arg == "discoveries" || !world_.levelOn()))
        return arg == "discovery" || arg == "discoveries" ? resetDiscoveries(achFired_, opt_.playerSaves && !opt_.background && opt_.shotPath.empty())
                                                          : carReset();
    if ((verb == "car" || verb == "plane") && !world_.levelOn()) {
        const bool keys = !arg.empty() && (arg == "stop" || arg.find_first_not_of("wasdqebfm-") == std::string::npos);
        if (arg == "out") {
            carScript_.clear();
            carExit();
            return verb + ": out";
        }
        if (keys) {
            if (!car_.on) return verb + ": not in one -- /" + verb + " first";
            carScript_ = arg == "stop" ? std::string("-") : arg;
            return verb + ": keys " + carScript_;
        }
        std::string name = arg;
        if (verb == "plane") {
            // THE RED BIPLANE IS THE PLANE (user 2026-11-16: "remove the current plane and voxelize a high quality bi plane.
            // make it red"): the Boeing-Stearman Model 75 (tools/voxelize_vehicle.py stearman). It replaces the Extra 330SC
            // stunt plane, which had been /plane since earlier the same day -- its files are left (game/assets/vehicles/
            // extra330.*) but no word spawns it now. The F-16 is /jet (and by name), the Cessna and the airliner by name
            if (name.empty() || name == "biplane" || name == "bi" || name == "stearman") name = "stearman";
            else if (name == "f16" || name == "f-16" || name == "jet" || name == "fighter") name = "f16";
            else if (name == "cessna" || name == "cessna172" || name == "small") name = "cessna172";
            else if (name == "airliner" || name == "a320" || name == "airbus") name = "a320";
        } else if (name.empty() || name == "red") {
            // THE CAR (user 2026-11-13: "replace the current car in the game with the car.vox on the desktop"): the user's
            // own model -- source/vehicles/car/car.vox, tools/vox_vehicle.py -> game/assets/vehicles/car.vehicle
            name = "car";
        } else if (name == "sports" || name == "sportscar" || name == "porsche" || name == "930") {
            name = "sports_car";   // (the voxelized 930 Turbo it replaced, still there by name)
        }
        carScript_.clear();
        return spawnVehicle(name);
    }
    if (verb == "car") {
        if (!car_.placed) return "car: this level has no car (no <level>.car)";
        if (arg == "out") {
            carScript_.clear();
            carExit();
            return "car: out";
        }
        if (arg.empty() || !car_.on) {
            if (car_.on) carExit();
            else carEnter();
            if (arg.empty()) return car_.on ? "car: in" : "car: out";
        }
        carScript_ = arg == "stop" ? std::string("-") : arg;
        return "car: keys " + carScript_;
    }
    // THE BODY'S CLIPS ON ASK (user 2026-10-12: "add all of those animations to the player model"): "/anim <name>"
    // plays one whole-body while he stands still (moving ends it -- see PlayerBody::emote), "/anim stop" ends it,
    // "/anim" lists them (a * plays once). Seen in F5.
    if (verb == "anim") {
        if (arg.empty()) return "anim: " + playerBody_.clipNames();
        if (!playerBody_.emote(arg.c_str())) return "anim: no clip \"" + arg + "\" -- /anim lists them";
        return arg == "stop" ? std::string("anim: stopped") : "anim: " + arg + (view_ == 0 ? " (F5 to see it)" : "");
    }
    // /stride -- the walk and run: "swing" (each limb swung whole, PlayerBody::poseStride -- user 2026-12-03) or "clips" (the
    // baked walk / run / sprint); bare: which is on, and flips it. Seen in F5.
    if (verb == "stride") {
        if (gBodyWalkClips < 0) gBodyWalkClips = std::getenv("V2_WALK_SWING") != nullptr ? 2 : 1;
        const bool clips = arg == "clips" ? true : arg == "swing" ? false : gBodyWalkClips == 2;
        gBodyWalkClips = clips ? 1 : 2;
        return clips ? std::string("stride: the baked clips") : std::string("stride: swung (each limb whole)");
    }
    // /ride -- onto the nearest horse within 30 m, or off the one you are on (a TEST door to rideClick's mount: a
    // headless run has no mouse to aim and press with)
    // /pull (2026-10-21, a test's hand): the left click on a carrot or an onion -- the one under the crosshair, lifted out
    // to hover (pickCarrot)
    if (verb == "pull") return pickCarrot() ? std::string("pull: lifted out") : std::string("pull: no carrot or onion under the crosshair");
    if (verb == "ride") {
        if (bunnies_.ridden() >= 0) {
            dismountHorse();
            return std::string("ride: off the horse");
        }
        int best = -1;
        float bd = 30.0f;
        for (int i = 0; i < kMarchSlots; ++i) {
            Vec3 at;
            float th = 0.0f;
            if (lifeKindAt(kMarchSlot0 + i).name == nullptr || std::strcmp(lifeKindAt(kMarchSlot0 + i).name, "horse") != 0) continue;
            if (!bunnies_.marchPose(i, &at, &th)) continue;
            const float d = length(at - player_.pos);
            if (d < bd) bd = d, best = i;
        }
        if (best < 0) return std::string("ride: no horse within 30 m -- /tp horse first");
        return rideMount(best) ? std::string("ride: on the horse") : std::string("ride: could not get on");
    }
    if (verb == "view") {   // F5's view, by number (a test can drive it with --cmd-at): 0 first person, 1 behind, 2 front
        view_ = arg.empty() ? (view_ + 1) % 3 : ((std::atoi(arg.c_str()) % 3) + 3) % 3;
        static const char *kViews[3] = {"first person", "third person (behind)", "third person (front)"};
        return std::string("view: ") + kViews[view_];
    }
    // A TEST'S KILL (2026-10-12, for the meat pieces -- World::spawnCorpsePiece): "/kill <name>" drops a certain arrow
    // onto the nearest live one of a /tp name, through arrowKill as a shot would, and says what it left
    // A TEST'S ROUND (2026-10-12, user: "the bullets are not taking chunks out of the environment like it was done in
    // v1.6"): "/shoot [hunt]" -- one round down the look from the eye, no gun, no ammo; with --swing-log the impact
    // and what arrowChip made of it are printed
    if (verb == "shoot") {
        const bool hunt = arg == "hunt";
        const int r = bullets_.launch(pos_ + forward() * 0.3f, forward(), kBulletChipVox,   /* (the hunting round the hand's size too, 2026-11-19) */
                                      hunt ? kMuzzleHunt : kMuzzleRifle);
        return r >= 0 ? std::string("shoot: a round away") : std::string("shoot: no round free");
    }
    // A LEVEL TREE CUT THROUGH (a TEST door, 2026-11-14 -- World::fellLevelTrees): the nearest listed tree's trunk carved
    // through 1.5 m up, bite by bite across it from your side, as rounds or an axe would -- the last bite lets it go
    if (verb == "treecut") {
        Vec3 foot;
        if (!world_.levelOn() || !world_.levelTreeFoot(pos_, &foot)) return "treecut: no level tree here";
        const float y = foot.y + 1.5f;
        int bites = 0;
        for (int i = -5; i <= 5; ++i)
            for (int j = -5; j <= 5; ++j) {
                world_.carveLevelToBody(physics_, Vec3(foot.x + float(i) * 0.1f, y, foot.z + float(j) * 0.1f), 2, simMs_, kArrowAbsorbM);
                ++bites;
            }
        char buf[120];
        std::snprintf(buf, sizeof buf, "treecut: %d bites through the trunk at (%.1f, %.1f, %.1f)", bites, double(foot.x), double(y), double(foot.z));
        return buf;
    }
    // ...AND HOW MANY ARE STILL LYING THERE (a test's count, after the kill: "/meat")
    if (verb == "meat") return "meat: " + std::to_string(world_.meatLoose()) + " piece(s) loose";
    if (verb == "kill") {
        for (const LifeName &ln : lifeNames()) {
            if (arg != ln.name && !(ln.alias[0] && arg == ln.alias)) continue;
            Vec3 at{0, 0, 0};
            if (!nearestLife(ln.life, &at)) return std::string("no ") + ln.name + " alive near you";
            const int meat0 = world_.meatLoose();
            int r = -1;
            for (int shot = 0; shot < 12 && r != -2; ++shot)   // (a deer takes more than one)
                r = arrowKill(at + Vec3(0.0f, 2.5f, 0.0f), at - Vec3(0.0f, 0.3f, 0.0f), /*certain=*/true);
            char buf[200];
            std::snprintf(buf, sizeof buf, "%s at (%.1f, %.1f, %.1f): %s -- %d meat piece(s) loose", ln.name,
                          double(at.x), double(at.y), double(at.z), r == -2 ? "killed" : r >= 0 ? "wounded" : "missed",
                          world_.meatLoose() - meat0);
            // ...and stands you three metres off it, inside the pieces' reach, to see them taken
            char tp[64];
            std::snprintf(tp, sizeof tp, "/tp %.1f %.1f", double(at.x + 3.0f), double(at.z));
            runCommand(tp);
            return std::string(buf);
        }
        return "kill what?  " + arg;
    }
    // FALL DAMAGE, TESTED (2026-10-18): /falltest H -- full health, then lifted H metres where you stand; the landing
    // logs "v2: fell ..." (app_capture)
    // A HOLE ON ASK (2026-10-18, "when digging into the ground with a shovel, the dirt turns much lighter"): "/digtest [n]"
    // digs n shovel bites (kDigRadiusVox) straight down into the ground 2.5 m ahead -- what the shovel's swing does
    if (verb == "digtest") {
        // (and "/digtest n w": a w x w grid of such holes 0.25 m apart -- a pit a player shovels out)
        int n = 6, w = 1;
        std::sscanf(arg.c_str(), "%d %d", &n, &w);
        n = std::max(1, n), w = std::max(1, std::min(9, w));
        const Vec3 f = forward();
        const float fl = std::max(1e-4f, std::sqrt(f.x * f.x + f.z * f.z));
        const float x0 = player_.pos.x + 2.5f * f.x / fl, z0 = player_.pos.z + 2.5f * f.z / fl;
        size_t taken = 0;
        for (int i = 0; i < n; ++i)
            for (int a = 0; a < w; ++a)
                for (int b = 0; b < w; ++b) {
                    const float x = x0 + 0.25f * (float(a) - 0.5f * float(w - 1)), z = z0 + 0.25f * (float(b) - 0.5f * float(w - 1));
                    const float top = walkGroundM(walkWorld(), x, z);
                    taken += world_.dig(Vec3(x, top - 0.05f, z), kDigRadiusVox, nullptr, nullptr, nullptr);
                }
        char buf[96];
        std::snprintf(buf, sizeof buf, "digtest: %d bite(s), %zu voxels taken", n, taken);
        return buf;
    }
    // A THROW AND A WALK BACK (2026-10-18, "when throwing an item on the ground, and trying to absorb it again, it doesnt"):
    // "/droptest toss" throws a carried tool (not the bare arm) exactly as [Q] does; "away" steps 6 m off (out of
    // kPickupM, which arms the drop); "back" stands on where it was thrown to. The log says "picked up" when it comes back.
    if (verb == "droptest") {
        static Vec3 sAt(0.0f, 0.0f, 0.0f);
        if (arg == "toss") {
            int pick = -1;
            for (int i = 0; i < held_.count() && pick < 0; ++i) {
                const Tool &t = held_.tool(i);
                if (t.carried && !t.models.empty() && t.bare < 0) pick = i;
            }
            if (pick < 0) return "droptest: nothing carried to throw";
            held_.select(pick);
            held_.shown = true;
            const Vec3 dir = forward();
            const Vec3 from = pos_ + dir * 0.6f;
            const Tool &t = held_.tool(pick);
            const int model = held_.model();
            if (held_.dropSelected() < 0) return "droptest: the drop was refused";
            drops_.toss(pick, model, t.sx, t.sy, t.sz, from, dir);
            sAt = player_.pos + Vec3(dir.x, 0.0f, dir.z) * 2.5f;
            return std::string("droptest: threw the ") + t.name;
        }
        if (arg == "away" || arg == "back") {
            const Vec3 to = arg == "away" ? sAt + Vec3(6.0f, 0.0f, 0.0f) : sAt;
            player_.pos.x = to.x, player_.pos.z = to.z;
            player_.pos.y = walkGroundM(walkWorld(), to.x, to.z);
            player_.vy = 0.0f;
            pos_ = player_.eyePosition();
            return "droptest: " + arg;
        }
        return "droptest: toss | away | back";
    }
    // A SHARK ON ASK (2026-10-18, the circling): one put 20 m off you at your middle's height -- V2_SHARK_LOG=1 follows it
    // UNDER THE WATER ON ASK (2026-10-18, the [\] fog toggle): flying, eye where a live fish is
    if (verb == "dive") {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (!lake_.fishAt(&x, &y, &z)) return "dive: no fish in the lake";
        teleportTo(x, z);
        player_.fly = true;
        player_.pos.y = y - player_.eyeHeight();
        player_.vy = 0.0f, player_.onGround = false;
        pos_ = player_.eyePosition();
        char buf[96];
        std::snprintf(buf, sizeof(buf), "dive: %.0f, %.1f, %.0f", pos_.x, pos_.y, pos_.z);
        return std::string(buf);
    }
    if (verb == "sharkhere") {
        const Vec3 f = forward();
        const float fl = std::max(1e-4f, std::sqrt(f.x * f.x + f.z * f.z));
        if (!lake_.pullShark(player_.pos.x + 20.0f * f.x / fl, player_.pos.y + 0.9f, player_.pos.z + 20.0f * f.z / fl))
            return "sharkhere: no shark in the lake";
        return "sharkhere: a shark 20 m ahead";
    }
    // A DEATH ON ASK (2026-10-18, for the ragdoll): the bar emptied, as anything that kills you empties it
    // /snowlay [0..1] (2026-10-19, the lying snow tested): sets how much snow has lain (snowLain_ -- see snowLies in
    // Trace.cs.slang) and prints it with the wind the falling snow is carried by
    if (verb == "snowlay") {
        if (!arg.empty()) snowLain_ = clampf(std::strtof(arg.c_str(), nullptr), 0.0f, 1.0f);
        char buf[256];
        std::snprintf(buf, sizeof buf, "snowlay: %.2f lain, snow %s, wind (%.2f, %.2f, %.2f) m/s; sky %.2f (cloud cut %.3f, sun x%.2f)",
                      double(snowLain_), snowOn_ ? "falling" : "off", double(snowWind_.x), double(snowWind_.y), double(snowWind_.z),
                      double(snowSky_), double(clouds_.cut), double(world_.sky.sunScale));
        std::printf("v2: %s%c", buf, 10);
        std::fflush(stdout);
        return buf;
    }
    // /cavedig [n]: n blows (default 1) at the cave's rock under the crosshair, as a tool's (caveSwing + caveDig, the
    // pick's radius) -- what each took and what the re-mesh cost (world/app_cave.cpp, the tools in the cave)
    // /cavewalkcheck (user 2026-10-28: "I'm still hitting random hitboxes in the caves ... its on the ground somewhere"):
    // every walk voxel of the live cave with nothing drawn there -- not the model's rock, not a live plant's voxel --
    // counted, the first few listed (world x z, metres under the column's own ground) with their heights over the floor
    if (verb == "cavewalkcheck") {
        if (caves_.empty()) return std::string("cavewalkcheck: no cave grown");
        const CaveLive &c = caves_.front();
        const size_t plane = size_t(c.sx) * size_t(c.sz);
        long orphan = 0, walkN = 0, voxNoWalk = 0, plantSolid = 0;
        std::string first;
        int listed = 0;
        for (int y = 0; y < c.sy; ++y)
            for (int z = 0; z < c.sz; ++z)
                for (int x = 0; x < c.sx; ++x) {
                    const size_t i = size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * plane;
                    const bool w = c.walk[i] != 0, v = c.vox[i] != 0;
                    walkN += w;
                    if (v && !w) ++voxNoWalk;
                    if (!w || v) continue;
                    const auto it = c.plantAt.find(CaveLive::plantKey(x, y, z));
                    if (it != c.plantAt.end() && !c.plants[size_t(it->second)].gone && c.plants[size_t(it->second)].model >= 0) {
                        ++plantSolid;
                        continue;
                    }
                    ++orphan;
                    if (listed < 12) {
                        char b[160];
                        const size_t col = size_t(x) + size_t(z) * size_t(c.sx);
                        std::snprintf(b, sizeof b, "\n  world %.1f %.1f, %.1f m under its ground%s", (double(c.ci0 + x) + 0.5) * VOXEL_M,
                                      (double(c.cj0 + z) + 0.5) * VOXEL_M, double(c.surf[col] - (c.baseVox + y)) * VOXEL_M,
                                      it != c.plantAt.end() ? " (a plant's, not drawn)" : "");
                        first += b, ++listed;
                    }
                }
        char out[256];
        std::snprintf(out, sizeof out, "cavewalkcheck: %ld walk voxels; %ld drawn by a live plant; %ld solid with NOTHING drawn; %ld drawn but walked through",
                      walkN, plantSolid, orphan, voxNoWalk);
        return std::string(out) + first;
    }
    // /cavereach (2026-10-28, the cave TYPES walked): from the floor under you, every floor a walker gets to -- a step up
    // 0.95 m at most (the cave's stepUp), a drop 3 m at most, 1.8 m of air over every one -- and how far in and how deep
    // that is, against all the cave's floors
    if (verb == "cavereach") {
        if (caves_.empty()) return std::string("cavereach: no cave grown");
        const CaveLive &c = caves_.front();
        const size_t plane = size_t(c.sx) * size_t(c.sz);
        constexpr int kHead = 18, kUp = 9, kDown = 30;
        auto solid = [&](int x, int y, int z) { return y < 0 || (y < c.sy && c.walk[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * plane] != 0); };
        auto standable = [&](int x, int y, int z) {
            if (y <= 0 || y + kHead > c.sy || !solid(x, y - 1, z)) return false;
            for (int k = 0; k < kHead; ++k)
                if (solid(x, y + k, z)) return false;
            return true;
        };
        // every column's floors, low to high (CSR)
        std::vector<uint32_t> first(plane + 1, 0);
        std::vector<int16_t> fl;
        for (size_t col = 0; col < plane; ++col) {
            first[col] = uint32_t(fl.size());
            const int x = int(col % size_t(c.sx)), z = int(col / size_t(c.sx));
            for (int y = 1; y + kHead <= c.sy; ++y)
                if (standable(x, y, z)) fl.push_back(int16_t(y));
        }
        first[plane] = uint32_t(fl.size());
        const int px = int(std::floor((double(player_.pos.x) + clip_.originX) / VOXEL_M)) - int(c.ci0);
        const int pz = int(std::floor((double(player_.pos.z) + clip_.originZ) / VOXEL_M)) - int(c.cj0);
        const int py = int(std::floor((double(player_.pos.y) - double(clip_.datumY)) / VOXEL_M)) - c.baseVox + 3;
        if (px < 0 || pz < 0 || px >= c.sx || pz >= c.sz) return std::string("cavereach: you are off the cave's box");
        int start = -1;
        for (uint32_t k = first[size_t(px) + size_t(pz) * size_t(c.sx)]; k < first[size_t(px) + size_t(pz) * size_t(c.sx) + 1]; ++k)
            if (fl[k] <= py) start = int(k);
        if (start < 0) return std::string("cavereach: no floor under you in the cave's walk");
        std::vector<uint8_t> seen(fl.size(), 0);
        std::vector<uint32_t> q{uint32_t(start)};
        seen[size_t(start)] = 1;
        auto colOf = [&](uint32_t k) { return size_t(std::upper_bound(first.begin(), first.end(), k) - first.begin()) - 1; };
        double uMin = 1e9, uMax = -1e9;
        int yLow = INT_MAX, yHigh = INT_MIN;
        while (!q.empty()) {
            const uint32_t k = q.back();
            q.pop_back();
            const size_t col = colOf(k);
            const int x = int(col % size_t(c.sx)), z = int(col / size_t(c.sx)), y = fl[k];
            const double wx = (double(c.ci0 + x) + 0.5) * VOXEL_M - c.mouthX, wz = (double(c.cj0 + z) + 0.5) * VOXEL_M - c.mouthZ;
            const double u = wx * c.inX + wz * c.inZ;
            uMin = std::min(uMin, u), uMax = std::max(uMax, u), yLow = std::min(yLow, y);
            if (c.surf[col] != INT_MIN && y + c.baseVox < c.surf[col] - 30) yHigh = std::max(yHigh, y);
            static const int kD[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (const auto &d : kD) {
                const int nx = x + d[0], nz = z + d[1];
                if (nx < 0 || nz < 0 || nx >= c.sx || nz >= c.sz) continue;
                const size_t nc = size_t(nx) + size_t(nz) * size_t(c.sx);
                for (uint32_t n = first[nc]; n < first[nc + 1]; ++n) {
                    if (seen[n] || fl[n] - y > kUp || y - fl[n] > kDown) continue;
                    bool clear = true;   // (stepping up: the head's room over where you stand too)
                    for (int h = y + kHead; h < fl[n] + kHead && clear; ++h) clear = !solid(x, h, z);
                    if (!clear) continue;
                    seen[n] = 1, q.push_back(n);
                }
            }
        }
        long got = 0, under = 0, gotUnder = 0;
        int yAll = INT_MAX;
        for (size_t k = 0; k < fl.size(); ++k) {
            got += seen[k];
            const size_t col = colOf(uint32_t(k));
            if (c.surf[col] != INT_MIN && fl[k] + c.baseVox < c.surf[col] - 30) ++under, gotUnder += seen[k], yAll = std::min(yAll, int(fl[k]));
        }
        char out[384];
        std::snprintf(out, sizeof out, "cavereach: %ld of %zu floor cells reached (%ld of the %ld under the hill); in %.0f..%.0f m; "
                      "deepest reached %.1f m under the mouth, the cave's deepest %.1f m; the highest reached under the hill %.1f m "
                      "OVER the mouth",
                      got, fl.size(), gotUnder, under, uMin, uMax, double(c.mouthTopVox - (c.baseVox + yLow)) * VOXEL_M,
                      double(c.mouthTopVox - (c.baseVox + yAll)) * VOXEL_M,
                      yHigh == INT_MIN ? 0.0 : double(c.baseVox + yHigh - c.mouthTopVox) * VOXEL_M);
        // ...AND ITS PLAN (/cavereach <file.ppm>, 2026-10-28 -- the kit caves' joins looked at): from above, a column with a
        // floor reached green, one with floors under the hill none of them reached red, the rest of the cave's grey
        if (!arg.empty()) {
            const int W = c.sx, H = c.sz;
            std::vector<uint8_t> img(size_t(W) * size_t(H) * 3, 20);
            for (int z = 0; z < H; ++z)
                for (int x = 0; x < W; ++x) {
                    const size_t col = size_t(x) + size_t(z) * size_t(c.sx);
                    bool any = false, hit = false;
                    for (uint32_t k = first[col]; k < first[col + 1]; ++k) {   // (a floor with rock over it: the cave's own)
                        bool roofed = false;
                        for (int h = fl[k] + 18; h < c.sy && !roofed; ++h) roofed = solid(x, h, z);
                        if (roofed) any = true, hit = hit || seen[k];
                    }
                    uint8_t *p = &img[(size_t(H - 1 - z) * size_t(W) + size_t(x)) * 3];
                    if (hit) p[0] = 60, p[1] = 220, p[2] = 90;
                    else if (any) p[0] = 230, p[1] = 50, p[2] = 40;
                    else if (c.colTop[col] > 0) p[0] = p[1] = p[2] = 80;
                }
            if (FILE *f = std::fopen(arg.c_str(), "wb")) {
                std::fprintf(f, "P6\n%d %d\n255\n", W, H);
                std::fwrite(img.data(), 1, img.size(), f);
                std::fclose(f);
            }
        }
        return std::string(out);
    }
    // /housechop [n]: n axe blows at the [B] house under the crosshair (houseSwing + houseCarve, the axe's radius, the
    // chip spawned as a blow's) -- what each took (user 2026-10-30: "let the player damage the cabin with the axe")
    // /housesaw y0 y1: every voxel of the newest house's rows y0..y1 cut (a run of blows round its legs), then the collapse
    // a blow asks -- what stood on them comes away as a body and breaks (houseSaw, houseCollapse)
    if (verb == "housesaw") {
        int y0 = 30, y1 = 32;
        std::sscanf(arg.c_str(), "%d %d", &y0, &y1);
        char buf[120];
        std::snprintf(buf, sizeof buf, "housesaw: rows %d..%d -- %d voxel(s) cut", y0, y1, houseSaw(y0, y1));
        return std::string(buf);
    }
    // /houseaxe: the look turned onto the newest cabin's axe on its table, and the left click's pick-up (pickUpHouseAxe)
    if (verb == "houseaxe") {
        if (!lookoutHouse() || houseAxeModel_ < 0) return "houseaxe: no cabin, or no axe model";
        const Vec3 d = houseAxeMid(*lookoutHouse()) - player_.eyePosition();
        const float len = std::max(1e-3f, std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z));
        yaw_ = std::atan2(d.x, -d.z) * 57.2957795f, pitch_ = std::asin(d.y / len) * 57.2957795f;
        char buf[120];
        std::snprintf(buf, sizeof buf, "houseaxe: %.2f m away, yaw %.0f pitch %.0f -- %s", double(len), double(yaw_), double(pitch_),
                      pickUpHouseAxe() ? "picked up" : "missed");
        return std::string(buf);
    }
    // /housemend: the hammer's [F] at the house under the crosshair (houseMend) -- what it put back, what the wood lacked
    if (verb == "housemend") {
        int lacking = 0;
        const uint64_t before = world_.voxMem(kVkWood);
        const int mended = houseMend(&lacking);
        char buf[160];
        std::snprintf(buf, sizeof buf, "housemend: %d voxel(s) put back, %d lacking wood; wood %llu -> %llu", mended, lacking,
                      (unsigned long long)before, (unsigned long long)world_.voxMem(kVkWood));
        return std::string(buf);
    }
    if (verb == "housechop") {
        const int n = std::max(1, std::atoi(arg.c_str()));
        int ok = 0, chips = 0;
        for (int b = 0; b < n; ++b) {
            Swing s;
            houseSwing(&s);
            if (!houseHit_.on) break;
            std::vector<uint8_t> vol;
            int vn = 0;
            Vec3 at{0, 0, 0};
            float yaw = 0.0f;
            if (!houseCarve(kDigRadiusVox, &vol, &vn, &at, &yaw)) break;
            ++ok;
            if (physics_.available() &&
                world_.spawnDebris(physics_, vol, vn, at, Vec3(0, 0, 0), Vec3(0, 0, 0), simMs_, yaw, &s.solid, uint8_t(kDebrisWood),
                                   kAbsorbAnywhere, world_.flyerMatBase(houseKind(houses_[size_t(houseHit_.house)]).model)) >= 0)
                ++chips;
        }
        char buf[200];
        std::snprintf(buf, sizeof buf, "housechop: %d of %d blow(s) took a bite, %d chip(s); struck voxel %d %d %d of house %d", ok, n,
                      chips, houseHit_.x, houseHit_.y, houseHit_.z, houseHit_.house);
        return std::string(buf);
    }
    if (verb == "cavedig") {
        // ("/cavedig down [n]": at the floor in front of you; "/cavedig coal|iron|amethyst [fist] [n]": aimed at the
        //  nearest such deposit's face, a tool's blow -- or the bare hand's, which leaves coal and iron in -- 2026-10-27)
        // ("/cavedig report": every loose body within 60 m -- its middle over the cave's floor under it (caveBodyTopVox);
        //  a chunk that fell through reads negative, or is gone off under the cave -- "the chunks are falling through")
        // ("/cavedig bury": the body moved sideways into the nearest rock at chest height -- caveKeepOut's test)
        if (arg == "bury") {
            for (int r = 1; r <= 40; ++r)
                for (int k = 0; k < 16; ++k) {
                    const float a = float(k) * 0.3927f, d = float(r) * VOXEL_M;
                    const Vec3 p(player_.pos.x + d * std::cos(a), player_.pos.y, player_.pos.z + d * std::sin(a));
                    if (!caveBodyInRock(p)) continue;
                    player_.pos = p, player_.vy = 0.0f;
                    pos_ = player_.eyePosition();
                    char buf[120];
                    std::snprintf(buf, sizeof buf, "cavedig bury: moved %.1f m into the rock (body in the rock: %s)", double(d),
                                  caveBodyInRock(player_.pos) ? "yes" : "no");
                    return std::string(buf);
                }
            return std::string("cavedig bury: no rock within 4 m");
        }
        if (arg == "report") {
            int n = 0, through = 0;
            float lowest = 1e9f;
            for (int s = 0; s < kDebrisInstances; ++s) {
                Vec3 p{0, 0, 0};
                float q[4] = {0, 0, 0, 1};
                if (!world_.debrisPose(s, &p, q)) continue;
                if (std::fabs(p.x - pos_.x) > 60.0f || std::fabs(p.z - pos_.z) > 60.0f) continue;
                const int fl = caveBodyTopVox(int(std::floor(p.x / VOXEL_M)), int(std::floor(p.z / VOXEL_M)), int(std::floor(p.y / VOXEL_M)));
                const float over = fl == INT_MIN ? -99.0f : p.y - float(fl + 1) * VOXEL_M;
                ++n, through += over < -0.05f, lowest = std::min(lowest, over);
                std::printf("  chip     slot %d: %d voxels, middle %.2f m over the cave floor under it, %.2f m under your eye\n", s,
                            world_.debrisVoxels(s), double(over), double(pos_.y - p.y));
            }
            // ...and whether the EYE is in the cave's rock ("I got stuck in the walls and only saw black")
            const int eyeVox = int(std::floor(pos_.y / VOXEL_M));
            const int eyeTop = caveBodyTopVox(int(std::floor(pos_.x / VOXEL_M)), int(std::floor(pos_.z / VOXEL_M)), eyeVox);
            const bool eyeInRock = eyeTop != INT_MIN && eyeTop >= eyeVox;
            char buf[240];
            std::snprintf(buf, sizeof buf, "cavedig report: %d chunk(s) within 60 m, %d under the floor, lowest %.2f m over it; the eye %s, "
                          "the body %s", n, through, n ? double(lowest) : 0.0, eyeInRock ? "IN THE ROCK" : "in the air",
                          caveBodyInRock(player_.pos) ? "IN THE ROCK" : "clear");
            std::printf("v2: %s\n", buf);
            std::fflush(stdout);
            return buf;
        }
        std::string a = arg;
        if (a.rfind("down", 0) == 0) pitch_ = -60.0f, a = a.size() > 4 ? a.substr(5) : std::string();
        int aimKind = -1;
        for (int k = 0; k < 3; ++k) {
            const char *nm = k == 0 ? "coal" : k == 1 ? "iron" : "amethyst";
            if (a.rfind(nm, 0) == 0) aimKind = k, a = a.size() > std::strlen(nm) ? a.substr(std::strlen(nm) + 1) : std::string();
        }
        // ("/cavedig plant [fist] [n]": aimed at the nearest of the cave's plants -- a vine, fern, mushroom or blossom;
        //  "/cavedig shroom ...": the nearest MUSHROOM, its cap's middle)
        // ("/cavedig web|vine|crystal ...": the nearest cave SPIDER WEB, VINE or CRYSTAL, the same way)
        const bool webOnly = a.rfind("web", 0) == 0, vineOnly = a.rfind("vine", 0) == 0, crystalOnly = a.rfind("crystal", 0) == 0;
        const bool shroomOnly = a.rfind("shroom", 0) == 0 || webOnly || vineOnly || crystalOnly;
        const uint8_t onlyKind = webOnly ? cave::Out::kFloraWeb : vineOnly ? cave::Out::kFloraVine
                               : crystalOnly ? cave::Out::kFloraCrystal : cave::Out::kFloraShroom;
        if (shroomOnly) a = "plant" + a.substr(webOnly ? 3 : vineOnly ? 4 : crystalOnly ? 7 : 6);
        if (a.rfind("plant", 0) == 0 && !caves_.empty()) {
            a = a.size() > 5 ? a.substr(6) : std::string();
            const CaveLive &c = caves_.front();
            const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
            double best = 1e30;
            const CaveLive::Plant *nearPl = nullptr;
            for (const CaveLive::Plant &pl : c.plants) {
                if (pl.gone || (shroomOnly && pl.kind != onlyKind)) continue;
                const double dx = pl.cx - ox - double(pos_.x), dy = double(clip_.datumY + pl.cy) - double(pos_.y), dz = pl.cz - oz - double(pos_.z);
                const double d2 = dx * dx + dy * dy + dz * dz;
                if (d2 >= best) continue;
                best = d2, nearPl = &pl;
                yaw_ = float(std::atan2(dx, -dz) * 57.29578);
                pitch_ = float(std::atan2(dy, std::sqrt(dx * dx + dz * dz)) * 57.29578);
            }
            // (a mushroom: stood a metre off it on its floor -- caveKeepOut moves you clear if that is in a wall -- and
            //  looking at its cap, in a swing's reach)
            if (shroomOnly && nearPl) {
                // (its voxel box's middle, two thirds up -- the cap -- in world metres; stood on the box's floor)
                const Vec3 cap(float((double(c.ci0) + nearPl->bx0 + nearPl->bw * 0.5) * VOXEL_M - ox),
                               clip_.datumY + (float(c.baseVox) + float(nearPl->by0) + float(nearPl->bh) * (webOnly ? 0.5f : 0.67f)) * VOXEL_M,
                               float((double(c.cj0) + nearPl->bz0 + nearPl->bd * 0.5) * VOXEL_M - oz));
                // (round it, 1-1.6 m off, the first spot whose floor stands you with a clear sight of the cap -- the floor
                //  can rise between you and a small mushroom)
                const auto voxAt = [&](const Vec3 &p) -> int {   // 0 air, 1 rock, 2 this mushroom, 3 another plant
                    const int X = int(std::floor((double(p.x) + ox) / VOXEL_M - double(c.ci0)));
                    const int Y = int(std::floor((p.y - clip_.datumY) / VOXEL_M - float(c.baseVox)));
                    const int Z = int(std::floor((double(p.z) + oz) / VOXEL_M - double(c.cj0)));
                    if (X < 0 || Y < 0 || Z < 0 || X >= c.sx || Y >= c.sy || Z >= c.sz) return 1;
                    if (c.vox[size_t(X) + size_t(Z) * size_t(c.sx) + size_t(Y) * size_t(c.sx) * size_t(c.sz)]) return 1;
                    const auto it = c.plantAt.find(CaveLive::plantKey(X, Y, Z));
                    if (it == c.plantAt.end()) return 0;
                    return &c.plants[size_t(it->second)] == nearPl ? 2 : 3;
                };
                bool spFound = false;
                for (float spR = 1.0f; spR <= 1.61f && !spFound; spR += 0.3f)
                    for (int spK = 0; spK < 16 && !spFound; ++spK) {
                        const float ang = float(spK) * 0.3927f;
                        Vec3 spFeet(cap.x + spR * std::sin(ang), cap.y, cap.z - spR * std::cos(ang));
                        int spUp = 0;
                        while (spUp < 30 && voxAt(spFeet) != 0) spFeet.y += VOXEL_M, ++spUp;   // (out of rock, up)
                        int spDown = 0;
                        while (spDown < 40 && voxAt(spFeet - Vec3(0.0f, VOXEL_M, 0.0f)) == 0) spFeet.y -= VOXEL_M, ++spDown;
                        if (spUp >= 30 || spDown >= 40) continue;
                        player_.pos = Vec3(spFeet.x, spFeet.y + 0.02f, spFeet.z);
                        const Vec3 spEye = player_.eyePosition(), spTo = cap - spEye;
                        const float spLen = std::sqrt(spTo.x * spTo.x + spTo.y * spTo.y + spTo.z * spTo.z);
                        bool spClear = voxAt(spEye) == 0;
                        int spLast = 0;
                        for (float st = 0.05f; spClear && st < spLen + 0.3f; st += 0.05f) {
                            spLast = voxAt(spEye + spTo * (st / spLen));
                            if (spLast == 2) break;
                            if (spLast != 0) spClear = false;
                        }
                        spFound = spClear && spLast == 2;
                    }
                if (!spFound) player_.pos = Vec3(cap.x - 1.0f, clip_.datumY + (float(c.baseVox) + float(nearPl->by0)) * VOXEL_M + 0.05f, cap.z);
                player_.vy = 0.0f;
                pos_ = player_.eyePosition();
                const Vec3 d = cap - pos_;
                yaw_ = std::atan2(d.x, -d.z) * 57.29578f;
                pitch_ = std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z)) * 57.29578f;
                std::printf("v2: cavedig shroom: cap %.2f %.2f %.2f, box %dx%dx%d, eye %.2f %.2f %.2f (%s)\n", cap.x, cap.y, cap.z,
                            nearPl->bw, nearPl->bd, nearPl->bh, pos_.x, pos_.y, pos_.z, spFound ? "clear sight" : "NO clear spot");
            }
        }
        // ("/cavedig mouse": the nearest live cave mouse, the eye a metre off it and on it, strikeLife -- your blows' own
        //  code -- up to five times: "hitting rats in the caves dont work", 2026-10-27)
        if (a == "mouse" && !caveMice_.empty() && !caves_.empty()) {
            const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
            int best = -1;
            double bd = 1e30;
            for (size_t i = 0; i < caveMice_.size(); ++i) {
                if (caveMice_[i].dead) continue;
                const double dx = caveMice_[i].wx - ox - double(player_.pos.x), dz = caveMice_[i].wz - oz - double(player_.pos.z);
                if (dx * dx + dz * dz < bd) bd = dx * dx + dz * dz, best = int(i);
            }
            if (best < 0) return std::string("cavedig mouse: none alive");
            const CaveMouse &m = caveMice_[size_t(best)];
            const CaveLive &c = caves_[size_t(m.cave)];
            const float my = clip_.datumY + float(c.baseVox + m.yVox) * VOXEL_M;
            const Vec3 target(float(m.wx - ox), my + 0.05f, float(m.wz - oz));
            pos_ = Vec3(target.x - 1.0f, my + 0.8f, target.z);
            const Vec3 d = target - pos_;
            yaw_ = std::atan2(d.x, -d.z) * 57.29578f;
            pitch_ = std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z)) * 57.29578f;
            int blows = 0;
            bool killed = false;
            for (; blows < 5 && !killed; ++blows) {
                if (!strikeLife()) break;
                killed = caveMice_[size_t(best)].dead;
            }
            char buf[160];
            std::snprintf(buf, sizeof buf, "cavedig mouse: slot %d is life: %s; %d blow(s) landed, %s", gCaveMiceSlot0 + best,
                          lifeAtSlot(gCaveMiceSlot0 + best).alive() ? "yes" : "NO", blows, killed ? "KILLED" : "still alive");
            return std::string(buf);
        }
        // ("/cavedig stalcut": one bite of 4 voxels ON the nearest stalactite's axis just under its root -- through it in
        //  one, as a few blows of a pick would -- by the real caveDig, so what it leaves hanging is cut loose and falls)
        if (a == "stalcut" && !caves_.empty()) {
            CaveLive &c = caves_.front();
            auto vox = [&](int x, int y, int z) {
                return (x < 0 || y < 0 || z < 0 || x >= c.sx || y >= c.sy || z >= c.sz)
                           ? uint8_t(0) : c.vox[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz)];
            };
            double best = 1e30;
            int bx = -1, by = 0, bz = 0;
            const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
            for (const auto &d : c.drips) {
                int y = d[1] + 1, top = -1;
                while (y < c.sy && (vox(d[0], y, d[2]) >= cave::kStalTan && vox(d[0], y, d[2]) <= cave::kStalTanDeep)) top = y++;
                if (top < 0 || top - d[1] < 12) continue;
                const double dx = (double(c.ci0 + d[0]) + 0.5) * VOXEL_M - ox - double(pos_.x), dz = (double(c.cj0 + d[2]) + 0.5) * VOXEL_M - oz - double(pos_.z);
                if (dx * dx + dz * dz < best) best = dx * dx + dz * dz, bx = d[0], by = top - 4, bz = d[2];
            }
            if (bx < 0) return std::string("cavedig stalcut: no stalactite");
            caveHit_ = CaveHit{};
            caveHit_.on = true, caveHit_.cave = 0, caveHit_.x = bx, caveHit_.y = by, caveHit_.z = bz;
            std::vector<uint8_t> vol;
            int vn = 0;
            Vec3 at;
            uint32_t base = 0;
            const bool dug = caveDig(4, &vol, &vn, &at, true, &base);
            return std::string("cavedig stalcut: ") + (dug ? "cut" : "nothing taken") + " (see the 'cut loose' line)";
        }
        // ("/cavedig stal [n]": aimed just under the root of the nearest stalactite -- a drip point under its tip, walked
        //  up its tan voxels -- so the blows cut it from the roof and it falls)
        if (a.rfind("stal", 0) == 0 && !caves_.empty()) {
            a = a.size() > 4 ? a.substr(5) : std::string();
            const CaveLive &c = caves_.front();
            const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
            auto vox = [&](int x, int y, int z) {
                return (x < 0 || y < 0 || z < 0 || x >= c.sx || y >= c.sy || z >= c.sz)
                           ? uint8_t(0) : c.vox[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz)];
            };
            double best = 1e30;
            for (const auto &d : c.drips) {
                int y = d[1] + 1, top = -1;
                while (y < c.sy && (vox(d[0], y, d[2]) >= cave::kStalTan && vox(d[0], y, d[2]) <= cave::kStalTanDeep)) top = y++;
                if (top < 0 || top - d[1] < 8) continue;   // (a bare-ceiling drip, or a stub)
                const double wx = (double(c.ci0 + d[0]) + 0.5) * VOXEL_M - ox, wz = (double(c.cj0 + d[2]) + 0.5) * VOXEL_M - oz;
                const double wy = double(clip_.datumY) + (double(c.baseVox + top - 3) + 0.5) * VOXEL_M;
                const double dx = wx - double(pos_.x), dy = wy - double(pos_.y), dz = wz - double(pos_.z);
                const double d2 = dx * dx + dy * dy + dz * dz;
                if (d2 >= best || d2 > 3.0 * 3.0) continue;   // (within a swing's reach)
                best = d2;
                yaw_ = float(std::atan2(dx, -dz) * 57.29578);
                pitch_ = float(std::atan2(dy, std::sqrt(dx * dx + dz * dz)) * 57.29578);
            }
            if (best > 1e29) return std::string("cavedig stal: no stalactite within 3 m");
        }
        const bool fist = a.rfind("fist", 0) == 0;
        if (fist) a = a.size() > 4 ? a.substr(5) : std::string();
        const bool lookOnly = a.rfind("look", 0) == 0;   // ("/cavedig amethyst look": aimed at it, nothing dug)
        if (aimKind >= 0 && !caves_.empty()) {
            const CaveLive &c = caves_.front();
            const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
            double best = 1e30;
            for (const auto &d : c.deposits) {
                if (d[3] != aimKind) continue;
                const double dx = (double(c.ci0 + d[0]) + 0.5) * VOXEL_M - ox - double(pos_.x);
                const double dy = double(clip_.datumY) + (double(c.baseVox + d[1]) + 0.5) * VOXEL_M - double(pos_.y);
                const double dz = (double(c.cj0 + d[2]) + 0.5) * VOXEL_M - oz - double(pos_.z);
                const double d2 = dx * dx + dy * dy + dz * dz;
                if (d2 >= best) continue;
                best = d2;
                yaw_ = float(std::atan2(dx, -dz) * 57.29578);
                pitch_ = float(std::atan2(dy, std::sqrt(dx * dx + dz * dz)) * 57.29578);
            }
        }
        // ("/cavedig orecheck": every ore voxel you can see -- one face on the cave's air -- and how many of them caveDig's
        //  rule would refuse to take: user 2026-10-27, "when mining iron in the ground, it did nothing")
        if (a == "orecheck" && !caves_.empty()) {
            const CaveLive &c = caves_.front();
            const size_t plane = size_t(c.sx) * size_t(c.sz);
            auto vox = [&](int x, int y, int z) -> uint8_t {
                return (x < 0 || y < 0 || z < 0 || x >= c.sx || y >= c.sy || z >= c.sz) ? uint8_t(1) : c.vox[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * plane];
            };
            auto diggable = [&](int x, int y, int z) {
                const size_t col = size_t(x) + size_t(z) * size_t(c.sx);
                if (col < c.dugMask.size() && c.dugMask[col]) return true;
                const uint32_t hv = col < c.hollow.size() ? c.hollow[col] : 0u;
                if (!hv) return false;
                const int yAbs = c.baseVox + y;
                return yAbs >= int(hv & 0xFFFFu) && yAbs < int(hv >> 16);
            };
            int seen[3] = {}, refused[3] = {}, under[3] = {}, over[3] = {}, noHollow[3] = {};
            for (int y = 0; y < c.sy; ++y)
                for (int z = 0; z < c.sz; ++z)
                    for (int x = 0; x < c.sx; ++x) {
                        const uint8_t v = vox(x, y, z);
                        const int k = v == cave::kCoal || v == cave::kCoalShine ? 0 : v >= cave::kIronRust && v <= cave::kIronDark ? 1
                                    : v >= cave::kAmethystDark && v <= cave::kAmethystTip ? 2 : -1;
                        if (k < 0) continue;
                        if (vox(x + 1, y, z) && vox(x - 1, y, z) && vox(x, y + 1, z) && vox(x, y - 1, z) && vox(x, y, z + 1) && vox(x, y, z - 1)) continue;
                        ++seen[k];
                        if (diggable(x, y, z)) continue;
                        ++refused[k];
                        const size_t col = size_t(x) + size_t(z) * size_t(c.sx);
                        const uint32_t hv = col < c.hollow.size() ? c.hollow[col] : 0u;
                        if (!hv) ++noHollow[k];
                        else if (c.baseVox + y < int(hv & 0xFFFFu)) ++under[k];
                        else ++over[k];
                    }
            char ob[400];
            std::snprintf(ob, sizeof ob, "cavedig orecheck: seen coal %d iron %d amethyst %d; REFUSED coal %d iron %d amethyst %d "
                          "(under the hollow %d/%d/%d, over it %d/%d/%d, a column with none %d/%d/%d)", seen[0], seen[1], seen[2],
                          refused[0], refused[1], refused[2], under[0], under[1], under[2], over[0], over[1], over[2], noHollow[0],
                          noHollow[1], noHollow[2]);
            std::printf("v2: %s\n", ob);
            return std::string(ob);
        }
        // ("/cavedig coal|iron|amethyst stand": the nearest voxel of it ON the cave's air, the walker stood where the eye
        //  sees it first along a clear line, a metre or two off -- for --swing-hold's real blows)
        if (aimKind >= 0 && a == "stand" && !caves_.empty()) {
            const CaveLive &c = caves_.front();
            const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
            const size_t plane = size_t(c.sx) * size_t(c.sz);
            auto vox = [&](int x, int y, int z) -> uint8_t {
                return (x < 0 || y < 0 || z < 0 || x >= c.sx || y >= c.sy || z >= c.sz) ? uint8_t(1) : c.vox[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * plane];
            };
            auto kindOf = [&](uint8_t v) {
                return v == cave::kCoal || v == cave::kCoalShine ? 0 : v >= cave::kIronRust && v <= cave::kIronDark ? 1
                     : v >= cave::kAmethystDark && v <= cave::kAmethystTip ? 2 : -1;
            };
            auto cellOf = [&](const Vec3 &p, int *X, int *Y, int *Z) {
                *X = int(std::floor((double(p.x) + ox) / VOXEL_M - double(c.ci0)));
                *Y = int(std::floor((p.y - clip_.datumY) / VOXEL_M - float(c.baseVox)));
                *Z = int(std::floor((double(p.z) + oz) / VOXEL_M - double(c.cj0)));
            };
            int px, py, pz;
            cellOf(player_.pos, &px, &py, &pz);
            // the exposed ones, nearest the walker first (a box 30 m round him)
            std::vector<std::array<int, 4>> cand;
            for (int y = std::max(0, py - 150); y < std::min(c.sy, py + 150); ++y)
                for (int z = std::max(0, pz - 300); z < std::min(c.sz, pz + 300); ++z)
                    for (int x = std::max(0, px - 300); x < std::min(c.sx, px + 300); ++x) {
                        if (kindOf(vox(x, y, z)) != aimKind) continue;
                        if (vox(x + 1, y, z) && vox(x - 1, y, z) && vox(x, y + 1, z) && vox(x, y - 1, z) && vox(x, y, z + 1) && vox(x, y, z - 1)) continue;
                        const int d2 = (x - px) * (x - px) + (y - py) * (y - py) + (z - pz) * (z - pz);
                        cand.push_back({d2, x, y, z});
                    }
            std::sort(cand.begin(), cand.end());
            int tried = 0;
            for (const auto &cd : cand) {
                if (++tried > 400) break;
                const Vec3 tgt(float((double(c.ci0 + cd[1]) + 0.5) * VOXEL_M - ox), clip_.datumY + (float(c.baseVox + cd[2]) + 0.5f) * VOXEL_M,
                               float((double(c.cj0 + cd[3]) + 0.5) * VOXEL_M - oz));
                for (float r = 1.0f; r <= 1.81f; r += 0.4f)
                    for (int k = 0; k < 12; ++k) {
                        const float ang = float(k) * 0.5236f;
                        Vec3 feet(tgt.x + r * std::sin(ang), tgt.y, tgt.z - r * std::cos(ang));
                        int X, Y, Z, up = 0, down = 0;
                        for (cellOf(feet, &X, &Y, &Z); up < 20 && vox(X, Y, Z); ++up) feet.y += VOXEL_M, cellOf(feet, &X, &Y, &Z);
                        for (cellOf(feet - Vec3(0.0f, VOXEL_M, 0.0f), &X, &Y, &Z); down < 40 && !vox(X, Y, Z); ++down)
                            feet.y -= VOXEL_M, cellOf(feet - Vec3(0.0f, VOXEL_M, 0.0f), &X, &Y, &Z);
                        if (up >= 20 || down >= 40) continue;
                        player_.pos = Vec3(feet.x, feet.y + 0.02f, feet.z);
                        const Vec3 eye = player_.eyePosition(), to = tgt - eye;
                        const float len = length(to);
                        if (len > 2.6f) continue;
                        bool ok = false;
                        for (float st = 0.05f; st < len + 0.2f; st += 0.025f) {
                            cellOf(eye + to * (st / len), &X, &Y, &Z);
                            if (!vox(X, Y, Z)) continue;
                            ok = X == cd[1] && Y == cd[2] && Z == cd[3];
                            break;
                        }
                        if (!ok) continue;
                        player_.vy = 0.0f;
                        pos_ = eye;
                        yaw_ = std::atan2(to.x, -to.z) * 57.29578f;
                        pitch_ = std::atan2(to.y, std::sqrt(to.x * to.x + to.z * to.z)) * 57.29578f;
                        char sb[200];
                        std::snprintf(sb, sizeof sb, "cavedig stand: the voxel (%d %d %d), entry %d, %.2f m off, in sight", cd[1], cd[2], cd[3],
                                      int(vox(cd[1], cd[2], cd[3])), double(len));
                        std::printf("v2: %s\n", sb);
                        return std::string(sb);
                    }
            }
            return std::string("cavedig stand: none in sight within 30 m");
        }
        if (lookOnly) return std::string("cavedig: looking at it");
        const int n = a.empty() ? 1 : std::max(1, std::atoi(a.c_str()));
        int blows = 0, voxels = 0, oreVox = 0, oreHits = 0, plantHits = 0;
        uint32_t spoilBase = 0;
        double ms = 0.0;
        for (int k = 0; k < n; ++k) {
            Swing s;
            caveSwing(&s);
            if (!caveHit_.on) break;
            oreHits += s.ore;
            plantHits += caveHit_.plant >= 0;
            if (fist && s.ore) continue;   // (app_capture's handAs: the bare hand takes no ore -- nothing dug)
            std::vector<uint8_t> vol;
            int vn = 0;
            Vec3 at;
            const auto t0 = std::chrono::steady_clock::now();
            uint32_t base = 0;
            if (!caveDig(fist ? 2 : kDigRadiusVox, &vol, &vn, &at, !fist, &base)) break;
            ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            ++blows;
            for (uint8_t v : vol) voxels += v != mat::AIR;
            oreVox += caveDigOre_;
            spoilBase = base;
        }
        char buf[240];
        std::snprintf(buf, sizeof buf, "cavedig: %d blow(s)%s, %d voxels taken (%d of them ore or amethyst; %d swing(s) met ore, %d a plant), "
                      "chunk table %u, %.1f ms a blow on the main thread", blows, fist ? " by the fist" : "", voxels, oreVox, oreHits,
                      plantHits, unsigned(spoilBase), blows ? ms / blows : 0.0);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // /give <tool> (user 2026-10-27: "can you put the torch in my inventory"): a tool by its name ("torch", "stone pick",
    // "flint and steel" ...) into the wheel and into the hand
    // ...BACK FOR THE DEVELOPER, BY A SHORT NAME TOO (user 2026-12-01: "implment a command that works like /give (item). so
    // /give rod, for example"): on in the developer's game (it had gone to the automated tests only, 11-24) -- still never in
    // the players' build; a name, a short one (rod, pick, axe, flint ...), or any unique part of one. /take <tool> (also
    // /remove) puts one out of the kit again (user, the same hour: "remove the fishing rod from my inventory")
    if (verb == "give" || verb == "take" || verb == "remove" || verb == "clear") {
        if (opt_.playerBuild && !opt_.background) return std::string("unknown command: ") + verb;
        const bool giving = verb == "give";
        // (...AND VOXELS -- /give wood 1kb, giveVoxels: in this same if, not one of its own -- a new block here renumbers
        //  runCommand's local structs and blink refuses)
        // (/clear rides this if and its return too -- see clearKit: an if of its own here renumbered runCommand's local
        //  structs and blink refused it, 2026-12-08)
        if (verb == "clear" || arg.empty() || (giving && voxGiveKind(arg) >= 0))
            return verb == "clear" ? clearKit(held_, world_) : !arg.empty() ? giveVoxels(world_, arg)
                   : giving ? std::string("give: a tool's name, and how many if it stacks -- /give rod, /give steak 2, or voxels -- /give wood 1kb (/take <name> puts one away)")
                            : std::string("take: a tool's name -- /take rod");
        // (...AND "log" -- user 2026-12-07: "let me type /give log for a log (in the crafting bench currently)": the bench's
        //  logs are the campfire's, its flame off the bench since that morning. kShort2: the array renamed as it grew -- blink
        //  will not resize a static)
        static const std::pair<const char *, const char *> kShort2[] = {
            {"rod", "fishing rod"}, {"pick", "stone pick"}, {"pickaxe", "stone pick"}, {"axe", "stone axe"},
            {"shovel", "stone shovel"}, {"hoe", "stone hoe"}, {"spear", "stone spear"}, {"flint", "flint and steel"},
            {"rifle", "hunting rifle"}, {"gun", "pistol"}, {"bulb", "lightbulb"}, {"light", "lightbulb"}, {"fire", "campfire"},
            {"seed", "seeds"}, {"hand", "empty hand"}, {"log", "campfire"}, {"logs", "campfire"}};
        // ...AND A COUNT (user 2026-12-03: "let me type /give steak 2, to give me 2 steak.. have this apply for anything that
        // is stackable"): a whole number last is how many -- piled onto what you carry, up to the stack's cap; a tool that
        // does not stack still comes one
        // (in helpers, not here: a new block in runCommand renumbers its local structs, and blink refuses the reload)
        std::string want = arg;
        // (...NO NUMBER = 1 -- user 2026-12-08: "it wants an amount, not everything can be stacked. if I dont put a number
        //  just default to 1": /give steak with steak already carried gave none; now one more, a tool that does not stack one)
        const int many = std::max(1, giveCountOff(&want));
        for (const auto &sh : kShort2)
            if (want == sh.first) want = sh.second;
        int found = -1, partial = -1, partials = 0;
        for (int i = 0; i < held_.count(); ++i) {
            if (menuHandTool(i) || !held_.tool(i).name) continue;
            const std::string nm = held_.tool(i).name;
            if (nm == want) { found = i; break; }
            if (nm.find(want) != std::string::npos) partial = i, ++partials;
        }
        if (found < 0 && partials == 1) found = partial;
        if (found < 0)
            return partials > 1 ? std::string(giving ? "give" : "take") + ": '" + arg + "' could be more than one tool -- say more"
                                : std::string(giving ? "give" : "take") + ": no tool called '" + want + "'";
        const std::string nm = held_.tool(found).name;
        if (giving) {   // (no new if or block here -- see above: the count rides the old ones)
            if (!held_.tool(found).carried && many <= 0) held_.give(found);
            held_.select(found);
            return many > 0 ? giveMany(held_, found, many) : std::string("give: ") + nm + " -- in your hand";
        }
        if (nm == "empty hand") return std::string("take: the empty hand stays");
        if (!held_.tool(found).carried) return std::string("take: no ") + nm + " in your inventory";
        if (held_.selected() == found)   // (out of the hand first: to the empty hand)
            for (int i = 0; i < held_.count(); ++i)
                if (held_.tool(i).name && std::string(held_.tool(i).name) == "empty hand") { held_.select(i); break; }
        held_.stow(found);
        return std::string("take: ") + nm + " -- out of your inventory";
    }
    if (verb == "die") {
        vitals_.hp = 0;
        vitals_.deathWhy = "the console";
        return "die: you died";
    }
    // THE LIFE AS A WALL, TESTED (2026-10-19, user: "I can still walk right through a bear"): /lifewalk -- the biggest
    // ground animal within 80 m, held still for the test; the player is stood 3 m off its body and walked straight at
    // it for 3 s (the real step: walkWorldWithLife, Player::update, pushOutOfLife), then again from INSIDE it. Prints
    // where you ended against its middle along the walk -- "through" if you came out the far side.
    if (verb == "lifewalk") {
        int best = -1;
        float bestH = 0.0f;
        for (const auto &band : {std::pair<int, int>{kBunnySlot0, kBunnySlots}, std::pair<int, int>{kMarchSlot0, kMarchSlots}})
            for (int sl = band.first; sl < band.first + band.second; ++sl) {
                Vec3 mid, half;
                if (!world_.flyerBox(sl, &mid, &half)) continue;
                const float dx = mid.x - player_.pos.x, dz = mid.z - player_.pos.z;
                if (dx * dx + dz * dz > 80.0f * 80.0f) continue;
                const float h = std::max(half.x, half.z);
                if (h > bestH) bestH = h, best = sl;
            }
        // ("/lifewalk car": the parked vehicle instead -- the boat's hitbox, 2026-11-17)
        if (arg == "car" || arg == "vehicle" || arg == "boat") {
            Vec3 mid, half;
            best = world_.flyerBox(kCarSlot0, &mid, &half) && !car_.on ? kCarSlot0 : -1;
            bestH = best >= 0 ? std::max(half.x, half.z) : 0.0f;
            if (best < 0) return "lifewalk: no parked vehicle";
        }
        if (best < 0) return "lifewalk: no animal within 80 m";
        Vec3 body;
        if (!world_.flyerBodyMid(best, &body)) return "lifewalk: no body";
        std::string out;
        for (int run = 0; run < 2; ++run) {
            // from the side the player is on, 3 m out (run 1: at the body's middle)
            float ux = player_.pos.x - body.x, uz = player_.pos.z - body.z;
            const float ul = std::sqrt(ux * ux + uz * uz);
            ux = ul > 1e-3f ? ux / ul : 1.0f, uz = ul > 1e-3f ? uz / ul : 0.0f;
            if (best == kCarSlot0) ux = -std::sin(car_.yaw), uz = -std::cos(car_.yaw);   // (a vehicle: from behind, along its road)
            const float off = run == 0 ? (best == kCarSlot0 ? bestH + 3.0f : 3.0f) : 0.0f;
            player_.fly = false;
            player_.pos.x = body.x + ux * off, player_.pos.z = body.z + uz * off;
            player_.pos.y = player_.groundHeight(walkWorld(), player_.pos.x, player_.pos.z);
            player_.vy = 0.0f;
            player_.onGround = true;
            const Vec3 move(-ux, 0.0f, -uz);
            float closest = 1e9f;
            int deepest = 0, walls = 0, insideSteps = 0, pushes = 0;
            for (int i = 0; i < (best == kCarSlot0 ? 600 : 180); ++i) {   // (a vehicle's 3 m: 10 s of walking, not 3)
                const WalkWorld lw = walkWorldWithLife();
                walls = std::max(walls, int(lifeWalls_.size()));
                if (lw.lifeIn)
                    deepest = std::max(deepest, lw.lifeIn(lw.lifeCtx, player_.pos.x - ux * 0.3f, player_.pos.z - uz * 0.3f,
                                                          player_.pos.y + 0.05f, player_.pos.y + player_.eyeHeight(),
                                                          player_.halfWidth));
                const float a0 = (player_.pos.x - body.x) * ux + (player_.pos.z - body.z) * uz;
                player_.update(lw, move, false, false, false, false, 1.0f / 60.0f);
                const int inU = lw.lifeIn ? lw.lifeIn(lw.lifeCtx, player_.pos.x, player_.pos.z, player_.pos.y + 0.05f,
                                                      player_.pos.y + player_.eyeHeight(), player_.halfWidth) : 0;
                const float a1 = (player_.pos.x - body.x) * ux + (player_.pos.z - body.z) * uz;
                pushOutOfLife(lw);
                const float a2 = (player_.pos.x - body.x) * ux + (player_.pos.z - body.z) * uz;
                (void)a0;
                if (inU > 0 && i > 0) ++insideSteps;   // (a step that ENDED in it -- the first, from inside, is the push's)
                if (std::fabs(a2 - a1) > 1e-4f) ++pushes;
                const float along = (player_.pos.x - body.x) * ux + (player_.pos.z - body.z) * uz;
                closest = std::min(closest, along);
            }
            const float along = (player_.pos.x - body.x) * ux + (player_.pos.z - body.z) * uz;
            const Vec3 c(player_.pos.x, player_.pos.y + 1.0f, player_.pos.z);
            char buf[320];
            Vec3 bm, bh;
            world_.flyerBox(best, &bm, &bh);
            std::snprintf(buf, sizeof buf,
                          "%s%s: ended %.2f m from its middle (closest %.2f), %.2f m from its voxels, feet %.2f vs its box "
                          "y %.2f..%.2f (half %.2f %.2f %.2f), walls %d, deepest ahead %d, slid %.2f m aside, steps ended "
                          "INSIDE it %d, pushed out %d -- %s",
                          run ? "; " : "", run ? "from inside" : "from 3 m", double(along), double(closest),
                          double(world_.flyerBodyDist(best, c, 3.0f)), double(player_.pos.y), double(bm.y - bh.y),
                          double(bm.y + bh.y), double(bh.x), double(bh.y), double(bh.z), walls, deepest,
                          double(std::fabs((player_.pos.x - body.x) * -uz + (player_.pos.z - body.z) * ux)), insideSteps,
                          pushes, insideSteps ? "WENT INTO IT" : "never inside");
            out += buf;
        }
        char hb[64];
        std::snprintf(hb, sizeof hb, "lifewalk (slot %d, half %.2f m): ", best, double(bestH));
        out = hb + out;
        pos_ = player_.eyePosition();
        std::printf("v2: %s\n", out.c_str());
        std::fflush(stdout);
        return out;
    }
    // AN ARROW ON YOURSELF, TESTED (2026-10-19): /arrowup [m/s] -- full health, a shaft loosed straight up from 30 cm over
    // your head (outside your box, as one that has left the bow), to come back down on you; app_frame logs the hit
    if (verb == "arrowup") {
        const float v = arg.empty() ? 15.0f : std::strtof(arg.c_str(), nullptr);
        if (!(v > 0.0f)) return "arrowup: a speed in m/s";
        vitals_.hp = kVitHpMax;
        arrows_.launch(player_.pos + Vec3(0.0f, player_.eyeHeight() + 0.4f, 0.0f), Vec3(0.0f, v, 0.0f));
        char buf[96];
        std::snprintf(buf, sizeof buf, "arrowup: loosed straight up at %.1f m/s, hp %d", double(v), vitals_.hp);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // ...AND AS THE BOW LOOSES IT: /arrowself [draw 0..1] -- full health, the view straight up as far as the mouse goes
    // (89 degrees), and the real shot (loose); V2_ARROW_SELF_LOG=1 says where it comes back down past you
    if (verb == "arrowself") {
        const float k = arg.empty() ? 1.0f : std::strtof(arg.c_str(), nullptr);
        vitals_.hp = kVitHpMax;
        pitch_ = 89.0f;
        const bool ok = loose(k);
        char buf[96];
        std::snprintf(buf, sizeof buf, "arrowself: draw %.2f straight up -- %s, hp %d", double(k), ok ? "loosed" : "NOT loosed",
                      vitals_.hp);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // THE DRAW'S WORTH, TESTED (2026-10-19): /arrowrange [hold s] -- the shot a hold of that long looses (HeldItem's
    // curve, kBowDrawMs), 20 degrees up; --swing-log prints where it lands ("arrow stuck at")
    // /face <yaw> [pitch] (2026-10-31, a test's hand): look that way -- a shot at a cabin's wall from inside it
    // /aimbot (2026-11-09, a test's hand for fps.bat's fight): look at the bot's chest -- then /shoot puts a round in him
    if (verb == "aimbot") {
        // (a TEST door, as /aimbot is: "/aimbot zombie" / "/aimbot zombie head" -- the nearest standing zombie's chest or head)
        if (arg.rfind("zombie", 0) == 0) {
            int best = -1;
            float bd = 1e30f;
            for (int i = 0; i < kZombieMax; ++i)
                if (zombies_[i].on && zombies_[i].deadUntilMs < 0.0) {
                    const float dd = lengthSq(zombies_[i].walker.pos - player_.pos);
                    if (dd < bd) bd = dd, best = i;
                }
            if (best < 0) return std::string("aimbot: no zombie");
            const Zombie &z = zombies_[best];
            const bool head = arg.find("head") != std::string::npos;
            const Vec3 d = z.walker.pos + z.facing * 0.15f + Vec3(0.0f, head ? 1.7f : 1.15f, 0.0f) - pos_;
            const float h = std::sqrt(d.x * d.x + d.z * d.z);
            yaw_ = std::atan2(d.x, -d.z) * 57.29578f;
            pitch_ = std::atan2(d.y, std::max(1e-3f, h)) * 57.29578f;
            return "aimbot: on zombie " + std::to_string(best) + (head ? " (head), " : ", ") + std::to_string(int(h)) + " m";
        }
        if (!bot_.on) return std::string("aimbot: no bot");
        const Vec3 d = bot_.walker.pos + Vec3(0.0f, 1.25f, 0.0f) - pos_;
        const float h = std::sqrt(d.x * d.x + d.z * d.z);
        yaw_ = std::atan2(d.x, -d.z) * 57.29578f;
        pitch_ = std::atan2(d.y, std::max(1e-3f, h)) * 57.29578f;
        return "aimbot: on him, " + std::to_string(int(h)) + " m";
    }
    // /ypanel [off]: the [Y] panel open (or shut) -- a headless shot's way to it (2026-11-19, the 2D sliders + keybinds box)
    if (verb == "ypanel") {
        setCapPanelOpen(arg != "off");
        return arg == "off" ? std::string("ypanel: shut") : std::string("ypanel: open");
    }
    // /minimap [off]: the minimap on (or off), as M -- ui.bat turns it on at the start (2026-11-19)
    if (verb == "minimap") {
        minimapOn_ = arg != "off";
        return minimapOn_ ? std::string("minimap: on") : std::string("minimap: off");
    }
    if (verb == "face") {
        float y = yaw_, p = pitch_;
        std::sscanf(arg.c_str(), "%f %f", &y, &p);
        yaw_ = y, pitch_ = clampf(p, -89.0f, 89.0f);
        char buf[64];
        std::snprintf(buf, sizeof buf, "face: yaw %.0f pitch %.0f", double(yaw_), double(pitch_));
        return buf;
    }
    if (verb == "arrowrange") {
        const float s = arg.empty() ? 1.0f : std::strtof(arg.c_str(), nullptr);
        const float f = clampf(s * 1000.0f / kBowDrawMs, 0.0f, 1.0f);
        const float k = (f * f + 2.0f * f) / 3.0f;
        pitch_ = 20.0f;
        const Vec3 at = pos_;
        const bool ok = loose(k);
        char buf[160];
        std::snprintf(buf, sizeof buf, "arrowrange: held %.2f s -> worth %.2f, 20 deg up from %.1f %.1f %.1f -- %s", double(s),
                      double(k), double(at.x), double(at.y), double(at.z), ok ? "loosed" : "NOT loosed");
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // THE SKUNK'S GAS, TESTED (2026-10-19): /skunked [puffs] -- full health and a slow cloud let go at your knees; app_frame
    // logs each heart it takes ("the skunk's gas got you")
    if (verb == "skunked") {
        const int n = arg.empty() ? 12 : std::max(1, std::atoi(arg.c_str()));
        vitals_.hp = kVitHpMax;
        gas_.emit(player_.pos + Vec3(0.0f, 0.5f, 0.0f), 1.0f, 0.0f, n, 0.1f, simMs_);
        char buf[96];
        std::snprintf(buf, sizeof buf, "skunked: %d puffs at your knees, hp %d", n, vitals_.hp);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    if (verb == "falltest") {
        const float h = arg.empty() ? 10.0f : std::strtof(arg.c_str(), nullptr);
        if (!(h > 0.0f)) return "falltest: a height in metres";
        vitals_.hp = kVitHpMax;
        player_.pos.y += h;
        player_.vy = 0.0f;
        player_.onGround = false;
        pos_ = player_.eyePosition();
        char buf[96];
        std::snprintf(buf, sizeof buf, "falltest: up %.1f m, hp %d", double(h), vitals_.hp);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // THE SLIDE, TESTED (2026-10-18): /steeptest -- onto the steepest terrain within 80 m (8-way drop over 0.5 m,
    // the slide's own measure), 30 cm over it; app_capture logs the slide starting and stopping
    // ...and /climbtest: the same spot, turned to face straight UP the slope (with --shot-walk holding W, the run
    // shows whether a walk can climb it; app_capture logs the slide)
    if (verb == "steeptest" || verb == "climbtest") {
        const WalkWorld ww = walkWorld();
        // an optional grade (rise over run) picks the spot closest to it instead of the steepest: /climbtest 1.2.
        // MEASURED OVER 2 M as well as the slide's 0.5 m (the smaller of the two), so the spot is a real slope and
        // not one steep voxel lip a walk steps straight off
        // ...and an optional run-up after it: /climbtest 1.2 4 starts 4 m DOWNHILL of the spot, so a held W walks
        // into the slope at full speed
        const bool steepest = arg.empty();
        char *rest = nullptr;
        const float want = steepest ? 0.0f : std::strtof(arg.c_str(), &rest);
        const float runUp = (rest && *rest) ? std::strtof(rest, nullptr) : 0.0f;
        float best = 0.0f, bx = player_.pos.x, bz = player_.pos.z, bestScore = -1e30f;
        for (int a = -80; a <= 80; ++a)
            for (int b = -80; b <= 80; ++b) {
                const float x = player_.pos.x + float(a), z = player_.pos.z + float(b);
                const float h0 = walkGroundM(ww, x, z);
                float g5 = 0.0f, g20 = 0.0f;
                for (int k = 0; k < 8; ++k) {
                    const float an = float(k) * 0.7853982f, c = std::cos(an), sn = std::sin(an);
                    g5 = std::max(g5, (h0 - walkGroundM(ww, x + c * 0.5f, z + sn * 0.5f)) / 0.5f);
                    g20 = std::max(g20, (h0 - walkGroundM(ww, x + c * 2.0f, z + sn * 2.0f)) / 2.0f);
                }
                const float g = std::min(g5, g20);
                const float score = steepest ? g : -std::fabs(g - want);
                if (score > bestScore) bestScore = score, best = g, bx = x, bz = z;
            }
        player_.pos = Vec3(bx, walkGroundM(ww, bx, bz) + 0.3f, bz);
        player_.vy = 0.0f;
        player_.onGround = false;
        if (verb == "climbtest") {   // face uphill: the yaw whose flat forward best matches the slope's rise
            float ux = 0.0f, uz = 0.0f;
            const float h0 = walkGroundM(ww, bx, bz);
            for (int k = 0; k < 8; ++k) {
                const float an = float(k) * 0.7853982f;
                const float rise = walkGroundM(ww, bx + std::cos(an) * 2.0f, bz + std::sin(an) * 2.0f) - h0;
                if (rise > 0.0f) ux += std::cos(an) * rise, uz += std::sin(an) * rise;
            }
            float bestDot = -2.0f, bestYaw = yaw_;
            for (int k = 0; k < 360; ++k) {
                const float y = float(k);   // Camera::direction takes DEGREES, as yaw_ is
                const Vec3 f = Camera::direction(y, 0.0f);
                const float dot = (f.x * ux + f.z * uz) / std::max(1e-6f, std::sqrt(ux * ux + uz * uz));
                if (dot > bestDot) bestDot = dot, bestYaw = y;
            }
            yaw_ = bestYaw;
            pitch_ = 0.0f;
            if (runUp > 0.0f) {
                const float ul = std::max(1e-6f, std::sqrt(ux * ux + uz * uz));
                const float rx = bx - ux / ul * runUp, rz = bz - uz / ul * runUp;
                player_.pos = Vec3(rx, walkGroundM(ww, rx, rz) + 0.05f, rz);
            }
            std::printf("v2: climbtest faces uphill (%.2f, %.2f), forward . uphill = %.2f\n", double(ux), double(uz),
                        double(bestDot));
        }
        pos_ = player_.eyePosition();
        char buf[128];
        std::snprintf(buf, sizeof buf, "%s: at (%.1f, %.1f), feet %.2f, grade %.2f (%.0f deg)", verb.c_str(), double(bx), double(bz),
                      double(player_.pos.y), double(best), double(std::atan(best) * 57.29578f));
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // THE BARE HAND ON EVERY ROCK AND EVERY STONE GROUND NEARBY (user 2026-10-13: "hitting a rock with the hand only
    // works sometimes ... make sure that stone in the ground/terrain is able be hit/taken chunks out"): /axetest's
    // way, with the swing's own decisions (app_capture's impact: the wide world, the models re-asked, the hand's
    // rule): each streamed boulder within 30 m from five aims (its middle, left, right, high, low), then each stone
    // ground spot on a 3 m grid within 30 m from above -- a line for every blow that fails, and why
    if (verb == "handtest") {
        if (!clip_.ok) return "handtest: the streamed map only";
        constexpr int kHandR = 2;   // app_capture's kHandRadiusVox
        const Vec3 home = player_.pos;
        const auto handTakes = [&](const Swing &s) {   // app_capture's handAs: everything but bedrock
            if (!s.hit) return false;
            if (s.kind == Swing::Ground) return s.material != mat::BEDROCK;
            return s.kind == Swing::Rock || s.kind == Swing::Trunk || s.kind == Swing::Loose;
        };
        std::vector<Solid> rocks;
        trees_.rocksNear(clip_.originX + home.x, clip_.originZ + home.z, 30.0f, clip_.originX, clip_.originZ,
                         clip_.datumY, &rocks);
        int blows = 0, ok = 0, missed = 0, ground = 0, refused = 0, noCarve = 0, n = 0;
        for (const Solid &r : rocks) {
            if (n >= 40) break;
            ++n;
            float ax = home.x - r.cx, az = home.z - r.cz;
            const float al = sqrtf(ax * ax + az * az);
            if (al < 1e-3f) ax = 1.0f, az = 0.0f;
            else ax /= al, az /= al;
            const float ext = std::max(r.hx, r.hz);
            player_.placeOnGround(walkWorld(), r.cx + ax * (ext + 1.0f), r.cz + az * (ext + 1.0f));
            pos_ = player_.eyePosition();
            const float side[5] = {0.0f, -0.6f, 0.6f, 0.0f, 0.0f}, up[5] = {0.5f, 0.5f, 0.5f, 0.85f, 0.2f};
            for (int a = 0; a < 5; ++a) {
                // the aim point: across the rock's width (side) at a share of its height (up)
                const float px = r.cx + (-az) * side[a] * ext, pz = r.cz + ax * side[a] * ext;
                const float py = r.baseY + up[a] * (r.top - r.baseY);
                const float dx = px - pos_.x, dz = pz - pos_.z;
                yaw_ = std::atan2(dx, -dz) * 57.2957795f;
                pitch_ = std::atan2(py - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
                ++blows;
                Swing sw = swingRay(wideWalkWorld(8.0f), pos_, forward());
                if (sw.hit && sw.kind == Swing::Ground) {   // the impact's rule: a ground hit inside a boulder's footprint is the boulder
                    const WalkWorld ww = wideWalkWorld(8.0f);
                    for (int k = 0; k < ww.solidCount; ++k) {
                        const Solid &b = ww.solids[k];
                        if (b.ownerChunk != World::kStreamTreeOwner || !b.standable) continue;
                        if (std::fabs(sw.point.x - b.cx) > b.hx + 0.3f || std::fabs(sw.point.z - b.cz) > b.hz + 0.3f) continue;
                        if (sw.point.y > b.top + 0.3f || sw.point.y < b.baseY - 0.3f) continue;
                        sw.kind = Swing::Rock, sw.solid = b, sw.soft = sw.anyTool = false;
                        break;
                    }
                }
                if (!handTakes(sw)) {   // the impact's re-ask: the models without the ground
                    const Swing ms = swingRayModels(wideWalkWorld(8.0f), pos_, forward());
                    if (ms.hit && handTakes(ms)) sw = ms;
                }
                const char *why = nullptr;
                if (!sw.hit) why = "MISSED", ++missed;
                else if (sw.kind == Swing::Ground) why = "STRUCK THE GROUND", ++ground;
                else if (!handTakes(sw)) why = "THE HAND REFUSED IT", ++refused;
                if (!why) {
                    std::vector<uint8_t> vol;
                    int vn = 0;
                    Vec3 at{0, 0, 0};
                    float yawS = 0.0f;
                    if (world_.carveModel(sw.solid, sw.eye, sw.dir, sw.reach, kHandR, &vol, &vn, &at, &yawS)) { ++ok; continue; }
                    why = "CARVED NOTHING", ++noCarve;
                }
                std::printf("  handtest rock %2d aim %d (%.1f x %.1f, %.1f tall) dist %.2f kind %d: %s\n", n, a, double(2 * r.hx),
                            double(2 * r.hz), double(r.top - r.baseY), double(sw.dist), int(sw.kind), why);
            }
        }
        // ...AND STONE GROUND: every 3 m within 30 m whose clipmap material is stone (clipSpoil's centre), from 1.5 m off
        int gBlows = 0, gOk = 0, gNotStone = 0, gMiss = 0, gNoDig = 0, gStone = 0;
        for (int j = -10; j <= 10 && gBlows < 40; ++j)
            for (int i = -10; i <= 10 && gBlows < 40; ++i) {
                const float gx = home.x + 3.0f * float(i), gz = home.z + 3.0f * float(j);
                const float gy = float(clip_.topAt(gx, gz));
                std::vector<uint8_t> v;
                int vn = 0;
                Vec3 va{0, 0, 0};
                const uint8_t m0 = clipSpoil(clip_, Vec3(gx, gy - 0.05f, gz), 0, &v, &vn, &va);
                if (!m0) continue;   // (every ground now -- the fist takes all of it; stone counted)
                ++gBlows;
                gStone += isStoneMat(m0) ? 1 : 0;
                player_.placeOnGround(walkWorld(), gx + 1.5f, gz);
                pos_ = player_.eyePosition();
                const float dx = gx - pos_.x, dz = gz - pos_.z;
                yaw_ = std::atan2(dx, -dz) * 57.2957795f;
                pitch_ = std::atan2(gy - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
                Swing sw = swingRay(wideWalkWorld(8.0f), pos_, forward());
                if (sw.hit && sw.kind == Swing::Ground) {   // the impact's read of the streamed ground's material
                    if (const uint8_t m = clipSpoil(clip_, sw.point, 0, &v, &vn, &va)) sw.material = m;
                }
                const char *why = nullptr;
                if (!sw.hit) why = "MISSED", ++gMiss;
                else if (!handTakes(sw)) why = "NOT STONE TO THE SWING", ++gNotStone;
                if (!why) {
                    std::vector<uint8_t> vol;
                    int vn2 = 0;
                    Vec3 at{0, 0, 0};
                    clipSpoil(clip_, sw.point, kHandR, &vol, &vn2, &at);
                    if (world_.dig(sw.point, kHandR, &vol, &vn2, &at) && vn2 > 0) { ++gOk; continue; }
                    why = "DUG NOTHING", ++gNoDig;
                }
                std::printf("  handtest ground %2d at (%.1f, %.1f) mat %u: struck kind %d mat %u at %.2f m: %s\n", gBlows,
                            double(gx), double(gz), unsigned(m0), int(sw.kind), unsigned(sw.material), double(sw.dist), why);
            }
        player_.placeOnGround(walkWorld(), home.x, home.z);
        pos_ = player_.eyePosition();
        char buf[300];
        std::snprintf(buf, sizeof buf,
                      "handtest: %d rocks, %d blows -- %d took a chunk, %d missed, %d struck ground, %d refused, %d no carve | "
                      "ground %d blows (%d on stone) -- %d took a chunk, %d refused, %d missed, %d dug nothing",
                      n, blows, ok, missed, ground, refused, noCarve, gBlows, gStone, gOk, gNotStone, gMiss, gNoDig);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // THE HAND'S CHIP LANDS ON THE ROCK IT CAME OUT OF (user 2026-10-13: "the chunks when hit by hand, just fall
    // through. when they should have hitboxes in relation to each other"): `/chiptest` -- up to 8 boulders within 30 m,
    // each struck on its top by the fist's own carve (kHandRadiusVox) and its chip made a body the swing's way (never
    // collected, so it stays to be looked at), then on its side at chest height; `/chiptest report` a second or two
    // later -- where each chip lies, and how much of it is inside the stone (World::debrisInRock): FELL INTO THE ROCK
    // /treeprobe [r]: every streamed tree within r m (30) -- its kind, model, kit -- and the camera turned to the
    // tallest one's crown (user 2026-10-13: "theres a tree with weird legs artifacts coming out the top of the tree")
    // /treeslot N (2026-10-18, a test's hand): stood 8 m off the nearest drawn pine grown from pinegen slot N (37 = the
    // whitebark "five-stemmed clump") within 1.5 km, looking at it half way up
    if (verb == "treeslot") {
        if (!clip_.ok) return "treeslot: the streamed map only";
        // `/treeslot N S`: S 0..3 picks the side it is looked at from
        char *rest = nullptr;
        const int slot = arg.empty() ? 37 : int(std::strtol(arg.c_str(), &rest, 10));
        const int side = (rest && *rest) ? (std::atoi(rest) & 3) : 0;
        float tx = 0, tz = 0, ty = 0, h = 0;
        if (!trees_.findSlot(clip_.originX + double(player_.pos.x), clip_.originZ + double(player_.pos.z), 1500.0f, slot, &tx, &tz, &ty, &h))
            return "treeslot: none of slot " + std::to_string(slot) + " within 1.5 km";
        const float lx = float(double(tx) - clip_.originX), lz = float(double(tz) - clip_.originZ);
        static const float kOx[4] = {8.0f, -8.0f, 3.0f, -3.0f}, kOz[4] = {3.0f, -3.0f, -8.0f, 8.0f};
        const float sx = lx + kOx[side], sz = lz + kOz[side];
        player_.pos = Vec3(sx, clip_.topAt(sx, sz), sz);
        player_.vy = 0.0f;
        pos_ = player_.eyePosition();
        const float wy = clip_.datumY + ty + 0.45f * h, dx = lx - pos_.x, dz = lz - pos_.z;
        yaw_ = std::atan2(dx, -dz) * 57.2957795f;
        if (yaw_ < 0.0f) yaw_ += 360.0f;
        pitch_ = std::atan2(wy - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
        char buf[160];
        std::snprintf(buf, sizeof buf, "treeslot: slot %d at world (%.1f, %.1f), %.1f m tall -- facing it from 8.5 m", slot, double(tx),
                      double(tz), double(h));
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // LANDING ON A TREE, TESTED (2026-10-19, user: "when I fall on a tree, I fall right thought it" / "the player should
    // be able to jump on trees"): /treeland -- the tallest tree within 30 m; the player dropped from 3 m over its top,
    // over the trunk and then 1, 2 and 3 m out from it, 4 s each (the real step). Prints where each came to rest: on the
    // tree (how high over the ground) or on the ground under it.
    if (verb == "treeland") {
        if (!clip_.ok) return "treeland: the streamed map only";
        float tx = 0, tz = 0, ty = 0, top = 0;
        if (!trees_.probe(clip_.originX + double(player_.pos.x), clip_.originZ + double(player_.pos.z), 30.0f, &tx, &tz, &ty, &top))
            return "treeland: no trees";
        const float lx = float(double(tx) - clip_.originX), lz = float(double(tz) - clip_.originZ);
        std::string out = "treeland:";
        static const float kOut[4] = {0.0f, 1.0f, 2.0f, 3.0f};
        for (float o : kOut) {
            player_.fly = false;
            player_.pos.x = lx + o, player_.pos.z = lz;
            player_.pos.y = clip_.datumY + top + 3.0f;
            player_.vy = 0.0f;
            player_.onGround = false;
            for (int i = 0; i < 240; ++i) {
                const WalkWorld lw = walkWorldWithLife();
                player_.update(lw, Vec3(0.0f, 0.0f, 0.0f), false, false, false, false, 1.0f / 60.0f);
            }
            const float ground = player_.groundHeight(groundWorld(), player_.pos.x, player_.pos.z);
            char buf[260];
            std::snprintf(buf, sizeof buf, " [%.0f m out: %s, %.2f m over the ground, top %.1f m", double(o),
                          player_.onGround ? (player_.pos.y - ground > 0.3f ? "ON THE TREE" : "on the ground") : "still falling",
                          double(player_.pos.y - ground), double(top - ty));
            out += buf;
            // ...AND THEN THE CLIMB (2026-10-19, "the player can climb right up the tree"): 4 s walking in at the trunk,
            // sprinting -- up the crown. How high it got over where it landed, and where it ended
            if (player_.onGround && player_.pos.y - ground > 0.3f && o > 0.0f) {
                const float y0 = player_.pos.y;
                float most = 0.0f;
                for (int i = 0; i < 240; ++i) {
                    const WalkWorld lw = walkWorldWithLife();
                    player_.update(lw, Vec3(-1.0f, 0.0f, 0.0f), true, false, false, false, 1.0f / 60.0f);
                    most = std::max(most, player_.pos.y - y0);
                }
                std::snprintf(buf, sizeof buf, "; walked in 4 s: rose at most %.2f m, ended %+.2f m (%.2f m from the trunk)",
                              double(most), double(player_.pos.y - y0), double(std::fabs(player_.pos.x - lx)));
                out += buf;
            }
            out += "]";
        }
        pos_ = player_.eyePosition();
        std::printf("v2: %s\n", out.c_str());
        std::fflush(stdout);
        return out;
    }
    if (verb == "treeprobe") {
        if (!clip_.ok) return "treeprobe: the streamed map only";
        const float r = arg.empty() ? 30.0f : float(std::atof(arg.c_str()));
        float tx = 0, tz = 0, ty = 0, top = 0;
        if (!trees_.probe(clip_.originX + double(player_.pos.x), clip_.originZ + double(player_.pos.z), r, &tx, &tz, &ty, &top))
            return "treeprobe: no trees";
        const float lx = float(double(tx) - clip_.originX), lz = float(double(tz) - clip_.originZ);
        const float wy = clip_.datumY + 0.75f * top + 0.25f * ty;   // three quarters up it
        const float dx = lx - pos_.x, dz = lz - pos_.z;
        yaw_ = std::atan2(dx, -dz) * 57.2957795f;
        pitch_ = std::atan2(wy - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
        char buf[160];
        std::snprintf(buf, sizeof buf, "treeprobe: the tallest is at local (%.1f, %.1f), %.1f m tall -- facing it", double(lx),
                      double(lz), double(top - ty));
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // /shrubgo [n]: stand 1.6 m off the n'th nearest shrub, facing just under its top; `/shrubgo report`: has that one
    // been bitten (a worked handle) -- the swing's own impact path, driven by --swing-hold (user 2026-10-13: "I still
    // cant hit the leaves on a bush")
    if (verb == "shrubgo") {
        if (!clip_.ok) return "shrubgo: the streamed map only";
        static int lastSlot = -1;
        char buf[200];
        if (arg == "report") {
            const int h = lastSlot >= 0 ? trees_.findHandle(lastSlot) : -1;
            std::snprintf(buf, sizeof buf, "shrubgo report: slot %d %s", lastSlot, h >= 0 ? "WAS BITTEN (worked)" : "untouched");
        } else if (arg == "flower") {
            // (/shrubgo flower, 2026-11-24: the nearest flower-layer plant from where you stand -- the fern, berry, flower
            //  a swing now bites (TreeStream::plantAlong) -- faced along the ray that meets it first, within 2.5 m)
            float bestD = 1e30f, bestYaw = 0.0f, bestPitch = 0.0f;
            int bestSlot = -1;
            auto scan = [&](float reach, int pitchLo) {
                pos_ = player_.eyePosition();
                bestD = 1e30f, bestSlot = -1;
                for (int py = -5; py >= pitchLo; py -= 5)
                    for (int yw = 0; yw < 360; yw += 3) {
                        const float yr = float(yw) * 0.0174533f, pr = float(py) * 0.0174533f;
                        const Vec3 d(std::sin(yr) * std::cos(pr), std::sin(pr), -std::cos(yr) * std::cos(pr));
                        Solid so;
                        float t = 0.0f;
                        if (trees_.plantAlong(pos_, d, reach, &so, &t) && t < bestD)
                            bestD = t, bestYaw = float(yw), bestPitch = float(py), bestSlot = int(so.decorSlot);
                    }
            };
            scan(2.5f, -85);
            if (bestSlot < 0) {   // (none in reach: the nearest out to 8 m, and the player stood 1.2 m short of it)
                scan(8.0f, -40);
                if (bestSlot < 0) return "shrubgo flower: no flower-layer plant within 8 m";
                const float yr = bestYaw * 0.0174533f, pr = bestPitch * 0.0174533f;
                const Vec3 p = pos_ + Vec3(std::sin(yr) * std::cos(pr), std::sin(pr), -std::cos(yr) * std::cos(pr)) * bestD;
                player_.placeOnGround(walkWorld(), p.x - std::sin(yr) * 1.2f, p.z + std::cos(yr) * 1.2f);
                scan(2.5f, -85);
                if (bestSlot < 0) return "shrubgo flower: walked up to one, then lost it";
            }
            lastSlot = bestSlot;
            yaw_ = bestYaw, pitch_ = bestPitch;
            std::snprintf(buf, sizeof buf, "shrubgo flower: slot %d, %.2f m off -- facing it", lastSlot, double(bestD));
        } else {
            std::vector<Solid> sh;
            trees_.shrubsNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, 40.0f, clip_.originX, clip_.originZ, &sh);
            // (/shrubgo mush: a MUSHROOM instead -- the red and the brown are bushes to the swing too)
            const bool mush = arg.rfind("mush", 0) == 0;
            std::vector<const Solid *> tall;
            for (const Solid &s : sh)
                if (mush ? trees_.isMushroomKind(s.modelIndex) : (s.top - s.baseY >= 0.8f && !trees_.isMushroomKind(s.modelIndex)))
                    tall.push_back(&s);   // (a shrub that stands clear of the slope)
            if (tall.empty()) return mush ? "shrubgo: no mushroom within 40 m" : "shrubgo: no shrub 0.8 m+ within 40 m (/world shrubs?)";
            const Vec3 me = player_.pos;
            std::sort(tall.begin(), tall.end(), [&](const Solid *a, const Solid *b) {
                return (a->cx - me.x) * (a->cx - me.x) + (a->cz - me.z) * (a->cz - me.z) <
                       (b->cx - me.x) * (b->cx - me.x) + (b->cz - me.z) * (b->cz - me.z);
            });
            const Solid &s = *tall[size_t(std::clamp(std::atoi(mush ? arg.c_str() + 4 : arg.c_str()), 0, int(tall.size()) - 1))];
            lastSlot = int(s.decorSlot);
            player_.placeOnGround(walkWorld(), s.cx + s.hx + 1.6f, s.cz);
            pos_ = player_.eyePosition();
            // (/shrubgo mushstem[NN]: aimed at the stem, NN% up (33 if none) -- the blow that cuts the cap free)
            const size_t st = arg.find("stem");
            const float up = st == std::string::npos ? 0.0f : arg.size() > st + 4 ? float(std::atoi(arg.c_str() + st + 4)) / 100.0f : 0.33f;
            const float dx = s.cx - pos_.x, dz = s.cz - pos_.z, aimY = st != std::string::npos ? s.baseY + up * (s.top - s.baseY) : s.top - 0.2f;
            yaw_ = std::atan2(dx, -dz) * 57.2957795f;
            pitch_ = std::atan2(aimY - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
            std::snprintf(buf, sizeof buf, "shrubgo: slot %d, %.1f m tall, %.1f m across -- facing it", lastSlot, double(s.top - s.baseY),
                          double(2.0f * s.hx));
        }
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // /vitals [hp] [food]: set them (a test's hand -- eating only starts when one is short); no args: read them
    if (verb == "vitals") {
        int hp = -1, food = -1;
        std::sscanf(arg.c_str(), "%d %d", &hp, &food);
        if (hp >= 0) vitals_.hp = std::min(hp, kVitHpMax);
        if (food >= 0) vitals_.food = std::min(food, kVitFoodMax);
        return "vitals: hp " + std::to_string(vitals_.hp) + "/" + std::to_string(kVitHpMax) + ", food " + std::to_string(vitals_.food) +
               "/" + std::to_string(kVitFoodMax);
    }
    // /hold <tool>: that tool handed over and in the hand (the test's hand -- e.g. "/hold stone axe")
    if (verb == "hold") {
        for (int i = 0; i < held_.count(); ++i)
            if (std::string(held_.tool(i).name) == arg) {
                held_.give(i);
                held_.select(i);
                return "hold: " + arg;
            }
        return "hold: no tool called " + arg;
    }
    // /chopgo: stand 1.1 m off the tallest streamed tree within 30 m, facing its trunk at the chest -- a held swing
    // (--swing-hold) then chops it down as the player does (user 2026-10-13: "there is a really bad hitch right at the
    // moment the tree starts falling and tilting over")
    // /crushgo (2026-10-19, user: "the tree damage isnt working"): the player stood on the ground where a felled tree
    // still tipping over will bring its upper trunk down (World::felledLanding) -- the falling-tree damage, tested
    // A HIVE DOWN, TESTED (2026-10-19): /hivedown -- full health, stood 3 m from the nearest hive, and the swarm let out of
    // it as a tree coming down lets it out (TreeStream::takeHivesDown -> Bees::anger + Bees::swarm, app_frame)
    if (verb == "hivedown") {
        if (hivesNear_.empty()) return "hivedown: no hive near";
        const Vec3 *best = nullptr;
        for (const Vec3 &h : hivesNear_)
            if (!best || lengthSq(h - player_.pos) < lengthSq(*best - player_.pos)) best = &h;
        const Vec3 h = *best;
        vitals_.hp = kVitHpMax;
        player_.fly = false;
        player_.placeOnGround(walkWorld(), h.x + 3.0f, h.z);
        pos_ = player_.eyePosition();
        const int woke = bees_.anger(h, kBeeAngerM);
        const int out = bees_.swarm(h);
        char buf[128];
        std::snprintf(buf, sizeof buf, "hivedown: hive at (%.1f, %.1f, %.1f) -- %d angered, %d out, hp %d", double(h.x), double(h.y),
                      double(h.z), woke, out, vitals_.hp);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    if (verb == "crushgo") {
        Vec3 at;
        const float frac = arg.empty() ? 0.6f : std::strtof(arg.c_str(), nullptr);   // (how far out, of its height)
        if (!world_.felledLanding(&at, frac)) return "crushgo: no felled tree is tipping over";
        player_.fly = false;
        player_.placeOnGround(walkWorld(), at.x, at.z);
        pos_ = player_.eyePosition();
        char buf[128];
        std::snprintf(buf, sizeof buf, "crushgo: stood at (%.1f, %.1f) under the fall, hp %d", double(at.x), double(at.z), vitals_.hp);
        std::printf("v2: %s%c", buf, 10);
        std::fflush(stdout);
        return buf;
    }
    if (verb == "chopgo") {
        if (!clip_.ok) return "chopgo: the streamed map only";
        std::vector<Solid> trunks;
        trees_.trunksNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, 30.0f, clip_.originX, clip_.originZ,
                          clip_.datumY, &trunks);
        // (/chopgo small: the SMALLEST tree over 6 m instead -- a few swings fell it)
        const bool smallest = arg == "small";   // (not `small`: rpcndr.h defines it as char)
        const Solid *best = nullptr;
        for (const Solid &t : trunks)
            if (t.ownerChunk == World::kStreamTreeOwner && (smallest ? t.vsy >= 60 && (!best || t.vsy < best->vsy) : (!best || t.vsy > best->vsy)))
                best = &t;
        if (!best) return "chopgo: no tree within 30 m";
        const Solid &t = *best;
        chopAtX_ = clip_.originX + t.cx, chopAtZ_ = clip_.originZ + t.cz, chopAt_ = true;
        player_.placeOnGround(walkWorld(), t.cx + t.hx + 1.1f, t.cz);
        pos_ = player_.eyePosition();
        const float dx = t.cx - pos_.x, dz = t.cz - pos_.z, aimY = pos_.y - 0.3f;
        yaw_ = std::atan2(dx, -dz) * 57.2957795f;
        pitch_ = std::atan2(aimY - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
        char buf[160];
        std::snprintf(buf, sizeof buf, "chopgo: a %.1f m tree (kind %d), trunk r %.2f -- facing it", double(t.vsy) * VOXEL_M, int(t.modelIndex),
                      double(t.hx));
        std::printf("v2: %s%c", buf, 10);
        std::fflush(stdout);
        return buf;
    }
    // /standing: the tree slots drawn on /chopgo's tree's spot now (user 2026-10-14: "a tree falling, creating a copy of
    // itself and breaking into chunks while a copy stays behind") -- the whole tree, its carved copy, a kit's base
    if (verb == "standing") {
        if (!clip_.ok || !chopAt_) return "standing: /chopgo first";
        const std::string st = "standing: " + trees_.drawnNear(chopAtX_, chopAtZ_, 1.5f);
        std::printf("v2: %s%c", st.c_str(), 10);
        std::fflush(stdout);
        return st;
    }
    // /campfire: a campfire handed over and set down 2.5 m ahead, as a right click with it in hand does (the test's hand)
    if (verb == "campfire") {
        int t = -1;
        for (int i = 0; i < held_.count(); ++i)
            if (std::string(held_.tool(i).name) == "campfire") t = i;
        if (t < 0) return "campfire: no campfire item loaded";
        held_.give(t);
        held_.select(t);
        pitch_ = -32.0f;   // (looking down at the ground ahead)
        const bool ok = placeCampfire();
        // (/campfire lit: every log set down lit at once, no flint -- the perf test's pile, 2026-12-07)
        if (ok && arg == "lit")
            for (const Campfire &c : campfires_) campfireSetLit(c.wx, c.wz, true);
        return ok ? "campfire: set down -- " + std::to_string(campfires_.size()) + " placed" : std::string("campfire: refused");
    }
    // /torch: a torch set down 2.5 m ahead, as a right click with it in hand does (the test's hand -- /digtest digs under
    // it there); /torchup: the left click that takes the placed torch under the crosshair back up (user 2026-10-31)
    if (verb == "torch") {
        if (torchTool_ < 0) return "torch: no torch item loaded";
        held_.give(torchTool_);
        held_.select(torchTool_);
        pitch_ = -32.0f;
        const bool ok = placeTorch();
        return ok ? "torch: set down -- " + std::to_string(torches_.size()) + " placed" : std::string("torch: refused");
    }
    // /door: the left click on the cozy cabin's door under the crosshair -- open / shut (user 2026-11-02)
    // /door look: a TEST's feet put 2.5 m out in front of the newest door, the look on it
    if (verb == "door" && arg == "look") {
        for (size_t i = houses_.size(); i-- > 0;) {
            if (houseKind(houses_[i]).doorModel < 0) continue;
            Vec3 mid, r, in;
            houseDoorFrame(houses_[i], &mid, &r, &in);
            const float half = 0.5f * float(houseKind(houses_[i]).doorSy) * VOXEL_M;
            player_.pos = Vec3(mid.x, mid.y - half + 0.05f, mid.z - 2.5f);
            player_.fly = false, player_.vy = 0.0f;
            pos_ = player_.eyePosition();
            const Vec3 d = mid - pos_;
            yaw_ = std::atan2(d.x, -d.z) * 57.2957795f;
            pitch_ = std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z)) * 57.2957795f;
            return "door: looking at the door, 2.5 m out";
        }
        return "door: no house with a door";
    }
    // /houseundo, /houseredo: Ctrl+Z and Ctrl+Shift+Z (a test's keys)
    if (verb == "houseundo") return undoHouse() ? "houseundo: " + std::to_string(houses_.size()) + " standing" : std::string("houseundo: nothing");
    if (verb == "houseredo") return redoHouse() ? "houseredo: " + std::to_string(houses_.size()) + " standing" : std::string("houseredo: nothing");
    if (verb == "door") return toggleHouseDoor() ? std::string("door: swung") : std::string("door: no door under the crosshair");
    if (verb == "torchup") return pickUpTorch() ? std::string("torchup: done") : std::string("torchup: no torch under the crosshair");
    // /barrel 1|2: the [1] / [2] key's barrel set down ahead, looking down at the ground (a test's hand); /barrelup: the
    // right click that takes the placed barrel under the crosshair back up (user 2026-11-02)
    if (verb == "barrel") {
        const int k = std::atoi(arg.c_str()) == 2 ? 1 : 0;
        if (barrelModel_[k] < 0) return "barrel: barrel " + std::to_string(k + 1) + " not loaded";
        pitch_ = -32.0f;
        placeBarrel(k);
        return "barrel: " + std::to_string(barrels_.size()) + " placed";
    }
    if (verb == "barrelup") return pickUpBarrel() ? std::string("barrelup: done") : std::string("barrelup: no barrel under the crosshair");
    // (the right click's, for a test: the barrel under the crosshair shakes and its storage comes up over it -- and the
    //  view lifts to where it stands)
    // /axe look | take | back (a test's hand -- user 2026-11-02, the axe back on its table): look = turn to the nearest
    // lookout's axe place; take / back = the left click's pick-up and the right click's put-back, at the crosshair
    if (verb == "axe") {
        if (arg == "take") return pickUpHouseAxe() ? std::string("axe: off its table") : std::string("axe: no axe on the crosshair");
        if (arg == "back") return putBackHouseAxe() ? std::string("axe: on its way back") : std::string("axe: no stone axe in hand / no empty place on the crosshair");
        int best = -1;
        float bd = 1e30f;
        for (int i = 0; i < std::min(int(houses_.size()), kHouseAxeSlots); ++i) {
            if (houses_[size_t(i)].kind != 0) continue;
            const Vec3 m = houseAxeMid(houses_[size_t(i)]) - player_.eyePosition();
            if (dot(m, m) < bd) bd = dot(m, m), best = i;
        }
        if (best < 0) return "axe: no lookout cabin";
        const Vec3 h = houseAxeMid(houses_[size_t(best)]);
        const Vec3 e = player_.eyePosition();
        const float dx = h.x - e.x, dz = h.z - e.z;
        yaw_ = std::atan2(dx, -dz) * 57.2957795f;
        pitch_ = std::atan2(h.y - e.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
        return "axe: looking at the table's axe place, " + std::to_string(int(std::sqrt(bd) * 100.0f)) + " cm off";
    }
    if (verb == "barrelopen") {
        if (!openBarrel()) return "barrelopen: no barrel under the crosshair";
        pitch_ = 14.0f;
        return "barrelopen: opening";
    }
    // /steakfire: a raw steak handed over and laid on the campfire under the crosshair (the right click); /campfireup:
    // the left click that picks the campfire back up
    if (verb == "steakfire") {
        if (steakTool_ < 0) return "steakfire: no steak item loaded";
        held_.give(steakTool_);
        held_.select(steakTool_);
        const bool ok = placeSteakOnFire();
        rmbUsed_ = false;
        return ok ? std::string("steakfire: done") : std::string("steakfire: no campfire under the crosshair");
    }
    // /till: the stone hoe handed over, a swing at the ground 1.5 m ahead (the swing's ray, then tillGround); /sow: the
    // seeds' right click on what the crosshair is on
    if (verb == "till") {
        int t = -1;
        for (int i = 0; i < held_.count(); ++i)
            if (held_.tool(i).takes == Takes::Earth) t = i;
        if (t < 0) return "till: no hoe loaded";
        held_.give(t);
        held_.select(t);
        pitch_ = -40.0f;
        lastSwing_ = swingRay(wideWalkWorld(8.0f), player_.eyePosition(), forward());
        const bool ok = tillGround();
        return ok ? "till: turned " + std::to_string(clip_.tilledAt(lastSwing_.point.x, lastSwing_.point.z)) : std::string("till: nothing turned");
    }
    if (verb == "sow") {
        if (seedsTool_ < 0) return "sow: no seeds loaded";
        held_.give(seedsTool_);
        held_.select(seedsTool_);
        return plantSeed() ? std::string("sow: planted") : std::string("sow: refused");
    }
    // /grow: every seed in the ground grows into wheat now, not ClipGround::kGrowSec after it went in; /harvest: LMB's
    if (verb == "grow") {
        const size_t was = crops_.size();
        tickCrops(true);
        return "grow: " + std::to_string(crops_.size() - std::min(was, crops_.size())) + " grew, " + std::to_string(crops_.size()) + " standing";
    }
    // /layegg: every hen lays on the next tick; /hatch: every egg hatches now; /chickgrow: every chick grows up now
    if (verb == "layegg") {
        bunnies_.layNow();
        return "layegg: every hen lays on the next tick";
    }
    if (verb == "hatch") {
        const size_t was = eggs_.size();
        tickEggs(true);
        return "hatch: " + std::to_string(was - std::min(was, eggs_.size())) + " hatched, " + std::to_string(eggs_.size()) + " waiting";
    }
    if (verb == "chickgrow") return "chickgrow: " + std::to_string(bunnies_.ageChicks(Bunnies::kChickGrowSec)) + " chick(s) grow up on the next tick";
    if (verb == "harvest") {
        // (a test's hand: with no plant under the crosshair, the view turns to the nearest within 4 m first -- and with
        //  none that near, you are stood 1.5 m off the nearest within 80 m, as /chopgo stands you at a tree)
        if (cropUnderCrosshair(4.0f) < 0 && !crops_.empty()) {
            const double ox0 = clip_.ok ? clip_.originX : 0.0, oz0 = clip_.ok ? clip_.originZ : 0.0;
            const Crop *nc = nullptr;
            float nd = 80.0f;
            for (const Crop &c : crops_) {
                const float d = std::hypot(float(c.wx - ox0) - player_.pos.x, float(c.wz - oz0) - player_.pos.z);
                if (d < nd) nd = d, nc = &c;
            }
            if (nc && nd > 3.0f) {
                player_.placeOnGround(walkWorld(), float(nc->wx - ox0) + 1.5f, float(nc->wz - oz0));
                pos_ = player_.eyePosition();
            }
        }
        if (cropUnderCrosshair(4.0f) < 0 && !crops_.empty()) {
            const Vec3 eye = player_.eyePosition();
            const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
            float bestD = 16.0f;
            Vec3 aim;
            bool got = false;
            for (const Crop &c : crops_) {
                const Vec3 mid(float(c.wx - ox), c.y + 0.5f * float(cropSy_[c.model]) * VOXEL_M, float(c.wz - oz));
                const float d2 = lengthSq(mid - eye);
                if (d2 < bestD) bestD = d2, aim = mid, got = true;
            }
            if (got) {
                const Vec3 d = normalize(aim - eye);
                yaw_ = std::atan2(d.x, -d.z) * 180.0f / PI;   // (yaw 0 faces -z)
                if (yaw_ < 0.0f) yaw_ += 360.0f;
                pitch_ = std::asin(std::clamp(d.y, -1.0f, 1.0f)) * 180.0f / PI;
            }
        }
        return harvestCrop() ? std::string("harvest: done") : std::string("harvest: no wheat under the crosshair");
    }
    // /reedcut (2026-10-18, a test's hand): stood 1.5 m off the nearest near reed bed, the view on its middle, then the
    // blow cutReed takes (the swing's impact, without the swing)
    if (verb == "reedcut") {
        if (!clip_.ok) return "reedcut: the streamed map only";
        double mx = 0, mz = 0;
        float foot = 0, top = 0;
        if (!trees_.nearestReed(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, &mx, &mz, &foot, &top))
            return "reedcut: no reed bed near";
        const float lx = float(mx - clip_.originX), lz = float(mz - clip_.originZ);
        player_.pos = Vec3(lx + 2.2f, std::max(walkGroundM(walkWorld(), lx + 2.2f, lz), foot), lz);
        player_.vy = 0.0f;
        pos_ = player_.eyePosition();
        const Vec3 eye = player_.eyePosition();
        const Vec3 d = normalize(Vec3(lx, std::min(top - 0.2f, std::max(foot + 0.3f, eye.y - 0.3f)), lz) - eye);
        yaw_ = std::atan2(d.x, -d.z) * 180.0f / PI;
        if (yaw_ < 0.0f) yaw_ += 360.0f;
        pitch_ = std::asin(std::clamp(d.y, -1.0f, 1.0f)) * 180.0f / PI;
        // stems are thin: the aim swept round the middle, a degree at a time, until it is on one
        const float y0 = yaw_, p0 = pitch_;
        bool on = false;
        for (int ring = 0; ring <= 20 && !on; ++ring)
            for (int k = -ring; k <= ring && !on; ++k)
                for (int j = -ring; j <= ring && !on; ++j) {
                    if (std::max(std::abs(k), std::abs(j)) != ring) continue;
                    yaw_ = y0 + float(k), pitch_ = p0 + float(j);
                    on = trees_.reedUnderRay(player_.eyePosition(), forward(), 4.0f).hit;
                }
        if (!on) yaw_ = y0, pitch_ = p0;
        return cutReed() ? std::string("reedcut: done") : std::string("reedcut: missed the bed");
    }
    if (verb == "campfireup") return pickUpCampfire() ? std::string("campfireup: done") : std::string("campfireup: no campfire under the crosshair");
    // /fellall: ONE TREE OF EVERY KIND within 120 m, its TRUNK sawn through 1 m up (a 0.6 m disc round its middle, three
    // rows -- what a run of blows at the bole does), then the fell question asked (user 2026-10-13: "this tree is clearly
    // cut in half, but is not falling down ... it looks like its a certain type of tree that doesnt fall"). With
    // V2_FELL_WHY=1 each answer carries its loose cells and hinge row.
    // /felled [r]: every felled body within r (default 150 m) -- WHOLE ones are trees lying unbroken (user 2026-10-17:
    // "it falls and breaks, but theres one left behind" / "the tree is lying down"); see World::felledCensus
    if (verb == "felled") {
        float r = 150.0f;
        if (std::sscanf(arg.c_str(), "%f", &r) != 1) r = 150.0f;
        std::string cen;
        world_.felledCensus(physics_, simMs_, player_.pos.x, player_.pos.z, r, &cen);
        return "felled: " + cen;
    }
    // /fellslot N (2026-10-18, a test's hand): the nearest tree grown from pinegen slot N within 120 m (37 = the whitebark
    // "five-stemmed clump"), sawn through a metre up as /fellall saws, and the fell question asked -- with --hitch the run
    // says what its fall cost frame by frame (user: "the birch tree that hitches extremely bad when tilting over")
    if (verb == "fellslot") {
        if (!clip_.ok) return "fellslot: the streamed map only";
        const int slot = arg.empty() ? 37 : std::atoi(arg.c_str());
        std::vector<Solid> trunks;
        trees_.trunksNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, 120.0f, clip_.originX, clip_.originZ,
                          clip_.datumY, &trunks);
        const Solid *best = nullptr;
        float bd = 1e30f;
        for (const Solid &t : trunks) {
            if (t.ownerChunk != World::kStreamTreeOwner || trees_.kindGenSlot(int(t.modelIndex)) != slot) continue;
            const float d = (t.cx - player_.pos.x) * (t.cx - player_.pos.x) + (t.cz - player_.pos.z) * (t.cz - player_.pos.z);
            if (d < bd) bd = d, best = &t;
        }
        if (!best) return "fellslot: no tree of slot " + std::to_string(slot) + " within 120 m";
        const int y0 = 5 + 10;
        const int cut = world_.sawStreamSolid(*best, y0, y0 + 2, 9);
        const bool fell = cut > 0 && world_.fellTree(physics_, *best, Vec3{1.0f, 0.0f, 0.0f}, simMs_);
        char buf[200];
        std::snprintf(buf, sizeof buf, "fellslot: slot %d (kind %d, %d x %d x %d voxels) %.1f m off: sawn %d voxels -> %s", slot,
                      int(best->modelIndex), int(best->msx), int(best->vsy), int(best->msz), double(std::sqrt(bd)), cut,
                      fell ? "FALLS" : "STANDS");
        std::printf("v2: %s%c", buf, 10);
        std::fflush(stdout);
        return buf;
    }
    if (verb == "fellall") {
        if (!clip_.ok) return "fellall: the streamed map only";
        std::vector<Solid> trunks;
        trees_.trunksNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, 120.0f, clip_.originX, clip_.originZ,
                          clip_.datumY, &trunks);
        std::vector<int> seenKind;
        int kinds = 0, falls = 0, stands = 0;
        const int onlyKind = arg.empty() ? -1 : std::atoi(arg.c_str());   // "/fellall 45": that kind alone (one tree)
        std::string standing;
        for (const Solid &t : trunks) {
            if (t.ownerChunk != World::kStreamTreeOwner || t.vsy < 40) continue;
            if (onlyKind >= 0 && int(t.modelIndex) != onlyKind) continue;
            if (std::find(seenKind.begin(), seenKind.end(), int(t.modelIndex)) != seenKind.end()) continue;
            seenKind.push_back(int(t.modelIndex));
            ++kinds;
            const int y0 = 5 + 10;   // (planted 5 voxels deep: a metre over the ground)
            static const int kSawR = std::getenv("V2_SAW_R") ? std::atoi(std::getenv("V2_SAW_R")) : 9;   // (-2: every bit of wood)
            const int cut = world_.sawStreamSolid(t, y0, y0 + 2, kSawR);   // (the bole, found and sawn through)
            const bool fell = cut > 0 && world_.fellTree(physics_, t, Vec3{1.0f, 0.0f, 0.0f}, simMs_);
            (fell ? falls : stands) += 1;
            std::printf("  fellall  kind %d (%d x %d x %d voxels, %.1f m tall): sawn %d voxels -> %s%c", int(t.modelIndex), int(t.msx),
                        int(t.vsy), int(t.msz), double(t.vsy) * VOXEL_M, cut, fell ? "FALLS" : "STANDS", 10);
            if (!fell) standing += (standing.empty() ? "" : " ") + std::to_string(int(t.modelIndex));
        }
        char buf[240];
        std::snprintf(buf, sizeof buf, "fellall: %d kinds -- %d fall, %d stand (kinds %s)", kinds, falls, stands, standing.c_str());
        std::printf("v2: %s%c", buf, 10);
        std::fflush(stdout);
        return buf;
    }
    // /hivego [n] [side] [m]: stand m (4) off the n'th nearest beehive (within 300 m), on side 0..3 (a quarter turn each),
    // facing it -- to see it sit on its bark (user 2026-10-13: "the beehives are not connected to the trees")
    if (verb == "hivego") {
        if (!clip_.ok) return "hivego: the streamed map only";
        int nth = 0, side = 0;
        float back = 4.0f;
        std::sscanf(arg.c_str(), "%d %d %f", &nth, &side, &back);
        std::vector<Vec3> hv;
        trees_.hivesNear(clip_.originX + double(player_.pos.x), clip_.originZ + double(player_.pos.z), 300.0f, clip_.originX,
                         clip_.originZ, &hv);
        if (hv.empty()) return "hivego: no hives within 300 m (/world trees mushrooms?)";
        const Vec3 me = player_.pos;
        std::sort(hv.begin(), hv.end(), [&](const Vec3 &a, const Vec3 &b) {
            return (a.x - me.x) * (a.x - me.x) + (a.z - me.z) * (a.z - me.z) < (b.x - me.x) * (b.x - me.x) + (b.z - me.z) * (b.z - me.z);
        });
        const Vec3 h = hv[size_t(std::clamp(nth, 0, int(hv.size()) - 1))] + Vec3(0.25f, 0.25f, 0.25f);   // (its middle)
        const float ang = float(side & 3) * 1.5707963f;
        player_.placeOnGround(walkWorld(), h.x + back * std::cos(ang), h.z + back * std::sin(ang));
        pos_ = player_.eyePosition();
        const float dx = h.x - pos_.x, dz = h.z - pos_.z;
        yaw_ = std::atan2(dx, -dz) * 57.2957795f;
        pitch_ = std::atan2(h.y - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
        char buf[160];
        std::snprintf(buf, sizeof buf, "hivego: hive %d of %zu at local (%.1f, %.1f, %.1f), from side %d", nth, hv.size(), double(h.x),
                      double(h.y), double(h.z), side & 3);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // /webgo [n] [m]: stand m (4) in front of the n'th nearest spider web (within 300 m), facing its hub (user 2026-10-13:
    // "add spider webs to the world"; TreeStream::enableWebs) -- a swing from there breaks it (ForestApp::strikeWeb)
    // /webbreak (2026-10-21, a test's hand): the nearest web of websNear_ broken as a blow breaks it -- its spider falls
    if (verb == "webbreak") {
        if (websNear_.empty()) return "webbreak: no web near";
        size_t best = 0;
        float bd = 1e30f;
        for (size_t q = 0; q < websNear_.size(); ++q) {
            const float dx = websNear_[q].x - player_.pos.x, dz = websNear_[q].z - player_.pos.z;
            if (dx * dx + dz * dz < bd) bd = dx * dx + dz * dz, best = q;
        }
        const size_t was = websNear_.size();
        breakWebAt(best);
        return websNear_.size() < was ? "webbreak: broke the nearest web" : "webbreak: it would not break";
    }
    // /webfell (2026-10-21, a test's hand): the tree nearest the nearest web, sawn through a metre up as /fellall saws --
    // its web should come down with it (TreeStream::takeWebsDown) and its silk be string
    if (verb == "webfell") {
        if (!clip_.ok || websNear_.empty()) return "webfell: no web near";
        const TreeStream::Web *wb = nullptr;
        float bd = 1e30f;
        for (const TreeStream::Web &w : websNear_) {
            const float dx = w.x - player_.pos.x, dz = w.z - player_.pos.z;
            if (dx * dx + dz * dz < bd) bd = dx * dx + dz * dz, wb = &w;
        }
        const float mx = wb->x + 0.5f * wb->w, mz = wb->z + 0.5f * wb->w;   // (about its middle -- the turn aside)
        std::vector<Solid> trunks;
        trees_.trunksNear(clip_.originX + mx, clip_.originZ + mz, 12.0f, clip_.originX, clip_.originZ, clip_.datumY, &trunks);
        const Solid *best = nullptr;
        bd = 1e30f;
        for (const Solid &t : trunks) {
            if (t.ownerChunk != World::kStreamTreeOwner) continue;
            const float d = (t.cx - mx) * (t.cx - mx) + (t.cz - mz) * (t.cz - mz);
            if (d < bd) bd = d, best = &t;
        }
        if (!best) return "webfell: no tree by the web";
        const int y0 = 5 + 10;
        const int cut = world_.sawStreamSolid(*best, y0, y0 + 2, 9);
        const bool fell = cut > 0 && world_.fellTree(physics_, *best, Vec3{1.0f, 0.0f, 0.0f}, simMs_);
        return std::string("webfell: the tree ") + (fell ? "FALLS" : "STANDS") + " (" + std::to_string(int(std::sqrt(bd))) + " m from the web)";
    }
    if (verb == "webgo") {
        if (!clip_.ok) return "webgo: the streamed map only";
        int nth = 0;
        float back = 4.0f;
        std::sscanf(arg.c_str(), "%d %f", &nth, &back);
        std::vector<TreeStream::Web> wv;
        trees_.websNear(clip_.originX + double(player_.pos.x), clip_.originZ + double(player_.pos.z), 300.0f, clip_.originX,
                        clip_.originZ, &wv);
        if (wv.empty()) return "webgo: no webs within 300 m (/world trees mushrooms?)";
        static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
        auto hub = [&](const TreeStream::Web &w) {   // the orb's middle, in its plane (webModel: the hub is the box's middle)
            const float c = kC[w.turn & 3], s = kS[w.turn & 3], u = 0.5f * w.w, t = 0.5f * w.d;
            return Vec3(w.x + c * u + s * t, w.y + 0.5f * w.h, w.z - s * u + c * t);
        };
        const Vec3 me = player_.pos;
        std::sort(wv.begin(), wv.end(), [&](const TreeStream::Web &a, const TreeStream::Web &b) {
            const Vec3 ha = hub(a), hb = hub(b);
            return (ha.x - me.x) * (ha.x - me.x) + (ha.z - me.z) * (ha.z - me.z) < (hb.x - me.x) * (hb.x - me.x) + (hb.z - me.z) * (hb.z - me.z);
        });
        const TreeStream::Web &w = wv[size_t(std::clamp(nth, 0, int(wv.size()) - 1))];
        const Vec3 h = hub(w);
        const float s = kS[w.turn & 3], c = kC[w.turn & 3];   // its face: the model's +z, (s, c)
        player_.placeOnGround(walkWorld(), h.x + back * s, h.z + back * c);
        pos_ = player_.eyePosition();
        const float dx = h.x - pos_.x, dz = h.z - pos_.z;
        yaw_ = std::atan2(dx, -dz) * 57.2957795f;
        pitch_ = std::atan2(h.y - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
        char buf[200];
        std::snprintf(buf, sizeof buf, "webgo: web %d of %zu at local (%.1f, %.1f, %.1f), turn %d, %d silk", nth, wv.size(), double(h.x),
                      double(h.y), double(h.z), int(w.turn), w.silk);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // /where: the player's feet against every ground under them -- the drawn texel, the walk's top, the bare ground, a
    // boulder's top and ground line, the outcrop raise, the edit store -- at the feet's 10 cm column
    if (verb == "where") {
        if (!clip_.ok) return "where: the streamed map only";
        const int i = int(std::floor(player_.pos.x / VOXEL_M)), j = int(std::floor(player_.pos.z / VOXEL_M));
        const int64_t ci = std::llround(clip_.originX / VOXEL_M) + i, cj = std::llround(clip_.originZ / VOXEL_M) + j;
        uint32_t tv = 0;
        const bool have = clip_.texel0(ci, cj, &tv);
        const double wx = clip_.originX + double(player_.pos.x), wz = clip_.originZ + double(player_.pos.z);
        const int rt = trees_.ok ? trees_.rockTopVox(wx, wz) : INT_MIN, rb = trees_.ok ? trees_.rockBaseVox(wx, wz) : INT_MAX;
        const WalkWorld ww = walkWorld();
        char buf[320];
        std::snprintf(buf, sizeof buf, "where: local (%.2f, %.2f) feet %.2f (datum %.2f) | drawn %s%.2f | walk %.2f | bare %.2f | walkGround %.2f | "
                      "boulder top %s base %s | on ground %d",
                      double(player_.pos.x), double(player_.pos.z), double(player_.pos.y), double(clip_.datumY), have ? "" : "(off) ",
                      double(clip_.datumY + float(tv & 0xFFFFu) * VOXEL_M), double(clip_.topAt(player_.pos.x, player_.pos.z)),
                      double(clip_.datumY + float(clip_.bareTopVox(i, j) + 1) * VOXEL_M), double(walkGroundM(ww, player_.pos.x, player_.pos.z)),
                      rt == INT_MIN ? "none" : std::to_string(clip_.datumY + float(rt) * VOXEL_M).c_str(),
                      rb == INT_MAX ? "none" : std::to_string(clip_.datumY + float(rb) * VOXEL_M).c_str(), player_.onGround ? 1 : 0);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // /fallprobe [m]: every 10 cm column within m (12) of the player -- the ground the GPU DRAWS there (level 0's texel,
    // ClipGround::texel0) against the ground the walk STANDS on (topVox): where the walk is lower, you sink through what
    // you see (user 2026-10-13: "still falling through the terrain. at coords -426 1201 625")
    if (verb == "fallprobe") {
        if (!clip_.ok) return "fallprobe: the streamed map only";
        const float R = arg.empty() ? 12.0f : std::max(1.0f, float(std::atof(arg.c_str())));
        const int64_t oi = std::llround(clip_.originX / VOXEL_M), oj = std::llround(clip_.originZ / VOXEL_M);
        const int pi = int(std::floor(player_.pos.x / VOXEL_M)), pj = int(std::floor(player_.pos.z / VOXEL_M)), rv = int(R / VOXEL_M);
        int n = 0, miss = 0, under = 0, deep = 0, worst = 0, wi = 0, wj = 0, wSeen = 0, wWalk = 0;
        for (int dj = -rv; dj <= rv; ++dj)
            for (int di = -rv; di <= rv; ++di) {
                if (di * di + dj * dj > rv * rv) continue;
                uint32_t tv = 0;
                if (!clip_.texel0(oi + pi + di, oj + pj + dj, &tv)) { ++miss; continue; }
                if (ClipGround::texelWater(tv) > 0) continue;   // (a lake: the walk swims)
                ++n;
                const int seen = int(tv & 0xFFFFu), walk = clip_.topVox(pi + di, pj + dj) + 1;
                const int d = seen - walk;
                if (d > 1) ++under;
                if (d > 5) ++deep;
                if (d > worst) worst = d, wi = pi + di, wj = pj + dj, wSeen = seen, wWalk = walk;
            }
        char buf[260];
        std::snprintf(buf, sizeof buf, "fallprobe: %d columns (%d off level 0), %d with the walk under the drawn ground > 10 cm, %d > 50 cm; "
                      "worst %.1f m at local (%.1f, %.1f): drawn %d, walk %d (bare %d)", n, miss, under, deep, double(worst) * VOXEL_M,
                      double(wi) * VOXEL_M, double(wj) * VOXEL_M, wSeen, wWalk, clip_.bareTopVox(wi, wj) + 1);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // /sinkprobe [m]: every 20 cm column within m (40) of the player -- where the walk's ground sits UNDER the ground the
    // eye sees (the clip's lump with the boulder's ground-line clamp lifted), how many, how deep, the worst (user
    // 2026-10-13: "as a player, I fell right through the terrain")
    if (verb == "sinkprobe") {
        if (!clip_.ok) return "sinkprobe: the streamed map only";
        const float R = arg.empty() ? 40.0f : std::max(1.0f, float(std::atof(arg.c_str())));
        const auto keep = clip_.walkBaseVox;
        int n = 0, sunk = 0, deep = 0, worst = 0;
        float wx = 0.0f, wz = 0.0f;
        std::vector<int> walk;
        const float px = player_.pos.x, pz = player_.pos.z;
        for (float dz = -R; dz <= R; dz += 0.2f)
            for (float dx = -R; dx <= R; dx += 0.2f) {
                if (dx * dx + dz * dz > R * R) continue;
                walk.push_back(clip_.topVox(int(std::floor((px + dx) / VOXEL_M)), int(std::floor((pz + dz) / VOXEL_M))));
            }
        clip_.walkBaseVox = nullptr;   // (the eye's ground: no ground-line clamp)
        size_t k = 0;
        for (float dz = -R; dz <= R; dz += 0.2f)
            for (float dx = -R; dx <= R; dx += 0.2f) {
                if (dx * dx + dz * dz > R * R) continue;
                const int eye = clip_.topVox(int(std::floor((px + dx) / VOXEL_M)), int(std::floor((pz + dz) / VOXEL_M)));
                const int d = eye - walk[k++];
                ++n;
                if (d > 1) ++sunk;
                if (d > 5) ++deep;
                if (d > worst) worst = d, wx = px + dx, wz = pz + dz;
            }
        clip_.walkBaseVox = keep;
        char buf[200];
        std::snprintf(buf, sizeof buf, "sinkprobe: %d columns, %d with the walk under the seen ground (> 10 cm), %d over 50 cm, worst %.1f m at world (%.1f, %.1f)",
                      n, sunk, deep, double(worst) * VOXEL_M, double(wx) + clip_.originX, double(wz) + clip_.originZ);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // /rockcut: the nearest boulder 1.2 m+ tall sawn through level at 60% of its height (the fist's carve, ray after
    // ray across it), then the swing's own fell question (World::fellTree); `/rockcut report`: each loose body near it --
    // height, tilt off upright, voxels inside the rock (user 2026-10-13: "when cutting a rock in half, it tilts over ...
    // have it obey physics")
    // /picktest (2026-10-18): the ground on a 1 m grid within 40 m, each spot's material as the swing reads it (clipSpoil,
    // a voxel under the top), and whether the pick takes it (toolTakes Stone on a ground swing) -- a census by material
    if (verb == "picktest") {
        if (!clip_.ok) return "picktest: the streamed map only";
        std::map<int, std::pair<int, int>> byMat;   // material -> (spots, taken by the pick)
        for (int a = -40; a <= 40; ++a)
            for (int b = -40; b <= 40; ++b) {
                const float x = player_.pos.x + float(a), z = player_.pos.z + float(b);
                const float top = clip_.topAt(x, z);
                if (top < -1e29f) continue;
                std::vector<uint8_t> probe;
                int pn = 0;
                Vec3 pa{0.0f, 0.0f, 0.0f};
                const uint8_t m = clipSpoil(clip_, Vec3(x, top - 0.5f * ClipGround::kCell0, z), 0, &probe, &pn, &pa);
                Swing s;
                s.hit = true, s.kind = Swing::Ground, s.material = m;
                auto &e = byMat[int(m)];
                ++e.first;
                if (toolTakes(Takes::Stone, s)) ++e.second;
            }
        // ...and the photograph's 8 colours, with how much SOIL / LITTER ground wears each (the grey "stone" the eye sees
        // on a bare granite slope can be soil wearing a grey photograph)
        {
            int byPhoto[2][8] = {};
            for (int a = -40; a <= 40; ++a)
                for (int b = -40; b <= 40; ++b) {
                    const float x = player_.pos.x + float(a), z = player_.pos.z + float(b);
                    const int64_t ci = std::llround(clip_.originX / VOXEL_M) + int64_t(std::floor(x / VOXEL_M));
                    const int64_t cj = std::llround(clip_.originZ / VOXEL_M) + int64_t(std::floor(z / VOXEL_M));
                    uint32_t v = 0;
                    if (!clip_.texel0(ci, cj, &v) || ClipGround::texelWet(v) || ClipGround::texelCanopyCol(v)) continue;
                    const uint32_t fam = (v >> 19) & 7u;
                    if (fam == ClipGround::Soil) ++byPhoto[0][v >> 29];
                    else if (fam == ClipGround::Litter) ++byPhoto[1][v >> 29];
                }
            std::string pal = "picktest photo:";
            for (int q = 0; q < std::min(8, clip_.rampCount); ++q)
                pal += " [" + std::to_string(q) + "] " + std::to_string(clip_.ramp[q * 3]) + "," + std::to_string(clip_.ramp[q * 3 + 1]) + "," +
                       std::to_string(clip_.ramp[q * 3 + 2]) + " soil " + std::to_string(byPhoto[0][q]) + " litter " + std::to_string(byPhoto[1][q]);
            std::printf("v2: %s\n", pal.c_str());
        }
        // ...and how much STONE has a body's floor (bareTopVox: under a boulder, its ground line) below the drawn top
        // (topVox) -- a chunk dug there falls to the lower one, through the stone the eye sees
        {
            int stone = 0, sunk = 0, worst = 0;
            for (int a = -40; a <= 40; ++a)
                for (int b = -40; b <= 40; ++b) {
                    const float x = player_.pos.x + float(a), z = player_.pos.z + float(b);
                    const float top = clip_.topAt(x, z);
                    if (top < -1e29f) continue;
                    std::vector<uint8_t> probe;
                    int pn = 0;
                    Vec3 pa{0.0f, 0.0f, 0.0f};
                    if (!isStoneMat(clipSpoil(clip_, Vec3(x, top - 0.5f * ClipGround::kCell0, z), 0, &probe, &pn, &pa))) continue;
                    ++stone;
                    const int i = int(std::floor(x / VOXEL_M)), j = int(std::floor(z / VOXEL_M));
                    const int d = clip_.topVox(i, j) - clip_.bareTopVox(i, j);
                    if (d > 1) ++sunk, worst = std::max(worst, d);
                }
            std::printf("v2: picktest floors: %d stone spots, %d with a body's floor under the drawn top (worst %d voxels)%c", stone, sunk, worst, 10);
        }
        std::string out = "picktest:";
        for (const auto &kv : byMat)
            out += " mat " + std::to_string(kv.first) + " " + std::to_string(kv.second.second) + "/" + std::to_string(kv.second.first);
        std::printf("v2: %s\n", out.c_str());
        std::fflush(stdout);
        return out;
    }
    // /stonego (2026-10-18): the stone pick in hand, stood 1.3 m off the nearest STONE ground within 60 m and looking at
    // it (run with --swing-hold: the real swing digs there); `/stonego report`: every body within 4 m of that spot --
    // its middle against the ground top there (BELOW = fell through)
    if (verb == "stonego") {
        if (!clip_.ok) return "stonego: the streamed map only";
        static Vec3 spot{0.0f, 0.0f, 0.0f};
        static bool have = false;
        if (arg == "report") {
            if (!have) return "stonego: no spot yet";
            int n = 0, below = 0, vox = 0;
            float worst = 0.0f;
            for (int s = 0; s < kDebrisInstances; ++s) {
                Vec3 p{0, 0, 0};
                float q[4] = {0, 0, 0, 1};
                if (!world_.debrisPose(s, &p, q)) continue;
                if (std::fabs(p.x - spot.x) > 4.0f || std::fabs(p.z - spot.z) > 4.0f) continue;
                ++n;
                vox += world_.debrisVoxels(s);
                const float top = clip_.topAt(p.x, p.z);
                const float under = top - p.y;   // > 0: its middle is under the ground's top
                if (under > 0.15f) ++below;
                worst = std::max(worst, under);
            }
            // ...and EVERY body, wherever it went (a chunk that dropped through leaves the 4 m box at once): how many, how
            // many under the ground at their own column, the lowest under the spot, and the stone the memory holds
            int all = 0, allUnder = 0;
            float lowest = 0.0f;
            for (int s = 0; s < kDebrisInstances; ++s) {
                Vec3 p{0, 0, 0};
                float q[4] = {0, 0, 0, 1};
                if (!world_.debrisPose(s, &p, q)) continue;
                ++all;
                // each one near the spot: its window, and its middle over the bodies' floor at its column
                if (std::fabs(p.x - spot.x) < 6.0f && std::fabs(p.z - spot.z) < 6.0f) {
                    const int bi = int(std::floor(p.x / VOXEL_M)), bj = int(std::floor(p.z / VOXEL_M));
                    std::printf("  chip     slot %d window %d half %.2f m, middle %.2f m over the bodies' floor (drawn top %.2f over)%c", s,
                                world_.debrisWindow(s), double(world_.debrisHalfM(s)),
                                double(p.y - float(clip_.bareTopVox(bi, bj) + 1) * VOXEL_M - clip_.datumY),
                                double(p.y - clip_.topAt(p.x, p.z)), 10);
                }
                const float top = clip_.topAt(p.x, p.z);
                if (top > -1e29f && top - p.y > 0.15f) ++allUnder;
                lowest = std::min(lowest, p.y - spot.y);
            }
            char buf[300];
            std::snprintf(buf, sizeof buf, "stonego report: %d body(ies), %d voxels, %d with the middle under the ground (worst %.2f m under) | "
                          "ALL %d bodies, %d under, lowest %.2f m below the spot | stone %llu", n, vox, below, double(worst), all, allUnder,
                          double(lowest), static_cast<unsigned long long>(world_.voxMem(kVkStone)));
            std::printf("v2: %s\n", buf);
            std::fflush(stdout);
            return buf;
        }
        float bd = 1e30f;
        for (int a = -60; a <= 60; ++a)
            for (int b = -60; b <= 60; ++b) {
                const float x = player_.pos.x + float(a), z = player_.pos.z + float(b);
                const float top = clip_.topAt(x, z);
                if (top < -1e29f) continue;
                std::vector<uint8_t> probe;
                int pn = 0;
                Vec3 pa{0.0f, 0.0f, 0.0f};
                if (!isStoneMat(clipSpoil(clip_, Vec3(x, top - 0.5f * ClipGround::kCell0, z), 0, &probe, &pn, &pa))) continue;
                // `/stonego steep`: the steepest stone face instead of the nearest stone (the rock family IS the slopes)
                float d = float(a * a + b * b);
                if (arg == "lump") {   // stone on a lidar boulder's LUMP: a body's floor under the drawn top
                    const int i = int(std::floor(x / VOXEL_M)), j = int(std::floor(z / VOXEL_M));
                    if (clip_.topVox(i, j) - clip_.bareTopVox(i, j) <= 1) continue;
                }
                if (arg == "down") {   // the spot with the most stone round it (2 m): a hole that can keep going
                    int around = 0;
                    for (int u = -2; u <= 2; ++u)
                        for (int w = -2; w <= 2; ++w) {
                            const float tx = x + 0.5f * float(u), tz = z + 0.5f * float(w), tt = clip_.topAt(tx, tz);
                            if (tt > -1e29f && isStoneMat(clipSpoil(clip_, Vec3(tx, tt - 0.5f * ClipGround::kCell0, tz), 0, &probe, &pn, &pa))) ++around;
                        }
                    d = -float(around) * 10000.0f + d;
                }
                if (arg == "steep") {
                    const float gx = clip_.topAt(x + 1.0f, z) - clip_.topAt(x - 1.0f, z), gz = clip_.topAt(x, z + 1.0f) - clip_.topAt(x, z - 1.0f);
                    d = -(gx * gx + gz * gz);
                }
                if (d < bd) bd = d, spot = Vec3(x, top, z);
            }
        if (bd > 1e29f) return "stonego: no stone ground within 60 m";
        if (arg == "steep") std::printf("v2: stonego: steepest face, rise %.2f m over 2 m%c", double(std::sqrt(-bd)), 10);
        have = true;
        for (int i = 0; i < held_.count(); ++i)
            if (std::string(held_.tool(i).name) == "stone pick") {
                held_.give(i);
                held_.select(i);
                break;
            }
        // `/stonego down`: stood ON it, looking straight down -- each blow deepens the same hole
        const bool down = arg == "down";
        const float sx = spot.x + (down ? 0.0f : 1.3f), sz = spot.z;
        player_.pos = Vec3(sx, std::max(clip_.topAt(sx, sz), spot.y), sz);
        player_.vy = 0.0f;
        pos_ = player_.eyePosition();
        const Vec3 d = normalize(Vec3(spot.x, spot.y - 0.05f, spot.z) - player_.eyePosition());
        yaw_ = std::atan2(d.x, -d.z) * 180.0f / PI;
        if (yaw_ < 0.0f) yaw_ += 360.0f;
        pitch_ = std::asin(std::clamp(d.y, -1.0f, 1.0f)) * 180.0f / PI;
        if (down) pitch_ = -80.0f;
        char buf[160];
        std::snprintf(buf, sizeof buf, "stonego: at stone (%.1f, %.2f, %.1f), holding %s", double(spot.x), double(spot.y), double(spot.z),
                      held_.tool(held_.selected()).name);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    if (verb == "rockcut") {
        if (!clip_.ok) return "rockcut: the streamed map only";
        static Solid cutRock;
        static bool have = false;
        char buf[220];
        // `/rockcut report`: every body near it in one line -- how many, how many asleep or frozen, the fastest, the
        // voxels inside the rock -- and the biggest by itself; `/rockcut report full` also what each big one touches
        if (arg == "report" || arg == "report full") {
            if (!have) return "rockcut: nothing cut";
            const bool full = arg == "report full";
            int n = 0, asleep = 0, frozen = 0, inRock = 0, vox = 0, big = -1, bigN = 0;
            float fastest = 0.0f;
            for (int s = 0; s < kDebrisInstances; ++s) {
                Vec3 p{0, 0, 0};
                float q[4] = {0, 0, 0, 1};
                if (!world_.debrisPose(s, &p, q)) continue;
                if (std::fabs(p.x - cutRock.cx) > cutRock.hx + 3.0f || std::fabs(p.z - cutRock.cz) > cutRock.hz + 3.0f) continue;
                int total = 0;
                inRock += world_.debrisInRock(s, cutRock, &total);
                vox += total;
                ++n;
                const int body = world_.debrisBody(s);
                const int st = physics_.stateOf(body);
                if (st >= 0 && (st & 1)) ++asleep;
                if (st >= 0 && (st & 2)) ++frozen;
                Vec3 lv{0, 0, 0}, av{0, 0, 0};
                if (st >= 0 && !(st & 2) && physics_.velocityOf(body, &lv, &av))
                    fastest = std::max(fastest, std::sqrt(lv.x * lv.x + lv.y * lv.y + lv.z * lv.z) + std::sqrt(av.x * av.x + av.y * av.y + av.z * av.z));
                if (total > bigN) bigN = total, big = s;
                if (full && total >= 50) physics_.printTouching(body, 0.02f, 6);
            }
            if (big >= 0) {
                Vec3 p{0, 0, 0};
                float q[4] = {0, 0, 0, 1};
                world_.debrisPose(big, &p, q);
                const float tilt = std::acos(std::clamp(1.0f - 2.0f * (q[0] * q[0] + q[2] * q[2]), -1.0f, 1.0f)) * 57.2957795f;
                std::printf("  rockcut  biggest: body %d, %d voxels, centre y %.2f (rock %.2f..%.2f), tilt %.1f deg, state %d%c", big, bigN,
                            double(p.y), double(cutRock.baseY), double(cutRock.top), double(tilt), physics_.stateOf(world_.debrisBody(big)), 10);
            }
            std::snprintf(buf, sizeof buf,
                          "rockcut report: %d body(ies), %d voxels -- %d asleep, %d frozen, fastest %.2f (m/s + rad/s), %d voxels inside the rock",
                          n, vox, asleep, frozen, double(fastest), inRock);
            std::printf("v2: %s%c", buf, 10);
            std::fflush(stdout);
            return buf;
        }
        std::vector<Solid> wide;
        trees_.rocksNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, 400.0f, clip_.originX, clip_.originZ,
                         clip_.datumY, &wide);
        // `/rockcut [n]`: the n'th nearest (0 the nearest) -- each cut leaves the rock worked, so a run can saw several
        std::vector<std::pair<float, const Solid *>> tall;
        for (const Solid &r : wide)
            if (r.top - r.baseY >= 1.2f)
                tall.push_back({(r.cx - player_.pos.x) * (r.cx - player_.pos.x) + (r.cz - player_.pos.z) * (r.cz - player_.pos.z), &r});
        std::sort(tall.begin(), tall.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        // `/rockcut go [n]` only walks there (the walk's boulder snapshot follows the eye a frame later -- a cut in
        // the same frame as a 100 m jump is one no player can make); `/rockcut` then saws the nearest
        const bool goOnly = arg.rfind("go", 0) == 0;
        const std::string nArg = goOnly ? (arg.size() > 3 ? arg.substr(3) : std::string()) : arg;
        const size_t nth = nArg.empty() ? 0 : size_t(std::max(0, std::atoi(nArg.c_str())));
        if (nth >= tall.size()) return "rockcut: no such boulder 1.2 m tall within 400 m";
        if (goOnly) {
            const Solid &g = *tall[nth].second;
            player_.placeOnGround(walkWorld(), g.cx + g.hx + 3.0f, g.cz);
            pos_ = player_.eyePosition();
            return "rockcut: standing by it";
        }
        cutRock = *tall[nth].second;
        have = true;
        const Solid r = cutRock;
        player_.placeOnGround(walkWorld(), r.cx + r.hx + 3.0f, r.cz);
        pos_ = player_.eyePosition();
        const float cutY = r.baseY + 0.6f * (r.top - r.baseY);
        int bites = 0;
        // THE SAW: two rows at the cut taken out whole (World::sawStreamSolid) -- the fist's bites from outside would
        // do the same over a hundred blows; this is the physics after it that is under test
        const int row = int(std::floor((cutY - r.baseY) / VOXEL_M));
        bites = world_.sawStreamSolid(r, row, row + 1);
        // the three grounds across it, along x through its middle: the walk's, a body's, the boulder's ground line
        for (float ox = -r.hx - 0.6f; ox <= r.hx + 0.61f; ox += 0.4f) {
            const float x = r.cx + ox, z = r.cz;
            const int i = int(std::floor(x / VOXEL_M)), jz = int(std::floor(z / VOXEL_M));
            const int base = trees_.rockBaseVox(clip_.originX + double(x), clip_.originZ + double(z));
            std::printf("  rockcut  x %+.1f: walk %.2f  body %.2f  ground line %s%c", double(ox),
                        double(clip_.datumY + float(clip_.topVox(i, jz) + 1) * VOXEL_M),
                        double(clip_.datumY + float(clip_.bareTopVox(i, jz) + 1) * VOXEL_M),
                        base == INT_MAX ? "none" : std::to_string(clip_.datumY + float(base) * VOXEL_M).c_str(), 10);
        }
        const bool fell = world_.fellTree(physics_, r, Vec3{-1.0f, 0.0f, 0.0f}, simMs_);
        // ...and steps back out of the pieces' reach (kFellLootReachM), to watch them come apart and settle
        player_.placeOnGround(walkWorld(), r.cx + r.hx + 8.0f, r.cz);
        pos_ = player_.eyePosition();
        std::snprintf(buf, sizeof buf, "rockcut: a %.1f x %.1f m boulder %.1f m tall, sawn at %.2f m (%d voxels out) -- %s", double(2 * r.hx),
                      double(2 * r.hz), double(r.top - r.baseY), double(cutY - r.baseY), bites,
                      fell ? "it came loose" : "it STANDS");
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    if (verb == "chiptest") {
        if (!clip_.ok) return "chiptest: the streamed map only";
        struct Chip {
            int slot;
            Solid rock;
            Vec3 at;
            bool side;
        };
        static std::vector<Chip> chips;
        char buf[200];
        if (arg == "report") {
            int on = 0, through = 0, gone = 0;
            for (const Chip &c : chips) {
                Vec3 p{0, 0, 0};
                float q[4] = {0, 0, 0, 1};
                if (!world_.debrisPose(c.slot, &p, q)) { ++gone; continue; }
                // how much of it lies INSIDE the stone (fallen into it, or through it); a chip resting in its own
                // bite, or on the rock, or off it on the ground, has (next to) none in it
                int total = 0;
                const int in = world_.debrisInRock(c.slot, c.rock, &total);
                // ...AND UNDER THE GROUND (2026-10-19, bushes + mushrooms: "the chunks are falling through again"): voxels
                // whose centre is over a voxel below the bodies' ground at their own column
                const World::Sink sk = world_.debrisSink(c.slot, [&](float x, float z) {
                    const int i = int(std::floor(x / VOXEL_M)), j = int(std::floor(z / VOXEL_M));
                    const auto &top = world_.terrain.bodyGroundTopVox ? world_.terrain.bodyGroundTopVox : world_.terrain.groundTopVox;
                    return top ? float(top(i, j) + 1) * VOXEL_M - VOXEL_M : -1e9f;
                });
                const bool fell = total > 0 && (in * 4 > total || sk.under * 4 > sk.solid);
                if (!c.rock.standable && (c.side || c.rock.toolOnly)) {   // a plant or a tree (once): still swaying, on its own carved kit?
                    bool own = false;
                    const bool open = trees_.plantKitOpen(int(c.rock.decorSlot), &own);
                    std::printf("  chiptest plant slot %d: %s%c", int(c.rock.decorSlot), open ? (own ? "SWAYING (its own carved kit)" : "swaying (the kind's kit)") : "STILL (no kit open)", 10);
                }
                (fell ? through : on) += 1;
                std::printf("  chiptest chip %d (%s): born y %.2f, lies y %.2f, moved %.2f m -- rock %.2f..%.2f -- %d of %d voxels "
                            "inside the %s, %d of %d under the ground (worst %.2f m): %s%c",
                            c.slot, c.side ? "side" : "top", double(c.at.y), double(p.y),
                            double(sqrtf((p.x - c.at.x) * (p.x - c.at.x) + (p.y - c.at.y) * (p.y - c.at.y) + (p.z - c.at.z) * (p.z - c.at.z))),
                            double(c.rock.baseY), double(c.rock.top), in, total, c.rock.standable ? "stone" : "plant", sk.under, sk.solid,
                            double(sk.worst), fell ? "FELL THROUGH" : "ok", 10);
            }
            std::snprintf(buf, sizeof buf, "chiptest: %zu chips -- %d ok, %d FELL THROUGH, %d gone", chips.size(),
                          on, through, gone);
            std::printf("v2: %s\n", buf);
            std::fflush(stdout);
            return buf;
        }
        // `/chiptest face`: just stand 0.9 m off the nearest tall boulder (within 400 m), facing its middle at chest
        // height -- for --swing-hold, the REAL swing landing on it (user 2026-10-13: "sometimes right as I punch a rock
        // with my fist, the game freezes/hitches really bad")
        if (arg == "face") {
            const auto fT0 = std::chrono::steady_clock::now();
            std::vector<Solid> wide;
            trees_.rocksNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, 400.0f, clip_.originX,
                             clip_.originZ, clip_.datumY, &wide);
            const Solid *best = nullptr;
            float bd = 1e30f;
            for (const Solid &r : wide) {
                const float d = (r.cx - player_.pos.x) * (r.cx - player_.pos.x) + (r.cz - player_.pos.z) * (r.cz - player_.pos.z);
                if (r.top - r.baseY >= 1.2f && d < bd) bd = d, best = &r;
            }
            if (!best) return "chiptest face: no boulder 1.2 m tall within 400 m";
            const Solid r = *best;
            player_.placeOnGround(walkWorld(), r.cx + r.hx + 0.9f, r.cz);
            pos_ = player_.eyePosition();
            const float dx = r.cx - pos_.x, dz = r.cz - pos_.z, aimY = std::min(pos_.y - 0.2f, r.top - 0.3f);
            yaw_ = std::atan2(dx, -dz) * 57.2957795f;
            pitch_ = std::atan2(aimY - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
            std::snprintf(buf, sizeof buf, "chiptest face: at a %.1f x %.1f m boulder, %.1f m tall, kind %d (%.0f ms)", double(2 * r.hx),
                          double(2 * r.hz), double(r.top - r.baseY), int(r.modelIndex),
                          std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - fT0).count());
            std::printf("v2: %s\n", buf);
            std::fflush(stdout);
            return buf;
        }
        constexpr int kHandR = 2;   // app_capture's kHandRadiusVox
        chips.clear();
        // `/chiptest shrub` | `/chiptest mush`: the same fist on the BUSHES or the MUSHROOMS (user 2026-10-19: "all the fixes
        // that you made on chunking on the terrain stone, I need you to make for the bushes, and mushrooms. the chunks are
        // falling through again") -- up to 8 of the nearest within 400 m, top and side, chips as the swing makes them
        // `/chiptest tree`: the fist on the nearest streamed trees -- the trunk at the chest and the crown 70% up (user
        // 2026-10-19: "fix the trees too" / "hitting a pine sapling tree completely froze it") -- then the report says
        // whether each still sways on its own carved kit
        if (arg == "tree") {
            std::vector<Solid> trunks;
            trees_.trunksNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, 40.0f, clip_.originX, clip_.originZ,
                              clip_.datumY, &trunks);
            const Vec3 me = player_.pos;
            std::sort(trunks.begin(), trunks.end(), [&](const Solid &a, const Solid &b) {
                return (a.cx - me.x) * (a.cx - me.x) + (a.cz - me.z) * (a.cz - me.z) < (b.cx - me.x) * (b.cx - me.x) + (b.cz - me.z) * (b.cz - me.z);
            });
            int hit = 0;
            for (const Solid &t0 : trunks) {
                if (hit >= 8) break;
                if (t0.ownerChunk != World::kStreamTreeOwner) continue;
                ++hit;
                for (int crown = 0; crown < 2; ++crown) {
                    Solid so = t0;
                    world_.decorateSwingTree(so);
                    player_.placeOnGround(walkWorld(), so.cx + so.hx + (crown ? 3.0f : 1.0f), so.cz);
                    pos_ = player_.eyePosition();
                    const float aimY = crown ? so.baseY + 0.7f * (so.top - so.baseY) : pos_.y - 0.3f;
                    const float dx = so.cx - pos_.x, dz = so.cz - pos_.z;
                    yaw_ = std::atan2(dx, -dz) * 57.2957795f;
                    pitch_ = std::atan2(aimY - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
                    std::vector<uint8_t> vol;
                    int vn = 0;
                    Vec3 at{0, 0, 0};
                    float yawS = 0.0f;
                    if (!world_.carveModel(so, pos_, forward(), 40.0f, kHandR, &vol, &vn, &at, &yawS) || vn <= 0) continue;
                    const int slot = world_.spawnDebris(physics_, vol, vn, at, Vec3{0, 0, 0}, Vec3{0, 0, 0}, simMs_, yawS, &so,
                                                        uint8_t(kDebrisWood), kAbsorbNever);
                    if (slot >= 0) chips.push_back({slot, t0, at, crown != 0});
                }
                std::printf("  chiptest tree slot %d: %.1f m tall, kind %d%c", int(t0.decorSlot), double(t0.top - t0.baseY), int(t0.modelIndex), 10);
            }
            player_.placeOnGround(walkWorld(), me.x, me.z);
            pos_ = player_.eyePosition();
            std::snprintf(buf, sizeof buf, "chiptest tree: %zu chips off %d trees -- /chiptest report", chips.size(), hit);
            std::printf("v2: %s%c", buf, 10);
            std::fflush(stdout);
            return buf;
        }
        if (arg == "shrub" || arg == "mush") {
            const bool mush = arg == "mush";
            auto pick = [&](const Vec3 &c, float r, std::vector<Solid> *out) {
                std::vector<Solid> all;
                trees_.shrubsNear(clip_.originX + c.x, clip_.originZ + c.z, r, clip_.originX, clip_.originZ, &all);
                for (const Solid &s : all)
                    if (mush ? trees_.isMushroomKind(s.modelIndex) : (!trees_.isMushroomKind(s.modelIndex) && s.top - s.baseY >= 0.5f))
                        out->push_back(s);
            };
            std::vector<Solid> wide, near8;
            pick(player_.pos, 400.0f, &wide);
            if (wide.empty()) return mush ? "chiptest mush: no mushroom within 400 m" : "chiptest shrub: no bush 0.5 m+ within 400 m";
            const Vec3 me = player_.pos;
            auto d2 = [&](const Solid &s) { return (s.cx - me.x) * (s.cx - me.x) + (s.cz - me.z) * (s.cz - me.z); };
            std::sort(wide.begin(), wide.end(), [&](const Solid &a, const Solid &b) { return d2(a) < d2(b); });
            const Vec3 home{wide[0].cx + wide[0].hx + 2.0f, 0.0f, wide[0].cz};
            for (const Solid &s : wide)
                if ((s.cx - home.x) * (s.cx - home.x) + (s.cz - home.z) * (s.cz - home.z) < 30.0f * 30.0f && near8.size() < 8) near8.push_back(s);
            for (const Solid &r0 : near8)
                for (int side = 0; side < 2; ++side) {
                    Solid so = r0;
                    world_.decorateStreamSolid(so);   // a bitten one: its own voxels, as wideWalkWorld hands it
                    const float ext = std::max(so.hx, so.hz);
                    player_.placeOnGround(walkWorld(), so.cx + ext + 0.8f, so.cz);
                    pos_ = player_.eyePosition();
                    if (!side) pos_.y = std::max(pos_.y, so.top + 0.8f);
                    const float aimY = side ? 0.5f * (so.baseY + so.top) : so.top - 0.1f;
                    const float dx = so.cx - pos_.x, dz = so.cz - pos_.z;
                    yaw_ = std::atan2(dx, -dz) * 57.2957795f;
                    pitch_ = std::atan2(aimY - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
                    std::vector<uint8_t> vol;
                    int vn = 0;
                    Vec3 at{0, 0, 0};
                    float yawS = 0.0f;
                    if (!world_.carveModel(so, pos_, forward(), 12.0f, kHandR, &vol, &vn, &at, &yawS) || vn <= 0) continue;
                    const int slot = world_.spawnDebris(physics_, vol, vn, at, Vec3{0, 0, 0}, Vec3{0, 0, 0}, simMs_, yawS, &so,
                                                        uint8_t(mush ? kDebrisSoft : kDebrisWood), kAbsorbNever);
                    if (slot >= 0) {
                        std::printf("  chiptest chip %d (%s) born at %.2f %.2f %.2f off a %s %.2f..%.2f%c", slot, side ? "side" : "top",
                                    double(at.x), double(at.y), double(at.z), mush ? "mushroom" : "bush", double(so.baseY), double(so.top), 10);
                        chips.push_back({slot, r0, at, side != 0});
                    }
                    // ...and what the bite cut FREE (a mushroom's cap off its stem), as the swing sends it
                    const std::vector<uint8_t> *hv = nullptr;
                    int hn = 0;
                    Vec3 hat{0, 0, 0};
                    float hyaw = 0.0f;
                    if (world_.takeHangers(&hv, &hn, &hat, &hyaw))
                        world_.spawnHangerBody(physics_, *hv, hn, hat, hyaw, uint8_t(mush ? kDebrisSoft : kDebrisWood), mush, simMs_,
                                               world_.matBaseOf(so));
                }
            player_.placeOnGround(walkWorld(), home.x, home.z);
            pos_ = player_.eyePosition();
            std::snprintf(buf, sizeof buf, "chiptest %s: %zu chips knocked off %zu -- /chiptest report to see where they lie", arg.c_str(),
                          chips.size(), near8.size());
            std::printf("v2: %s%c", buf, 10);
            std::fflush(stdout);
            return buf;
        }
        // the nearest boulder within 400 m: the test stands there (and stays, so the chips stay near the player)
        Vec3 home = player_.pos;
        std::vector<Solid> rocks;
        {
            std::vector<Solid> wide;
            trees_.rocksNear(clip_.originX + home.x, clip_.originZ + home.z, 400.0f, clip_.originX, clip_.originZ,
                             clip_.datumY, &wide);
            float best = 1e30f;
            for (const Solid &r : wide) {
                const float d = (r.cx - home.x) * (r.cx - home.x) + (r.cz - home.z) * (r.cz - home.z);
                if (r.top - r.baseY >= 0.6f && d < best) best = d, home = Vec3{r.cx + std::max(r.hx, r.hz) + 2.0f, 0.0f, r.cz};
            }
        }
        trees_.rocksNear(clip_.originX + home.x, clip_.originZ + home.z, 30.0f, clip_.originX, clip_.originZ,
                         clip_.datumY, &rocks);
        for (const Solid &r : rocks) {
            if (chips.size() >= 16) break;
            if (r.top - r.baseY < 0.6f) continue;   // a rock tall enough to fall through
            float ax = home.x - r.cx, az = home.z - r.cz;
            const float al = sqrtf(ax * ax + az * az);
            if (al < 1e-3f) ax = 1.0f, az = 0.0f;
            else ax /= al, az /= al;
            const float ext = std::max(r.hx, r.hz);
            for (int side = 0; side < 2; ++side) {   // its top from over it, then its side from where you stand
                player_.placeOnGround(walkWorld(), r.cx + ax * (ext + 1.0f), r.cz + az * (ext + 1.0f));
                pos_ = player_.eyePosition();
                if (!side) pos_.y = std::max(pos_.y, r.top + 1.0f);
                const float aimY = side ? std::min(pos_.y - 0.3f, 0.5f * (r.baseY + r.top) + 0.2f) : r.top - 0.1f;
                const float dx = r.cx - pos_.x, dz = r.cz - pos_.z;
                yaw_ = std::atan2(dx, -dz) * 57.2957795f;
                pitch_ = std::atan2(aimY - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
                Solid so = r;
                std::vector<uint8_t> vol;
                int vn = 0;
                Vec3 at{0, 0, 0};
                float yawS = 0.0f;
                if (!world_.carveModel(so, pos_, forward(), 12.0f, kHandR, &vol, &vn, &at, &yawS) || vn <= 0) continue;
                const int slot = world_.spawnDebris(physics_, vol, vn, at, Vec3{0, 0, 0}, Vec3{0, 0, 0}, simMs_, yawS, &so,
                                                    uint8_t(kDebrisStone), kAbsorbNever);
                if (slot >= 0) {
                    int tot = 0;
                    const int in0 = world_.debrisInRock(slot, r, &tot);   // at birth: in its own bite, none
                    std::printf("  chiptest chip %d (%s) born: %d of %d voxels inside the stone (turn %d)%c", slot,
                                side ? "side" : "top", in0, tot, int(r.yaw & 3), 10);
                    chips.push_back({slot, r, at, side != 0});
                }
            }
        }
        player_.placeOnGround(walkWorld(), home.x, home.z);
        pos_ = player_.eyePosition();
        std::snprintf(buf, sizeof buf, "chiptest: %zu chips knocked off %zu rocks -- /chiptest report to see where they lie",
                      chips.size(), rocks.size());
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    // THE AXE ON EVERY TREE NEARBY (2026-10-12, user: "the axe is not working consistently on every tree"): each
    // streamed trunk within 30 m, up to 60 -- you stood 1.2 m off it facing its middle at chest height, one swing, one
    // carve -- and a line for every tree it fails on: what the trunk was, what the swing struck, what the carve said
    // `/axetest hand`: the bare fist's bite (2 voxels) in place of the axe's (user 2026-10-13: "when I went to hit smaller
    // trees with the fist, it did not register")
    if (verb == "axetest") {
        if (!clip_.ok) return "axetest: the streamed map only";
        // `/axetest shrub`: the fist on every streamed shrub instead (they are bushes to the swing -- shrubsNear)
        const bool shrubs = arg == "shrub";
        // `/axetest crown`: the fist at each tree's CROWN, 60% up it from 3 m off (user 2026-10-13: "this tree for example
        // could not be hit with the fist" -- the crosshair on the boughs, high up)
        const bool crown = arg == "crown";
        const bool fist = arg == "hand" || shrubs || crown;
        const int biteVox = fist ? 2 : kDigRadiusVox;
        std::vector<Solid> trunks;
        if (shrubs)
            trees_.shrubsNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, 30.0f, clip_.originX, clip_.originZ, &trunks);
        else
            trees_.trunksNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, 30.0f, clip_.originX,
                              clip_.originZ, clip_.datumY, &trunks);
        const Vec3 home = player_.pos;
        int n = 0, notTree = 0, missed = 0, notTrunk = 0, noCarve = 0, ok = 0;
        for (const Solid &t : trunks) {
            if (n >= 60) break;
            ++n;
            const bool fellable = t.ownerChunk == World::kStreamTreeOwner;
            if (!fellable) {
                ++notTree;
                std::printf("  axetest  tree %2d at (%.1f, %.1f) r %.2f top %.1f: NOT A TREE TO THE AXE (no handle)\n", n,
                            double(t.cx), double(t.cz), double(t.hx), double(t.top));
                continue;
            }
            float ax = home.x - t.cx, az = home.z - t.cz;
            const float al = sqrtf(ax * ax + az * az);
            if (al < 1e-3f) ax = 1.0f, az = 0.0f;
            else ax /= al, az /= al;
            const float stand = crown ? 3.0f : t.hx + 1.2f;
            player_.placeOnGround(walkWorld(), t.cx + ax * stand, t.cz + az * stand);
            pos_ = player_.eyePosition() - Vec3(0.0f, 0.3f, 0.0f);   // chest height
            const float dx = t.cx - pos_.x, dz = t.cz - pos_.z;
            yaw_ = std::atan2(dx, -dz) * 57.2957795f;
            // aimed at the trunk's middle, as a player looks down at a sapling (no higher than the chest)
            const float base = player_.pos.y, aimY = crown ? t.baseY + 0.6f * float(t.vsy) * VOXEL_M
                                                     : std::min(pos_.y, shrubs ? t.top - 0.1f : 0.5f * (base + t.top));   // (a shrub: its top, the part above the ground)
            pitch_ = std::atan2(aimY - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
            const Swing sw = swingRay((shrubs || crown) ? wideWalkWorld(8.0f) : walkWorld(), pos_, forward());   // (8 m: app_capture's kSwingWorldM)
            if (!sw.hit) {
                ++missed;
                std::printf("  axetest  tree %2d model %d r %.2f: MISSED (nothing in reach)\n", n, int(t.modelIndex), double(t.hx));
                continue;
            }
            if (shrubs && sw.kind != Swing::Trunk) {   // (what the swing's world held of it)
                const WalkWorld ww = wideWalkWorld(8.0f);
                int bushes = 0, mine = -1;
                for (int q = 0; q < ww.solidCount; ++q) {
                    bushes += ww.solids[q].toolOnly ? 1 : 0;
                    if (ww.solids[q].toolOnly && ww.solids[q].decorSlot == t.decorSlot) mine = q;
                }
                std::printf("  axetest  shrub %d: %d bushes in the swing's world, its own %s; eye (%.2f %.2f %.2f) dir (%.2f %.2f %.2f) "
                            "bush c (%.2f %.2f) h (%.2f %.2f) base %.2f top %.2f vol %d%c",
                            n, bushes, mine >= 0 ? "IN" : "MISSING", double(pos_.x), double(pos_.y), double(pos_.z), double(forward().x),
                            double(forward().y), double(forward().z), double(t.cx), double(t.cz), double(t.hx), double(t.hz),
                            double(t.baseY), double(t.top), mine >= 0 && ww.solids[mine].vol ? 1 : 0, 10);
            }
            if (sw.kind != Swing::Trunk) {
                ++notTrunk;
                std::printf("  axetest  tree %2d model %d r %.2f: struck kind %d at %.2f m, not the trunk\n", n,
                            int(t.modelIndex), double(t.hx), int(sw.kind), double(sw.dist));
                continue;
            }
            std::vector<uint8_t> vol;
            int vn = 0;
            Vec3 at{0, 0, 0};
            float yawS = 0.0f;
            if (!world_.carveModel(sw.solid, sw.eye, sw.dir, sw.reach, biteVox, &vol, &vn, &at, &yawS)) {
                ++noCarve;
                std::printf("  axetest  tree %2d model %d r %.2f dist %.2f: struck the trunk, CARVED NOTHING\n", n,
                            int(t.modelIndex), double(t.hx), double(sw.dist));
                continue;
            }
            ++ok;
        }
        player_.placeOnGround(walkWorld(), home.x, home.z);
        char buf[200];
        std::snprintf(buf, sizeof buf, "axetest%s: %d trees -- %d cut, %d not a tree, %d missed, %d struck other, %d no carve",
                      shrubs ? " (fist, shrubs)" : crown ? " (fist, crowns)" : fist ? " (fist)" : "", n, ok, notTree, missed, notTrunk, noCarve);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    if (verb == "pause") {   // the ESC menu, as [ESC] toggles it (a test can drive it with --cmd-at)
        setRoomOpen(!pauseOpen_);
        return pauseOpen_ ? std::string("esc menu open") : std::string("esc menu closed");
    }
    // A KEY, PRESSED (2026-10-18, for "tom was complaining the [E] keybind was not working"): "/press e" hands the
    // key handler the same KeyPressed event a keyboard does -- every gate in onKeyEvent applies (the players' build,
    // the ESC menu, death...), unlike "/craft", which calls the grid straight. A letter or digit only.
    if (verb == "press") {
        const bool esc = arg == "esc", bs = arg == "backslash";
        const bool comma = arg == "comma", period = arg == "period";   // (the deck's trees, 2026-10-23)
        if (!esc && !bs && !comma && !period && (arg.size() != 1 || !std::isalnum(static_cast<unsigned char>(arg[0]))))
            return "press: one letter or digit, esc, backslash, comma or period";
        KeyboardEvent ev{};
        ev.type = KeyboardEvent::Type::KeyPressed;
        ev.key = esc ? Input::Key::Escape : bs ? Input::Key::Backslash : comma ? Input::Key::Comma : period ? Input::Key::Period
                                                                       : Input::Key(uint32_t(std::toupper(static_cast<unsigned char>(arg[0]))));
        const bool taken = onKeyEvent(ev);
        return "press " + arg + (taken ? " (taken)" : "") + " -- crafting grid " + (craftOpen_ ? "open" : "closed") +
               ", esc menu " + (pauseOpen_ ? "open" : "closed") + ", cursor " + (looking_ ? "held" : "free") +
               (quitting_ ? ", QUITTING" : "");
    }
    if (verb == "craft") {   // the crafting grid, as [E] toggles it (a test can drive it with --cmd-at)
        // "/craft make": the item on show made, as a left click makes it -- or refused, red, with what it is short by
        if (arg == "make") return craftMake() ? std::string("craft: made") : std::string("craft: refused");
        // "/craft next" / "/craft prev": the wheel's step through the showcase
        if (arg == "next" || arg == "prev") {
            cycleCraftItem(arg == "next" ? 1 : -1);
            return "craft: " + arg;
        }
        openShowcase(false);   // ([X] since 2026-10-25)
        return craftOpen_ ? std::string("crafting grid open") : std::string("crafting grid closed");
    }
    // "/inventory": [E]'s inventory, as the key opens it (a test's -- see ForestApp::invMode_); "/inventory take" the left click
    if (verb == "inventory") {
        if (arg == "take") {
            invTake();
            return std::string("inventory: take");
        }
        openShowcase(true);
        return craftOpen_ ? std::string("inventory open") : std::string("inventory closed");
    }
    // THE VOXEL MEMORY, by hand (a developer's -- and a test's, with --cmd-at): "/vox <kind> <n>" adds n voxels
    // of a kind (wood leaves stone dirt sand snow plant); "/vox" lists what there is
    if (verb == "vox") {
        std::istringstream in(arg);
        std::string name;
        long long n = 0;
        if (in >> name >> n) {
            for (int k = 0; k < kVoxKinds; ++k)
                if (name == voxKindName(k)) {
                    if (n > 0) world_.giveVox(k, uint64_t(n));
                    return name + " " + std::to_string(world_.voxMem(k));
                }
            return "vox: wood, leaves, stone, dirt, sand, snow or plant";
        }
        std::string said;
        for (int k = 0; k < kVoxKinds; ++k)
            said += std::string(said.empty() ? "" : ", ") + voxKindName(k) + " " + std::to_string(world_.voxMem(k));
        return said;
    }
    // ...and "/craftmake [next|prev]": ENTER on the crafting showcase, or the wheel's step (the test's hand)
    if (verb == "craftmake") {
        if (!craftOpen_) return "craftmake: open the crafting showcase first (/craft)";
        if (arg == "next" || arg == "prev") {
            cycleCraftItem(arg == "next" ? 1 : -1);
            return "showing " + craftWhere();
        }
        // ...and "up|down": SHIFT + the wheel's row step (2026-10-28 -- the empty rows too)
        if (arg == "up" || arg == "down") {
            cycleCraftRow(arg == "up" ? 1 : -1, true);
            return "showing " + craftWhere();
        }
        // ...and "move": [caps] -- lift the item in the middle, or put the lifted one down there (2026-10-28)
        if (arg == "move") {
            craftMoveKey();
            return "move -- showing " + craftWhere();
        }
        return craftMake() ? std::string("craftmake: made it -- it flies into you")   // (see gCraftAbsorb)
                           : std::string("craftmake: refused (not enough bits -- the red flash -- or already owned)");
    }
    if (verb == "where") {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "%.0f, %.0f, %.0f -- the %s wood", pos_.x, pos_.y,
                      pos_.z,
                      world_.terrain.woodName(pos_.x, pos_.z));
        return std::string(buf);
    }
    if (verb == "help") {
        std::string maps;
        for (const World::LevelMap &m : world_.levelMaps())
            maps += (maps.empty() ? "" : ", ") + m.name;
        return std::string("/tp x z  or  /tp x y z   goes to those coordinates\n"
                           "/tp <place|biome|water>   /where   "
                           "ENTER runs and closes   ESC cancels\n") +
               (maps.empty() ? std::string()
                             : "/tp <map> walks you into the arcade: " + maps + "\n") +
               "/tp <animal> takes you to the nearest one:\n" + lifeList("  ", 7) +
               // The crop is found the same way and is not an animal --
               // see lifeList's own note on why it is listed apart.
               "\n/tp <fruit> takes you to the nearest one hanging:\n" +
               lifeList("  ", 7, true);
    }
    // /helicopter (user 2026-11-20: "let me summon it in with /helicopter" + "let me type /helicopter again to remove it"):
    // ForestApp::heliToggle, app_car.cpp. LAST, after every local static: any `if` above runCommand's `chips` (even one
    // with no braces) renumbers its scope and blink refuses the reload ("chips changed type")
    if (verb == "helicopter" || verb == "heli") return gHeliPick = arg, heliToggle();
    // /editor [file] (user 2026-11-22, the editor's new look: "put it on ui.bat as well"): opens the video editor without
    // recording first -- on that file, or else the newest video in recordings/ or the Videos folder (where OBS writes).
    // Here, at the END (the blink rule above)
    if (verb == "editor" || verb == "edit") {
        if (videoEdit_.isOpen()) return std::string("the editor is already open");
        std::string pick = arg;
        if (pick.empty()) {
            std::error_code ec;
            std::filesystem::file_time_type best{};
            std::vector<std::filesystem::path> dirs;
            if (const std::string rd = recordingsDir(); !rd.empty()) dirs.emplace_back(rd);
            if (const char *up = std::getenv("USERPROFILE")) dirs.emplace_back(std::filesystem::path(up) / "Videos");
            for (const auto &d : dirs) {
                for (auto it = std::filesystem::directory_iterator(d, ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
                    std::string ext = it->path().extension().string();
                    for (char &ch : ext) ch = char(std::tolower((unsigned char)ch));
                    if (ext != ".mp4" && ext != ".mkv" && ext != ".mov") continue;
                    std::error_code tec;
                    const auto wt = it->last_write_time(tec);
                    if (tec || !it->is_regular_file(tec)) continue;
                    if (pick.empty() || wt > best) {
                        const auto u8 = it->path().u8string();
                        best = wt, pick.assign(u8.begin(), u8.end());
                    }
                }
                ec.clear();
            }
            if (pick.empty()) return std::string("editor: no video in recordings/ or Videos -- try /editor <file>");
        }
        vb::Take t;
        t.path = pick;
        openVideoEditor(t);
        return videoEdit_.isOpen() ? "editor: " + pick : "editor: could not open " + pick;
    }
    // (HERE AT THE END for blink: its lambdas, placed before /tp, renumbered the local Chip type the running game keeps)
    // /spawn <life> (user 2026-12-08: "implement a new command /spawn (life) that spawns in the life in front of the
    // player. in this case it would be /spawn bunny. If using the command in the snowy peaks, it spawns a snow bunny
    // automaticaally"): one of the marchers (bunnies.h kMarchSpec -- every land animal of the woods, the desert, the
    // peaks and the tropics), 5 m in front of you on the ground, facing you; Bunnies::spawnAt. The name: the row's own
    // ("mountain goat"), one word of it ("goat"), spaces left out ("snowbunny"), a plural's s dropped; "bunny" and
    // "rabbit" are the rabbit -- the SNOW BUNNY where that spot is the peaks' snow (lifeWood's kWoodArctic)
    if (verb == "spawn") {
        if (arg.empty()) return std::string("spawn what?  /spawn bunny, /spawn deer, /spawn mountain goat ...");
        auto squash = [](std::string t) {
            std::string o;
            for (char c : t)
                if (c != ' ' && c != '-' && c != '_') o += c;
            return o;
        };
        std::string want = squash(arg);
        const float yr = yaw_ * 0.017453293f;
        const float fx = std::sin(yr), fz = -std::cos(yr);
        constexpr float kSpawnAheadM = 5.0f;
        const float x = player_.pos.x + fx * kSpawnAheadM, z = player_.pos.z + fz * kSpawnAheadM;
        auto find = [&](const std::string &w) {
            for (int k = 0; k < kMarchKinds; ++k)
                if (squash(kMarchSpec[k].name) == w) return k;
            return -1;
        };
        int kind = -1;
        if (want == "bunny" || want == "bunnies" || want == "rabbit" || want == "rabbits" || want == "cottontail")
            kind = int(kMarchRabbit);   // (the regular one on the peaks too since 2026-12-08: "just put the regular bunny")
        if (kind < 0) kind = find(want);
        if (kind < 0 && want.size() > 1 && want.back() == 's') kind = find(want.substr(0, want.size() - 1));
        if (kind < 0) {   // one word of a row's name ("goat" -> "mountain goat"), if only one row has it
            std::vector<int> hits;
            const std::string w1 = (want.size() > 1 && want.back() == 's') ? want.substr(0, want.size() - 1) : want;
            for (int k = 0; k < kMarchKinds; ++k) {
                std::string nm = kMarchSpec[k].name;
                size_t a = 0;
                while (a <= nm.size()) {
                    size_t b = nm.find(' ', a);
                    if (b == std::string::npos) b = nm.size();
                    const std::string word = nm.substr(a, b - a);
                    if (word == want || word == w1) {
                        hits.push_back(k);
                        break;
                    }
                    a = b + 1;
                }
            }
            if (hits.size() == 1) kind = hits[0];
            else if (hits.size() > 1) {
                std::string l;
                for (int k : hits) l += std::string(l.empty() ? "" : ", ") + kMarchSpec[k].name;
                return std::string("spawn: '") + arg + "' could be " + l + " -- say which";
            }
        }
        if (kind < 0) return std::string("spawn: no life called '") + arg + "'";
        const float th = std::atan2(-fx, -fz);   // (facing you: its heading is (sin th, cos th))
        const int slot = bunnies_.spawnAt(kind, x, z, th, [this](float gx, float gz) { return lifeGroundM(gx, gz); });
        if (slot < 0) return std::string("spawn: no ") + kMarchSpec[kind].name + " in this world (not loaded here)";
        std::printf("v2: /spawn %s -- slot %d at %.1f, %.1f%c", kMarchSpec[kind].name, slot, double(x), double(z), 10);
        return std::string("a ") + kMarchSpec[kind].name + " in front of you";
    }
    return std::string("unknown command '" + verb + "' -- try /help");
}

}  // namespace v2
