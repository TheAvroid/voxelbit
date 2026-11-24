// ---------------------------------------------------------------------------
// app_team.cpp -- the BODIES of the ForestApp methods declared in player/app_team.inl: TEAM DEATHMATCH, 3 v 3 (4 v 4 until 11-14: "make the fps map a 3v3, not 4v4").
//
// (user 2026-11-14: "on fps.bat remove the zombies (keep them in code) instead I want a 4v4 team mode. just team death
//  match. make my teamates jack (red) and the opposing teameates the green version")
//
// Read the .inl first. Each fighter is the fight bot's ways (app_bot.cpp: botFight / botShoot / botTakeHit) on his own,
// and the zombies' (app_zombie.cpp: the walk world, the nav grid, the ragdoll).
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <vector>

namespace v2 {

bool toolInFist(const PlayerBody &body, const Tool &t, bool aiming, HeldXform *out, const Vec3 *look);   // app_frame.cpp

namespace {
constexpr float kTeamHp = 100.0f;                // the shooter's 100
constexpr double kTeamHealDelayMs = 4000.0;      // the shooter's heal (app_bot's kFightHeal*)
constexpr float kTeamHealPerS = 67.0f;
constexpr double kTeamRespawnMs = 4000.0;        // down this long (a ragdoll), then back at his end
constexpr double kTeamArriveMs = 2500.0;         // --tdm: the match starts this long after the loading screen goes
constexpr int kTeamWinScore = 50;                // the first team to this many kills wins
constexpr double kTeamWinShowMs = 7000.0;        // "red wins" up this long, then the match starts over
constexpr double kTeamLookMs = 150.0;            // how often each looks for an enemy he can see
constexpr double kTeamReactMs = 650.0;           // an enemy in sight this long before the first round
constexpr double kTeamRoundGapMs = 165.0;        // the bot's bursts
constexpr int kTeamBurstMin = 3, kTeamBurstMax = 4;
constexpr double kTeamBurstRestMs = 850.0;
constexpr float kTeamSpreadRad = 0.055f, kTeamSpreadPerM = 0.0008f;
constexpr float kTeamRangeM = 80.0f;
constexpr float kTeamCloseM = 7.0f, kTeamFarM = 20.0f;
constexpr float kTeamBodyR = 0.38f, kTeamBodyH = 1.9f, kTeamHeadM = 0.35f;
constexpr double kTeamFieldMs = 500.0;           // the flow fields this often
constexpr double kTeamCheckMs = 700.0;           // headway judged this often
constexpr float kTeamSpawnR = 11.0f;             // a spawn within this of the team's end
constexpr float kTeamLaneR = 2.4f;               // a teammate's route claims this far either side of it...
constexpr float kTeamLaneCost = 3.0f;            // ...and walking there costs this many times more (his own way, if one)
constexpr float kTeamApartM = 3.0f;              // teammates nearer than this push apart (out of sight)
// the nav grid's (app_zombie.cpp's ZombieNav)
constexpr int kNavCellVox = 4, kNavStepVox = 5;
constexpr float kNavWallCost = 2.5f;
constexpr float kInf = std::numeric_limits<float>::infinity();
}   // namespace

float ForestApp::teamRand() {
    teamRng_ = teamRng_ * 1664525u + 1013904223u;
    return float((teamRng_ >> 8) & 0xFFFFu) / 65535.0f;
}

std::string ForestApp::teamCommand(const std::string &arg) {
    if (arg == "off" || arg == "stop") {
        teamStop();
        return "tdm: off";
    }
    if (!world_.levelOn()) return "tdm: only in a level (fps.bat)";
    teamStart();
    return "tdm: 3 v 3 -- you and two jacks (red) against three greens, first to 50";
}

void ForestApp::teamStop() {
    teamOn_ = false;
    for (Fighter &f : fighters_)
        if (f.on) f.on = false, f.body.hide(world_);
    teamGuns();
}

void ForestApp::teamStart() {
    if (!playerBody_.ready() || !botBody_.ready()) return;
    zombieClear();   // (their slots are the fighters')
    zombieNavUpdate(true);
    // THE TWO ENDS: yours where you stand (the map's arrival), theirs your spot turned through the map's middle
    teamBase_[0] = player_.pos;
    teamBase_[1] = player_.pos;
    if (const World::LevelMap *m = world_.levelMapAt(player_.pos.x, player_.pos.z)) {
        const float cx = 0.5f * (world_.levelMapMinX(*m) + world_.levelMapMaxX(*m));
        const float cz = 0.5f * (world_.levelMapMinZ(*m) + world_.levelMapMaxZ(*m));
        teamBase_[1] = Vec3(2.0f * cx - player_.pos.x, player_.pos.y, 2.0f * cz - player_.pos.z);
    }
    teamScore_[0] = teamScore_[1] = 0;
    teamWinner_ = -1, teamWinUntilMs_ = -1.0;
    youKills_ = youDeaths_ = 0;
    teamOn_ = false;   // (on after the line-up: teamPlace's field waits for everyone standing)
    for (int i = 0; i < kTeamBots; ++i) {
        Fighter &f = fighters_[i];
        if (f.on) f.body.hide(world_);
        f = Fighter{};
        f.on = true;
        f.team = i < kTeamRed ? 0 : 1;
        f.name = f.team == 0 ? "jack " + std::to_string(i + 1) : "green " + std::to_string(i - kTeamRed + 1);
        f.walker.walk = player_.walk;
        f.walker.eye = player_.eye;
        teamPlace(i);
    }
    teamOn_ = true;
    // every field now, one after another (each keeps off the routes before it), then one a turn
    {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kTeamBots; ++i) teamField(i);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("v2: tdm  fields: %d in %.1f ms (grid %dx%d)\n", kTeamBots, ms, znav_.nx, znav_.nz);
        for (int i = 0; i < kTeamBots; ++i) {   // (each one's lane: where his route is halfway)
            const Fighter &f = fighters_[i];
            if (f.route.empty()) continue;
            const Vec3 h = zombieNavCentre(f.route[f.route.size() / 2]);
            std::printf("v2: tdm    %-8s route %4zu cells, halfway (%.1f, %.1f)\n", f.name.c_str(), f.route.size(), double(h.x), double(h.z));
        }
    }
    teamFieldMs_ = simMs_, teamFieldNext_ = 0;
    std::printf("v2: tdm  START -- red (you + 2 jacks) at (%.1f, %.1f), green (3) at (%.1f, %.1f), first to %d\n",
                double(teamBase_[0].x), double(teamBase_[0].z), double(teamBase_[1].x), double(teamBase_[1].z), kTeamWinScore);
    std::fflush(stdout);
}

// OPEN FLOOR NEAR THE TEAM'S END: the zombies' grid's floor cells (the ground's height, nothing tall round them) within
// kTeamSpawnR, at random -- out of every live enemy's sight first
bool ForestApp::teamSpawnSpot(int team, Vec3 *out) {
    zombieNavUpdate(false);
    const Vec3 base = teamBase_[team];
    std::vector<Vec3> hidden, open;
    if (znav_.ok) {
        const ZombieNav &n = znav_;
        const int c0 = zombieNavCell(base.x, base.z);
        const int r = int(kTeamSpawnR / (float(kNavCellVox) * VOXEL_M)) + 1;
        if (c0 >= 0) {
            const int bx = c0 % n.nx, bz = c0 / n.nx;
            for (int dz = -r; dz <= r; ++dz)
                for (int dx = -r; dx <= r; ++dx) {
                    const int cx = bx + dx, cz = bz + dz;
                    if (cx < 1 || cz < 1 || cx >= n.nx - 1 || cz >= n.nz - 1) continue;
                    const int c = cx + cz * n.nx;
                    if (std::abs(n.h[size_t(c)] - n.floorH) > 2 || n.wall[size_t(c)]) continue;
                    bool roomy = true;
                    for (int a = -1; a <= 1 && roomy; ++a)
                        for (int b = -1; b <= 1; ++b)
                            if (n.wall[size_t((cx + a) + (cz + b) * n.nx)]) { roomy = false; break; }
                    if (!roomy) continue;
                    const Vec3 p = zombieNavCentre(c);
                    if (std::hypot(p.x - base.x, p.z - base.z) > kTeamSpawnR) continue;
                    bool crowded = false, seen = false;
                    for (const Fighter &o : fighters_) {
                        if (!o.on || o.deadUntilMs >= 0.0) continue;
                        if (std::hypot(o.walker.pos.x - p.x, o.walker.pos.z - p.z) < 1.5f) crowded = true;
                        if (o.team != team && !seen && std::hypot(o.walker.pos.x - p.x, o.walker.pos.z - p.z) < 60.0f &&
                            levelSeesLine(o.walker.pos + Vec3(0.0f, 1.6f, 0.0f), p + Vec3(0.0f, 1.3f, 0.0f)))
                            seen = true;
                    }
                    if (team != 0 && !player_.dead && std::hypot(player_.pos.x - p.x, player_.pos.z - p.z) < 60.0f &&
                        levelSeesLine(player_.eyePosition(), p + Vec3(0.0f, 1.3f, 0.0f)))
                        seen = true;
                    if (crowded) continue;
                    open.push_back(p);
                    if (!seen) hidden.push_back(p);
                }
        }
    }
    const std::vector<Vec3> &pool = !hidden.empty() ? hidden : open;
    if (pool.empty()) {
        Vec3 p = base;
        const float gy = levelGroundY(p.x, p.z, p.y);
        if (std::isfinite(gy)) p.y = gy;
        *out = p;
        return false;
    }
    *out = pool[std::min(pool.size() - 1, size_t(teamRand() * float(pool.size())))];
    return true;
}

void ForestApp::teamPlace(int i) {
    Fighter &f = fighters_[i];
    // A NEW LIFE IS A NEW BODY (the ragdoll let go -- as a zombie's): yours for red, the green man for green
    f.body = f.team == 0 ? playerBody_ : botBody_;
    f.body.asPeer(kZombieSlot0 + i * kPlayerBodySlots);
    Vec3 at;
    teamSpawnSpot(f.team, &at);
    f.walker.pos = at + Vec3(0.0f, 0.05f, 0.0f);
    f.walker.vy = 0.0f;
    const Vec3 mid = (teamBase_[0] + teamBase_[1]) * 0.5f;
    const Vec3 to(mid.x - at.x, 0.0f, mid.z - at.z);
    const float tl = std::sqrt(to.x * to.x + to.z * to.z);
    f.facing = tl > 1e-3f ? to * (1.0f / tl) : Vec3(0.0f, 0.0f, 1.0f);
    f.hp = kTeamHp, f.hurtMs = -1e9, f.deadUntilMs = -1.0;
    f.target = -2, f.sees = false, f.seenSinceMs = -1.0, f.burstLeft = 0;
    f.lookAtMs = simMs_ + 100.0 * double(teamRand());
    f.nextShotMs = simMs_ + 600.0;
    f.holdFireUntilMs = simMs_ + 1500.0;   // (spawn protection, the bot's)
    f.checkAt = f.walker.pos, f.checkMs = simMs_, f.stuck = 0, f.sideUntilMs = 0.0;
    f.route.clear();
    if (teamOn_) teamField(i);   // (his own way from here, off his teammates')
}

// -- HIS OWN FLOW FIELD: his walking distance to the nearest live enemy, on the zombies' grid -- the cells within
// kTeamLaneR of a live teammate's route kTeamLaneCost times dearer, so a second way that is not much longer is his.
// Then his route down it (steepest descent), for the next teammate's field to keep off.
void ForestApp::teamField(int i) {
    if (!znav_.ok) return;
    const ZombieNav &n = znav_;
    Fighter &f = fighters_[i];
    const size_t N = n.h.size();
    // the teammates' lanes
    static std::vector<uint8_t> lane;
    lane.assign(N, 0);
    const int lr = std::max(1, int(kTeamLaneR / (float(kNavCellVox) * VOXEL_M) + 0.5f));
    bool anyLane = false;
    for (int j = 0; j < kTeamBots; ++j) {
        const Fighter &o = fighters_[j];
        if (j == i || !o.on || o.team != f.team || o.deadUntilMs >= 0.0 || o.route.empty()) continue;
        if (o.fieldX0 != n.x0 || o.fieldZ0 != n.z0) continue;
        // (from where he is now: the part of his route behind him is not a lane any more)
        // (the route cell nearest him; none near -- he has left it -- and it is no lane)
        const int at = zombieNavCell(o.walker.pos.x, o.walker.pos.z);
        if (at < 0) continue;
        const int atx = at % n.nx, atz = at / n.nx;
        size_t k0 = 0;
        int bestD = std::numeric_limits<int>::max();
        for (size_t k = 0; k < o.route.size(); ++k) {
            const int c = o.route[k], ddx = c % n.nx - atx, ddz = c / n.nx - atz;
            if (ddx * ddx + ddz * ddz < bestD) bestD = ddx * ddx + ddz * ddz, k0 = k;
        }
        if (bestD > 4 * lr * lr) continue;
        for (size_t k = k0; k < o.route.size(); k += 2) {   // (every other cell: the disc covers the gap)
            const int c = o.route[k];
            if (c < 0 || size_t(c) >= N) continue;
            const int cx = c % n.nx, cz = c / n.nx;
            for (int dz = -lr; dz <= lr; ++dz)
                for (int dx = -lr; dx <= lr; ++dx) {
                    if (dx * dx + dz * dz > lr * lr) continue;
                    const int ax = cx + dx, az = cz + dz;
                    if (ax < 0 || az < 0 || ax >= n.nx || az >= n.nz) continue;
                    lane[size_t(ax + az * n.nx)] = 1;
                }
            anyLane = true;
        }
    }
    std::vector<float> &dist = f.field;
    dist.assign(N, kInf);
    f.fieldX0 = n.x0, f.fieldZ0 = n.z0;
    using QE = std::pair<float, int>;
    std::priority_queue<QE, std::vector<QE>, std::greater<QE>> q;
    auto seed = [&](const Vec3 &p) {
        const int c = zombieNavCell(p.x, p.z);
        if (c >= 0 && dist[size_t(c)] > 0.0f) dist[size_t(c)] = 0.0f, q.push({0.0f, c});
    };
    for (const Fighter &o : fighters_)
        if (o.on && o.team != f.team && o.deadUntilMs < 0.0) seed(o.walker.pos);
    if (f.team == 1 && !player_.dead && deathAtMs_ < 0.0) seed(player_.pos);
    const auto joined = [&](int a, int b) { return std::abs(n.h[size_t(a)] - n.h[size_t(b)]) <= kNavStepVox; };
    while (!q.empty()) {
        const auto [d, c] = q.top();
        q.pop();
        if (d > dist[size_t(c)]) continue;
        const int cx = c % n.nx, cz = c / n.nx;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dz) continue;
                const int ax = cx + dx, az = cz + dz;
                if (ax < 0 || az < 0 || ax >= n.nx || az >= n.nz) continue;
                const int a = ax + az * n.nx;
                if (!joined(c, a)) continue;
                if (dx && dz && (!joined(c, cx + dx + cz * n.nx) || !joined(c, cx + (cz + dz) * n.nx))) continue;
                float step = (dx && dz ? 1.41421f : 1.0f) * (n.wall[size_t(a)] ? kNavWallCost : 1.0f);
                if (anyLane && lane[size_t(a)]) step *= kTeamLaneCost;
                if (d + step < dist[size_t(a)]) dist[size_t(a)] = d + step, q.push({d + step, a});
            }
    }
    // HIS ROUTE: down the field from where he stands
    f.route.clear();
    int cur = zombieNavCell(f.walker.pos.x, f.walker.pos.z);
    if (cur < 0 || !std::isfinite(dist[size_t(cur)])) return;
    for (int k = 0; k < 4000 && dist[size_t(cur)] > 0.0f; ++k) {
        f.route.push_back(cur);
        const int cx = cur % n.nx, cz = cur / n.nx;
        int next = -1;
        float nd = dist[size_t(cur)];
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const int ax = cx + dx, az = cz + dz;
                if ((!dx && !dz) || ax < 0 || az < 0 || ax >= n.nx || az >= n.nz) continue;
                const int a = ax + az * n.nx;
                if (!joined(cur, a)) continue;
                if (dist[size_t(a)] < nd) nd = dist[size_t(a)], next = a;
            }
        if (next < 0) break;
        cur = next;
    }
}

// DOWN HIS FIELD (zombieNavDir's string-pull: the farthest cell down it he can walk to straight, kLook cells at most)
bool ForestApp::teamNavDir(const Fighter &f, Vec3 *dir) {
    if (!znav_.ok || f.field.size() != znav_.h.size() || f.fieldX0 != znav_.x0 || f.fieldZ0 != znav_.z0) return false;
    const ZombieNav &n = znav_;
    const std::vector<float> &dist = f.field;
    const Vec3 pos = f.walker.pos;
    const int c0 = zombieNavCell(pos.x, pos.z);
    if (c0 < 0 || !std::isfinite(dist[size_t(c0)])) return false;
    const auto straight = [&](int from, int to) {
        const Vec3 a = pos, b = zombieNavCentre(to);
        const float len = std::hypot(b.x - a.x, b.z - a.z);
        const int steps = std::max(1, int(len / (0.5f * float(kNavCellVox) * VOXEL_M)));
        int prev = from;
        for (int s = 1; s <= steps; ++s) {
            const float u = float(s) / float(steps);
            const int c = zombieNavCell(a.x + (b.x - a.x) * u, a.z + (b.z - a.z) * u);
            if (c < 0 || !std::isfinite(dist[size_t(c)])) return false;
            if (c == prev) continue;
            if (std::abs(n.h[size_t(c)] - n.h[size_t(prev)]) > kNavStepVox) return false;
            if (n.wall[size_t(c)] && c != to && c != from) return false;
            prev = c;
        }
        return true;
    };
    int cur = c0, best = -1;
    for (int k = 0; k < 12 && dist[size_t(cur)] > 0.0f; ++k) {
        const int cx = cur % n.nx, cz = cur / n.nx;
        int next = -1;
        float nd = dist[size_t(cur)];
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const int ax = cx + dx, az = cz + dz;
                if ((!dx && !dz) || ax < 0 || az < 0 || ax >= n.nx || az >= n.nz) continue;
                const int a = ax + az * n.nx;
                if (std::abs(n.h[size_t(a)] - n.h[size_t(cur)]) > kNavStepVox) continue;
                if (dist[size_t(a)] < nd) nd = dist[size_t(a)], next = a;
            }
        if (next < 0) break;
        cur = next;
        if (best < 0 || straight(c0, cur)) best = cur;
        else break;
    }
    if (best < 0) return false;
    const Vec3 t = zombieNavCentre(best);
    Vec3 d(t.x - pos.x, 0.0f, t.z - pos.z);
    const float l = std::sqrt(d.x * d.x + d.z * d.z);
    if (l < 1e-3f) return false;
    *dir = d * (1.0f / l);
    return true;
}

auto ForestApp::teamWalkWorld(Fighter &f) -> WalkWorld {
    f.solids.clear();
    world_.collidersNear(f.walker.pos, 6.0f, &f.solids, /*withToolOnly=*/true);
    const auto body = [&](const Vec3 &feet, float r) {
        const float dx = feet.x - f.walker.pos.x, dz = feet.z - f.walker.pos.z;
        if (dx * dx + dz * dz > 6.0f * 6.0f || dx * dx + dz * dz < 1e-4f) return;
        Solid s;
        s.cx = feet.x, s.cz = feet.z;
        s.hx = s.hz = r;
        s.top = feet.y + 1.85f;
        f.solids.push_back(s);
    };
    if (!player_.dead) body(player_.pos, 0.32f);
    for (const Fighter &o : fighters_)
        if (&o != &f && o.on && o.deadUntilMs < 0.0) body(o.walker.pos, 0.3f);
    Solid lv;
    if (world_.levelSolid(&lv)) f.solids.push_back(lv);
    WalkWorld w = groundWorld();
    w.terrain = nullptr;
    w.solids = f.solids.data();
    w.solidCount = int(f.solids.size());
    w.foliage = foliageIds_;
    return w;
}

Vec3 ForestApp::teamTargetPos(int target) const {
    return target == -1 ? player_.pos : fighters_[target].walker.pos;
}

bool ForestApp::teamTargetAlive(int target) const {
    if (target == -1) return !player_.dead && deathAtMs_ < 0.0 && bootShown_;
    return target >= 0 && target < kTeamBots && fighters_[target].on && fighters_[target].deadUntilMs < 0.0;
}

// ONE ROUND at a point (the bot's: from his muzzle, a cone of scatter, aimed up for the drop)
void ForestApp::teamShoot(int i, const Vec3 &at) {
    Fighter &f = fighters_[i];
    const Vec3 fw = f.facing;
    const Vec3 right(-fw.z, 0.0f, fw.x);
    const Vec3 muzzle = f.walker.pos + Vec3(0.0f, 1.42f, 0.0f) + fw * 0.8f + right * 0.18f;
    Vec3 dir = at - muzzle;
    const float L = length(dir);
    if (L < 1e-3f) return;
    dir = dir * (1.0f / L);
    const Vec3 up0 = std::fabs(dir.y) < 0.95f ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(1.0f, 0.0f, 0.0f);
    const Vec3 sa = normalize(cross(dir, up0)), sb = cross(sa, dir);
    const float cone = (kTeamSpreadRad + kTeamSpreadPerM * L) * (f.burstLeft >= kTeamBurstMin ? 1.4f : 1.0f);
    const float r = cone * std::sqrt(teamRand()), a = 6.2831853f * teamRand();
    dir = normalize(dir + sa * (r * std::cos(a)) + sb * (r * std::sin(a)));
    const float t = L / kMuzzleRifle;
    dir = normalize(dir * L + Vec3(0.0f, 0.5f * kBulletDrop * t * t, 0.0f));
    const int round = bullets_.launch(muzzle, dir, kBulletChipVox, kMuzzleRifle, /*shooter=*/kTeamShooter0 + i);
    if (round >= 0 && round < kBulletRounds) roundAim_[size_t(round)].slot = -1;
    const float heard = length(f.walker.pos - player_.pos);
    toolSfx_.gunFiredAt(std::clamp(10.0f / std::max(1.0f, heard), 0.08f, 0.85f));
    vb::duckAmbience(std::clamp(10.0f / std::max(1.0f, heard), 0.0f, 0.85f));
}

int ForestApp::teamBodyAt(const Vec3 &p, int notTeam) const {
    for (int i = 0; i < kTeamBots; ++i) {
        const Fighter &f = fighters_[i];
        if (!f.on || f.deadUntilMs >= 0.0 || f.team == notTeam) continue;
        const float dx = p.x - f.walker.pos.x, dz = p.z - f.walker.pos.z;
        if (dx * dx + dz * dz <= kTeamBodyR * kTeamBodyR && p.y >= f.walker.pos.y && p.y <= f.walker.pos.y + kTeamBodyH) return i;
    }
    return -1;
}

bool ForestApp::teamHead(int i, const Vec3 &p) const {
    return p.y >= fighters_[i].walker.pos.y + kTeamBodyH - kTeamHeadM;
}

// A FIGHTER'S ROUND: the first enemy body it is in -- the other team's fighters, and you if he is green. His own team it
// passes through (no friendly fire)
bool ForestApp::teamRoundHits(int si, const Vec3 &p) {
    if (si < 0 || si >= kTeamBots || !teamOn_) return false;
    const Fighter &s = fighters_[si];
    const int vi = teamBodyAt(p, s.team);
    if (vi >= 0) {
        const float apart = length(Vec3(fighters_[vi].walker.pos.x - s.walker.pos.x, 0.0f, fighters_[vi].walker.pos.z - s.walker.pos.z));
        teamTakeHit(vi, p, fightDamage(apart) * (teamHead(vi, p) ? 1.5f : 1.0f), si);
        return true;
    }
    if (s.team == 1 && teamTargetAlive(-1)) {
        const float dx = p.x - player_.pos.x, dz = p.z - player_.pos.z;
        if (dx * dx + dz * dz <= kTeamBodyR * kTeamBodyR && p.y >= player_.pos.y && p.y <= player_.pos.y + kTeamBodyH) {
            const float apart = length(Vec3(player_.pos.x - s.walker.pos.x, 0.0f, player_.pos.z - s.walker.pos.z));
            static std::string why;
            why = s.name + " got you";
            fightHitYou(fightDamage(apart) * (p.y >= player_.pos.y + kTeamBodyH - kTeamHeadM ? 1.5f : 1.0f), why.c_str());
            particles_.hitSparks(p, simMs_, /*red=*/true);
            if (!vitals_.alive()) teamKilled(-1, si);
            return true;
        }
    }
    return false;
}

void ForestApp::teamTakeHit(int i, const Vec3 &at, float dmg, int killer) {
    Fighter &f = fighters_[i];
    if (!f.on || f.deadUntilMs >= 0.0) return;
    f.hp -= dmg;
    f.hurtMs = simMs_;
    particles_.hitSparks(at, simMs_, /*red=*/true);
    if (killer == -1) {   // (yours: the hit sound and the marker, as the bot's)
        if (f.hp > 0.0f) toolSfx_.lifeHit();
        else toolSfx_.lifeKilled();
        hitMark(f.hp <= 0.0f);
    }
    if (f.hp > 0.0f) {   // (he turns on whoever shot him)
        if (!f.sees) f.target = killer, f.lookAtMs = simMs_;
        return;
    }
    // DOWN: a ragdoll (the zombie's), knocked away from the shooter, on the floor where he fell
    ++f.deaths;
    const Vec3 from = killer == -1 ? player_.pos : fighters_[killer].walker.pos;
    const float gy0 = levelGroundY(f.walker.pos.x, f.walker.pos.z, f.walker.pos.y);
    const float floorY = std::isfinite(gy0) ? gy0 : f.walker.pos.y;
    f.body.ground = [floorY](float, float) { return floorY; };
    Vec3 away(f.walker.pos.x - from.x, 0.0f, f.walker.pos.z - from.z);
    const float al = std::sqrt(away.x * away.x + away.z * away.z);
    away = al > 1e-3f ? away * (1.0f / al) : f.facing * -1.0f;
    if (!f.body.startRagdoll(Vec3(away.x * 1.2f, 0.4f, away.z * 1.2f), away * 3.2f))
        std::printf("v2: tdm  %s: no ragdoll (no posed body) -- the death clip\n", f.name.c_str());
    f.deadUntilMs = simMs_ + kTeamRespawnMs;
    f.burstLeft = 0, f.sees = false;
    teamKilled(i, killer);
}

void ForestApp::teamKilled(int victim, int killer) {
    const int kt = killer == -1 ? 0 : fighters_[killer].team;
    const int vt = victim == -1 ? 0 : fighters_[victim].team;
    if (kt != vt && teamWinner_ < 0) ++teamScore_[kt];
    if (killer == -1) ++youKills_;
    else ++fighters_[killer].kills;
    if (victim == -1) ++youDeaths_;
    const std::string kn = killer == -1 ? "you" : fighters_[killer].name;
    const std::string vn = victim == -1 ? "you" : fighters_[victim].name;
    teamFeed_ = kn + "  >  " + vn;
    teamFeedUntilMs_ = simMs_ + 3500.0;
    std::printf("v2: tdm  %s killed %s -- red %d : %d green\n", kn.c_str(), vn.c_str(), teamScore_[0], teamScore_[1]);
    std::fflush(stdout);
    if (teamWinner_ < 0 && teamScore_[kt] >= kTeamWinScore) {
        teamWinner_ = kt;
        teamWinUntilMs_ = simMs_ + kTeamWinShowMs;
        std::printf("v2: tdm  %s WINS %d : %d\n", kt == 0 ? "RED" : "GREEN", teamScore_[0], teamScore_[1]), std::fflush(stdout);
    }
}

void ForestApp::tickTeam(float dt) {
    if (opt_.playerBuild) return;
    // --tdm (fps.bat): the match, once, a moment after you are in
    if (opt_.tdm && !teamAutoDone_ && bootShown_ && world_.levelOn() && playerBody_.ready() && botBody_.ready()) {
        if (teamGoMs_ < 0.0) teamGoMs_ = simMs_;
        if (simMs_ - teamGoMs_ >= kTeamArriveMs) {
            teamAutoDone_ = true;
            teamStart();
        }
    }
    if (!teamOn_) return;
    if (!world_.levelOn()) {
        teamStop();
        return;
    }
    // THE MATCH OVER: the winner up kTeamWinShowMs, then it all starts over
    if (teamWinner_ >= 0 && simMs_ >= teamWinUntilMs_) {
        teamStart();
        return;
    }
    zombieNavUpdate(false);
    // ONE FIGHTER'S FIELD A TURN, round them all (each fresh every kTeamFieldMs)
    if (simMs_ - teamFieldMs_ >= kTeamFieldMs / double(kTeamBots)) {
        teamFieldMs_ = simMs_;
        for (int tries = 0; tries < kTeamBots; ++tries) {
            const int i = teamFieldNext_;
            teamFieldNext_ = (teamFieldNext_ + 1) % kTeamBots;
            if (fighters_[i].on && fighters_[i].deadUntilMs < 0.0) {
                teamField(i);
                break;
            }
        }
    }
    const bool frozen = teamWinner_ >= 0;   // (the winner's banner: everybody stands)
    for (int i = 0; i < kTeamBots; ++i) {
        Fighter &f = fighters_[i];
        if (!f.on) continue;
        // DOWN: the ragdoll, then a new life at his end
        if (f.deadUntilMs >= 0.0) {
            if (simMs_ < f.deadUntilMs) {
                PlayerBody::State st;
                st.dead = true;
                f.body.publish(world_, dt, f.walker.pos, f.facing, st, true);
                continue;
            }
            teamPlace(i);
        }
        // (fallen out of the map: back at his end)
        if (!std::isfinite(f.walker.pos.y) || f.walker.pos.y < player_.pos.y - 60.0f) teamPlace(i);
        // HIS HEAL
        if (f.hp < kTeamHp && simMs_ - f.hurtMs >= kTeamHealDelayMs) f.hp = std::min(kTeamHp, f.hp + kTeamHealPerS * dt);
        const WalkWorld w = teamWalkWorld(f);
        Vec3 move(0.0f, 0.0f, 0.0f), look = f.facing;
        // WHOM HE SEES: the nearest enemy with a clear line from his eyes to their chest, kTeamLookMs apart
        if (!frozen && simMs_ >= f.lookAtMs) {
            f.lookAtMs = simMs_ + kTeamLookMs + 40.0 * double(teamRand());
            std::vector<std::pair<float, int>> en;
            if (f.team == 1 && teamTargetAlive(-1)) en.push_back({length(player_.pos - f.walker.pos), -1});
            for (int j = 0; j < kTeamBots; ++j)
                if (fighters_[j].team != f.team && teamTargetAlive(j)) en.push_back({length(fighters_[j].walker.pos - f.walker.pos), j});
            std::sort(en.begin(), en.end());
            const int was = f.target;
            f.sees = false;
            f.target = en.empty() ? -2 : en.front().second;
            const Vec3 eye = f.walker.pos + Vec3(0.0f, 1.6f, 0.0f);
            for (const auto &e : en) {
                if (e.first > kTeamRangeM) break;
                if (levelSeesLine(eye, teamTargetPos(e.second) + Vec3(0.0f, 1.3f, 0.0f))) {
                    f.sees = true, f.target = e.second;
                    break;
                }
            }
            if (f.sees && (f.seenSinceMs < 0.0 || f.target != was)) f.seenSinceMs = simMs_;
            if (!f.sees) f.seenSinceMs = -1.0, f.burstLeft = 0;
        }
        if (!frozen && f.target != -2 && teamTargetAlive(f.target)) {
            const Vec3 tp = teamTargetPos(f.target);
            const Vec3 to(tp.x - f.walker.pos.x, 0.0f, tp.z - f.walker.pos.z);
            const float d = std::sqrt(to.x * to.x + to.z * to.z);
            const Vec3 toU = d > 1e-3f ? to * (1.0f / d) : f.facing;
            if (f.sees) {
                // IN SIGHT (the bot's): facing them, strafing, in when far, back when close -- and the bursts
                look = toU;
                const Vec3 side(-toU.z, 0.0f, toU.x);
                if (simMs_ >= f.strafeUntilMs) {
                    f.strafeSign = teamRand() < 0.5f ? 1.0f : -1.0f;
                    f.strafeUntilMs = simMs_ + 700.0 + 1400.0 * double(teamRand());
                }
                Vec3 m = side * (0.55f * f.strafeSign);
                if (d > kTeamFarM) m = m * 0.4f + toU * 0.9f;
                else if (d < kTeamCloseM) m = m * 0.5f - toU * 0.8f;
                if (f.stuck > 0) f.strafeSign = -f.strafeSign, f.stuck = 0;
                move = m;
                if (simMs_ - f.seenSinceMs >= kTeamReactMs && simMs_ >= f.nextShotMs && simMs_ >= f.holdFireUntilMs && bootShown_) {
                    if (f.burstLeft <= 0) f.burstLeft = kTeamBurstMin + int(teamRand() * float(kTeamBurstMax - kTeamBurstMin + 1) - 1e-3f);
                    teamShoot(i, tp + Vec3(0.0f, 1.0f + 0.6f * teamRand(), 0.0f));
                    --f.burstLeft;
                    f.nextShotMs = simMs_ + (f.burstLeft > 0 ? kTeamRoundGapMs : kTeamBurstRestMs * (1.0 + 0.5 * double(teamRand())));
                }
            } else {
                // OUT OF SIGHT: hunt the nearest enemy down his own field (his lane), round the walls (straight if none)
                Vec3 dir = toU;
                Vec3 nd;
                if (teamNavDir(f, &nd)) dir = nd;
                if (simMs_ < f.sideUntilMs) {
                    const float a = f.sideSign * 1.2f, c = std::cos(a), s = std::sin(a);
                    dir = Vec3(dir.x * c - dir.z * s, 0.0f, dir.x * s + dir.z * c);
                }
                // (and apart: a teammate nearer than kTeamApartM pushes him off sideways -- no conga lines)
                {
                    Vec3 push(0.0f, 0.0f, 0.0f);
                    const auto away = [&](const Vec3 &p) {
                        const float ax = f.walker.pos.x - p.x, az = f.walker.pos.z - p.z;
                        const float d2 = ax * ax + az * az;
                        if (d2 > kTeamApartM * kTeamApartM || d2 < 1e-4f) return;
                        const float dd = std::sqrt(d2);
                        push = push + Vec3(ax / dd, 0.0f, az / dd) * ((kTeamApartM - dd) / kTeamApartM);
                    };
                    for (int j = 0; j < kTeamBots; ++j)
                        if (j != i && fighters_[j].on && fighters_[j].team == f.team && fighters_[j].deadUntilMs < 0.0)
                            away(fighters_[j].walker.pos);
                    if (f.team == 0 && !player_.dead) away(player_.pos);
                    // (only the part across his way: pushed back he would stall behind the man in front)
                    const float along = push.x * dir.x + push.z * dir.z;
                    if (along < 0.0f) push = push - dir * along;
                    Vec3 m = dir + push * 0.9f;
                    const float ml = std::sqrt(m.x * m.x + m.z * m.z);
                    if (ml > 1e-3f) dir = m * (1.0f / ml);
                }
                move = dir * 0.85f;
                look = dir;
            }
        }
        // headway: stuck -> a side step (and the strafe flips above)
        if (simMs_ - f.checkMs >= kTeamCheckMs) {
            const float mv = std::hypot(f.walker.pos.x - f.checkAt.x, f.walker.pos.z - f.checkAt.z);
            const bool tried = lengthSq(move) > 0.04f;
            f.stuck = (tried && mv < 0.3f) ? f.stuck + 1 : 0;
            if (f.stuck > 0 && !f.sees) f.sideUntilMs = simMs_ + 900.0, f.sideSign = (f.stuck & 1) ? 1.0f : -1.0f;
            f.checkAt = f.walker.pos, f.checkMs = simMs_;
        }
        // (turned toward where he looks, eased -- not snapped)
        {
            const float k = 1.0f - std::exp(-10.0f * dt);
            Vec3 fc = f.facing + (look - f.facing) * k;
            const float fl = std::sqrt(fc.x * fc.x + fc.z * fc.z);
            if (fl > 1e-3f) f.facing = Vec3(fc.x / fl, 0.0f, fc.z / fl);
        }
        f.walker.update(w, move, /*sprint=*/!f.sees && lengthSq(move) > 0.25f, false, false, false, dt);
        PlayerBody::State st;
        st.swimming = f.walker.swimming();
        st.airborne = !f.walker.onGround && !st.swimming;
        st.gun = true;
        st.aiming = f.sees;
        f.body.publish(world_, dt, f.walker.pos, f.facing, st, true);
    }
    teamGuns();
}

// THE RIFLES IN THEIR FISTS (botGun's way: your assault rifle's model as a held model in the world -- drop instances
// kTeamGunDrop0 + i), at their target's chest while they see one, at the low ready while they do not
void ForestApp::teamGuns() {
    const bool rifle = rifleTool_ >= 0 && !held_.tool(rifleTool_).models.empty();
    for (int i = 0; i < kTeamBots; ++i) {
        const Fighter &f = fighters_[i];
        const int slot = kTeamGunDrop0 + i;
        if (!rifle || !teamOn_ || !f.on || f.deadUntilMs >= 0.0) {
            world_.setDropInstance(slot, 0, nullptr, 0.0f, 0.0f, 0.0f, false);
            continue;
        }
        const Tool &t = held_.tool(rifleTool_);
        Vec3 look = f.facing;
        if (f.sees && teamTargetAlive(f.target)) {
            const Vec3 d = teamTargetPos(f.target) + Vec3(0.0f, 1.3f, 0.0f) - (f.walker.pos + Vec3(0.0f, 1.6f, 0.0f));
            if (lengthSq(d) > 1e-4f) look = normalize(d);
        }
        HeldXform hx;
        if (!toolInFist(f.body, t, f.sees, &hx, &look)) {
            world_.setDropInstance(slot, 0, nullptr, 0.0f, 0.0f, 0.0f, false);
            continue;
        }
        world_.setDropInstance(slot, t.models[0], hx.m, hx.tx, hx.ty, hx.tz, true);
    }
    world_.flushDropInstances();
}

// THE SCORE at the top of the screen, red against green; under it the last kill; the winner over the middle
void ForestApp::teamHud(Gui *pGui, float cw, float ch) {
    if (!teamOn_) return;
    char line[96];
    std::snprintf(line, sizeof line, "red  %d   -   %d  green", teamScore_[0], teamScore_[1]);
    noticeText(pGui, line, cw * 0.5f, ch * 0.035f, 0.85f, 0.95f, ImVec4(0.96f, 0.96f, 0.94f, 1.0f), /*tracking=*/3.0f);
    if (simMs_ < teamFeedUntilMs_)
        noticeText(pGui, teamFeed_.c_str(), cw * 0.5f, ch * 0.075f, 0.55f, 0.9f, ImVec4(0.92f, 0.82f, 0.62f, 1.0f), /*tracking=*/2.0f);
    if (teamWinner_ >= 0)
        noticeText(pGui, teamWinner_ == 0 ? "red team wins" : "green team wins", cw * 0.5f, ch * 0.3f, 2.0f, 1.0f,
                   teamWinner_ == 0 ? ImVec4(0.95f, 0.32f, 0.28f, 1.0f) : ImVec4(0.45f, 0.92f, 0.40f, 1.0f), /*tracking=*/6.0f);
}

}   // namespace v2
