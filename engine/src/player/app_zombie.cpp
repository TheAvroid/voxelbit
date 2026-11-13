// ---------------------------------------------------------------------------
// app_zombie.cpp -- the BODIES of the ForestApp methods declared in player/app_zombie.inl: THE ZOMBIES.
//
// (user 2026-11-13: "can you create another npc that uses the same build as the character but can you texture it too
//  look like a zombie. then give it the same behaviors as a zombie. have it walk towards the player and attack the
//  player. let me spawn in a zombie with /zombie. put the zombie on the fps.bat map" + "also give the zombie zombie
//  sounds")
//
// Read the .inl first: each is the player's own walk and body (the bot's way, player/app_bot.cpp), his colours turned
// (PlayerBody::zombify) and his arms out in front (PlayerBody::poseZombie).
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include <cstdlib>
#include <algorithm>
#include <cmath>

namespace v2 {

namespace {
constexpr float kZombieHp = 100.0f;          // the shooter's 100 (the bot's, yours): 4 rifle rounds, 2 to the head
constexpr float kZombieHeadMul = 2.0f;       // a round in his head does twice (a zombie goes down to the head)
constexpr float kZombieHeadM = 0.45f;        // ...the top this much of him (he leans in: his head is low)
constexpr float kZombieBodyR = 0.45f;        // his body to a round: a column this wide...
constexpr float kZombieBodyH = 1.95f;        // ...this tall...
constexpr float kZombieBodyFwdM = 0.15f;     // ...this far forward of his feet (the lean)
constexpr float kZombieSpawnM = 9.0f;        // /zombie: this far in front of you
constexpr float kZombieLeashM = 220.0f;      // further than this from you (you flew off) and he is gone (or, resident, back)
constexpr float kZombieReachM = 1.05f;       // he walks until this near (your body stops him a little nearer)
constexpr float kZombieClawStartM = 1.6f;    // he swipes from this near...
constexpr float kZombieHitM = 1.9f;          // ...and it lands if you are still this near when it comes down
constexpr double kZombieClawMs = 900.0;      // a swipe, up to back out (PlayerBody::poseZombie)...
constexpr float kZombieClawHitFrac = 0.48f;  // ...landing this far through it (the arms at the bottom of the slash)
constexpr double kZombieClawGapMs = 450.0;   // ...and this long between two
// THE CLAW'S DAMAGE: in a level the shooter's 100 a life (40: three swipes and you are down, the heal as ever); in the
// wood one point of the five
constexpr float kZombieClawDmg = 40.0f;
constexpr double kZombieRespawnMs = 4000.0;  // --zombie's: back this long after you kill him
constexpr double kZombieArriveMs = 2500.0;   // --zombie's first: this long after the loading screen goes
constexpr double kZombieCheckMs = 700.0;     // headway judged this often (the side step round what blocks him)
constexpr float kZombieGroanFarM = 40.0f;    // his groans heard out to here, fading
// CLIMBING OUT OF THE GROUND: from this far under, over this long (zombieSunk), dust off the hole this often
constexpr float kZombieRiseDepthM = 2.0f;
constexpr double kZombieRiseMs = 2600.0;
constexpr double kZombieDustMs = 380.0;
// MORE AS TIME GOES ON (--zombie): one more of the map's own this often, up to kZombieMax
constexpr double kZombieWaveMs = 30000.0;
// A RAGDOLL (a level): he lies this long, then is gone -- the map's own climbs out again elsewhere
// DEAD: he lies kZombieSinkAfterMs, then sinks kZombieSinkDepthM into the ground over kZombieSinkMs and is gone (user
// 2026-11-13: "when the zombies die, have them sink into the ground after 5 seconds") -- in a level the ragdoll drawn
// lower (PlayerBody::ragSinkM), in the wood his meat sinks as roadkill's does (World::sinkExpiredMeat)
constexpr double kZombieSinkAfterMs = 5000.0;
constexpr double kZombieSinkMs = 3000.0;
constexpr float kZombieSinkDepthM = 2.2f;
constexpr double kZombieRagdollMs = kZombieSinkAfterMs + kZombieSinkMs;
}   // namespace

float ForestApp::zombieRand() {
    zombieRng_ = zombieRng_ * 1664525u + 1013904223u;
    return float((zombieRng_ >> 8) & 0xFFFFu) / 65535.0f;
}

std::string ForestApp::zombieCommand(const std::string &arg) {
    if (!zombieBody_.ready()) return "zombie: its body did not load (game/assets/player)";
    if (arg == "clear" || arg == "off" || arg == "remove") {
        int n = 0;
        for (Zombie &z : zombies_) n += z.on ? 1 : 0;
        zombieClear();
        char buf[96];
        std::snprintf(buf, sizeof buf, "zombie: %d gone", n);
        return buf;
    }
    if (arg == "help") return "zombie: /zombie spawns one in front of you, /zombie clear removes them all";
    const int i = zombieSpawn(false);
    if (i < 0) return "zombie: no room for one here";
    int n = 0;
    for (Zombie &z : zombies_) n += z.on ? 1 : 0;
    char buf[96];
    std::snprintf(buf, sizeof buf, "zombie: here (%d up) -- /zombie clear removes them", n);
    return buf;
}

void ForestApp::zombieClear() {
    for (Zombie &z : zombies_)
        if (z.on) {
            z.on = false;
            z.body.hide(world_);
        }
}

int ForestApp::zombieSpawn(bool resident) {
    if (!zombieBody_.ready()) return -1;
    // a free one -- or, all up, the oldest that is not the map's own (a /zombie one) goes for it
    int pick = -1;
    for (int i = 0; i < kZombieMax && pick < 0; ++i)
        if (!zombies_[i].on) pick = i;
    if (pick < 0)
        for (int i = 0; i < kZombieMax; ++i)
            if (!zombies_[i].resident && (pick < 0 || zombies_[i].bornMs < zombies_[pick].bornMs)) pick = i;
    if (pick < 0) return -1;
    Zombie &z = zombies_[pick];
    if (z.on) z.body.hide(world_);
    z = Zombie{};
    z.body = zombieBody_;
    z.body.asPeer(kZombieSlot0 + pick * kPlayerBodySlots);
    z.on = true;
    z.resident = resident;
    z.hp = kZombieHp;
    z.pace = 0.20f + 0.12f * zombieRand();   // (1.0 .. 1.6 m/s of the player's 5 m/s walk: you can outrun him)
    z.bornMs = simMs_;
    z.walker.walk = player_.walk;
    z.walker.eye = player_.eye;
    zombiePlace(z, resident);   // (...and he starts climbing out -- zombieRiseStart)
    std::printf("v2: zombie %d up at (%.1f, %.1f, %.1f)%s, %.1f m/s\n", pick, double(z.walker.pos.x), double(z.walker.pos.y),
                double(z.walker.pos.z), resident ? " (the map's own)" : "", double(z.pace * player_.walk));
    std::fflush(stdout);
    return pick;
}

void ForestApp::zombiePlace(Zombie &z, bool farEnd) {
    const Vec3 you = player_.pos;
    const Vec3 f = forward();
    const float fl = std::sqrt(f.x * f.x + f.z * f.z);
    const Vec3 ahead = fl > 1e-3f ? Vec3(f.x / fl, 0.0f, f.z / fl) : Vec3(0.0f, 0.0f, 1.0f);
    Vec3 at(you.x + ahead.x * kZombieSpawnM, you.y, you.z + ahead.z * kZombieSpawnM);
    if (world_.levelOn()) {
        // THE MAP'S FAR END (--zombie's): an open spot far from you, never where he came back last -- the fight's spawns
        if (farEnd) {
            Vec3 sp;
            float yd = 0.0f;
            if (fightSpawnPick(you, you.y, z.lastSpawn, &sp, &yd)) at = sp, z.lastSpawn = sp;
        }
        // (NOT placeOnGround in a level: it is ONE solid to the walk, and its clear-spot search sets him outside it --
        //  the bot's lesson. The floor under that point, and the walk settles him on it)
        const float gy = levelGroundY(at.x, at.z, at.y);
        if (std::isfinite(gy)) at.y = gy;
        z.walker.pos = at + Vec3(0.0f, 0.05f, 0.0f);
    } else {
        z.walker.pos = you;   // (his walk world is built round him: there first)
        z.walker.placeOnGround(zombieWalkWorld(z), at.x, at.z);
    }
    z.walker.vy = 0.0f;
    const Vec3 to(you.x - z.walker.pos.x, 0.0f, you.z - z.walker.pos.z);
    const float tl = std::sqrt(to.x * to.x + to.z * to.z);
    z.facing = tl > 1e-3f ? to * (1.0f / tl) : Vec3(-ahead.x, 0.0f, -ahead.z);
    z.checkAt = z.walker.pos, z.checkMs = simMs_, z.stuck = 0, z.sideUntilMs = 0.0;
    z.clawT0 = -1.0;
    zombieRiseStart(z);   // (wherever he is put, he comes up out of the ground there)
}

// -- OUT OF THE GROUND (user 2026-11-13: "can you have the zombies spawn by crawling out of the ground") -----------------
void ForestApp::zombieRiseStart(Zombie &z) {
    z.riseT0 = simMs_;
    z.dustAtMs = simMs_;
    z.groanAtMs = simMs_ + kZombieRiseMs * 0.35 + 400.0 * double(zombieRand());   // (a groan as his head breaks through)
    z.nextClawMs = std::max(z.nextClawMs, simMs_ + kZombieRiseMs + 400.0);
}

float ForestApp::zombieSunk(const Zombie &z) const {
    if (z.riseT0 < 0.0) return 0.0f;
    const float u = float((simMs_ - z.riseT0) / kZombieRiseMs);
    if (u >= 1.0f) return 0.0f;
    // up in hauls, not a lift: eased out (fast through the earth, slow at the top), with a lurch a haul
    const float e = 1.0f - (1.0f - u) * (1.0f - u);
    const float lurch = 0.06f * std::fabs(std::sin(u * 3.14159265f * 3.0f)) * (1.0f - u);
    return std::max(0.0f, kZombieRiseDepthM * (1.0f - e) - lurch);
}

auto ForestApp::zombieWalkWorld(Zombie &z) -> WalkWorld {
    world_.collidersNear(z.walker.pos, 6.0f, &z.solids, /*withToolOnly=*/true);
    if (clip_.ok) {
        const size_t t0 = z.solids.size();
        trees_.trunksNear(clip_.originX + z.walker.pos.x, clip_.originZ + z.walker.pos.z, 6.0f, clip_.originX, clip_.originZ,
                          clip_.datumY, &z.solids);
        for (size_t q = t0; q < z.solids.size(); ++q) world_.decorateSwingTree(z.solids[q]);
    }
    // YOU, THE BOT AND THE OTHER ZOMBIES: an upright column a body wide each -- they crowd you, not walk through you or
    // each other
    const auto body = [&](const Vec3 &feet, float r) {
        const float dx = feet.x - z.walker.pos.x, dz = feet.z - z.walker.pos.z;
        if (dx * dx + dz * dz > 6.0f * 6.0f || dx * dx + dz * dz < 1e-4f) return;
        Solid s;
        s.cx = feet.x, s.cz = feet.z;
        s.hx = s.hz = r;
        s.top = feet.y + 1.85f;
        z.solids.push_back(s);
    };
    if (!player_.dead) body(player_.pos, 0.32f);
    if (bot_.on) body(bot_.walker.pos, 0.32f);
    for (const Zombie &o : zombies_)
        if (&o != &z && o.on && o.deadUntilMs < 0.0) body(o.walker.pos, 0.28f);
    if (world_.levelOn()) {
        Solid lv;
        if (world_.levelSolid(&lv)) z.solids.push_back(lv);
    }
    WalkWorld w = groundWorld();
    if (world_.levelOn() || (world_.terrain.groundless && !world_.terrain.groundTopVox)) w.terrain = nullptr;
    w.solids = z.solids.data();
    w.solidCount = int(z.solids.size());
    w.foliage = foliageIds_;
    return w;
}

int ForestApp::zombieAt(const Vec3 &p) const {
    for (int i = 0; i < kZombieMax; ++i) {
        const Zombie &z = zombies_[i];
        if (!z.on || z.deadUntilMs >= 0.0) continue;
        const float cx = z.walker.pos.x + z.facing.x * kZombieBodyFwdM, cz = z.walker.pos.z + z.facing.z * kZombieBodyFwdM;
        const float dx = p.x - cx, dz = p.z - cz;
        // (still climbing out: only what is above the ground -- the body drawn zombieSunk lower)
        const float base = z.walker.pos.y - zombieSunk(z);
        if (dx * dx + dz * dz <= kZombieBodyR * kZombieBodyR && p.y >= std::max(base, z.walker.pos.y) && p.y <= base + kZombieBodyH)
            return i;
    }
    return -1;
}

bool ForestApp::zombieHead(int i, const Vec3 &p) const {
    return i >= 0 && i < kZombieMax &&
           p.y >= zombies_[i].walker.pos.y - zombieSunk(zombies_[i]) + kZombieBodyH - kZombieHeadM;
}

void ForestApp::zombieTakeHit(int i, const Vec3 &at, float dmg) {
    Zombie &z = zombies_[i];
    if (!z.on || z.deadUntilMs >= 0.0) return;
    z.hp -= dmg;
    const bool kill = z.hp <= 0.0f;
    if (kill) toolSfx_.lifeKilled();
    else toolSfx_.lifeHit();
    hitMark(kill);
    particles_.hitSparks(at, simMs_, /*red=*/true);
    const float d = length(z.walker.pos - player_.pos);
    const float g = std::clamp(1.0f - (d - 3.0f) / kZombieGroanFarM, 0.25f, 1.0f);
    std::printf("v2: zombie %d hit for %.0f -- %.0f hp left\n", i, double(dmg), double(std::max(0.0f, z.hp))), std::fflush(stdout);
    if (!kill) {
        // a cry (not every round: a burst would be one long scream) and a flinch, and the next swipe a moment later
        if (zombieRand() < 0.6f) toolSfx_.zombieSound(ZombieSound::Hurt, g);
        z.body.act((z.hp > 50.0f) ? "hit_chest" : "hit_head", true, 0.3f);
        z.nextClawMs = std::max(z.nextClawMs, simMs_ + 350.0);
        return;
    }
    toolSfx_.zombieSound(ZombieSound::Death, g);
    z.clawT0 = -1.0;
    // DOWN IN A LEVEL: A RAGDOLL (user 2026-11-13: "on fps.bat can you introduce ragdol physics instead of the zombies
    // bursting") -- the player's own (PlayerBody::startRagdoll: every limb a rigid tetrahedron, pinned at the joints,
    // under the one gravity), knocked over away from you, on the level's floor where he fell (flat: one height); he lies
    // kZombieRagdollMs, then is gone (the map's own climbs out somewhere else)
    if (world_.levelOn()) {
        const float gy0 = levelGroundY(z.walker.pos.x, z.walker.pos.z, z.walker.pos.y);
        const float floorY = std::isfinite(gy0) ? gy0 : z.walker.pos.y;
        z.body.ground = [floorY](float, float) { return floorY; };
        Vec3 away(z.walker.pos.x - player_.pos.x, 0.0f, z.walker.pos.z - player_.pos.z);
        const float al = std::sqrt(away.x * away.x + away.z * away.z);
        away = al > 1e-3f ? away * (1.0f / al) : z.facing * -1.0f;
        if (z.body.startRagdoll(Vec3(away.x * 1.2f, 0.4f, away.z * 1.2f), away * 3.2f)) {
            z.deadUntilMs = simMs_ + kZombieRagdollMs;
            std::printf("v2: zombie %d KILLED -- ragdoll, sinking in %.0f s%s\n", i, kZombieSinkAfterMs / 1000.0,
                        z.resident ? ", another climbs out after" : ""), std::fflush(stdout);
            return;
        }
    }
    // DOWN (the wood): the meat, as you and the bot break (bakeVolume -> shatterVolume) -- food there
    std::vector<uint8_t> vol;
    int vx = 0, vy = 0, vz = 0;
    Vec3 c;
    float yaw = 0.0f;
    if (z.body.bakeVolume(&vol, &vx, &vy, &vz, &c, &yaw)) {
        static constexpr int kZombieChunkVox = 45;   // (the player's kPlayerChunkVox)
        // (his meat sinks kZombieSinkAfterMs after he falls: a life of its own -- sinkExpiredMeat starts the sink 2 s
        //  before it is up)
        world_.meatLifeOverride = kZombieSinkAfterMs + 2000.0;
        world_.shatterVolume(physics_, vol, vx, vy, vz, 0u, c, yaw, c, simMs_, kDebrisSoft, kZombieChunkVox);
        world_.meatLifeOverride = 0.0;
        particles_.deathBurst(c, simMs_);
        z.body.shattered(c);
    }
    z.deadUntilMs = simMs_ + (z.resident ? kZombieRespawnMs : 100.0);
    std::printf("v2: zombie %d KILLED%s\n", i, z.resident ? " -- another in 4 s" : ""), std::fflush(stdout);
}

void ForestApp::tickZombies(float dt) {
    if (opt_.playerBuild || !zombieBody_.ready()) return;
    // --zombie (fps.bat): the map's own, once, a moment after you are in
    if (opt_.zombie && !zombieAutoDone_ && bootShown_) {
        if (zombieGoMs_ < 0.0) zombieGoMs_ = simMs_;
        if (simMs_ - zombieGoMs_ >= kZombieArriveMs) {
            zombieAutoDone_ = true;
            if (zombieSpawn(true) >= 0) zombieWave_ = 1;
            zombieWaveAtMs_ = simMs_ + kZombieWaveMs;
        }
    }
    const bool youUp = !player_.dead && deathAtMs_ < 0.0 && bootShown_;
    // ...AND ONE MORE EVERY kZombieWaveMs (user 2026-11-13: "can you also progressively spawn more zombies as time goes
    // on"): another of the map's own, out of the ground away from you, up to kZombieMax (a /zombie one makes room)
    if (opt_.zombie && zombieAutoDone_ && zombieWaveAtMs_ >= 0.0 && simMs_ >= zombieWaveAtMs_) {
        zombieWaveAtMs_ = simMs_ + kZombieWaveMs;
        if (zombieWave_ < kZombieMax && youUp && zombieSpawn(true) >= 0) {
            ++zombieWave_;
            std::printf("v2: zombie wave -- %d of the map's own now\n", zombieWave_), std::fflush(stdout);
        }
    }
    for (int i = 0; i < kZombieMax; ++i) {
        Zombie &z = zombies_[i];
        if (!z.on) continue;
        // DEAD: meat (nothing of him drawn) -- then gone, or (the map's own) back at the far end
        if (z.deadUntilMs >= 0.0) {
            if (simMs_ < z.deadUntilMs) {
                PlayerBody::State st;
                st.dead = true;
                if (z.body.ragdollOn()) {   // (lying kZombieSinkAfterMs, then down into the ground -- eased in)
                    const double since = simMs_ - (z.deadUntilMs - kZombieRagdollMs);
                    const float u = float(std::clamp((since - kZombieSinkAfterMs) / kZombieSinkMs, 0.0, 1.0));
                    z.body.ragSinkM = kZombieSinkDepthM * u * u * (3.0f - 2.0f * u);
                }
                z.body.publish(world_, dt, z.walker.pos, z.facing, st, true);
                continue;
            }
            if (!z.resident) {
                z.on = false;
                z.body.hide(world_);
                continue;
            }
            z.deadUntilMs = -1.0;
            z.hp = kZombieHp;
            z.pace = 0.20f + 0.12f * zombieRand();
            zombiePlace(z, true);   // (...climbing out of the ground there -- zombieRiseStart)
            std::printf("v2: zombie %d back at (%.1f, %.1f)\n", i, double(z.walker.pos.x), double(z.walker.pos.z)), std::fflush(stdout);
        }
        // FAR FROM YOU (you flew off), or fallen out of the world: gone -- or, the map's own, back
        {
            const float dx = z.walker.pos.x - player_.pos.x, dz = z.walker.pos.z - player_.pos.z;
            const bool lost = !std::isfinite(z.walker.pos.y) || z.walker.pos.y < player_.pos.y - 60.0f;
            if (lost || dx * dx + dz * dz > kZombieLeashM * kZombieLeashM) {
                if (!z.resident) {
                    z.on = false;
                    z.body.hide(world_);
                    continue;
                }
                zombiePlace(z, true);
            }
        }
        // CLIMBING OUT OF THE GROUND: where he will stand, drawn zombieSunk under it, arms hauling, dust off the hole --
        // turning to face you, neither walking nor clawing
        if (z.riseT0 >= 0.0) {
            const double since = simMs_ - z.riseT0;
            if (since < kZombieRiseMs) {
                const float u = float(since / kZombieRiseMs);
                const Vec3 tw(player_.pos.x - z.walker.pos.x, 0.0f, player_.pos.z - z.walker.pos.z);
                const float tl = std::sqrt(tw.x * tw.x + tw.z * tw.z);
                if (tl > 0.3f) z.facing = tw * (1.0f / tl);
                if (simMs_ >= z.dustAtMs && u < 0.8f) {
                    z.dustAtMs = simMs_ + kZombieDustMs;
                    particles_.groundDust(z.walker.pos, simMs_, u < 0.1f ? 10 : 4, u < 0.1f ? 0.55f : 0.4f);
                }
                if (simMs_ >= z.groanAtMs) {   // (as his head breaks through)
                    z.groanAtMs = simMs_ + 1e9;
                    const float dd = length(z.walker.pos - player_.pos);
                    if (dd < kZombieGroanFarM) {
                        const float g = std::clamp(1.0f - (dd - 2.0f) / kZombieGroanFarM, 0.0f, 1.0f);
                        toolSfx_.zombieSound(ZombieSound::Moan, g);
                    }
                }
                PlayerBody::State st;
                st.zombie = true;
                st.rise = u;
                z.body.publish(world_, dt, z.walker.pos - Vec3(0.0f, zombieSunk(z), 0.0f), z.facing, st, true);
                continue;
            }
            z.riseT0 = -1.0;
            z.groanAtMs = simMs_ + 2000.0 + 3000.0 * double(zombieRand());
            z.checkAt = z.walker.pos, z.checkMs = simMs_;
        }
        const WalkWorld w = zombieWalkWorld(z);
        const Vec3 to(player_.pos.x - z.walker.pos.x, 0.0f, player_.pos.z - z.walker.pos.z);
        const float d = std::sqrt(to.x * to.x + to.z * to.z);
        const float dy = player_.pos.y - z.walker.pos.y;
        const Vec3 toU = d > 1e-3f ? to * (1.0f / d) : z.facing;
        Vec3 move(0.0f, 0.0f, 0.0f), look = z.facing;
        bool jump = false;
        bool clawing = z.clawT0 >= 0.0 && simMs_ - z.clawT0 < kZombieClawMs;
        {   // (V2_ZOMBIE_TRACE=1: each one's distance to you every second -- a TEST knob)
            static const bool trace = [] { const char *e = std::getenv("V2_ZOMBIE_TRACE"); return e && *e == '1'; }();
            static double traceAt[kZombieMax] = {};
            if (trace && simMs_ >= traceAt[i]) {
                traceAt[i] = simMs_ + 1000.0;
                std::printf("v2: zombie %d trace t=%.1f d=%.2f dy=%.2f %s next claw in %.0f ms, you %s\n", i, simMs_ * 0.001, double(d),
                            double(dy), clawing ? "CLAWING" : "", z.nextClawMs - simMs_, youUp ? "up" : "down"), std::fflush(stdout);
            }
        }
        if (z.clawT0 >= 0.0 && !clawing) z.clawT0 = -1.0;
        if (youUp) {
            look = d > 0.3f ? toU : z.facing;
            // AT YOU: straight on, a little quicker the last few metres; blocked, a side step round it (the bot's)
            if (d > kZombieReachM) {
                Vec3 dir = toU;
                if (simMs_ - z.checkMs >= kZombieCheckMs) {
                    const Vec3 p = z.walker.pos;
                    const float moved = std::hypot(p.x - z.checkAt.x, p.z - z.checkAt.z);
                    const float expect = 0.25f * z.pace * z.walker.walk * float(kZombieCheckMs * 0.001);
                    z.stuck = (moved < std::max(0.12f, expect) && !clawing) ? z.stuck + 1 : 0;
                    z.checkAt = p, z.checkMs = simMs_;
                    if (z.stuck > 0) {
                        const float rise = world_.levelOn() ? 0.0f
                                                            : walkGroundM(groundWorld(), p.x + toU.x * 0.8f, p.z + toU.z * 0.8f) - p.y;
                        if (rise > 0.3f && rise < 1.4f) jump = true;
                        else z.sideUntilMs = simMs_ + 1100.0, z.sideSign = (z.stuck & 2) ? 1.0f : -1.0f;
                    }
                }
                if (simMs_ < z.sideUntilMs) {
                    const float a = z.sideSign * 1.2f, c = std::cos(a), s = std::sin(a);
                    dir = Vec3(toU.x * c - toU.z * s, 0.0f, toU.x * s + toU.z * c);
                }
                const float pace = z.pace * (d < 5.0f ? 1.25f : 1.0f) * (clawing ? 0.3f : 1.0f);
                move = dir * pace;
            }
            // THE CLAW: within reach, a swipe; it lands at the bottom of the slash if you are still there
            if (!clawing && d <= kZombieClawStartM && std::fabs(dy) < 1.6f && simMs_ >= z.nextClawMs) {
                z.clawT0 = simMs_, z.clawLanded = false, clawing = true;
                z.nextClawMs = simMs_ + kZombieClawMs + kZombieClawGapMs;
                toolSfx_.zombieSound(ZombieSound::Attack, 1.0f);
            }
            if (clawing && !z.clawLanded && simMs_ - z.clawT0 >= kZombieClawMs * double(kZombieClawHitFrac)) {
                z.clawLanded = true;
                if (d <= kZombieHitM && std::fabs(dy) < 1.6f) {
                    if (world_.levelOn()) fightHitYou(kZombieClawDmg, "a zombie got you");
                    else vitals_.hurt(kVitDmgPerPoint, "a zombie got you", /*bypass=*/true);
                    particles_.hitSparks(player_.pos + Vec3(0.0f, 1.3f, 0.0f) - toU * 0.3f, simMs_, /*red=*/true);
                    std::printf("v2: zombie %d clawed you%s\n", i, vitals_.alive() ? "" : " -- you are down"), std::fflush(stdout);
                }
            }
        }
        // HIS GROANS, now and then as he comes -- louder near
        if (simMs_ >= z.groanAtMs) {
            z.groanAtMs = simMs_ + 2600.0 + 4400.0 * double(zombieRand());
            if (d < kZombieGroanFarM) {
                const float g = std::clamp(1.0f - (d - 2.0f) / kZombieGroanFarM, 0.0f, 1.0f);
                toolSfx_.zombieSound(ZombieSound::Moan, g * g);
            }
        }
        z.facing = look;
        z.walker.update(w, move, false, jump, false, false, dt);
        PlayerBody::State st;
        st.swimming = z.walker.swimming();
        st.airborne = !z.walker.onGround && !st.swimming;
        st.zombie = true;
        st.claw = clawing ? float((simMs_ - z.clawT0) / kZombieClawMs) : -1.0f;
        z.body.publish(world_, dt, z.walker.pos, z.facing, st, true);
    }
}

}   // namespace v2
