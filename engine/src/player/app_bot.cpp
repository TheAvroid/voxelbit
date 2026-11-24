// ---------------------------------------------------------------------------
// app_bot.cpp -- the BODIES of the ForestApp methods declared in player/app_bot.inl: THE BOT.
//
// (user 2026-10-30: "create me an ai bot within the game. this bot can punch and knock over trees. it can navigate the
//  terrain by walking, running, and etc. let me type in the command box: /bot pause, to stop and /bot wood, to start
//  felling trees and collecting wood. make this bot the bot steve with the cyan shirt. have text above the bots head as
//  bot" + "let me summon and unsummon the bot with /bot" + "have the bot do not spawn by default, only when I type /bot
//  does the bot spawn in near me")
//
// Read the .inl first: he is the player's own walk and body, and his blows are the arrow's chip.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include <cstdlib>
#include <limits>
#include <algorithm>
#include <queue>    // the routes' search
#include <random>   // the fight's scatter
#include <utility>
namespace v2 {
bool toolInFist(const PlayerBody &body, const Tool &t, bool aiming, HeldXform *out, const Vec3 *look);   // platform/app_frame.cpp
}

namespace v2 {

namespace {
constexpr float kBotSummonM = 3.0f;      // summoned this far in front of you
constexpr float kBotLeashM = 150.0f;     // further from you than this (you flew off) and he is put back beside you
constexpr float kBotSearchM = 45.0f;     // the trees he looks at round himself...
constexpr float kBotFromYouM = 110.0f;   // ...that are no further than this from you (the wood is streamed round you)
constexpr float kBotFollowM = 4.0f;      // with no tree to go to he keeps this near you
constexpr float kBotReachM = 0.55f;      // he punches from this far off the bark
constexpr float kBotWalkPace = 0.45f;    // of the player's walk: ~2.2 m/s, the walk clip (PlayerBody: run from 2.6)
constexpr float kBotRunM = 6.0f;         // further off than this he runs (the player's walk, 5 m/s)...
constexpr float kBotSprintM = 25.0f;     // ...and this, sprints (9.2 m/s)
constexpr double kBotCheckMs = 700.0;    // how often headway is judged
constexpr int kBotGiveUp = 7;            // checks in a row with none: the tree is out of his reach
// ...or this long getting to one (the side steps reset the count above): 8 s and 1.2 s a metre of the way (a 3 m tree he
// circled for 30 s, boxed in by its neighbours' boughs, was half a minute lost)
constexpr double kBotWalkGiveUpMs = 8000.0, kBotWalkGiveUpPerM = 1200.0;
constexpr float kBotBoughReachM = 2.2f;  // held off by its low boughs (the walk's bark walls) he punches from this far
constexpr float kBotPunchS = 0.45f;      // a blow, wind-up to recovery (the punch clip played over this)
constexpr float kBotHitFrac = 0.45f;     // ...landing this far through it
constexpr float kBotPunchY = 1.05f;      // the fist meets the trunk this high over his feet -- the saw's metre (fellall)
constexpr int kBotFistVox = 2;           // a blow takes what the bare fist does (app_capture's kHandRadiusVox)
constexpr double kBotGatherWaitMs = 1500.0;   // the tree starts to fall before he goes after its pieces...
constexpr float kBotGatherR = 18.0f;          // ...every piece of wood within this of the stump (or the tree's height + 6)
constexpr double kBotGatherDoneMs = 1500.0;   // ...none left for this long: done
constexpr double kBotGatherMaxMs = 45000.0;   // ...and never longer than this on one tree
// THE BOULDERS (/bot stone): blows a boulder, his bite (a fist's is 2 -- stone wants more of it a blow), his chips' gather
constexpr int kBotRockBlows = 12;
constexpr int kBotRockBiteVox = 3;
constexpr float kBotRockGatherM = 6.0f;          // round the boulder's edge
constexpr double kBotRockGatherWaitMs = 600.0;   // the last chip lands
// THE FIGHT (/bot fight, fps.bat -- user 2026-11-09: "spawn a bot into the scene with an ar. let it shoot the player. the
// player can die. also let the player shoot the bot. once the bot dies it respawns")
// THE SHOOTER'S NUMBERS (user 2026-11-09: "make it realisitc though. make it mimic call of duties damage and heal
// timings"): Modern Warfare's -- 100 health, an assault rifle's round 30 close / 25 mid / 20 far (4 / 4 / 5 to a kill),
// the heal held off ~4 s after the last wound and then back to full in ~1.5 s
constexpr float kFightHpMax = 100.0f;
constexpr double kFightHealDelayMs = 4000.0;
constexpr float kFightHealPerS = 67.0f;
constexpr float kFightCloseM = 12.0f, kFightMidM = 25.0f;   // the damage's range bands
constexpr float kFightSpawnFarM = 22.0f;   // a spawn at least this far from the other fighter (when the map has one)
constexpr double kBotRespawnMs = 3000.0;      // dead this long, then back at his spawn
// (MADE WORSE -- user 2026-11-09: "make the bot worse, its wayyy tooo good": a slower eye, shorter and rarer bursts,
//  a far wider scatter that grows with range, and the first round of a burst the wildest)
// (...THEN A LITTLE BETTER -- user, same evening: "now the bot is alot worse. make him a little better": between the two)
constexpr double kBotReactMs = 700.0;         // you in sight this long before the first round
constexpr double kBotLookMs = 120.0;          // how often he checks he can see you
constexpr double kBotRoundGapMs = 165.0;      // between the rounds of a burst...
constexpr int kBotBurstMin = 3, kBotBurstMax = 4;   // ...of this many
constexpr double kBotBurstRestMs = 850.0;    // ...and this long (+ up to 50%) between bursts
constexpr float kBotSpreadRad = 0.055f;       // ~3.2 degrees of scatter (+ kBotSpreadPerM a metre, x1.4 the burst's first)
constexpr float kBotSpreadPerM = 0.0008f;
constexpr float kBotFightRangeM = 80.0f;      // he shoots no further than this
constexpr float kBotCloseM = 7.0f, kBotFarM = 20.0f;   // nearer than this he backs off; further, he closes in
constexpr float kBotBodyR = 0.38f, kBotBodyH = 1.9f;   // the body a round must hit (his and yours)
constexpr float kBotLabelM = 2.3f;            // his name, this far over his feet (he is 2.0 m)
constexpr float kBotLabelFarM = 120.0f;       // ...and not past this
// HIS ROUTES (a level's .nav): plan again this often while he hunts; a node is reached this near (level metres)
constexpr double kBotPlanMs = 1000.0;
constexpr float kBotNodeM = 1.0f;
}   // namespace

std::string ForestApp::botCommand(const std::string &arg, const std::string &rawArg) {
    Bot &b = bot_;
    if (!botBody_.ready()) return "bot: his body did not load (game/assets/player)";
    if (arg.empty() || arg == "summon" || arg == "dismiss" || arg == "unsummon") {
        const bool want = arg.empty() ? !b.on : arg == "summon";
        // IN A LEVEL (fps.bat) /bot IS THE FIGHTING BOT (user 2026-11-09: "when typing bot on fps.bat it gives me the
        // run.bat bot. I need the fps bot again"): summoned armed at the far end, as --bot-fight does
        if (want && (world_.levelOn() || opt_.botFight)) {
            botSummon();
            botFightStart();
            return "bot: armed -- he is coming for you (/bot again sends him away)";
        }
        if (want) {
            botSummon();
            return "bot: here -- /bot wood to fell trees, /bot pause to stop, /bot again to send him away";
        }
        if (!b.on) return "bot: not here -- /bot summons him";
        botDismiss();
        return "bot: gone";
    }
    if (arg == "wood") {
        if (!clip_.ok) return "bot: there are no trees for him on this map";
        const bool fresh = !b.on;
        if (fresh) botSummon();
        b.job = BotJob::Wood;
        b.step = BotStep::Seek;
        b.seekAtMs = 0.0;
        b.toldNone = false;
        std::printf("v2: bot  wood -- felling trees%s\n", fresh ? " (summoned)" : ""), std::fflush(stdout);
        return fresh ? "bot: here, and off to fell trees" : "bot: felling trees and gathering wood";
    }
    if (arg == "stone") {
        if (!clip_.ok) return "bot: there are no boulders for him on this map";
        const bool fresh = !b.on;
        if (fresh) botSummon();
        b.job = BotJob::Stone;
        b.step = BotStep::Seek;
        b.seekAtMs = 0.0;
        b.toldNone = false;
        std::printf("v2: bot  stone -- breaking boulders%s\n", fresh ? " (summoned)" : ""), std::fflush(stdout);
        return "bot: breaking boulders and gathering stone";
    }
    if (arg == "pause" || arg == "stop") {
        if (!b.on) return "bot: not here -- /bot summons him";
        b.job = BotJob::Idle;
        b.step = BotStep::Seek;
        b.hitAtMs = -1.0;
        char buf[160];
        std::snprintf(buf, sizeof buf, "bot: paused -- carrying %llu wood and %llu stone", static_cast<unsigned long long>(world_.botVox(kVkWood)),
                      static_cast<unsigned long long>(world_.botVox(kVkStone)));
        std::printf("v2: %s\n", buf), std::fflush(stdout);
        return buf;
    }
    if (arg == "give") {
        const unsigned long long w = world_.botVox(kVkWood), s = world_.botVox(kVkStone);
        world_.botGive();
        char buf[160];
        std::snprintf(buf, sizeof buf, "bot: here -- %llu wood and %llu stone", w, s);
        return buf;
    }
    if (arg == "follow" || arg == "come") {
        const bool fresh = !b.on;
        if (fresh) botSummon();
        b.job = arg == "follow" ? BotJob::Follow : BotJob::Come;
        b.step = BotStep::Seek;
        b.stuck = 0, b.checkAt = b.walker.pos, b.checkMs = simMs_, b.sideUntilMs = 0.0;
        std::printf("v2: bot  %s\n", arg.c_str()), std::fflush(stdout);
        return arg == "follow" ? "bot: following you" : "bot: coming over";
    }
    if (arg == "fight") {
        if (!b.on) botSummon();
        botFightStart();
        return "bot: armed -- he is coming for you";
    }
    if (arg == "help") return "bot: /bot, wood, stone, pause, follow, come, give, fight -- or just talk to me";
    // ANYTHING ELSE IS SAID TO HIM: his model picks the verb and answers (botBrain_ -- the answer lands in tickBot)
    if (!botBrain_.available()) return "bot: he has no words in this build -- " + botBrain_.whyNot() + " (/bot help)";
    if (!b.on) botSummon();
    if (!botBrain_.ask(rawArg, botSituation())) return "bot: still thinking about the last thing you said";
    return "bot: ...";
}

// (the shape kShots in botbrain.cpp show him -- keep the two alike)
std::string ForestApp::botSituation() {
    const Bot &b = bot_;
    static const char *kJob[] = {"standing still", "felling trees", "following you", "walking over to you", "breaking boulders",
                                 "fighting you"};
    const float d = length(b.walker.pos - player_.pos);
    const int mins = int(clock_.tday * 24.0f * 60.0f) % (24 * 60);
    char buf[240];
    std::snprintf(buf, sizeof buf, "%s; carrying %llu wood, %llu stone; %d trees felled; %.0f m from you; time %02d:%02d",
                  kJob[int(b.job)], static_cast<unsigned long long>(world_.botVox(kVkWood)),
                  static_cast<unsigned long long>(world_.botVox(kVkStone)), b.felled, double(d), mins / 60, mins % 60);
    return buf;
}

void ForestApp::botSay(const std::string &line) {
    std::string s = line;
    if (s.rfind("bot: ", 0) == 0) s = s.substr(5);
    if (s.empty() || s == "...") return;   // ("..." -- he is thinking; botLabel shows that itself)
    bot_.say = s;
    bot_.sayUntil = nowSeconds() + std::max(5.0, 0.09 * double(s.size()));
    std::printf("v2: bot  says \"%s\"\n", s.c_str()), std::fflush(stdout);
}

void ForestApp::botSummon() {
    Bot &b = bot_;
    const Vec3 f = forward();
    const float fl = std::sqrt(f.x * f.x + f.z * f.z);
    const Vec3 ahead = fl > 1e-3f ? Vec3(f.x / fl, 0.0f, f.z / fl) : Vec3(0.0f, 0.0f, 1.0f);
    b = Bot{};
    b.walker.walk = player_.walk;
    b.walker.eye = player_.eye;
    b.walker.pos = player_.pos;   // (his walk world is built round him: there first)
    b.walker.placeOnGround(botWalkWorld(), player_.pos.x + ahead.x * kBotSummonM, player_.pos.z + ahead.z * kBotSummonM);
    b.facing = Vec3(-ahead.x, 0.0f, -ahead.z);   // looking at you
    b.on = true;
    b.checkAt = b.walker.pos, b.checkMs = simMs_;
    std::printf("v2: bot  summoned at (%.1f, %.1f, %.1f)\n", double(b.walker.pos.x), double(b.walker.pos.y), double(b.walker.pos.z));
    std::fflush(stdout);
}

void ForestApp::botDismiss() {
    bot_.on = false;
    bot_.job = BotJob::Idle;
    world_.botCollect = false;
    botBody_.hide(world_);
    world_.setDropInstance(kBotGunDrop, 0, nullptr, 0.0f, 0.0f, 0.0f, false);   // (his rifle)
    world_.flushDropInstances();
    tracer_.holo[kHoloBot] = V2Holo{};
    std::printf("v2: bot  sent away (%d trees down)\n", bot_.felled), std::fflush(stdout);
}

auto ForestApp::botWalkWorld() -> WalkWorld {
    Bot &b = bot_;
    world_.collidersNear(b.walker.pos, 6.0f, &b.solids, /*withToolOnly=*/true);
    if (clip_.ok) {
        const size_t t0 = b.solids.size();
        trees_.trunksNear(clip_.originX + b.walker.pos.x, clip_.originZ + b.walker.pos.z, 6.0f, clip_.originX, clip_.originZ,
                          clip_.datumY, &b.solids);
        for (size_t q = t0; q < b.solids.size(); ++q) world_.decorateSwingTree(b.solids[q]);   // (the bark, as yours)
    }
    // ...AND YOU, AND THE OTHER PLAYERS (user 2026-11-01: "make sure that the bot has a hitbox compared to the player"): an
    // upright column a body wide (no voxels: the ellipse -- Solid's own fallback) from the ground to the top of the head
    const auto body = [&](const Vec3 &feet) {
        const float dx = feet.x - b.walker.pos.x, dz = feet.z - b.walker.pos.z;
        if (dx * dx + dz * dz > 6.0f * 6.0f) return;
        Solid s;
        s.cx = feet.x, s.cz = feet.z;
        s.hx = s.hz = 0.32f;
        s.top = feet.y + 1.85f;
        b.solids.push_back(s);
    };
    if (!player_.dead) body(player_.pos);
    for (const NetPeer &p : peers_)
        if (p.drawn) body(p.drawnAt);
    // ...AND THE LEVEL (fps.bat's fight, 2026-11-09): it is not in a chunk, so collidersNear never has it -- one solid,
    // as walkWorld adds it for you
    if (world_.levelOn()) {
        Solid lv;
        if (world_.levelSolid(&lv)) b.solids.push_back(lv);
    }
    WalkWorld w = groundWorld();
    if (world_.levelOn() || (world_.terrain.groundless && !world_.terrain.groundTopVox)) w.terrain = nullptr;
    w.solids = b.solids.data();
    w.solidCount = int(b.solids.size());
    w.foliage = foliageIds_;   // (walkWorld fills it every frame)
    return w;
}

bool ForestApp::botFindTree() {
    Bot &b = bot_;
    std::vector<Solid> trunks;
    const Vec3 at = b.walker.pos;
    trees_.trunksNear(clip_.originX + at.x, clip_.originZ + at.z, kBotSearchM, clip_.originX, clip_.originZ, clip_.datumY,
                      &trunks);
    const WalkWorld gw = groundWorld();
    const Solid *best = nullptr;
    float bd = 1e30f, bestGround = 0.0f;
    for (const Solid &t : trunks) {
        if (t.ownerChunk != World::kStreamTreeOwner || t.vsy < 40) continue;   // a tree, 4 m or more (not a shrub)
        const float px = t.cx - player_.pos.x, pz = t.cz - player_.pos.z;
        if (px * px + pz * pz > kBotFromYouM * kBotFromYouM) continue;
        bool seen = false;
        for (const Vec3 &d : b.done) seen = seen || ((d.x - t.cx) * (d.x - t.cx) + (d.z - t.cz) * (d.z - t.cz) < 0.8f * 0.8f);
        if (seen || wetColumnAt(t.cx, t.cz)) continue;
        const float g = walkGroundM(gw, t.cx, t.cz);
        if (t.top - g < 3.0f) continue;   // a stump (its collider cut down to it -- setTrunkTop)
        const float d = (t.cx - at.x) * (t.cx - at.x) + (t.cz - at.z) * (t.cz - at.z);
        if (d < bd) bd = d, best = &t, bestGround = g;
    }
    if (!best) return false;
    b.treeAt = Vec3(best->cx, bestGround, best->cz);
    b.treeR = std::max(0.1f, best->hx);
    b.treeH = best->top - bestGround;
    b.punches = 0;
    // a thicker bole takes more blows: 5 for a sapling's, up to 14
    b.punchesToFell = std::clamp(int(4.0f + 2.0f * b.treeR * 8.0f), 5, 14);
    b.hitAtMs = -1.0;
    std::printf("v2: bot  going to a tree %.0f m off (kind %d, %.1f m tall, trunk %.2f m across, %d blows)\n", double(std::sqrt(bd)),
                int(best->modelIndex), double(b.treeH), double(2.0f * b.treeR), b.punchesToFell);
    std::fflush(stdout);
    return true;
}

bool ForestApp::botTreeNow(Solid *out) {
    const Bot &b = bot_;
    std::vector<Solid> trunks;
    trees_.trunksNear(clip_.originX + b.treeAt.x, clip_.originZ + b.treeAt.z, 1.0f, clip_.originX, clip_.originZ, clip_.datumY,
                      &trunks);
    float bd = 0.6f * 0.6f;
    bool found = false;
    for (const Solid &t : trunks) {
        if (t.ownerChunk != World::kStreamTreeOwner) continue;
        const float d = (t.cx - b.treeAt.x) * (t.cx - b.treeAt.x) + (t.cz - b.treeAt.z) * (t.cz - b.treeAt.z);
        if (d < bd) bd = d, *out = t, found = true;
    }
    return found && out->top - b.treeAt.y >= 3.0f;
}

// -- THE BOULDERS (/bot stone -- user 2026-10-30: "I type /bot gather stone, but it does nothing") ---------------------
// TreeStream's lidar boulders (rocksNear: carvable as a tree is, World::carveStreamTree): the nearest one big enough to
// stand at and punch, by you, not done yet. He takes kBotRockBlows bites off it, gathers the chips, and goes on.
bool ForestApp::botFindRock() {
    Bot &b = bot_;
    std::vector<Solid> rocks;
    const Vec3 at = b.walker.pos;
    // round him, and everything streamed round you (boulders are fewer than trees: 45 m round him found none at a spawn
    // in the pines)
    trees_.rocksNear(clip_.originX + at.x, clip_.originZ + at.z, kBotSearchM, clip_.originX, clip_.originZ, clip_.datumY, &rocks);
    trees_.rocksNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, kBotFromYouM, clip_.originX, clip_.originZ,
                     clip_.datumY, &rocks);
    const WalkWorld gw = groundWorld();
    const Solid *best = nullptr;
    float bd = 1e30f, bestGround = 0.0f;
    for (const Solid &r : rocks) {
        if (r.ownerChunk != World::kStreamTreeOwner) continue;
        const float half = std::max(r.hx, r.hz);
        if (half < 0.3f || half > 6.0f) continue;   // (a pebble is not worth the walk; a crag is not a boulder)
        const float px = r.cx - player_.pos.x, pz = r.cz - player_.pos.z;
        if (px * px + pz * pz > kBotFromYouM * kBotFromYouM) continue;
        bool seen = false;
        for (const Vec3 &d : b.done) seen = seen || ((d.x - r.cx) * (d.x - r.cx) + (d.z - r.cz) * (d.z - r.cz) < 0.8f * 0.8f);
        if (seen || wetColumnAt(r.cx, r.cz)) continue;
        const float g = walkGroundM(gw, r.cx, r.cz);
        const float d = (r.cx - at.x) * (r.cx - at.x) + (r.cz - at.z) * (r.cz - at.z);
        if (d < bd) bd = d, best = &r, bestGround = std::min(g, r.baseY + 0.5f);
    }
    if (!best) return false;
    b.treeAt = Vec3(best->cx, bestGround, best->cz);
    b.treeR = std::max(best->hx, best->hz);
    b.treeH = std::max(0.3f, best->top - bestGround);
    b.punches = 0, b.misses = 0;
    b.punchesToFell = kBotRockBlows;
    b.hitAtMs = -1.0;
    std::printf("v2: bot  going to a boulder %.0f m off (%.1f x %.1f m, %.1f m high)\n", double(std::sqrt(bd)), double(2.0f * best->hx),
                double(2.0f * best->hz), double(b.treeH));
    std::fflush(stdout);
    return true;
}

bool ForestApp::botRockNow(Solid *out) {
    const Bot &b = bot_;
    std::vector<Solid> rocks;
    trees_.rocksNear(clip_.originX + b.treeAt.x, clip_.originZ + b.treeAt.z, 1.0f + b.treeR, clip_.originX, clip_.originZ,
                     clip_.datumY, &rocks);
    float bd = 0.6f * 0.6f;
    bool found = false;
    for (const Solid &r : rocks) {
        if (r.ownerChunk != World::kStreamTreeOwner) continue;
        const float d = (r.cx - b.treeAt.x) * (r.cx - b.treeAt.x) + (r.cz - b.treeAt.z) * (r.cz - b.treeAt.z);
        if (d < bd) bd = d, *out = r, found = true;
    }
    return found;
}

bool ForestApp::botPunchRock() {
    Bot &b = bot_;
    Solid r;
    if (!botRockNow(&r)) {
        botNext("the boulder is gone");
        return false;
    }
    const Vec3 eye = b.walker.pos + Vec3(0.0f, kBotPunchY, 0.0f);
    Vec3 toward(r.cx - eye.x, 0.0f, r.cz - eye.z);
    const float tl = std::sqrt(toward.x * toward.x + toward.z * toward.z);
    toward = tl > 1e-4f ? toward * (1.0f / tl) : b.facing;
    const Vec3 side(-toward.z, 0.0f, toward.x);
    // ALL OVER ITS NEAR FACE, blow by blow -- across it, and from his chest down to the ground (a low boulder's top)
    static constexpr float kAcross[] = {0.0f, -0.4f, 0.4f, -0.2f, 0.2f, -0.6f, 0.6f};
    const float across = kAcross[size_t(b.punches) % (sizeof kAcross / sizeof kAcross[0])] * std::min(b.treeR, 1.2f);
    const float y = std::clamp(eye.y - 0.25f * float(b.punches % 4), r.baseY + 0.15f, std::max(r.baseY + 0.15f, r.top - 0.15f));
    const Vec3 aim = Vec3(r.cx, y, r.cz) + side * across;
    Vec3 dir = aim - eye;
    dir = dir * (1.0f / std::max(1e-4f, std::sqrt(dot(dir, dir))));
    ++b.punches;
    std::vector<uint8_t> vol;
    int n = 0;
    Vec3 at{0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;
    const bool dug = world_.carveModel(r, eye, dir, b.treeR + 2.5f, kBotRockBiteVox, &vol, &n, &at, &yaw);
    // (a bite that leaves a piece hanging lets it go, as the pick's does -- arrowChip's rule for a Rock)
    if (dug && physics_.available()) world_.fellTree(physics_, r, toward, simMs_);
    if (dug && n > 0)
        world_.spawnDebris(physics_, vol, n, at, Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f), simMs_, yaw, &r, kDebrisStone,
                           kArrowAbsorbM);
    b.misses = dug && n > 0 ? 0 : b.misses + 1;
    if (b.punches < b.punchesToFell && b.misses < 3) return false;
    ++b.rocks;
    b.fallDir = toward;
    b.step = BotStep::Gather;
    b.gatherT0 = simMs_;
    b.idleSinceMs = -1.0;
    b.stuck = 0;
    std::printf("v2: bot  %d blows on the boulder%s (%d done)\n", b.punches, b.misses >= 3 ? " -- it would give no more" : "", b.rocks);
    std::fflush(stdout);
    return true;
}

void ForestApp::botNext(const char *why) {
    Bot &b = bot_;
    b.done.push_back(b.treeAt);
    if (b.done.size() > 256) b.done.erase(b.done.begin());
    b.step = BotStep::Seek;
    b.seekAtMs = simMs_ + 400.0;
    b.hitAtMs = -1.0;
    b.stuck = 0;
    std::printf("v2: bot  %s\n", why), std::fflush(stdout);
}

bool ForestApp::botPunch() {
    Bot &b = bot_;
    Solid t;
    if (!botTreeNow(&t)) {
        botNext("the tree is gone");
        return false;
    }
    const Vec3 eye = b.walker.pos + Vec3(0.0f, kBotPunchY, 0.0f);
    Vec3 toward(t.cx - eye.x, 0.0f, t.cz - eye.z);
    const float tl = std::sqrt(toward.x * toward.x + toward.z * toward.z);
    toward = tl > 1e-4f ? toward * (1.0f / tl) : b.facing;
    const Vec3 side(-toward.z, 0.0f, toward.x);
    // ACROSS THE TRUNK, blow by blow -- a notch the width of the bole, not a tunnel through its middle
    static constexpr float kAcross[] = {0.0f, -0.5f, 0.5f, -0.25f, 0.25f, -0.75f, 0.75f};
    const float across = kAcross[size_t(b.punches) % (sizeof kAcross / sizeof kAcross[0])] * b.treeR;
    const Vec3 aim = Vec3(t.cx, eye.y + 0.06f * float(b.punches % 3 - 1), t.cz) + side * across;
    Vec3 dir = aim - eye;
    dir = dir * (1.0f / std::max(1e-4f, std::sqrt(dot(dir, dir))));
    ++b.punches;
    bool fell = false;
    std::vector<uint8_t> vol;
    int n = 0;
    Vec3 at{0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;
    const bool dug = world_.carveModel(t, eye, dir, b.treeR + 2.0f, kBotFistVox, &vol, &n, &at, &yaw);
    if (dug && physics_.available()) fell = world_.fellTree(physics_, t, toward, simMs_);
    // ...the chip a body, as the arrow's is -- gathered by whoever stands near (kArrowAbsorbM)
    if (dug && n > 0)
        world_.spawnDebris(physics_, vol, n, at, Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f), simMs_, yaw, &t, kDebrisWood,
                           kArrowAbsorbM);
    // THE LAST BLOW KNOCKS IT OVER: a fist's bites alone would take a hundred on a big bole, so the blow that makes the
    // count saws the notch through where he has been punching -- /fellall's cut (a disc round the bole, then all of it)
    if (!fell && b.punches >= b.punchesToFell && physics_.available()) {
        for (const int r : {9, -2}) {
            if (world_.sawStreamSolid(t, 15, 17, r) > 0 && world_.fellTree(physics_, t, toward, simMs_)) {
                fell = true;
                break;
            }
            if (!botTreeNow(&t)) break;
        }
        if (!fell) {
            botNext("that tree would not come down -- leaving it");
            return false;
        }
    }
    if (!fell) return false;
    ++b.felled;
    birds_.startle(b.treeAt, 30.0f);   // the crash flushes the wood round it
    b.fallDir = toward;
    b.step = BotStep::Gather;
    b.gatherT0 = simMs_;
    b.idleSinceMs = -1.0;
    b.stuck = 0;
    std::printf("v2: bot  TIMBER -- felled in %d blows (%d down)\n", b.punches, b.felled), std::fflush(stdout);
    return true;
}

bool ForestApp::botSteer(const Vec3 &goal, float nearM, Vec3 *move, bool *sprint, bool *jump) {
    Bot &b = bot_;
    const Vec3 p = b.walker.pos;
    *move = Vec3(0.0f, 0.0f, 0.0f), *sprint = false, *jump = false;
    float dx = goal.x - p.x, dz = goal.z - p.z;
    const float d = std::sqrt(dx * dx + dz * dz);
    if (d <= nearM) {
        b.stuck = 0, b.checkAt = p, b.checkMs = simMs_;
        return true;
    }
    dx /= d, dz /= d;
    // THE GAIT: far, a sprint; middling, a run; close, a walk -- the body's clip follows the speed by itself
    const float pace = d > kBotRunM ? 1.0f : kBotWalkPace;
    *sprint = d > kBotSprintM;
    // HEADWAY, judged every kBotCheckMs: none and he steps round it to one side then the other -- and hops only when it
    // is the GROUND that rose in front of him (a bank, a step), never into a tree: a jump into boughs stood him on them
    // (user 2026-10-30: "its jumping on top of trees. prevent this")
    if (simMs_ - b.checkMs >= kBotCheckMs) {
        const float moved = std::sqrt((p.x - b.checkAt.x) * (p.x - b.checkAt.x) + (p.z - b.checkAt.z) * (p.z - b.checkAt.z));
        const float expect = 0.25f * pace * b.walker.walk * float(kBotCheckMs * 0.001);
        b.stuck = moved < std::max(0.25f, expect) ? b.stuck + 1 : 0;
        b.checkAt = p, b.checkMs = simMs_;
        if (b.stuck > 0) {
            const float rise = walkGroundM(groundWorld(), p.x + dx * 0.8f, p.z + dz * 0.8f) - p.y;
            if (rise > 0.3f && rise < 1.4f) *jump = true;
            else b.sideUntilMs = simMs_ + 1200.0, b.sideSign = (b.stuck & 2) ? 1.0f : -1.0f;
        }
    }
    if (simMs_ < b.sideUntilMs) {
        const float a = b.sideSign * 1.2f, c = std::cos(a), s = std::sin(a);
        const float rx = dx * c - dz * s, rz = dx * s + dz * c;
        dx = rx, dz = rz;
    }
    *move = Vec3(dx * pace, 0.0f, dz * pace);
    return false;
}

void ForestApp::tickBot(float dt) {
    if (opt_.playerBuild) return;   // (no bot in the players' build -- user 2026-10-31)
    Bot &b = bot_;
    // WHAT HE MADE OF WHAT YOU SAID (botBrain_): the verb through /bot's own door, his line over his head (botSay -- the
    // verb's own answer is not shown: his model's line says it)
    {
        BotBrain::Answer a;
        if (botBrain_.poll(&a)) {
            std::string did;
            if (a.ok && a.act != "none" && b.on) did = botCommand(a.act, a.act);
            std::printf("v2: bot  model chose %s in %.0f ms%s%s\n", a.act.c_str(), a.ms, did.empty() ? "" : " -> ", did.c_str());
            botSay(a.say);
        }
    }
    world_.botCollect = b.on && (b.job == BotJob::Wood || b.job == BotJob::Stone);
    // --bot-fight (fps.bat): summoned armed, once, a moment into the level
    // NOT BEFORE YOU ARE IN (user 2026-11-09: "the bot can shoot me before I even load in. fix this"): the summon waits
    // for the loading screen to go (bootShown_) and kBotArriveMs more
    static constexpr double kBotArriveMs = 2500.0;
    if (opt_.botFight && !botFightAutoDone_ && world_.levelOn() && botBody_.ready() && bootShown_) {
        if (botFightGoMs_ < 0.0) botFightGoMs_ = simMs_;
        if (simMs_ - botFightGoMs_ >= kBotArriveMs) {
            botFightAutoDone_ = true;
            if (!b.on) botSummon();
            botFightStart();
        }
    }
    if (!b.on || !botBody_.ready()) return;
    // FAR BEHIND YOU (you flew, you hopped): put back beside you, as a dog would come running -- the wood is only
    // streamed round you
    {
        const float dx = b.walker.pos.x - player_.pos.x, dz = b.walker.pos.z - player_.pos.z;
        if (dx * dx + dz * dz > kBotLeashM * kBotLeashM || !std::isfinite(b.walker.pos.y)) {
            const BotJob job = b.job;
            const int felled = b.felled;
            botSummon();
            b.job = job, b.felled = felled;
        }
    }
    const WalkWorld w = botWalkWorld();
    Vec3 move{0.0f, 0.0f, 0.0f};
    bool sprint = false, jump = false;
    Vec3 look = b.facing;   // where he faces this frame (the way he goes, unless he is at work)
    // THE FIGHT: dead, he is meat (nothing drawn) until kBotRespawnMs is up, then stands up at his spawn
    if (b.job == BotJob::Fight) {
        if (b.deadUntilMs >= 0.0) {
            if (simMs_ < b.deadUntilMs) {
                PlayerBody::State st;
                st.dead = true;
                botBody_.publish(world_, dt, b.walker.pos, b.facing, st, true);
                botGun();
                return;
            }
            b.deadUntilMs = -1.0;
            b.hp = kFightHpMax;
            b.hurtMs = -1e9;
            // A NEW SPOT EACH TIME (user 2026-11-09: "improve the spawns. your spawning me in the same spot over and
            // over again"): open floor, far from you, never where he came back last
            Vec3 at = b.spawnAt;
            float yawDeg = 0.0f;
            if (world_.levelOn() && fightSpawnPick(player_.pos, b.spawnAt.y, b.lastSpawn, &at, &yawDeg)) b.lastSpawn = at;
            // (a new life, a new lane taste -- navPlan)
            b.routeSeed = b.routeSeed * 1664525u + 1013904223u;
            b.path.clear(), b.pathAt = 0, b.planAtMs = 0.0;
            b.walker.pos = at + Vec3(0.0f, 0.3f, 0.0f);   // (a little over it: the walk lands him -- see botFightStart)
            b.walker.vy = 0.0f;
            const Vec3 to(player_.pos.x - b.walker.pos.x, 0.0f, player_.pos.z - b.walker.pos.z);
            const float tl = std::sqrt(to.x * to.x + to.z * to.z);
            if (tl > 1e-3f) b.facing = look = to * (1.0f / tl);
            b.seenSinceMs = -1.0, b.burstLeft = 0, b.nextShotMs = simMs_ + 600.0;
            std::printf("v2: bot  back at (%.1f, %.1f) (%d deaths, %d kills)\n", double(b.walker.pos.x), double(b.walker.pos.z),
                        b.deaths, b.kills), std::fflush(stdout);
        }
        // HIS HEAL: the shooter's -- nothing for kFightHealDelayMs after a wound, then back to full
        if (b.hp < kFightHpMax && simMs_ - b.hurtMs >= kFightHealDelayMs) {
            b.hp = std::min(kFightHpMax, b.hp + kFightHealPerS * dt);
            if (b.hp >= kFightHpMax) std::printf("v2: bot  healed to full (%.1f s after his last wound)\n", (simMs_ - b.hurtMs) * 0.001), std::fflush(stdout);
        }
        botFight(dt, &move, &sprint, &jump, &look);
    }
    // FOLLOW: keep by you, at your pace (the gait from the distance); COME: walk over, then wait, facing you
    if (b.job == BotJob::Follow || b.job == BotJob::Come) {
        if (botSteer(player_.pos, b.job == BotJob::Come ? 2.5f : kBotFollowM, &move, &sprint, &jump)) {
            const Vec3 to(player_.pos.x - b.walker.pos.x, 0.0f, player_.pos.z - b.walker.pos.z);
            const float tl = std::sqrt(to.x * to.x + to.z * to.z);
            if (tl > 1e-3f) look = to * (1.0f / tl);
            if (b.job == BotJob::Come) {
                b.job = BotJob::Idle;
                std::printf("v2: bot  here beside you -- waiting\n"), std::fflush(stdout);
            }
        }
    }
    if ((b.job == BotJob::Wood || b.job == BotJob::Stone) && clip_.ok) {
        const bool rock = b.job == BotJob::Stone;
        switch (b.step) {
        case BotStep::Seek:
            if (simMs_ >= b.seekAtMs) {
                if (rock ? botFindRock() : botFindTree()) {
                    b.step = BotStep::Walk;
                    b.stuck = 0, b.checkAt = b.walker.pos, b.checkMs = simMs_, b.sideUntilMs = 0.0, b.walkT0 = simMs_;
                    b.walkM = length(Vec3(b.treeAt.x - b.walker.pos.x, 0.0f, b.treeAt.z - b.walker.pos.z));
                } else {
                    b.seekAtMs = simMs_ + 3000.0;   // none round him: keep by you and look again
                    if (!b.toldNone) {   // (and say so, once -- he was silently following you about)
                        botSay(rock ? "I can't find any boulders around here." : "I can't find any trees around here.");
                        b.toldNone = true;
                    }
                }
            }
            if (b.step == BotStep::Seek) botSteer(player_.pos, kBotFollowM, &move, &sprint, &jump);
            break;
        case BotStep::Walk: {
            Solid t;
            if (!botTargetNow(&t)) {
                botNext(rock ? "the boulder is gone" : "the tree is gone");
                break;
            }
            const float dx = b.treeAt.x - b.walker.pos.x, dz = b.treeAt.z - b.walker.pos.z;
            const bool heldOff = b.stuck >= 2 && dx * dx + dz * dz <= (b.treeR + kBotBoughReachM) * (b.treeR + kBotBoughReachM);
            if (botSteer(b.treeAt, b.treeR + kBotReachM, &move, &sprint, &jump) || heldOff) {
                b.step = BotStep::Punch;
                b.nextPunchMs = simMs_ + 200.0;
                b.stuck = 0;
                world_.prepareCarve(t);   // (the tree's own voxels regrown off the frame, before the first blow)
                std::printf("v2: bot  at the %s%s -- punching\n", rock ? "boulder" : "tree", heldOff ? " (held off)" : ""), std::fflush(stdout);
            } else if (b.stuck >= kBotGiveUp || simMs_ - b.walkT0 > kBotWalkGiveUpMs + kBotWalkGiveUpPerM * b.walkM) {
                botNext(rock ? "could not get to that boulder -- trying another" : "could not get to that tree -- trying another");
            }
            break;
        }
        case BotStep::Punch: {
            const Vec3 to(b.treeAt.x - b.walker.pos.x, 0.0f, b.treeAt.z - b.walker.pos.z);
            const float tl = std::sqrt(to.x * to.x + to.z * to.z);
            if (tl > 1e-3f) look = to * (1.0f / tl);
            if (tl > b.treeR + kBotBoughReachM + 0.6f) {   // (shoved off it, slid down the bank): back to it
                b.step = BotStep::Walk;
                b.walkT0 = simMs_;
                b.hitAtMs = -1.0;
                break;
            }
            if (b.hitAtMs >= 0.0) {
                if (simMs_ >= b.hitAtMs) {
                    b.hitAtMs = -1.0;
                    if (rock) botPunchRock();
                    else botPunch();
                }
            } else if (simMs_ >= b.nextPunchMs) {
                botBody_.act((b.punches & 1) ? "punch_cross" : "punch_jab", true, kBotPunchS);
                b.hitAtMs = simMs_ + double(kBotPunchS * kBotHitFrac) * 1000.0;
                b.nextPunchMs = simMs_ + double(kBotPunchS) * 1000.0 + 60.0;
            }
            break;
        }
        case BotStep::Gather: {
            // THE PIECES BEFORE THE NEXT TREE (user 2026-10-30: "the bot isnt collecting chunks. it just proptizies
            // felling trees"): he walked the fall line once and left for the next tree, whatever still lay there. Now
            // he goes to each piece of wood left round the stump (World::botPieceNear) -- they fly to him from
            // kFellLootReachM -- waits while the trunk still lies whole (it breaks on its own), and only moves on when
            // none is left, or kBotGatherMaxMs is up
            const double since = simMs_ - b.gatherT0;
            look = b.fallDir;
            if (since < (rock ? kBotRockGatherWaitMs : kBotGatherWaitMs)) break;
            Vec3 piece;
            bool whole = false;
            // (a boulder's chips lie at his feet: a few metres round it; a tree's along all of its length)
            const float reach = rock ? b.treeR + kBotRockGatherM : std::max(kBotGatherR, b.treeH + 6.0f);
            if (world_.botPieceNear(b.treeAt, reach, rock ? kDebrisStone : kDebrisWood, &piece, &whole)) {
                b.idleSinceMs = -1.0;
                botSteer(piece, 2.5f, &move, &sprint, &jump);
                if (b.stuck >= kBotGiveUp) botNext("the pieces are out of his reach -- the next tree");
            } else if (!rock && whole && since < kBotGatherMaxMs) {
                botSteer(b.treeAt + b.fallDir * (0.5f * b.treeH), 3.0f, &move, &sprint, &jump);   // by the trunk, waiting
            } else {
                if (b.idleSinceMs < 0.0) b.idleSinceMs = simMs_;
                // (a breath for the last pieces to land and fly in)
                if (simMs_ - b.idleSinceMs > kBotGatherDoneMs) botNext(rock ? "gathered the stone -- the next boulder" : "gathered every piece -- the next tree");
            }
            if (since > kBotGatherMaxMs) botNext("gathered what he could -- the next tree");
            break;
        }
        }
    }
    const float ml = std::sqrt(move.x * move.x + move.z * move.z);
    const bool punching = (b.job == BotJob::Wood || b.job == BotJob::Stone) && b.step == BotStep::Punch;
    if (b.job == BotJob::Fight) {
        // (botFight set `look`: at you while he strafes or backs off, the way he goes while he hunts you)
    } else if (ml > 0.05f && b.step != BotStep::Punch) {
        look = move * (1.0f / ml);
    } else if (!punching) {
        // STANDING, HE WATCHES YOU (user 2026-11-03: "HAVE THE BOT constantly look at the player when they are
        // stationary"): whenever his feet are still and his fists are not at a tree, he turns to face you -- and keeps
        // turning as you walk round him -- at kBotLookTurn, never a snap
        const Vec3 to(player_.pos.x - b.walker.pos.x, 0.0f, player_.pos.z - b.walker.pos.z);
        const float tl = std::sqrt(to.x * to.x + to.z * to.z);
        if (tl > 0.3f) {
            constexpr float kBotLookTurn = 4.0f;   // radians a second
            const Vec3 want = to * (1.0f / tl), cur = b.facing;
            const float cosA = std::clamp(cur.x * want.x + cur.z * want.z, -1.0f, 1.0f);
            const float ang = std::acos(cosA), step = std::min(ang, kBotLookTurn * dt);
            if (ang < 1e-3f) {
                look = want;
            } else {
                const float side = cur.x * want.z - cur.z * want.x >= 0.0f ? 1.0f : -1.0f;   // (the shorter way round)
                const float c = std::cos(step * side), s = std::sin(step * side);
                look = Vec3(cur.x * c - cur.z * s, 0.0f, cur.x * s + cur.z * c);
            }
        }
    }
    b.facing = look;
    b.walker.update(w, move, sprint, jump, false, false, dt);
    // NEVER UP A TREE (user 2026-10-30: "its jumping on top of trees. prevent this"): stood on one's boughs a moment, he
    // is set down on the ground beside it -- a clear spot (findClear) at the TERRAIN's height, not the boughs'
    // (UP in it: a stump or a log under his feet is a tree's too, and setting him down there only stood him back on it)
    if (b.walker.onGround && b.walker.onTree_ && b.walker.pos.y - walkGroundM(groundWorld(), b.walker.pos.x, b.walker.pos.z) > 1.3f) {
        if (b.onTreeMs < 0.0) b.onTreeMs = simMs_;
        if (simMs_ - b.onTreeMs > 250.0) {
            float x = b.walker.pos.x, z = b.walker.pos.z;
            b.walker.findClear(w, &x, &z);
            b.walker.pos = Vec3(x, walkGroundM(groundWorld(), x, z), z);
            b.walker.vy = 0.0f;
            b.walker.onTree_ = false;
            b.onTreeMs = -1.0;
            std::printf("v2: bot  was up a tree -- back on the ground\n"), std::fflush(stdout);
        }
    } else {
        b.onTreeMs = -1.0;
    }
    // HIS BODY, the player's clips on his speed (PlayerBody::publish)
    PlayerBody::State st;
    st.swimming = b.walker.swimming();
    st.airborne = !b.walker.onGround && !st.swimming;
    st.gun = b.job == BotJob::Fight;            // (the fight: the rifle's pose -- and down its sights while he sees you)
    st.aiming = st.gun && b.sees;
    botBody_.publish(world_, dt, b.walker.pos, b.facing, st, true);
    botGun();
    world_.botCollectAt = b.walker.pos + Vec3(0.0f, 1.1f, 0.0f);   // (the pieces fly to his chest)
}

// =====================================================================================================================
// THE FIGHT (/bot fight; fps.bat starts it with --bot-fight -- user 2026-11-09: "spawn a bot into the scene with an ar.
// let it shoot the player. the player can die. also let the player shoot the bot. once the bot dies it respawns")
//
// HE IS STILL THE PLAYER'S OWN PARTS: his feet the walk (botSteer's stuck dance included), his body the PlayerBody, his
// rounds the player's own Bullets (launched with shooter 1 -- they fly, drop and chip the map exactly as yours do; the
// hit test is ForestApp's hitActor in app_frame), your death the vitals' own (vitals_.hurt -> the meat, the curtain, the
// respawn), his the same meat (bakeVolume -> shatterVolume).
// =====================================================================================================================
void ForestApp::botFightStart() {
    Bot &b = bot_;
    b.job = BotJob::Fight;
    b.step = BotStep::Seek;
    b.hp = kFightHpMax;
    b.hurtMs = -1e9;
    b.deadUntilMs = -1.0;
    b.seenSinceMs = -1.0, b.sees = false, b.lookAtMs = 0.0, b.burstLeft = 0, b.nextShotMs = simMs_ + 800.0;
    b.holdFireUntilMs = simMs_ + 2500.0;   // (armed, he walks in a moment before he fires)
    b.strafeUntilMs = 0.0;
    b.spawnAt = b.walker.pos;
    // IN A LEVEL: his spawn is the far end -- your spawn turned through the map's middle
    if (world_.levelOn()) {
        const Vec3 you = player_.pos;
        if (const World::LevelMap *m = world_.levelMapAt(you.x, you.z)) {
            const float cx = 0.5f * (world_.levelMapMinX(*m) + world_.levelMapMaxX(*m));
            const float cz = 0.5f * (world_.levelMapMinZ(*m) + world_.levelMapMaxZ(*m));
            b.spawnAt = Vec3(2.0f * cx - you.x, you.y, 2.0f * cz - you.z);
        }
        // ...OR THE MAP'S OWN SPAWN POINTS when it has them (fps.bat's Tallac, 2026-11-10: its bounds run 300 m out over
        // the lake, and "your spawn turned through the middle" stood him out there): fightSpawnPick, as his respawns do
        bool fromNav = false;
        if (!nav_.tried) loadLevelNav();
        if (nav_.ok && !nav_.spawns.empty()) {
            Vec3 ns;
            float yd = 0.0f;
            if (fightSpawnPick(you, you.y, Vec3(1.0e9f, 0.0f, 1.0e9f), &ns, &yd)) b.spawnAt = ns, fromNav = true;
        }
        // (NOT placeOnGround: the level is ONE solid to the walk, and its clear-spot search set him down outside it --
        //  he fell off the map. The floor is flat: your feet's height, and the walk settles him on it)
        {   // (on the ground there -- a hill's, not your height)
            const float gy = levelGroundY(b.spawnAt.x, b.spawnAt.z, fromNav ? b.spawnAt.y : you.y);
            if (std::isfinite(gy)) b.spawnAt.y = gy;
        }
        b.walker.pos = b.spawnAt + Vec3(0.0f, 0.05f, 0.0f);
        b.walker.vy = 0.0f;
        const Vec3 to(you.x - b.walker.pos.x, 0.0f, you.z - b.walker.pos.z);
        const float tl = std::sqrt(to.x * to.x + to.z * to.z);
        if (tl > 1e-3f) b.facing = to * (1.0f / tl);
    }
    std::printf("v2: bot  FIGHT -- armed at (%.1f, %.1f, %.1f), %.0f hp\n", double(b.walker.pos.x), double(b.walker.pos.y),
                double(b.walker.pos.z), b.hp);
    std::fflush(stdout);
}

bool ForestApp::botLooksAtYou() {
    const Bot &b = bot_;
    const Vec3 eye = b.walker.pos + Vec3(0.0f, 1.6f, 0.0f);
    const Vec3 chest = player_.pos + Vec3(0.0f, 1.3f, 0.0f);
    const Vec3 d = chest - eye;
    const float L = length(d);
    if (L < 1e-3f || L > kBotFightRangeM) return false;
    static std::vector<Solid> sol;   // (the level -- and any placed cabin -- round the line's middle)
    sol.clear();
    const WalkWorld w = walkWorldRound(eye + d * 0.5f, 0.5f * L + 4.0f, &sol);
    const Vec3 u = d * (1.0f / L);
    for (float t = 0.6f; t < L - 0.6f; t += 0.25f)
        if (insideWorld(w, eye + u * t)) return false;
    return true;
}

void ForestApp::botShoot() {
    Bot &b = bot_;
    static std::mt19937 rng(0xB07u);
    std::uniform_real_distribution<float> u01(0.0f, 1.0f);
    const Vec3 f = b.facing;
    const Vec3 right(-f.z, 0.0f, f.x);
    const Vec3 muzzle = b.walker.pos + Vec3(0.0f, 1.42f, 0.0f) + f * 0.8f + right * 0.18f;
    const Vec3 aim = player_.pos + Vec3(0.0f, 1.0f + 0.6f * u01(rng), 0.0f);
    Vec3 dir = aim - muzzle;
    const float L = length(dir);
    if (L < 1e-3f) return;
    dir = dir * (1.0f / L);
    // THE SCATTER: a cone kBotSpreadRad wide -- he is good, not perfect (and the drop: aimed a little up, as fireGun zeroes)
    const Vec3 up0 = std::fabs(dir.y) < 0.95f ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(1.0f, 0.0f, 0.0f);
    const Vec3 sa = normalize(cross(dir, up0)), sb = cross(sa, dir);
    const float cone = (kBotSpreadRad + kBotSpreadPerM * L) * (b.burstLeft >= kBotBurstMin ? 1.4f : 1.0f);
    const float r = cone * std::sqrt(u01(rng)), a = 6.2831853f * u01(rng);
    dir = normalize(dir + sa * (r * std::cos(a)) + sb * (r * std::sin(a)));
    const float t = L / kMuzzleRifle;
    dir = normalize(dir * L + Vec3(0.0f, 0.5f * kBulletDrop * t * t, 0.0f));
    const int round = bullets_.launch(muzzle, dir, kBulletChipVox, kMuzzleRifle, /*shooter=*/1);
    if (round >= 0 && round < kBulletRounds) roundAim_[size_t(round)].slot = -1;   // (it follows nothing -- steerRounds)
    toolSfx_.gunFiredAt(std::clamp(10.0f / std::max(1.0f, L), 0.2f, 0.85f));
    vb::duckAmbience(std::clamp(10.0f / std::max(1.0f, L), 0.0f, 0.85f));
}

bool ForestApp::botBodyAt(const Vec3 &p) const {
    const Bot &b = bot_;
    if (!b.on || b.job != BotJob::Fight || b.deadUntilMs >= 0.0) return false;
    const float dx = p.x - b.walker.pos.x, dz = p.z - b.walker.pos.z;
    return dx * dx + dz * dz <= kBotBodyR * kBotBodyR && p.y >= b.walker.pos.y && p.y <= b.walker.pos.y + kBotBodyH;
}

void ForestApp::botTakeHit(const Vec3 &at, float dmg) {
    Bot &b = bot_;
    if (b.deadUntilMs >= 0.0) return;
    b.hp -= dmg;
    b.hurtMs = simMs_;
    // THE LIFE'S OWN SOUNDS (user 2026-11-09: "put a sound effect when the bot gets shot. the same sound effect when
    // shooting a deer for example"): a round in him is a struck deer's hit; the round that drops him, its kill
    if (b.hp > 0.0f) toolSfx_.lifeHit();
    else toolSfx_.lifeKilled();
    hitMark(b.hp <= 0.0f);   // (the hitmarker round the crosshair -- red on the kill)
    particles_.hitSparks(at, simMs_, /*red=*/true);   // (a red puff off him where it struck)
    std::printf("v2: bot  hit for %.0f -- %.0f hp left\n", double(dmg), double(std::max(0.0f, b.hp))), std::fflush(stdout);
    if (b.hp > 0.0f) {
        b.seenSinceMs = std::min(b.seenSinceMs < 0.0 ? simMs_ : b.seenSinceMs, simMs_ - kBotReactMs);   // (he turns on you)
        return;
    }
    // DOWN: the meat, as you break (app_actions' death block -- bakeVolume -> shatterVolume, tree-sized pieces)
    ++b.deaths;
    std::vector<uint8_t> vol;
    int vx = 0, vy = 0, vz = 0;
    Vec3 c;
    float yaw = 0.0f;
    if (botBody_.bakeVolume(&vol, &vx, &vy, &vz, &c, &yaw)) {
        static constexpr int kBotChunkVox = 45;   // (the player's kPlayerChunkVox)
        world_.shatterVolume(physics_, vol, vx, vy, vz, 0u, c, yaw, c, simMs_, kDebrisSoft, kBotChunkVox);
        particles_.deathBurst(c, simMs_);
        botBody_.shattered(c);
    }
    b.deadUntilMs = simMs_ + kBotRespawnMs;
    b.burstLeft = 0;
    std::printf("v2: bot  KILLED (%d deaths) -- back in %.0f s\n", b.deaths, kBotRespawnMs * 0.001), std::fflush(stdout);
}

void ForestApp::botFight(float dt, Vec3 *move, bool *sprint, bool *jump, Vec3 *look) {
    (void)dt;
    Bot &b = bot_;
    const bool youUp = !player_.dead && deathAtMs_ < 0.0;
    // (V2_BOT_TRACE=1: where he is every 2 s -- the headless check that he walks the lanes)
    static const bool trace = [] { const char *e = std::getenv("V2_BOT_TRACE"); return e && *e == '1'; }();
    static double traceAtMs = 0.0;
    if (trace && simMs_ >= traceAtMs) {
        traceAtMs = simMs_ + 2000.0;
        std::printf("v2: bot  trace t=%.0f s at (%.1f, %.1f, %.1f) %s, route %zu/%zu, you at (%.1f, %.1f)\n", simMs_ * 0.001,
                    double(b.walker.pos.x - nav_.mid.x + 32.0f), double(b.walker.pos.y - nav_.mid.y),
                    double(b.walker.pos.z - nav_.mid.z + 32.0f), b.sees ? "SEES YOU" : "hunting", b.pathAt, b.path.size(),
                    double(player_.pos.x - nav_.mid.x + 32.0f), double(player_.pos.z - nav_.mid.z + 32.0f)), std::fflush(stdout);
    }
    const Vec3 to(player_.pos.x - b.walker.pos.x, 0.0f, player_.pos.z - b.walker.pos.z);
    const float d = std::sqrt(to.x * to.x + to.z * to.z);
    const Vec3 toU = d > 1e-3f ? to * (1.0f / d) : b.facing;
    // HE LOOKS kBotLookMs apart (a line of insideWorld probes -- cheap, not free)
    if (simMs_ >= b.lookAtMs) {
        b.lookAtMs = simMs_ + kBotLookMs;
        b.sees = youUp && botLooksAtYou();
        if (b.sees && b.seenSinceMs < 0.0) b.seenSinceMs = simMs_;
        if (!b.sees) b.seenSinceMs = -1.0, b.burstLeft = 0;
    }
    if (!youUp) {   // you are down: he stands, and waits for you to come back
        *look = b.facing;
        return;
    }
    if (b.sees) {
        // IN SIGHT: keep his distance -- in when far, back when close, else strafe from side to side -- facing you
        *look = toU;
        const Vec3 side(-toU.z, 0.0f, toU.x);
        if (simMs_ >= b.strafeUntilMs) {
            static uint32_t s = 0x5EEDu;
            s = s * 1664525u + 1013904223u;
            b.strafeSign = (s >> 16) & 1 ? 1.0f : -1.0f;
            b.strafeUntilMs = simMs_ + 700.0 + double((s >> 8) % 1400u);
        }
        Vec3 m = side * (0.55f * b.strafeSign);
        // (closing in: down his route where the level has one -- straight at you walked him into the low wall between,
        //  fps6's yard, and pinned him there; botRouteGoal)
        Vec3 inU = toU;
        if (d > kBotFarM && world_.levelOn() && nav_.ok) {
            float nm = 2.0f;
            const Vec3 gp = botRouteGoal(&nm);
            const float gl = std::hypot(gp.x - b.walker.pos.x, gp.z - b.walker.pos.z);
            if (gl > 0.2f) inU = Vec3((gp.x - b.walker.pos.x) / gl, 0.0f, (gp.z - b.walker.pos.z) / gl);
        }
        if (d > kBotFarM) m = m * 0.4f + inU * 0.9f;
        else if (d < kBotCloseM) m = m * 0.5f - toU * 0.8f;
        // (strafed into a wall: the other way at once -- his walk would only slide along it)
        if (b.stuck > 0) b.strafeSign = -b.strafeSign, b.stuck = 0;
        *move = m;
        // ...AND HE SHOOTS: after his reaction, in bursts
        if (simMs_ - b.seenSinceMs >= kBotReactMs && simMs_ >= b.nextShotMs && simMs_ >= b.holdFireUntilMs && bootShown_) {
            if (b.burstLeft <= 0) b.burstLeft = kBotBurstMin + int((uint32_t(simMs_) >> 3) % uint32_t(kBotBurstMax - kBotBurstMin + 1));
            botShoot();
            --b.burstLeft;
            b.nextShotMs = simMs_ + (b.burstLeft > 0 ? kBotRoundGapMs : kBotBurstRestMs * (1.0 + 0.5 * double((uint32_t(simMs_) >> 4) % 100u) / 100.0));
        }
        // (headway for the stuck test above -- botSteer's own judge, kept up while he strafes)
        if (simMs_ - b.checkMs >= kBotCheckMs) {
            const float mv = length(Vec3(b.walker.pos.x - b.checkAt.x, 0.0f, b.walker.pos.z - b.checkAt.z));
            b.stuck = mv < 0.25f ? b.stuck + 1 : 0;
            b.checkAt = b.walker.pos, b.checkMs = simMs_;
        }
        return;
    }
    // OUT OF SIGHT: hunt you -- to where you are, round what is between (botSteer's side steps), facing his way
    // ...DOWN THE LANES when the level has routes (fps6.nav) -- botRouteGoal
    float nearM = 2.0f;
    const Vec3 goal = botRouteGoal(&nearM);
    botSteer(goal, nearM, move, sprint, jump);
    *sprint = false;
    const float ml = std::sqrt(move->x * move->x + move->z * move->z);
    *look = ml > 0.05f ? *move * (1.0f / ml) : toU;
}

// THE RIFLE IN HIS HANDS: your own assault rifle's model, a held model standing in the world (World's drop instance
// kBotGunDrop -- a dropped item's door), across his chest, its barrel along where he faces; nothing while he is dead
void ForestApp::botGun() {
    const Bot &b = bot_;
    const bool show = b.on && b.job == BotJob::Fight && b.deadUntilMs < 0.0 && rifleTool_ >= 0 &&
                      !held_.tool(rifleTool_).models.empty();
    if (!show) {
        world_.setDropInstance(kBotGunDrop, 0, nullptr, 0.0f, 0.0f, 0.0f, false);
        world_.flushDropInstances();
        return;
    }
    const Tool &t = held_.tool(rifleTool_);
    // IN HIS FISTS AS YOURS IS IN YOURS (user 2026-11-09: "adjust the guns position in 3rd person ... the bot and the
    // players gun position needs to be adjusted"): the player's own third-person hold (toolInFist, platform/app_frame.cpp)
    // -- the rifle by its rear in his right fist, the barrel along where he looks: at your chest while he sees you (down
    // the sights), his facing dipped to the low ready while he does not
    Vec3 look = b.facing;
    if (b.sees) {
        const Vec3 d = player_.pos + Vec3(0.0f, 1.3f, 0.0f) - (b.walker.pos + Vec3(0.0f, 1.6f, 0.0f));
        if (lengthSq(d) > 1e-4f) look = normalize(d);
    }
    HeldXform hx;
    if (!toolInFist(botBody_, t, b.sees, &hx, &look)) {
        world_.setDropInstance(kBotGunDrop, 0, nullptr, 0.0f, 0.0f, 0.0f, false);
        world_.flushDropInstances();
        return;
    }
    world_.setDropInstance(kBotGunDrop, t.models[0], hx.m, hx.tx, hx.ty, hx.tz, true);
    world_.flushDropInstances();
}

// -- THE SHOOTER'S HEALTH -- yours (the bot's is in tickBot / botTakeHit) ------------------------------------------------
float ForestApp::fightDamage(float distM) {
    return distM <= kFightCloseM ? 30.0f : distM <= kFightMidM ? 25.0f : 20.0f;
}

// ONE OF HIS ROUNDS IN YOU: the 100 down by the round, the 5-point bar following it (ceil(hp / 20)) through the vitals'
// own hurt -- so the bar, the red burst and the death (meat, curtain, respawn) are the game's as ever
void ForestApp::fightHitYou(float dmg, const char *why) {
    if (vitals_.hp * 20.0f < fightHp_) fightHp_ = float(vitals_.hp) * 20.0f;   // (a fall took some: start from there)
    fightHp_ = std::max(0.0f, fightHp_ - dmg);
    fightHurtMs_ = simMs_;
    const int pts = fightHp_ <= 0.0f ? 0 : std::max(1, int(std::ceil(fightHp_ / 20.0f)));
    if (pts < vitals_.hp) vitals_.hurt((vitals_.hp - pts) * kVitDmgPerPoint, why, /*bypass=*/true);
    else vitals_.hurtT = 1.0f;   // (a round that took no whole point still flashes the hurt)
}

// YOUR HEAL (drainVitals, in a level): nothing for kFightHealDelayMs after the last wound, then back to full at
// kFightHealPerS; the bar shows it point by point. Dead or getting up: full again for the next life.
void ForestApp::fightHealYou(float dt) {
    if (player_.dead || deathAtMs_ >= 0.0 || !vitals_.alive()) {
        fightHp_ = kFightHpMax;
        fightHurtMs_ = -1e9;
        return;
    }
    if (vitals_.hp * 20.0f < fightHp_ - 19.999f) fightHp_ = float(vitals_.hp) * 20.0f;   // (hurt some other way: a fall)
    if (fightHp_ < kFightHpMax && simMs_ - fightHurtMs_ >= kFightHealDelayMs) {
        fightHp_ = std::min(kFightHpMax, fightHp_ + kFightHealPerS * dt);
        if (fightHp_ >= kFightHpMax) std::printf("v2: you healed to full (%.1f s after your last wound)\n", (simMs_ - fightHurtMs_) * 0.001), std::fflush(stdout);
    }
    const int pts = std::min(kVitHpMax, std::max(1, int(std::ceil(fightHp_ / 20.0f - 1e-4f))));
    if (pts > vitals_.hp) vitals_.hp = pts;
}

// A SPAWN POINT (user 2026-11-09: "improve the spawns. your spawning me in the same spot over and over again"): the level
// map's floor on a 3 m grid, 3 m in from the rim, every spot with room to stand (nothing solid at the knees, the chest or
// the head, nor half a metre round), then -- of those far from `avoid` -- one at random, never within 6 m of `last`;
// facing the map's middle. False: no level map here.
float ForestApp::levelGroundY(float x, float z, float nearY) const {
    bool airAbove = false;
    for (float y = nearY + 4.0f; y > nearY - 4.0f; y -= 0.1f) {
        const bool solid = world_.levelSolidAtM(Vec3(x, y, z));
        if (solid && airAbove) return y + 0.05f;   // (the top of the voxel under the first air -- through a crown first)
        if (!solid) airAbove = true;
    }
    return std::numeric_limits<float>::quiet_NaN();
}

bool ForestApp::fightSpawnPick(const Vec3 &avoid, float floorY, const Vec3 &last, Vec3 *out, float *yawDeg) {
    // THE MAP'S OWN SPAWN POINTS when it has them (fps6.nav): CoD's way -- far from the other fighter AND out of his
    // sight first, then far, then any; never within 6 m of the last; facing the middle
    if (world_.levelOn() && !nav_.tried) loadLevelNav();
    if (nav_.ok && !nav_.spawns.empty()) {
        std::vector<Vec3> any, distant, hidden;
        for (const Vec3 &p : nav_.spawns) {
            if (std::hypot(p.x - last.x, p.z - last.z) < 6.0f) continue;
            any.push_back(p);
            if (std::hypot(p.x - avoid.x, p.z - avoid.z) < kFightSpawnFarM) continue;
            distant.push_back(p);
            if (!levelSeesLine(p + Vec3(0.0f, 1.6f, 0.0f), avoid + Vec3(0.0f, 1.5f, 0.0f))) hidden.push_back(p);
        }
        const std::vector<Vec3> &pool = !hidden.empty() ? hidden : !distant.empty() ? distant : any;
        if (!pool.empty()) {
            static std::mt19937 nrng(0x5BA4u);
            *out = pool[std::uniform_int_distribution<size_t>(0, pool.size() - 1)(nrng)];
            *yawDeg = std::atan2(nav_.mid.x - out->x, -(nav_.mid.z - out->z)) * 57.29578f;
            std::printf("v2: fight spawn (%.1f, %.1f) of %zu (%zu far, %zu out of sight)\n", double(out->x), double(out->z),
                        any.size(), distant.size(), hidden.size()), std::fflush(stdout);
            return true;
        }
    }
    const World::LevelMap *m = world_.levelMapAt(avoid.x, avoid.z);
    if (!m) m = world_.levelMapAt(last.x, last.z);
    if (!m) return false;
    const float x0 = world_.levelMapMinX(*m) + 3.0f, x1 = world_.levelMapMaxX(*m) - 3.0f;
    const float z0 = world_.levelMapMinZ(*m) + 3.0f, z1 = world_.levelMapMaxZ(*m) - 3.0f;
    const float cx = 0.5f * (x0 + x1), cz = 0.5f * (z0 + z1);
    std::vector<Vec3> roomy, distant;   // (not "far": a windows.h macro)
    for (float z = z0; z <= z1; z += 3.0f)
        for (float x = x0; x <= x1; x += 3.0f) {
            // (THE GROUND HERE, not one floor: the clearing's hills -- levelGroundY)
            const float gy = levelGroundY(x, z, floorY);
            bool clear = std::isfinite(gy);
            for (const float y : {0.3f, 1.0f, 1.7f})
                for (const Vec3 &o : {Vec3(0, 0, 0), Vec3(0.5f, 0, 0), Vec3(-0.5f, 0, 0), Vec3(0, 0, 0.5f), Vec3(0, 0, -0.5f)})
                    clear = clear && !world_.levelSolidAtM(Vec3(x + o.x, gy + y, z + o.z));
            if (!clear) continue;
            const Vec3 p(x, gy, z);
            const float dl = length(Vec3(p.x - last.x, 0.0f, p.z - last.z));
            if (dl < 6.0f) continue;
            roomy.push_back(p);
            if (length(Vec3(p.x - avoid.x, 0.0f, p.z - avoid.z)) >= kFightSpawnFarM) distant.push_back(p);
        }
    const std::vector<Vec3> &pool = distant.empty() ? roomy : distant;
    if (pool.empty()) return false;
    static std::mt19937 rng(0x5BA3u);
    *out = pool[std::uniform_int_distribution<size_t>(0, pool.size() - 1)(rng)];
    *yawDeg = std::atan2(cx - out->x, -(cz - out->z)) * 57.29578f;   // (yaw 0 = -z, as the console's /face)
    return true;
}

// THE LEVEL'S ROUTES: <level>.nav beside the .vox (tools/fps_map6.py) -- "map <name>", then "spawn x y z" and "node x y z"
// (metres from that map's corner, y over its ground) and "edge i j" (nodes numbered from 0). Read once, the first time
// the fight asks; no file, or nothing in it, and nav_.ok stays false (the old ways).
void ForestApp::loadLevelNav() {
    nav_ = LevelNav{};
    nav_.tried = true;
    const char *env = std::getenv("V2_LEVEL_VOX");
    if (!env || !*env) return;
    std::string path = asset(env);
    const size_t dot = path.find_last_of('.');
    if (dot != std::string::npos) path.resize(dot);
    path += ".nav";
    FILE *f = std::fopen(path.c_str(), "r");
    if (!f) return;
    const World::LevelMap *m = nullptr;
    const float groundY = world_.levelSpawn().y;   // (the floor's top, as the arrival stands on it)
    Vec3 at0(0.0f, 0.0f, 0.0f);
    char line[256], name[64];
    std::vector<std::pair<int, int>> edges;
    while (std::fgets(line, sizeof line, f)) {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        int i = 0, j = 0;
        if (line[0] == '#') continue;
        if (std::sscanf(line, "map %63s", name) == 1) {
            m = world_.findLevelMap(name);
            if (m) {
                at0 = Vec3(world_.levelMapMinX(*m), groundY, world_.levelMapMinZ(*m));
                nav_.mid = Vec3(0.5f * (world_.levelMapMinX(*m) + world_.levelMapMaxX(*m)), groundY,
                                0.5f * (world_.levelMapMinZ(*m) + world_.levelMapMaxZ(*m)));
            }
            continue;
        }
        if (!m) continue;
        if (std::sscanf(line, "spawn %f %f %f", &x, &y, &z) == 3) nav_.spawns.push_back(at0 + Vec3(x, y, z));
        else if (std::sscanf(line, "node %f %f %f", &x, &y, &z) == 3) nav_.nodes.push_back(at0 + Vec3(x, y, z));
        else if (std::sscanf(line, "edge %d %d", &i, &j) == 2) edges.emplace_back(i, j);
    }
    std::fclose(f);
    nav_.adj.assign(nav_.nodes.size(), std::vector<std::pair<int, float>>());
    int kept = 0;
    for (const auto &e : edges) {
        if (e.first < 0 || e.second < 0 || size_t(e.first) >= nav_.nodes.size() || size_t(e.second) >= nav_.nodes.size()) continue;
        const Vec3 &a = nav_.nodes[size_t(e.first)], &c = nav_.nodes[size_t(e.second)];
        const float d = std::hypot(c.x - a.x, c.z - a.z);
        nav_.adj[size_t(e.first)].emplace_back(e.second, d);
        nav_.adj[size_t(e.second)].emplace_back(e.first, d);
        ++kept;
    }
    nav_.ok = !nav_.nodes.empty() && kept > 0;
    std::printf("v2: level routes %s -- %zu spawn points, %zu nodes, %d edges%s\n", path.c_str(), nav_.spawns.size(),
                nav_.nodes.size(), kept, m ? "" : " (NO map line -- unused)"), std::fflush(stdout);
}

// A WALK FROM a TO b: nothing in the level at the knee (0.45 m) or the chest (1.2 m) over the line, nor 0.3 m to either
// side of it -- the generator's own test (fps_map6.blocked_on), so an edge it passed passes here
bool ForestApp::levelWalkClear(const Vec3 &a, const Vec3 &b) const {
    const float dx = b.x - a.x, dz = b.z - a.z, L = std::hypot(dx, dz);
    if (L < 1e-3f) return true;
    const float px = -dz / L, pz = dx / L;
    const int n = std::max(2, int(L / 0.15f));
    for (int i = 0; i <= n; ++i) {
        const float t = float(i) / float(n);
        const Vec3 p(a.x + dx * t, a.y + (b.y - a.y) * t, a.z + dz * t);
        for (const float h : {0.45f, 1.2f})
            for (const float o : {-0.3f, 0.0f, 0.3f})
                if (world_.levelSolidAtM(Vec3(p.x + px * o, p.y + h, p.z + pz * o))) return false;
    }
    return true;
}

bool ForestApp::levelSeesLine(const Vec3 &a, const Vec3 &b) const {
    const Vec3 d = b - a;
    const float L = length(d);
    const int n = std::max(2, int(L / 0.25f));
    for (int i = 1; i < n; ++i)
        if (world_.levelSolidAtM(a + d * (float(i) / float(n)))) return false;
    return true;
}

// THE NEAREST NODE p CAN WALK TO in a straight line (of its 8 nearest -- a node on the deck counts its height thrice);
// none clear, the nearest anyway
int ForestApp::navNearest(const Vec3 &p) const {
    std::vector<std::pair<float, int>> by;
    by.reserve(nav_.nodes.size());
    for (size_t i = 0; i < nav_.nodes.size(); ++i) {
        const Vec3 &n = nav_.nodes[i];
        by.emplace_back(std::hypot(n.x - p.x, n.z - p.z) + 3.0f * std::fabs(n.y - p.y), int(i));
    }
    if (by.empty()) return -1;
    std::sort(by.begin(), by.end());
    for (size_t k = 0; k < by.size() && k < 8; ++k)
        if (levelWalkClear(p, nav_.nodes[size_t(by[k].second)])) return by[k].second;
    return by[0].second;
}

// WHERE TO WALK NEXT TOWARD YOU: in a level with routes (fps6.nav), node to node along the graph (his lane taste this
// life, routeSeed), planned again every kBotPlanMs, skipping ahead whenever the node after is already a clear walk; the
// last stretch -- and any level without routes -- straight at you. *nearM: how near counts as there.
Vec3 ForestApp::botRouteGoal(float *nearM) {
    Bot &b = bot_;
    *nearM = 2.0f;
    if (world_.levelOn() && !nav_.tried) loadLevelNav();
    if (!world_.levelOn() || !nav_.ok) return player_.pos;
    if (b.path.empty() || simMs_ >= b.planAtMs) {
        navPlan(b.walker.pos, player_.pos);
        b.planAtMs = simMs_ + kBotPlanMs;
    }
    while (b.pathAt < b.path.size()) {
        const Vec3 &n = nav_.nodes[size_t(b.path[b.pathAt])];
        if (std::hypot(n.x - b.walker.pos.x, n.z - b.walker.pos.z) > kBotNodeM) break;
        ++b.pathAt;
    }
    if (b.pathAt + 1 < b.path.size() && simMs_ >= b.skipAtMs) {
        b.skipAtMs = simMs_ + 250.0;
        if (levelWalkClear(b.walker.pos, nav_.nodes[size_t(b.path[b.pathAt + 1])])) ++b.pathAt;
    }
    if (b.pathAt >= b.path.size()) return player_.pos;
    *nearM = 0.3f;
    return nav_.nodes[size_t(b.path[b.pathAt])];
}

// HIS ROUTE TO YOU: the cheapest way along the lanes from his node to yours, each edge's cost jittered 1x..1.8x by his
// lane taste this life (routeSeed) -- one life he comes through the houses, the next down the long cut, as players do
bool ForestApp::navPlan(const Vec3 &from, const Vec3 &to) {
    Bot &b = bot_;
    const int s = navNearest(from), t = navNearest(to);
    if (s < 0 || t < 0) {
        b.path.clear(), b.pathAt = 0;
        return false;
    }
    const size_t N = nav_.nodes.size();
    const float kInf = std::numeric_limits<float>::infinity();
    std::vector<float> dist(N, kInf);
    std::vector<int> prev(N, -1);
    using QE = std::pair<float, int>;
    std::priority_queue<QE, std::vector<QE>, std::greater<QE>> q;
    dist[size_t(s)] = 0.0f;
    q.push(QE(0.0f, s));
    while (!q.empty()) {
        const QE top = q.top();
        q.pop();
        const int u = top.second;
        if (top.first > dist[size_t(u)]) continue;
        if (u == t) break;
        for (const auto &e : nav_.adj[size_t(u)]) {
            const int v = e.first;
            uint32_t h = b.routeSeed * 2654435761u ^ uint32_t(std::min(u, v)) * 40503u ^ uint32_t(std::max(u, v)) * 69069u;
            h ^= h >> 15, h *= 2246822519u, h ^= h >> 13;
            const float c = e.second * (1.0f + 0.8f * float(h & 1023u) / 1023.0f);
            if (top.first + c < dist[size_t(v)]) {
                dist[size_t(v)] = top.first + c;
                prev[size_t(v)] = u;
                q.push(QE(dist[size_t(v)], v));
            }
        }
    }
    b.path.clear(), b.pathAt = 0;
    if (!(dist[size_t(t)] < kInf)) return false;
    for (int k = t; k >= 0; k = prev[size_t(k)]) b.path.push_back(k);
    std::reverse(b.path.begin(), b.path.end());
    // (already past his first node: on to the second -- no step back each time he plans again)
    if (b.path.size() > 1 && levelWalkClear(from, nav_.nodes[size_t(b.path[1])])) b.pathAt = 1;
    return true;
}

void ForestApp::botLabel(const Vec3 &camPos, const Vec3 &camDir) {
    V2Holo &h = tracer_.holo[kHoloBot];
    h = V2Holo{};
    for (int i = 0; i < kHoloBotSays; ++i) tracer_.holo[kHoloBotSay0 + i] = V2Holo{};
    if (!bot_.on || pauseOpen_ || menuOpen_) return;
    const Vec3 at = bot_.walker.pos + Vec3(0.0f, kBotLabelM, 0.0f);
    const float d = length(at - camPos);
    if (d > kBotLabelFarM) return;
    const Vec3 side = cross(camDir, Vec3(0.0f, 1.0f, 0.0f));
    if (lengthSq(side) < 1e-6f) return;   // straight down: no "right" to read along
    const Vec3 rt = normalize(side);
    const Vec3 up = cross(rt, camDir);
    // his words' size: what the name tag's was -- never smaller on screen than ~0.75x cinema's names far off; drawn over
    // the world (Tonemap's onTop) (halved -- user 2026-10-30: "make the bot text twice as smaller")
    const float cellM = 0.5f * maxf(0.03f, 1.5f * kCineNameCellPerM * d);
    // white (user 2026-10-30: "make the bot text white" -- it was his shirt's cyan)
    const float3 tint(kLabelNits, kLabelNits, kLabelNits);
    // (NO NAME ANY MORE -- user 2026-10-30: "remove the bot name text". kHoloBot stays cleared above; his words take its place)
    // -- WHAT HE SAYS, over his head (user 2026-10-30: "the bot doesnt talk to me.. it just says ..."): his model's line,
    //    word-wrapped to kSayLine glyphs, up to kHoloBotSays / 2 lines, the bottom line where the name was; "..." while he
    //    thinks. (The console's corner line has it too -- it was the only place, and you are looking at him.)
    std::string say = bot_.say;
    if (botBrain_.busy()) say = "...";
    else if (nowSeconds() >= bot_.sayUntil) say.clear();
    if (say.empty()) return;
    constexpr int kSayLine = 2 * kHoloMaxGlyphs, kSayLines = (kHoloBotSays - 1) / 2;
    std::vector<std::string> lines;
    while (!say.empty() && int(lines.size()) < kSayLines) {
        size_t cut = say.size();
        if (cut > size_t(kSayLine)) {
            cut = say.find_last_of(' ', size_t(kSayLine));
            if (cut == std::string::npos || cut == 0) cut = size_t(kSayLine);
        }
        lines.push_back(say.substr(0, cut));
        say = say.substr(cut);
        while (!say.empty() && say[0] == ' ') say.erase(0, 1);
    }
    const float lineH = float(kHoloRows + 3) * cellM;
    // THE GREY PILL UNDER THEM, the console's (Tonemap pillCover): white words on a bright sky were all but unreadable
    {
        int widest = 0;
        for (const std::string &l : lines) widest = std::max(widest, int(l.size()));
        const float wide = float(widest * kHoloAdvance - (kHoloAdvance - kHoloCols)) * cellM;
        const float inkH = float(int(lines.size()) - 1) * lineH + float(kHoloRows) * cellM;
        const float r = 0.5f * inkH + 2.5f * cellM;
        // (the lines' middle: the bottom line's centre is `at`, the top's lines.size() - 1 line-heights over it)
        const Vec3 c = at + up * (0.5f * lineH * float(lines.size() - 1));
        V2Holo &p = tracer_.holo[kHoloBotSay0 + kHoloBotSays - 1];
        p.org = float3(c.x, c.y, c.z);
        p.right = float3(rt.x, rt.y, rt.z);
        p.up = float3(up.x, up.y, up.z);
        p.cell = r;
        p.pad1 = 0.5f * wide + r;
        p.pad0 = 6.0f;
        p.count = 1u;   // (a slot with no glyphs is not live)
        const float alpha = 0.55f;
        std::memcpy(&p.bits[0].x, &alpha, sizeof alpha);
    }
    for (size_t li = 0; li < lines.size(); ++li) {
        // bottom line at `at`, the rest stacked up from it
        const Vec3 mid = at + up * (lineH * float(lines.size() - 1 - li));
        const std::string &l = lines[li];
        const float wide = float(holoWidthCells(l.substr(0, size_t(kHoloMaxGlyphs)))) +
                           (l.size() > size_t(kHoloMaxGlyphs) ? float(kHoloAdvance + holoWidthCells(l.substr(size_t(kHoloMaxGlyphs)))) : 0.0f);
        const Vec3 left = mid - rt * (0.5f * wide * cellM);
        for (int k = 0; k < 2; ++k) {
            const size_t from = size_t(k * kHoloMaxGlyphs);
            if (from >= l.size()) break;
            const std::string part = l.substr(from, size_t(kHoloMaxGlyphs));
            const Vec3 m = left + rt * ((float(int(from) * kHoloAdvance) + 0.5f * float(holoWidthCells(part))) * cellM);
            holoSetWord(tracer_.holo[kHoloBotSay0 + int(li) * 2 + k], part, float3(m.x, m.y, m.z), float3(rt.x, rt.y, rt.z),
                        float3(up.x, up.y, up.z), cellM, tint);
        }
    }
}

}   // namespace v2
