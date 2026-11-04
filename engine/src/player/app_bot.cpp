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
constexpr float kBotLabelM = 2.3f;            // his name, this far over his feet (he is 2.0 m)
constexpr float kBotLabelFarM = 120.0f;       // ...and not past this
}   // namespace

std::string ForestApp::botCommand(const std::string &arg, const std::string &rawArg) {
    Bot &b = bot_;
    if (!botBody_.ready()) return "bot: his body did not load (game/assets/player)";
    if (arg.empty() || arg == "summon" || arg == "dismiss" || arg == "unsummon") {
        const bool want = arg.empty() ? !b.on : arg == "summon";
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
    if (arg == "help") return "bot: /bot, wood, stone, pause, follow, come, give -- or just talk to me";
    // ANYTHING ELSE IS SAID TO HIM: his model picks the verb and answers (botBrain_ -- the answer lands in tickBot)
    if (!botBrain_.available()) return "bot: he has no words in this build -- " + botBrain_.whyNot() + " (/bot help)";
    if (!b.on) botSummon();
    if (!botBrain_.ask(rawArg, botSituation())) return "bot: still thinking about the last thing you said";
    return "bot: ...";
}

// (the shape kShots in botbrain.cpp show him -- keep the two alike)
std::string ForestApp::botSituation() {
    const Bot &b = bot_;
    static const char *kJob[] = {"standing still", "felling trees", "following you", "walking over to you", "breaking boulders"};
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
    if (ml > 0.05f && b.step != BotStep::Punch) {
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
    botBody_.publish(world_, dt, b.walker.pos, b.facing, st, true);
    world_.botCollectAt = b.walker.pos + Vec3(0.0f, 1.1f, 0.0f);   // (the pieces fly to his chest)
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
