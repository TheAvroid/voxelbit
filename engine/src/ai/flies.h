// ===========================================================================
// ai/flies.h -- THE CANYON'S FLIES
// ===========================================================================
//
// (user 2026-10-30, the Grand Canyon: "add a single fly to the canyons map that
//  flies around" -> "multple flys of course, but one that flys alone".)
//
// A HANDFUL, EACH ON ITS OWN. Not a swarm: every fly keeps a spot of its own
// a few metres from the next, and does what a house fly does there -- darts in
// short straight zips a foot or two off the ground, hangs, changes its mind,
// zips again; every few seconds it leaves for a new spot a few metres off (now
// and then one closer to you -- they pester), and now and then it lands and
// sits a moment. Born out of reach round the player, given up past kGoneM.
//
// GROWN, not drawn (no .vox of the user's): a house fly in voxels -- grey thorax
// with its dark stripes, the dark abdomen, the big red-brown compound eyes, six
// black legs, two smoky wings -- in two frames, wings up and wings down, swapped
// every frame in flight so they read as the blur they are. Modelled on a lattice
// of its own and drawn SMALL (kScale of the game's 10 cm voxel, ~5 cm long --
// a fly at three times life, the scale the rest of the canyon's life keeps, so
// it can be seen). Heard by its buzz (LifeVoices "fly", sound/nature/fly_buzz_*),
// only when it is close.
//
// It borrows the BUTTERFLIES' run of the flyer band: a place that has flies
// (a .vbplace 'life songbirds') has no butterflies, so their slots are free.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

#include "player/collide.h"
#include "voxel/vox.h"
#include "world/world.h"

namespace v2 {

class Flies {
  public:
    std::function<float(float, float)> ground;   // the ground's height (LOCAL x, z)
    int wanted = 5;

    bool load(World &world) {
        for (int f = 0; f < 2; ++f) {
            const VoxModel mo = flyFrame(f == 1);
            int sx = 0, sy = 0, sz = 0;
            const int m = world.addFlyerModel(mo, "fly", &sx, &sy, &sz, true, 1);
            if (m < 0) return false;
            models_[f] = m;
            hx_[f] = 0.5f * float(sx) * VOXEL_M, hy_[f] = 0.5f * float(sy) * VOXEL_M, hz_[f] = 0.5f * float(sz) * VOXEL_M;
        }
        flies_.assign(size_t(std::min(wanted, kButterflySlots)), Fly{});
        ready_ = true;
        std::printf("  flies    %zu house flies, each on its own (grown, two wing frames)\n", flies_.size());
        return true;
    }
    bool ready() const { return ready_; }

    void update(float dt, const Vec3 &player) {
        if (!ready_ || !ground) return;
        clock_ += dt;
        ++frame_;
        for (size_t i = 0; i < flies_.size(); ++i) {
            Fly &f = flies_[i];
            if (!f.live) {
                if (clock_ >= f.retry) spawn(&f, uint32_t(i), player);
                continue;
            }
            f.age += dt;
            const float pdx = f.ax - player.x, pdz = f.az - player.z;
            if (pdx * pdx + pdz * pdz > kGoneM * kGoneM) {
                f.live = false;
                f.retry = clock_ + 3.0f;
                continue;
            }
            const float g = ground(f.x, f.z);
            // SITTING: on the ground till it is up again
            if (f.sitUntil > clock_) {
                f.y = g + kSitM;
                continue;
            }
            // A NEW SPOT every few seconds -- a few metres off, now and then toward you; never on top of another fly
            if (clock_ >= f.nextSpot) {
                float a = u01(uint32_t(i), 0xF1A1u) * 6.2831853f, d = 2.0f + 4.0f * u01(uint32_t(i), 0xF1A2u);
                float tx = f.ax + std::sin(a) * d, tz = f.az + std::cos(a) * d;
                if (u01(uint32_t(i), 0xF1A3u) < 0.3f) {   // ...pestering: halfway to the player
                    tx = 0.5f * (f.ax + player.x) + std::sin(a), tz = 0.5f * (f.az + player.z) + std::cos(a);
                }
                if (!crowded(i, tx, tz)) f.ax = tx, f.az = tz;
                f.nextSpot = clock_ + 4.0f + 6.0f * u01(uint32_t(i), 0xF1A4u);
                // ...or down, to sit a moment
                if (u01(uint32_t(i), 0xF1A5u) < 0.25f) f.landing = true;
            }
            // THE DART: a new point near the spot every fraction of a second, a straight zip to it
            if (clock_ >= f.nextDart) {
                const float a = u01(uint32_t(i), 0xF1A6u) * 6.2831853f, r = 0.9f * u01(uint32_t(i), 0xF1A7u);
                f.dx = f.ax + std::sin(a) * r, f.dz = f.az + std::cos(a) * r;
                f.dy = f.landing ? g + kSitM : ground(f.dx, f.dz) + 0.3f + 1.6f * u01(uint32_t(i), 0xF1A8u);
                f.nextDart = clock_ + 0.15f + 0.5f * u01(uint32_t(i), 0xF1A9u);
            }
            const float vx = f.dx - f.x, vy = f.dy - f.y, vz = f.dz - f.z;
            const float dist = std::sqrt(vx * vx + vy * vy + vz * vz);
            if (dist > 0.02f) {
                const float step = std::min(dist, kSpeedMs * dt);
                f.x += vx / dist * step, f.y += vy / dist * step, f.z += vz / dist * step;
                if (vx * vx + vz * vz > 1e-4f) f.th = std::atan2(vx, vz);
            } else if (f.landing) {
                f.landing = false;
                f.sitUntil = clock_ + 1.0f + 3.0f * u01(uint32_t(i), 0xF1AAu);
            }
            f.y = std::max(f.y, ground(f.x, f.z) + kSitM);   // never into the ground
        }
    }

    // Into the flyer band from slot0 (the butterflies' run -- see the header)
    void publish(World &world, int slot0) {
        if (!ready_) return;
        for (size_t i = 0; i < flies_.size(); ++i) put(world, slot0 + int(i), flies_[i]);
    }

    // For the life census (the buzz) and /tp.
    void livePoints(std::vector<LifeAt> *out) const {
        for (const Fly &f : flies_)
            if (f.live && f.sitUntil <= clock_) out->push_back({Vec3(f.x, f.y, f.z), "fly", 0.05f, false, false});
    }

  private:
    struct Fly {
        bool live = false, landing = false;
        float ax = 0, az = 0;              // its spot
        float x = 0, y = 0, z = 0, th = 0;
        float dx = 0, dy = 0, dz = 0;      // where the dart is going
        float age = 0, retry = 0, nextSpot = 0, nextDart = 0, sitUntil = -1.0f;
    };
    static constexpr float kSpeedMs = 3.2f;   // a house fly's zip
    static constexpr float kGoneM = 32.0f, kSitM = 0.03f, kApartM = 4.0f;
    static constexpr float kScale = 0.04f;    // of the game's voxel: 4 mm a cell, ~5 cm a fly

    bool crowded(size_t self, float x, float z) const {
        for (size_t j = 0; j < flies_.size(); ++j)
            if (j != self && flies_[j].live && (flies_[j].ax - x) * (flies_[j].ax - x) + (flies_[j].az - z) * (flies_[j].az - z) < kApartM * kApartM)
                return true;
        return false;
    }
    float u01(uint32_t i, uint32_t salt) const {
        uint32_t h = (i + 1u) * 2654435761u ^ salt * 2246822519u ^ uint32_t(clock_ * 131.0f) * 3266489917u;
        h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12;
        return float(h & 0xFFFFFFu) / 16777216.0f;
    }
    void spawn(Fly *f, uint32_t i, const Vec3 &player) {
        f->retry = clock_ + 1.0f;
        const float a = u01(i, 0xF1B1u) * 6.2831853f, d = 5.0f + 12.0f * u01(i, 0xF1B2u);
        const float x = player.x + std::sin(a) * d, z = player.z + std::cos(a) * d;
        if (crowded(size_t(-1), x, z)) return;   // each on its own
        *f = Fly{};
        f->live = true;
        f->ax = x, f->az = z;
        f->x = f->dx = x, f->z = f->dz = z;
        f->y = f->dy = ground(x, z) + 0.5f + 1.0f * u01(i, 0xF1B3u);
        f->nextSpot = clock_ + 3.0f + 5.0f * u01(i, 0xF1B4u);
    }
    void put(World &world, int slot, const Fly &f) const {
        if (!f.live) {
            world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
            return;
        }
        // wings: a blur in flight (up, down, frame by frame), folded down when it sits
        const int fr = f.sitUntil > clock_ ? 0 : int(frame_ & 1u);
        const float Fx = std::sin(f.th), Fz = std::cos(f.th);
        const float ax = Fz, az = -Fx;
        const float k = kScale * std::fmin(1.0f, f.age / 0.5f);
        // the eagles' basis, level: x across, y up, z back along the heading
        const float m[9] = {ax * k, 0.0f, -Fx * k, 0.0f, k, 0.0f, az * k, 0.0f, -Fz * k};
        const float ox = m[0] * hx_[fr] + m[1] * hy_[fr] + m[2] * hz_[fr];
        const float oy = m[3] * hx_[fr] + m[4] * hy_[fr] + m[5] * hz_[fr];
        const float oz = m[6] * hx_[fr] + m[7] * hy_[fr] + m[8] * hz_[fr];
        const float anchor[3] = {f.x, f.y, f.z};
        world.setFlyerInstance(slot, models_[fr], m, f.x - ox, f.y - oy, f.z - oz, nullptr, true, nullptr, anchor);
    }

    // THE HOUSE FLY, a cell at a time: x across, y nose -> tail, z up (the eagles' lattice), 15 x 14 x 9 cells
    static VoxModel flyFrame(bool wingsUp) {
        VoxModel m;
        m.sx = 15, m.sy = 14, m.sz = 9;
        m.m.assign(size_t(m.sx) * m.sy * m.sz, 0);
        int np = 0;
        auto add = [&](int r, int g, int b) {
            m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
            return uint8_t(++np);
        };
        const uint8_t eye = add(122, 28, 18), eyeDark = add(80, 18, 12), thorax = add(74, 74, 78), stripe = add(28, 28, 30);
        const uint8_t belly = add(38, 36, 34), bellySheen = add(58, 60, 52), leg = add(14, 14, 14), wing = add(176, 184, 196);
        const uint8_t vein = add(120, 124, 132);
        auto set = [&](int x, int y, int z, uint8_t c) {
            if (x >= 0 && y >= 0 && z >= 0 && x < m.sx && y < m.sy && z < m.sz) m.m[size_t(x) + size_t(y) * m.sx + size_t(z) * m.sx * m.sy] = c;
        };
        const float cx = 7.0f;
        for (int z = 0; z < m.sz; ++z)
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x) {
                    const float px = float(x) - cx, py = float(y), pz = float(z);
                    // the head with its two great eyes, the thorax, the abdomen
                    const float dHead = (px * px) / 6.0f + (py - 2.0f) * (py - 2.0f) / 3.0f + (pz - 4.0f) * (pz - 4.0f) / 4.0f;
                    const float dThor = (px * px) / 5.0f + (py - 5.5f) * (py - 5.5f) / 5.0f + (pz - 4.0f) * (pz - 4.0f) / 5.0f;
                    const float dAbd = (px * px) / 5.5f + (py - 9.5f) * (py - 9.5f) / 9.0f + (pz - 3.6f) * (pz - 3.6f) / 3.5f;
                    if (dHead <= 1.0f) set(x, y, z, std::fabs(px) >= 1.0f ? (pz > 4.5f ? eyeDark : eye) : thorax);
                    else if (dThor <= 1.0f) set(x, y, z, (pz >= 5.0f && (x == 6 || x == 8)) ? stripe : thorax);
                    else if (dAbd <= 1.0f) set(x, y, z, ((y + x) % 3 == 0) ? bellySheen : belly);
                }
        // six legs, down and out from the thorax
        for (int s = -1; s <= 1; s += 2)
            for (int k = 0; k < 3; ++k) {
                const int y = 4 + 2 * k;
                set(int(cx) + 2 * s, y, 2, leg);
                set(int(cx) + 3 * s, y + (k == 2 ? 1 : 0), 1, leg);
                set(int(cx) + 3 * s, y + (k == 2 ? 1 : 0), 0, leg);
            }
        // the wings, back along the abdomen and out: level at rest, raised on the upstroke
        for (int s = -1; s <= 1; s += 2)
            for (int y = 5; y <= 12; ++y)
                for (int w = 1; w <= 6; ++w) {
                    const float t = float(y - 5) / 7.0f;
                    if (float(w) > 2.0f + 4.0f * std::sin(3.14159f * std::min(1.0f, t * 1.2f))) continue;
                    const int z = wingsUp ? 5 + w / 2 + 1 : 5;
                    set(int(cx) + s * w, y, std::min(z, m.sz - 1), (w == 3 || y == 8) ? vein : wing);
                }
        return m;
    }

    std::vector<Fly> flies_;
    int models_[2] = {0, 0};
    float hx_[2] = {}, hy_[2] = {}, hz_[2] = {};
    float clock_ = 0.0f;
    uint32_t frame_ = 0;
    bool ready_ = false;
};

}  // namespace v2
