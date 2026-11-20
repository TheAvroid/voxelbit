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
#include <functional>
#include <limits>
#include <queue>
#include <vector>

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
// THE WAY TO YOU (ZombieNav, app_zombie.inl)
constexpr int kNavCellVox = 4;               // a cell: 0.4 m (a 1 m door is two cells whatever its line-up)
constexpr int kNavStepVox = 5;               // a step he takes: 0.5 m (the walk's stepUp is 0.62)
constexpr float kNavWallCost = 2.5f;         // a cell beside a wall costs this many to cross
constexpr double kNavHeightsMs = 1000.0;     // the heights read again this often (a wall shot through)...
constexpr double kNavDistMs = 400.0;         // ...the distances at least this often (and whenever you change cell)
constexpr int kNavLookCells = 12;            // he aims at the farthest cell this far down the field he can walk to straight
constexpr float kZombieSpawnMinPathM = 14.0f;   // the map's own climb out at least this far from you, walking
constexpr float kNavInf = std::numeric_limits<float>::infinity();
}   // namespace

// -- THE GRID AND THE DISTANCES (see ZombieNav) --------------------------------------------------------------------------
void ForestApp::zombieNavUpdate(bool force) {
    if (!world_.levelOn()) {
        znav_.ok = false;
        return;
    }
    const Vec3 o = World::levelOrigin();
    // THE MAP YOU ARE IN (the .maps rectangles), or the whole level
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    if (const World::LevelMap *m = world_.levelMapAt(player_.pos.x, player_.pos.z)) {
        x0 = m->x0, z0 = m->z0, x1 = m->x1, z1 = m->z1;
    } else {
        x1 = int((world_.levelMaxX() - o.x) / VOXEL_M), z1 = int((world_.levelMaxZ() - o.z) / VOXEL_M);
    }
    // A BIG MAP, A WINDOW OF IT (user 2026-11-14: the compound set into a 300 m patch of Diablo -- 562k cells, a Dijkstra
    // every 0.4 s): kNavWinVox a side round you, its corner stepped kNavWinStep at a time (each step re-reads the heights)
    {
        constexpr int kNavWinVox = 1600, kNavWinStep = 200;
        const int px = int((player_.pos.x - o.x) / VOXEL_M), pz = int((player_.pos.z - o.z) / VOXEL_M);
        if (x1 - x0 > kNavWinVox) {
            int a = ((px - kNavWinVox / 2) / kNavWinStep) * kNavWinStep;
            a = std::clamp(a, x0, x1 - kNavWinVox);
            x0 = a, x1 = a + kNavWinVox;
        }
        if (z1 - z0 > kNavWinVox) {
            int a = ((pz - kNavWinVox / 2) / kNavWinStep) * kNavWinStep;
            a = std::clamp(a, z0, z1 - kNavWinVox);
            z0 = a, z1 = a + kNavWinVox;
        }
    }
    const int nx = std::max(0, (x1 - x0) / kNavCellVox), nz = std::max(0, (z1 - z0) / kNavCellVox);
    if (nx < 2 || nz < 2) {
        znav_.ok = false;
        return;
    }
    const bool newMap = !znav_.ok || x0 != znav_.x0 || z0 != znav_.z0 || nx != znav_.nx || nz != znav_.nz;
    ZombieNav &n = znav_;
    if (newMap || force || simMs_ - n.heightsMs >= kNavHeightsMs) {
        n.x0 = x0, n.z0 = z0, n.nx = nx, n.nz = nz;
        n.h.assign(size_t(nx) * size_t(nz), 0);
        n.wall.assign(n.h.size(), 0);
        std::vector<int> hist;
        for (int cz = 0; cz < nz; ++cz)
            for (int cx = 0; cx < nx; ++cx) {
                int top = 0;
                for (int dz = 0; dz < kNavCellVox; ++dz)
                    for (int dx = 0; dx < kNavCellVox; ++dx) {
                        const float wx = o.x + (float(x0 + cx * kNavCellVox + dx) + 0.5f) * VOXEL_M;
                        const float wz = o.z + (float(z0 + cz * kNavCellVox + dz) + 0.5f) * VOXEL_M;
                        top = std::max(top, int(std::lround((world_.levelGroundM(wx, wz) - o.y) / VOXEL_M)));
                    }
                n.h[size_t(cx + cz * nx)] = int16_t(std::clamp(top, 0, 32767));
                if (size_t(top) >= hist.size()) hist.resize(size_t(top) + 1, 0);
                ++hist[size_t(top)];
            }
        n.floorH = int(std::max_element(hist.begin(), hist.end()) - hist.begin());
        for (int cz = 0; cz < nz; ++cz)
            for (int cx = 0; cx < nx; ++cx) {
                const int hc = n.h[size_t(cx + cz * nx)];
                uint8_t w = 0;
                for (int dz = -1; dz <= 1 && !w; ++dz)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int ax = cx + dx, az = cz + dz;
                        if (ax < 0 || az < 0 || ax >= nx || az >= nz) continue;
                        if (std::abs(n.h[size_t(ax + az * nx)] - hc) > kNavStepVox) { w = 1; break; }
                    }
                n.wall[size_t(cx + cz * nx)] = w;
            }
        n.heightsMs = simMs_;
        n.ok = true;
        force = true;
    }
    const int seed = zombieNavCell(player_.pos.x, player_.pos.z);
    if (seed < 0) {
        n.seed = -1;
        n.dist.assign(n.h.size(), kNavInf);
        return;
    }
    if (!force && seed == n.seed && simMs_ - n.distMs < kNavDistMs) return;
    // DIJKSTRA FROM YOUR CELL: 8 ways, a diagonal only where both its sides are open too
    n.seed = seed, n.distMs = simMs_;
    n.dist.assign(n.h.size(), kNavInf);
    using QE = std::pair<float, int>;
    std::priority_queue<QE, std::vector<QE>, std::greater<QE>> q;
    n.dist[size_t(seed)] = 0.0f;
    q.push({0.0f, seed});
    const auto joined = [&](int a, int b) { return std::abs(n.h[size_t(a)] - n.h[size_t(b)]) <= kNavStepVox; };
    while (!q.empty()) {
        const auto [d, c] = q.top();
        q.pop();
        if (d > n.dist[size_t(c)]) continue;
        const int cx = c % nx, cz = c / nx;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dz) continue;
                const int ax = cx + dx, az = cz + dz;
                if (ax < 0 || az < 0 || ax >= nx || az >= nz) continue;
                const int a = ax + az * nx;
                if (!joined(c, a)) continue;
                if (dx && dz && (!joined(c, cx + dx + cz * nx) || !joined(c, cx + (cz + dz) * nx))) continue;
                const float step = (dx && dz ? 1.41421f : 1.0f) * (n.wall[size_t(a)] ? kNavWallCost : 1.0f);
                if (d + step < n.dist[size_t(a)]) n.dist[size_t(a)] = d + step, q.push({d + step, a});
            }
    }
}

int ForestApp::zombieNavCell(float wx, float wz) const {
    if (!znav_.ok) return -1;
    const Vec3 o = World::levelOrigin();
    const int cx = int(std::floor(((wx - o.x) / VOXEL_M - float(znav_.x0)) / float(kNavCellVox)));
    const int cz = int(std::floor(((wz - o.z) / VOXEL_M - float(znav_.z0)) / float(kNavCellVox)));
    if (cx < 0 || cz < 0 || cx >= znav_.nx || cz >= znav_.nz) return -1;
    return cx + cz * znav_.nx;
}

Vec3 ForestApp::zombieNavCentre(int c) const {
    const Vec3 o = World::levelOrigin();
    const int cx = c % znav_.nx, cz = c / znav_.nx;
    return Vec3(o.x + (float(znav_.x0 + cx * kNavCellVox) + 0.5f * kNavCellVox) * VOXEL_M,
                o.y + float(znav_.h[size_t(c)]) * VOXEL_M,
                o.z + (float(znav_.z0 + cz * kNavCellVox) + 0.5f * kNavCellVox) * VOXEL_M);
}

// WHICH WAY TO WALK: down the field from his cell, kNavLookCells at most, and of those cells the farthest he can walk to
// in a straight line (every cell the line crosses a step from the last, none of them beside a wall but his own and that
// one) -- the corner cut, not walked into. False: no way to you from here (he goes straight at you, as before)
bool ForestApp::zombieNavDir(const Vec3 &pos, Vec3 *dir, float *pathM) {
    if (!znav_.ok || znav_.seed < 0) return false;
    const ZombieNav &n = znav_;
    const int c0 = zombieNavCell(pos.x, pos.z);
    if (c0 < 0 || !std::isfinite(n.dist[size_t(c0)])) return false;
    *pathM = n.dist[size_t(c0)] * float(kNavCellVox) * VOXEL_M;
    const auto straight = [&](int from, int to) {
        const Vec3 a = pos, b = zombieNavCentre(to);
        const float len = std::hypot(b.x - a.x, b.z - a.z);
        const int steps = std::max(1, int(len / (0.5f * float(kNavCellVox) * VOXEL_M)));
        int prev = from;
        for (int s = 1; s <= steps; ++s) {
            const float u = float(s) / float(steps);
            const int c = zombieNavCell(a.x + (b.x - a.x) * u, a.z + (b.z - a.z) * u);
            if (c < 0 || !std::isfinite(n.dist[size_t(c)])) return false;
            if (c == prev) continue;
            if (std::abs(n.h[size_t(c)] - n.h[size_t(prev)]) > kNavStepVox) return false;
            if (n.wall[size_t(c)] && c != to && c != from) return false;
            prev = c;
        }
        return true;
    };
    int cur = c0, best = -1;
    for (int k = 0; k < kNavLookCells && cur != n.seed; ++k) {
        const int cx = cur % n.nx, cz = cur / n.nx;
        int next = -1;
        float nd = n.dist[size_t(cur)];
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const int ax = cx + dx, az = cz + dz;
                if ((!dx && !dz) || ax < 0 || az < 0 || ax >= n.nx || az >= n.nz) continue;
                const int a = ax + az * n.nx;
                if (std::abs(n.h[size_t(a)] - n.h[size_t(cur)]) > kNavStepVox) continue;
                if (n.dist[size_t(a)] < nd) nd = n.dist[size_t(a)], next = a;
            }
        if (next < 0) break;
        cur = next;
        if (best < 0 || straight(c0, cur)) best = cur;
        else break;   // (past the first cell the line is blocked: what was clear stays the aim)
    }
    if (best < 0) return false;
    const Vec3 t = best == n.seed ? player_.pos : zombieNavCentre(best);
    Vec3 d(t.x - pos.x, 0.0f, t.z - pos.z);
    const float l = std::sqrt(d.x * d.x + d.z * d.z);
    if (l < 1e-3f) return false;
    *dir = d * (1.0f / l);
    return true;
}

// WHERE ONE CLIMBS OUT (user 2026-11-14: "the zombies come out of the top of walls when they should come out of the
// ground"): a cell of the GROUND -- the map's commonest height, give or take two voxels -- with all eight round it the
// same height and none beside a wall, that can walk to you. farFromYou (the map's own): kZombieSpawnMinPathM or more
// from you on foot, never within 6 m of `last`, out of your sight first, then any of those, at random; else (/zombie)
// the one nearest `want`. False: the grid has none (the old pick stands)
bool ForestApp::zombieSpawnSpot(const Vec3 &want, bool farFromYou, const Vec3 &last, Vec3 *out) {
    zombieNavUpdate(true);
    if (!znav_.ok) return false;
    const ZombieNav &n = znav_;
    const float cellM = float(kNavCellVox) * VOXEL_M;
    // (YOU UP WHERE THEY CANNOT CLIMB -- the 3 m spawn pad, a crate: no floor cell walks to you. The floor all the same,
    //  far by a straight line instead -- the old pick here put the 11-14 test's waves on top of things again)
    bool anyWay = n.seed >= 0;
    if (anyWay) {
        anyWay = false;
        for (size_t c = 0; c < n.h.size() && !anyWay; ++c)
            anyWay = std::isfinite(n.dist[c]) && std::abs(n.h[c] - n.floorH) <= 2 && n.dist[c] * cellM >= kZombieSpawnMinPathM;
    }
    std::vector<int> hidden, open;
    int nearest = -1;
    float nearestD = 1e30f;
    for (int cz = 2; cz < n.nz - 2; ++cz)
        for (int cx = 2; cx < n.nx - 2; ++cx) {
            const int c = cx + cz * n.nx;
            if (std::abs(n.h[size_t(c)] - n.floorH) > 2) continue;
            if (anyWay && !std::isfinite(n.dist[size_t(c)])) continue;
            bool roomy = true;
            for (int dz = -1; dz <= 1 && roomy; ++dz)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int a = (cx + dx) + (cz + dz) * n.nx;
                    if (n.wall[size_t(a)] || std::abs(n.h[size_t(a)] - n.h[size_t(c)]) > 1) { roomy = false; break; }
                }
            if (!roomy) continue;
            const Vec3 p = zombieNavCentre(c);
            if (farFromYou) {
                if (anyWay ? n.dist[size_t(c)] * cellM < kZombieSpawnMinPathM
                           : std::hypot(p.x - player_.pos.x, p.z - player_.pos.z) < kZombieSpawnMinPathM) continue;
                if (std::hypot(p.x - last.x, p.z - last.z) < 6.0f) continue;
                open.push_back(c);
                if (!levelSeesLine(p + Vec3(0.0f, 1.6f, 0.0f), player_.pos + Vec3(0.0f, 1.5f, 0.0f))) hidden.push_back(c);
            } else {
                if (std::hypot(p.x - player_.pos.x, p.z - player_.pos.z) < 3.0f) continue;
                const float d = std::hypot(p.x - want.x, p.z - want.z);
                if (d < nearestD) nearestD = d, nearest = c;
            }
        }
    int pick = nearest;
    if (farFromYou) {
        const std::vector<int> &pool = !hidden.empty() ? hidden : open;
        if (pool.empty()) return false;
        pick = pool[std::min(pool.size() - 1, size_t(zombieRand() * float(pool.size())))];
    }
    if (pick < 0) return false;
    *out = zombieNavCentre(pick);
    return true;
}

float ForestApp::zombieRand() {
    zombieRng_ = zombieRng_ * 1664525u + 1013904223u;
    return float((zombieRng_ >> 8) & 0xFFFFu) / 65535.0f;
}

// THE ROUNDS' NUMBERS: round n brings kRoundBase + kRoundStep n of them (6, 8 ... 24 at round 10, no end), at most
// min(kZombieMax, 2 + n) up at once, one every max(0.8, 3.2 - 0.2 n) s; each with 100 + 15 (n - 1) hp and a pace up to
// 1.6x (5% a round); kRoundBreakMs between rounds, the banner kRoundBannerMs
constexpr int kRoundBase = 4, kRoundStep = 2;
constexpr double kRoundBreakMs = 8000.0, kRoundBannerMs = 3500.0, kRoundFirstMs = 2500.0;
static int roundCount(int n) { return kRoundBase + kRoundStep * n; }
static int roundCap(int n) { return std::min(kZombieMax, 2 + n); }
static double roundEveryMs(int n) { return 1000.0 * std::max(0.8, 3.2 - 0.2 * double(n)); }
static float roundHp(int n) { return 100.0f + 15.0f * float(n - 1); }
static float roundPaceMul(int n) { return std::min(1.6f, 1.0f + 0.05f * float(n - 1)); }

void ForestApp::zombieRoundsStart(int round) {
    zombieClear();
    zombieRound_ = std::max(1, round);
    zombieRoundLeft_ = 0;
    zombieRoundKills_ = 0;
    zombieRoundBreakUntilMs_ = simMs_ + kRoundFirstMs;   // (a moment, then the round's banner and its first)
    std::printf("v2: zombie rounds -- round %d coming\n", zombieRound_), std::fflush(stdout);
}

void ForestApp::tickZombieRounds(bool youUp) {
    if (zombieRound_ <= 0) return;
    int alive = 0, free = 0;
    for (const Zombie &z : zombies_) {
        if (!z.on) ++free;
        else if (z.round) ++alive;   // (a dead one lying there still counts until he is gone)
    }
    if (zombieRoundBreakUntilMs_ >= 0.0) {   // THE BREAK: then the round begins
        if (simMs_ < zombieRoundBreakUntilMs_) return;
        zombieRoundBreakUntilMs_ = -1.0;
        zombieRoundLeft_ = roundCount(zombieRound_);
        zombieRoundBannerMs_ = simMs_;
        zombieRoundNextMs_ = simMs_ + 600.0;
        std::printf("v2: zombie round %d -- %d of them, %d at once, %.0f hp\n", zombieRound_, zombieRoundLeft_,
                    roundCap(zombieRound_), double(roundHp(zombieRound_))), std::fflush(stdout);
        toolSfx_.zombieSound(ZombieSound::Moan, 1.0f);
        return;
    }
    if (zombieRoundLeft_ > 0 && youUp && free > 0 && alive < roundCap(zombieRound_) && simMs_ >= zombieRoundNextMs_) {
        zombieRoundNextMs_ = simMs_ + roundEveryMs(zombieRound_);
        const int i = zombieSpawn(true);   // (the map's own place: away from you, out of sight)
        if (i >= 0) {
            Zombie &z = zombies_[i];
            z.resident = false, z.round = true;
            z.hp = roundHp(zombieRound_);
            z.pace *= roundPaceMul(zombieRound_);
            --zombieRoundLeft_;
        }
    }
    if (zombieRoundLeft_ == 0 && alive == 0) {   // CLEARED: the next round after the break
        std::printf("v2: zombie round %d cleared\n", zombieRound_), std::fflush(stdout);
        ++zombieRound_;
        zombieRoundBreakUntilMs_ = simMs_ + kRoundBreakMs;
    }
}

void ForestApp::drawZombieRoundHud() {
    if (zombieRound_ <= 0 || cinema_) return;
    // THE BIG FACE, DRAWN AT ITS OWN SIZE OR UNDER (user 2026-11-19: "this text looks blurry.. fix it" -- the 28 px face had
    // been stretched to ~180 px): yBigFont_ (the panel's Jost made big, bakePx3); the panel's face if it did not load
    ImFont *face = yBigFont_ ? yBigFont_ : yFont_ ? yFont_ : ImGui::GetFont();
    ImFont *labelFace = yFont_ ? yFont_ : face;   // (not "small": a Windows header #defines it)
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float k = std::max(1.0f, ds.y / 1080.0f);
    const float big = std::min(face->FontSize, 96.0f * k);   // (the banner: at the face's own size, never over it)
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    const ImU32 shade = IM_COL32(0, 0, 0, 150);
    // (a word drawn glyph by glyph: the face's tracking kept for words, TIGHT for a number -- user 2026-11-19, the corner's
    //  "2 0": the panel's 0.26 em tracking pulled two digits apart into two numbers)
    const auto text = [&](ImFont *f, float fs, ImVec2 at, ImU32 col, const std::string &t, bool tight, float sh) {
        const float sc = fs / f->FontSize;
        const float extra = f->ConfigData ? f->ConfigData->GlyphExtraSpacing.x : 0.0f;
        float x = at.x;
        for (char ch : t) {
            const char one[2] = {ch, 0};
            const ImFontGlyph *gl = f->FindGlyph(ImWchar((unsigned char)ch));
            const float adv = gl ? (gl->AdvanceX - (tight ? extra : 0.0f)) * sc : fs * 0.5f;
            if (sh > 0.0f) dl->AddText(f, fs, ImVec2(floorf(x + sh), floorf(at.y + sh)), shade, one);
            dl->AddText(f, fs, ImVec2(floorf(x), floorf(at.y)), col, one);
            x += adv;
        }
        return x - at.x;
    };
    const auto width = [&](ImFont *f, float fs, const std::string &t, bool tight) {
        const float sc = fs / f->FontSize;
        const float extra = f->ConfigData ? f->ConfigData->GlyphExtraSpacing.x : 0.0f;
        float w = 0.0f;
        for (char ch : t) {
            const ImFontGlyph *gl = f->FindGlyph(ImWchar((unsigned char)ch));
            w += gl ? (gl->AdvanceX - (tight ? extra : 0.0f)) * sc : fs * 0.5f;
        }
        return w;
    };
    // the round, always, in the BOTTOM RIGHT corner (user 2026-11-19: "put the round (number) on the bottom right side"):
    // its number big and red, "round" over it in the panel's size, both against the right edge
    {
        const std::string n = std::to_string(zombieRound_);
        const float fs = floorf(big * 0.67f);
        const float right = ds.x - 32.0f * k;
        const ImVec2 at(floorf(right - width(face, fs, n, true)), floorf(ds.y - 32.0f * k - fs));
        text(face, fs, at, IM_COL32(214, 46, 40, 235), n, /*tight=*/true, 2.0f * k);
        const float lw = width(labelFace, labelFace->FontSize, "round", false);
        text(labelFace, labelFace->FontSize, ImVec2(floorf(right - lw), at.y - labelFace->FontSize), IM_COL32(235, 235, 235, 200),
             "round", false, 0.0f);
    }
    // ...and as a round begins, across the middle, fading
    const double age = simMs_ - zombieRoundBannerMs_;
    if (age >= 0.0 && age < kRoundBannerMs) {
        const float u = float(age / kRoundBannerMs);
        const float a = u < 0.15f ? u / 0.15f : u > 0.7f ? (1.0f - u) / 0.3f : 1.0f;
        const std::string t = "round " + std::to_string(zombieRound_);
        const float w = width(face, big, t, false);
        const ImVec2 at(floorf(0.5f * (ds.x - w)), floorf(0.30f * ds.y));
        const float sh = 3.0f * k;
        text(face, big, ImVec2(at.x + sh, at.y + sh), IM_COL32(0, 0, 0, int(150.0f * a)), t, false, 0.0f);
        text(face, big, at, IM_COL32(214, 46, 40, int(235.0f * a)), t, false, 0.0f);
    }
}

std::string ForestApp::zombieCommand(const std::string &arg) {
    if (!zombieBody_.ready()) return "zombie: its body did not load (game/assets/player)";
    // (NO "/zombie one" OR "/zombie clear" since 2026-11-19 -- user: "remove the zombie one and zombie clear command";
    //  "/zombie off" stops the rounds, as a second /zombie does)
    if (arg == "off") {
        if (zombieRound_ <= 0) return "zombies are off";
        zombieRound_ = 0, zombieRoundLeft_ = 0, zombieRoundBreakUntilMs_ = -1.0;
        zombieClear();
        return "zombies off";
    }
    if (arg == "help") return "zombie: /zombie starts the rounds (again: off), /zombie N starts at round N";
    // ROUNDS (user 2026-11-19: "can you add round numbers to the zombies.. level 1 is the easiest of course level 10 is
    // harder and so on. there is no cap, but each round has more and more zombies... I can type /zombie level 10 to fast
    // forward a level. change the command to /zombie instead of /zombies") -- zombieRoundsStart / tickZombieRounds
    if (arg.rfind("level", 0) == 0 || arg.rfind("round", 0) == 0) {
        const int n = std::atoi(arg.c_str() + 5);
        if (n < 1) return "zombie: /zombie level N -- N from 1 up";
        zombieRoundsStart(n);
        return "zombie: round " + std::to_string(n);
    }
    // THE WAVES, ON AND OFF (user 2026-11-19: "LET ME TURN ON ZOMBIES WITH /zombie.... then zombies start spawning.. make
    // it obey the same rules as our earlier zombies game mode... over time... more and more zombies start to spawn... when
    // typing /zombies again they turn off"): /zombie (or /zombies) is fps.bat's --zombie, switched -- the first climbs out
    // kZombieArriveMs after, one more every kZombieWaveMs up to kZombieMax, a killed one back kZombieRespawnMs later far from
    // you (tickZombies); again, and every one is gone and no more come. "/zombie one": the old single one in front of you
    if (arg.empty() || arg == "on") {
        if (zombieRound_ > 0 && arg.empty()) {
            const int was = zombieRound_;
            zombieRound_ = 0, zombieRoundLeft_ = 0, zombieRoundBreakUntilMs_ = -1.0;
            zombieClear();
            std::printf("v2: zombie rounds OFF at round %d\n", was), std::fflush(stdout);
            return "zombies off";
        }
        zombieRoundsStart(1);
        return "zombies on -- round 1, /zombie again to stop them";
    }
    // /zombie N -- THE GAME AT ROUND N (user 2026-11-19: "when I type /zombie (number) are you showing the proper amount of
    // zombies??? or are you just spawning a zombie close to the player.. typing /zombie should start the game mode": a bare
    // number fell through to the single one in front of you below)
    if (!arg.empty() && std::isdigit((unsigned char)arg[0])) {
        const int n = std::atoi(arg.c_str());
        if (n < 1) return "zombie: /zombie N -- N from 1 up";
        zombieRoundsStart(n);
        return "zombies on -- round " + std::to_string(n) + ", /zombie again to stop them";
    }
    return "zombie: /zombie starts the rounds (again: off), /zombie N starts at round N";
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
        // OUT OF THE GROUND, NEVER A WALL'S TOP (zombieSpawnSpot): open floor that can walk to you -- the map's own far
        // off and out of sight, a /zombie one the floor nearest the spot in front of you
        Vec3 sp;
        if (zombieSpawnSpot(at, farEnd, z.lastSpawn, &sp)) {
            at = sp;
            if (farEnd) z.lastSpawn = sp;
        } else {   // (no grid: the old way)
            if (farEnd) {
                float yd = 0.0f;
                if (fightSpawnPick(you, you.y, z.lastSpawn, &sp, &yd)) at = sp, z.lastSpawn = sp;
            }
            // (NOT placeOnGround in a level: it is ONE solid to the walk, and its clear-spot search sets him outside it --
            //  the bot's lesson. The floor under that point, and the walk settles him on it)
            const float gy = levelGroundY(at.x, at.z, at.y);
            if (std::isfinite(gy)) at.y = gy;
        }
        z.walker.pos = at + Vec3(0.0f, 0.05f, 0.0f);
    } else {
        // THE MAP'S OWN ON OPEN GROUND (the waves on earth.bat -- /zombie, 2026-11-19): as a level's, away from you and out
        // of sight -- 30..45 m off, more than 100 degrees from where you look, never in water (eight tries, then the last)
        if (farEnd) {
            for (int t = 0; t < 8; ++t) {
                const float side = zombieRand() < 0.5f ? -1.0f : 1.0f;
                const float ang = side * (1.75f + zombieRand() * 1.39f);   // (100..180 degrees off the look)
                const float dist = 30.0f + 15.0f * zombieRand();
                const float ca = std::cos(ang), sa = std::sin(ang);
                const Vec3 dir(ahead.x * ca - ahead.z * sa, 0.0f, ahead.x * sa + ahead.z * ca);
                at = Vec3(you.x + dir.x * dist, you.y, you.z + dir.z * dist);
                if (!wetColumnAt(at.x, at.z)) break;
            }
        }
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

// -- UP THE TOWER'S STEPS (user 2026-11-19: "make the pathfinding able to go up the towers steps") -----------------------
// Each [B] building's voxels, once, as a WALK MAP: a node wherever a body can stand -- a voxel's top with kTowerHeadVox clear
// over it (a floor, a stair's tread, a landing, the ground inside its footprint) -- joined to the eight round it within a
// step either way (the walk's stepUp, 0.62 m). While you stand up in one, a flow field from your node (breadth-first, kept
// until you move to another node) leads each zombie: in the footprint, along it a few nodes ahead; outside it, to the ground
// node the way in is shortest from. Down on the ground, or in no building, he comes straight at you as before.
namespace {
constexpr int kTowerHeadVox = 17;    // headroom a node needs (1.7 m)
constexpr int kTowerStepVox = 6;     // a step either way between nodes (the walk's stepUp)
constexpr int kTowerAheadNodes = 6;  // how far down the flow he aims (0.6 m)
// ROOM FOR HIS BODY (the 11-19 test: one on the stairs walked a 3.4 m circle 12 m under you for 45 s -- the map ran
// along lanes a voxel wide, against walls and rails his body could not pass): a node keeps kTowerBodyVox columns clear
// every way from knee height (over a step, kTowerStepVox + 1) to his head
constexpr int kTowerBodyVox = 2;
struct TowerGraph {
    int sx = 0, sy = 0, sz = 0;
    std::vector<int16_t> nx, ny, nz;   // each node's column and its feet's row
    std::vector<uint8_t> onGround;     // ...stood on the terrain (a way in from outside), not on the building
    std::vector<int32_t> colFirst;     // the nodes of column (x + z sx): colFirst[c] .. colFirst[c + 1]
    std::vector<int32_t> nbrFirst, nbr;
};
// (EACH PLACED BUILDING'S OWN, made the first time it is needed: the ground under it is its own -- the 11-19 test's tower on
//  a hillside had the slope 4.5 m over its base inside its footprint, and a map that took the base for the ground led him
//  to ways in buried under it)
std::map<std::tuple<long long, long long, int>, TowerGraph> gTowerGraphs;
struct TowerFlow {
    int house = -1, src = -1;
    std::vector<int32_t> dist;
} gTowerFlow;

// `groundRow`: each column's terrain, rows over the building's base (x + z sx) -- a node stands on a voxel of the building
// or on the terrain, never under it
const TowerGraph &towerGraph(const std::tuple<long long, long long, int> &key, const std::vector<uint8_t> &v, int sx, int sy,
                             int sz, const std::vector<int> &groundRow) {
    auto it = gTowerGraphs.find(key);
    if (it != gTowerGraphs.end()) return it->second;
    const int kind = std::get<2>(key);
    TowerGraph &g = gTowerGraphs[key];
    g.sx = sx, g.sy = sy, g.sz = sz;
    const size_t plane = size_t(sx) * size_t(sz);
    const bool ok = v.size() == plane * size_t(sy);
    const auto solid = [&](int x, int y, int z) {
        return ok && y >= 0 && y < sy && v[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane] != 0;
    };
    g.colFirst.assign(plane + 1, 0);
    for (int z = 0; z < sz; ++z)
        for (int x = 0; x < sx; ++x) {
            g.colFirst[size_t(x) + size_t(z) * size_t(sx)] = int32_t(g.nx.size());
            const int gr = std::max(0, groundRow[size_t(x) + size_t(z) * size_t(sx)]);
            for (int f = gr; f <= sy; ++f) {
                const bool onTerrain = f == gr;
                if (!onTerrain && !solid(x, f - 1, z)) continue;   // (standing on a voxel -- or the terrain under it)
                bool clear = true;
                for (int k = 0; k < kTowerHeadVox && clear; ++k) clear = !solid(x, f + k, z);
                for (int dz = -kTowerBodyVox; dz <= kTowerBodyVox && clear; ++dz)
                    for (int dx = -kTowerBodyVox; dx <= kTowerBodyVox && clear; ++dx) {
                        const int cx = x + dx, cz = z + dz;
                        if ((!dx && !dz) || cx < 0 || cz < 0 || cx >= sx || cz >= sz) continue;
                        for (int k = kTowerStepVox + 1; k < kTowerHeadVox && clear; ++k) clear = !solid(cx, f + k, cz);
                    }
                if (!clear) continue;
                g.nx.push_back(int16_t(x)), g.ny.push_back(int16_t(f)), g.nz.push_back(int16_t(z));
                g.onGround.push_back(uint8_t(onTerrain && !(f > 0 && solid(x, f - 1, z))));
            }
        }
    g.colFirst[plane] = int32_t(g.nx.size());
    const int n = int(g.nx.size());
    g.nbrFirst.assign(size_t(n) + 1, 0);
    for (int a = 0; a < n; ++a) {
        g.nbrFirst[size_t(a)] = int32_t(g.nbr.size());
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dz) continue;
                const int x = g.nx[size_t(a)] + dx, z = g.nz[size_t(a)] + dz;
                if (x < 0 || z < 0 || x >= sx || z >= sz) continue;
                const size_t c = size_t(x) + size_t(z) * size_t(sx);
                for (int b = g.colFirst[c]; b < g.colFirst[c + 1]; ++b)
                    if (std::abs(int(g.ny[size_t(b)]) - int(g.ny[size_t(a)])) <= kTowerStepVox) g.nbr.push_back(b);
            }
    }
    g.nbrFirst[size_t(n)] = int32_t(g.nbr.size());
    std::printf("v2: zombie walk map for building kind %d -- %d places to stand, %zu ways between them\n", kind, n, g.nbr.size());
    std::fflush(stdout);
    return g;
}

// the node nearest (lx, ly, lz) -- voxels in the building -- within `rad` columns and `tolY` rows (-1: none)
int towerNode(const TowerGraph &g, int lx, int ly, int lz, int rad, int tolY) {
    int best = -1, bestS = 1 << 30;
    for (int dz = -rad; dz <= rad; ++dz)
        for (int dx = -rad; dx <= rad; ++dx) {
            const int x = lx + dx, z = lz + dz;
            if (x < 0 || z < 0 || x >= g.sx || z >= g.sz) continue;
            const size_t c = size_t(x) + size_t(z) * size_t(g.sx);
            for (int b = g.colFirst[c]; b < g.colFirst[c + 1]; ++b) {
                const int ddy = std::abs(int(g.ny[size_t(b)]) - ly);
                if (ddy > tolY) continue;
                const int sc = ddy + 3 * (std::abs(dx) + std::abs(dz));
                if (sc < bestS) bestS = sc, best = b;
            }
        }
    return best;
}
}   // namespace

bool ForestApp::zombieTowerDir(const Vec3 &feet, Vec3 *dir) {
    if (world_.levelOn() || houses_.empty()) return false;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    // the building you stand up in
    int hi = -1, src = -1;
    const TowerGraph *g = nullptr;
    float tx = 0.0f, tz = 0.0f, by = 0.0f;
    for (size_t i = 0; i < houses_.size() && hi < 0; ++i) {
        const House &h = houses_[i];
        const HouseKind &k = houseKind(h);
        const float htx = float(h.wx - ox), htz = float(h.wz - oz);
        const int lx = int(std::floor((player_.pos.x - htx) / VOXEL_M)), lz = int(std::floor((player_.pos.z - htz) / VOXEL_M));
        const int ly = int(std::lround((player_.pos.y - h.baseY) / VOXEL_M));
        if (lx < 0 || lz < 0 || lx >= k.sx || lz >= k.sz || ly <= kTowerStepVox + 2 || ly > k.sy + 2) continue;   // (not up in it)
        const auto key = std::make_tuple((long long)std::llround(h.wx * 10.0), (long long)std::llround(h.wz * 10.0), h.kind);
        std::vector<int> groundRow;
        if (!gTowerGraphs.count(key)) {   // (the terrain under each of its columns -- only the first time)
            groundRow.assign(size_t(k.sx) * size_t(k.sz), 0);
            const WalkWorld gw = groundWorld();
            for (int z = 0; z < k.sz; ++z)
                for (int x = 0; x < k.sx; ++x)
                    groundRow[size_t(x) + size_t(z) * size_t(k.sx)] =
                        int(std::lround((walkGroundM(gw, htx + (float(x) + 0.5f) * VOXEL_M, htz + (float(z) + 0.5f) * VOXEL_M) - h.baseY) / VOXEL_M));
        }
        const TowerGraph &gg = towerGraph(key, world_.flyerVoxels(k.model), k.sx, k.sy, k.sz, groundRow);
        const int s = towerNode(gg, lx, ly, lz, 3, 4);
        if (s < 0) continue;
        hi = int(i), src = s, g = &gg, tx = htx, tz = htz, by = h.baseY;
    }
    if (hi < 0 || !g) return false;
    // the flow from your node, again only when you are on another
    if (gTowerFlow.house != hi || gTowerFlow.src != src || gTowerFlow.dist.size() != g->nx.size()) {
        gTowerFlow.house = hi, gTowerFlow.src = src;
        gTowerFlow.dist.assign(g->nx.size(), -1);
        std::vector<int32_t> q;
        q.reserve(g->nx.size());
        q.push_back(src);
        gTowerFlow.dist[size_t(src)] = 0;
        for (size_t qi = 0; qi < q.size(); ++qi) {
            const int a = q[qi];
            for (int e = g->nbrFirst[size_t(a)]; e < g->nbrFirst[size_t(a) + 1]; ++e) {
                const int b = g->nbr[size_t(e)];
                if (gTowerFlow.dist[size_t(b)] >= 0) continue;
                gTowerFlow.dist[size_t(b)] = gTowerFlow.dist[size_t(a)] + 1;
                q.push_back(b);
            }
        }
    }
    const std::vector<int32_t> &dist = gTowerFlow.dist;
    const auto nodeAt = [&](int b) {
        return Vec3(tx + (float(g->nx[size_t(b)]) + 0.5f) * VOXEL_M, by + float(g->ny[size_t(b)]) * VOXEL_M,
                    tz + (float(g->nz[size_t(b)]) + 0.5f) * VOXEL_M);
    };
    const int zx = int(std::floor((feet.x - tx) / VOXEL_M)), zz = int(std::floor((feet.z - tz) / VOXEL_M));
    const int zy = int(std::lround((feet.y - by) / VOXEL_M));
    int at = -1;
    if (zx >= 0 && zz >= 0 && zx < g->sx && zz < g->sz) at = towerNode(*g, zx, std::max(0, zy), zz, 3, 6);
    Vec3 goal;
    if (at >= 0 && dist[size_t(at)] > 0) {
        // ON IT: down the flow a few nodes
        int cur = at;
        for (int step = 0; step < kTowerAheadNodes; ++step) {
            int next = -1;
            for (int e = g->nbrFirst[size_t(cur)]; e < g->nbrFirst[size_t(cur) + 1]; ++e) {
                const int b = g->nbr[size_t(e)];
                if (dist[size_t(b)] >= 0 && dist[size_t(b)] < dist[size_t(cur)] && (next < 0 || dist[size_t(b)] < dist[size_t(next)])) next = b;
            }
            if (next < 0) break;
            cur = next;
        }
        if (cur == at) return false;
        goal = nodeAt(cur);
    } else if (at >= 0) {
        return false;   // (on your node: straight at you)
    } else {
        // OUTSIDE IT: to the ground node the way up is shortest from, counting the walk there
        int best = -1;
        float bestC = 1e30f;
        for (size_t b = 0; b < g->nx.size(); ++b) {
            if (!g->onGround[b] || dist[b] < 0) continue;
            const Vec3 p = nodeAt(int(b));
            const float c = float(dist[b]) * VOXEL_M + std::hypot(p.x - feet.x, p.z - feet.z);
            if (c < bestC) bestC = c, best = int(b);
        }
        if (best < 0) return false;
        goal = nodeAt(best);
    }
    {   // (V2_ZOMBIE_TRACE=1: once a second, where he stands on the map and the node he heads for -- a TEST knob)
        static const bool trace = [] { const char *e = std::getenv("V2_ZOMBIE_TRACE"); return e && *e == '1'; }();
        static double traceAt = 0.0;
        if (trace && simMs_ >= traceAt) {
            traceAt = simMs_ + 1000.0;
            std::printf("v2: zombie tower -- feet local (%d %d %d) node %d dist %d -> goal (%.1f %.1f %.1f) local\n", zx, zy, zz, at,
                        at >= 0 ? dist[size_t(at)] : -1, double((goal.x - tx) / VOXEL_M), double((goal.y - by) / VOXEL_M),
                        double((goal.z - tz) / VOXEL_M));
            std::fflush(stdout);
        }
    }
    const Vec3 to(goal.x - feet.x, 0.0f, goal.z - feet.z);
    const float l = std::sqrt(to.x * to.x + to.z * to.z);
    if (l < 1e-3f) return false;
    *dir = to * (1.0f / l);
    return true;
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
    } else {
        // THE [B] BUILDINGS (user 2026-11-19: "make the pathfinding able to go up the towers steps"): he walked through
        // them -- their walls stop him and their floors and stairs carry him, as they do you (houseSolids)
        houseSolids(&z.solids, 6.0f, &z.walker.pos);
    }
    WalkWorld w = groundWorld();
    if (world_.levelOn() || (world_.terrain.groundless && !world_.terrain.groundTopVox)) w.terrain = nullptr;
    w.solids = z.solids.data();
    w.solidCount = int(z.solids.size());
    w.foliage = foliageIds_;
    return w;
}

// HIS HEAD WHERE IT IS DRAWN (user 2026-11-19: "im shooting the zombie in the head but its not dying in 1 hit"): the
// earth.bat log had every hunting round counted a BODY hit -- the head was a fixed band (the top kZombieHeadM of a column
// round his feet), and his drawn head, leaned in and lolled, is lower and further forward. The head part's own instance
// (World::flyerAt -- its middle and its reach), as he is posed this frame
static bool zombieHeadBall(const World &w, const PlayerBody &b, Vec3 *c, float *r) {
    const int s = b.partSlot("head");
    return s >= 0 && w.flyerAt(s, c, r) && *r > 0.05f;
}

int ForestApp::zombieAt(const Vec3 &p) const {
    for (int i = 0; i < kZombieMax; ++i) {
        const Zombie &z = zombies_[i];
        if (!z.on || z.deadUntilMs >= 0.0) continue;
        {   // (his head too, where it leans out past the column)
            Vec3 hc;
            float hr = 0.0f;
            if (zombieHeadBall(world_, z.body, &hc, &hr) && lengthSq(p - hc) <= hr * hr) return i;
        }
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
    if (i < 0 || i >= kZombieMax) return false;
    Vec3 hc;
    float hr = 0.0f;
    // (a round at or over the bottom of his drawn head -- its middle less most of its reach; the old band without one)
    if (zombieHeadBall(world_, zombies_[i].body, &hc, &hr)) return p.y >= hc.y - 0.75f * hr;
    return p.y >= zombies_[i].walker.pos.y - zombieSunk(zombies_[i]) + kZombieBodyH - kZombieHeadM;
}

void ForestApp::zombieTakeHit(int i, const Vec3 &at, float dmg) {
    Zombie &z = zombies_[i];
    if (!z.on || z.deadUntilMs >= 0.0) return;
    z.hp -= dmg;
    const bool kill = z.hp <= 0.0f;
    if (kill) toolSfx_.lifeKilled();
    if (kill && z.round) ++zombieRoundKills_;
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
    tickZombieRounds(youUp);   // (/zombie's rounds)
    // ...AND ONE MORE EVERY kZombieWaveMs (user 2026-11-13: "can you also progressively spawn more zombies as time goes
    // on"): another of the map's own, out of the ground away from you, up to kZombieMax (a /zombie one makes room)
    if (opt_.zombie && zombieAutoDone_ && zombieWaveAtMs_ >= 0.0 && simMs_ >= zombieWaveAtMs_) {
        zombieWaveAtMs_ = simMs_ + kZombieWaveMs;
        constexpr int kZombieWaveMax = 8;   // (fps.bat --zombie's waves stay at the old 8 -- kZombieMax grew for the rounds)
        if (zombieWave_ < std::min(kZombieWaveMax, kZombieMax) && youUp && zombieSpawn(true) >= 0) {
            ++zombieWave_;
            std::printf("v2: zombie wave -- %d of the map's own now\n", zombieWave_), std::fflush(stdout);
        }
    }
    {   // THE WAY TO YOU (zombieNavUpdate), when any is up in a level
        bool any = false;
        for (const Zombie &z : zombies_) any = any || z.on;
        if (any && world_.levelOn()) zombieNavUpdate(false);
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
                if (!z.resident && !z.round) {   // (a round's one is put back, not lost: the round needs him)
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
            // AT YOU: in a level down the way round the walls (zombieNavDir), else straight on; a little quicker the last
            // few metres; blocked (another zombie, you), a side step round it (the bot's)
            Vec3 towerDir;
            const bool tower = !world_.levelOn() && zombieTowerDir(z.walker.pos, &towerDir);
            if (d > kZombieReachM || (tower && std::fabs(dy) > 1.2f)) {   // (up the tower: on, though you are over him)
                Vec3 dir = toU;
                Vec3 navDir;
                float pathM = 0.0f;
                if (tower) {
                    dir = towerDir;
                    look = towerDir;
                } else if (world_.levelOn() && zombieNavDir(z.walker.pos, &navDir, &pathM)) {
                    dir = navDir;
                    if (d > 3.0f) look = navDir;   // (facing the way he walks round a corner, you when he is on you)
                }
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
                    const Vec3 b = dir;   // (the way he was going: the route's, or straight at you)
                    dir = Vec3(b.x * c - b.z * s, 0.0f, b.x * s + b.z * c);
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
        // ...FEWER (user 2026-11-19: "do the zombies have 3x audio?? it feels like I can hear them constantly"): each one
        // groaned every 2.6..7 s out to 40 m, and a round's eight made more than one a second -- none of it placed in the
        // world, all of it in both ears. Now each every 5..12 s, heard to kZombieGroanM 30 m, and ONE groan at a time
        // across them all (kGroanGapMs since the last began)
        constexpr float kZombieGroanM = 30.0f;
        constexpr double kGroanGapMs = 2500.0;
        static double groanGateMs = -1e9;   // (constant-initialised: when the last groan of any of them began)
        if (simMs_ >= z.groanAtMs) {
            z.groanAtMs = simMs_ + 5000.0 + 7000.0 * double(zombieRand());
            if (d < kZombieGroanM && simMs_ - groanGateMs >= kGroanGapMs) {
                groanGateMs = simMs_;
                const float g = std::clamp(1.0f - (d - 2.0f) / kZombieGroanM, 0.0f, 1.0f);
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
