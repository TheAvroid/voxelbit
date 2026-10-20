#pragma once
// ---------------------------------------------------------------------------
// gas.h -- THE SKUNK'S GAS (user 2026-09-29: "make skunks 'fart' or gas").
//
// Two things come out of a skunk:
//
//   THE PUFF   now and then, walking about its business, a few clouds off the
//              rump that drift back and up and thin away -- the "fart".
//   THE SPRAY  at the end of its warning (the tail-up, stamping alert -- see
//              Bunnies::behave), a burst thrown off the rump that spreads into
//              a cloud and hangs for a few seconds before it clears.
//
// A PUFF IS A LITTLE CLOUD OF 10 cm VOXELS, never a scaled one (see the 10 cm
// rule): three sizes -- a single voxel, a 3-voxel blob, a 5-voxel blob -- each
// grown at five DENSITIES, the lower ones the same cloud with voxels taken out
// by a fixed hash. A puff grows through the sizes as it spreads and then steps
// down the densities to nothing:
//
//   (user 2026-09-29: "instead of making the skunks fart shrink at the end.
//    make it fade away instead")
//
// so it FADES by dissolving, voxel by voxel, which is what a fade can be in a
// world with no translucent entry to spare. Drawn unrotated, so every voxel
// sits square. Three shades of a sickly yellow-green inside each cloud, in the
// models' own table exactly (matchTol 1) -- nothing in the wood is repainted.
//
// Positions are a closed form off the birth, as the sparks' are: a drag-slowed
// throw plus a slow rise and a wander. Nothing is integrated, so a missed frame
// cannot change a puff's path.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

#include "voxel/vox.h"
#include "world/world.h"

namespace v2 {

class SkunkGas {
  public:
    static constexpr int kSizes = 3;      // radius 0, 1, 2 voxels
    static constexpr int kLevels = 5;     // density 1 .. 0.12
    bool load(World &world) {
        static const float kDensity[kLevels] = {1.0f, 0.72f, 0.48f, 0.28f, 0.12f};
        for (int sz = 0; sz < kSizes; ++sz)
            for (int lv = 0; lv < kLevels; ++lv) {
                const int R = sz, D = 2 * R + 1;
                VoxModel mo;
                mo.sx = mo.sy = mo.sz = D;
                mo.m.assign(size_t(D) * D * D, 0);
                mo.pal[0] = {186, 196, 92, 255};
                mo.pal[1] = {164, 178, 80, 255};
                mo.pal[2] = {208, 212, 124, 255};
                int kept = 0;
                for (int z = 0; z < D; ++z)
                    for (int y = 0; y < D; ++y)
                        for (int x = 0; x < D; ++x) {
                            const float dx = float(x - R), dy = float(y - R), dz = float(z - R);
                            // a lumpy ball, not a cube: the corners go
                            const float h = hash3(x, y, z, 0x6A5u + uint32_t(sz) * 17u);
                            if (dx * dx + dy * dy + dz * dz > float(R * R) + 0.6f * float(R) + h * 1.2f) continue;
                            // THE FADE: the same cloud with voxels taken out --
                            // a voxel kept at a density is kept at every higher one
                            if (hash3(x, y, z, 0xFADEu) > kDensity[lv] && !(R == 0)) continue;
                            if (R == 0 && lv >= 3) continue;   // a single voxel dissolves by going
                            mo.m[size_t(x) + size_t(y) * D + size_t(z) * D * D] = uint8_t(1 + int(h * 3.0f) % 3);
                            ++kept;
                        }
                int sx = 0, sy = 0, sz2 = 0;
                model_[sz][lv] = kept ? world.addFlyerModel(mo, "skunk gas", &sx, &sy, &sz2, false, 1) : -1;
            }
        ready_ = model_[1][0] >= 0;
        std::printf("  gas      %d puff slots, %d sizes x %d densities%s\n", kGasSlots, kSizes, kLevels,
                    ready_ ? "" : " -- NOT LOADED");
        return ready_;
    }
    bool ready() const { return ready_; }

    // n puffs off `at`, thrown along (bx, bz) -- the way it is aimed -- at
    // `power` (1 is the spray's full throw, ~0.25 a puff's lazy drift).
    void emit(const Vec3 &at, float bx, float bz, int n, float power, double nowMs) {
        if (!ready_) return;
        const float bl = std::sqrt(bx * bx + bz * bz);
        if (bl > 1e-4f) bx /= bl, bz /= bl;
        for (int k = 0; k < n; ++k) {
            P &q = p_[size_t(take())];
            q = P{};
            q.live = true;
            q.born = nowMs;
            const float spread = 0.35f + 0.65f * power;   // the spray fans out, a puff hardly at all
            const float a = (rnd() - 0.5f) * 2.0f * spread;
            const float ca = std::cos(a), sa = std::sin(a);
            const float dx = bx * ca - bz * sa, dz = bx * sa + bz * ca;
            // the spray is THROWN -- metres, at the full power -- a puff only drifts
            const float sp = (0.6f + 4.5f * power * power) * (0.6f + 0.8f * rnd());
            q.p0 = at + Vec3((rnd() - 0.5f) * 0.12f, (rnd() - 0.5f) * 0.08f, (rnd() - 0.5f) * 0.12f);
            q.v = Vec3(dx * sp, (0.15f + 0.35f * rnd()) * (0.4f + 0.6f * power), dz * sp);
            q.life = (2.2f + 1.3f * rnd()) * (1.0f + 0.6f * power);
            q.big = power > 0.5f ? (rnd() < 0.6f ? 2 : 1) : (rnd() < 0.5f ? 1 : 0);   // how far it swells
            q.ph = rnd() * 6.2831853f;
        }
    }

    void update(double nowMs) {
        for (P &q : p_)
            if (q.live && float((nowMs - q.born) * 0.001) > q.life) q.live = false;
    }

    int live() const {
        int n = 0;
        for (const P &q : p_) n += q.live ? 1 : 0;
        return n;
    }

    // Is `p` inside the gas right now -- within a cloud's own reach of one?
    // For the player's reaction (see App).
    // ...ANY BUBBLE TOUCHING A BOX -- the player's whole body, feet to crown (user 2026-10-19: "take damage on first
    // contact with the skunk bubbles"): a bubble at the knees counts as one at the face
    bool touchesBox(const Vec3 &lo, const Vec3 &hi, double nowMs) const {
        for (const P &q : p_) {
            if (!q.live) continue;
            const float t = float((nowMs - q.born) * 0.001);
            int sz = 0, lv = 0;
            stage(q, t, &sz, &lv);
            const Vec3 w = pos(q, t);
            const float r = 0.25f + 0.1f * float(sz);
            const float cx = std::clamp(w.x, lo.x, hi.x), cy = std::clamp(w.y, lo.y, hi.y), cz = std::clamp(w.z, lo.z, hi.z);
            const float dx = w.x - cx, dy = w.y - cy, dz = w.z - cz;
            if (dx * dx + dy * dy + dz * dz < r * r) return true;
        }
        return false;
    }
    bool inCloud(const Vec3 &p, double nowMs) const {
        for (const P &q : p_) {
            if (!q.live) continue;
            const float t = float((nowMs - q.born) * 0.001);
            int sz = 0, lv = 0;
            stage(q, t, &sz, &lv);
            const Vec3 w = pos(q, t);
            const float r = 0.25f + 0.1f * float(sz);
            const Vec3 d = p - w;
            if (d.x * d.x + d.y * d.y + d.z * d.z < r * r) return true;
        }
        return false;
    }

    void publish(World &world, double nowMs) {
        for (int i = 0; i < kGasSlots; ++i) {
            const P &q = p_[size_t(i)];
            int sz = 0, lv = 0;
            const float t = float((nowMs - q.born) * 0.001);
            if (q.live) stage(q, t, &sz, &lv);
            const int model = (ready_ && q.live) ? model_[sz][lv] : -1;
            if (model < 0) {
                world.setFlyerInstance(kGasSlot0 + i, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
                continue;
            }
            const Vec3 w = pos(q, t);
            // UNROTATED, UNSCALED: 10 cm voxels, square to the world
            static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            const float h = 0.5f * float(2 * sz + 1) * VOXEL_M;
            world.setFlyerInstance(kGasSlot0 + i, model, kI, w.x - h, w.y - h, w.z - h, nullptr, true);
        }
    }

  private:
    static constexpr float kDrag = 1.6f;    // 1/s: the throw dies off
    struct P {
        bool live = false;
        Vec3 p0{0, 0, 0}, v{0, 0, 0};
        double born = 0.0;
        float life = 0.0f, ph = 0.0f;
        int big = 1;
    };
    static Vec3 pos(const P &q, float t) {
        const float k = (1.0f - std::exp(-kDrag * t)) / kDrag;   // how far the throw has carried it
        const float wob = 0.12f * std::sin(t * 1.7f + q.ph);
        return Vec3(q.p0.x + q.v.x * k + wob, q.p0.y + q.v.y * k + 0.10f * t,
                    q.p0.z + q.v.z * k + 0.12f * std::cos(t * 1.4f + q.ph));
    }
    // WHICH CLOUD, AT WHAT DENSITY: it swells through the sizes over the first
    // 40% of its life, holds, and dissolves down the densities over the last 45%.
    static void stage(const P &q, float t, int *sz, int *lv) {
        const float u = std::clamp(t / std::max(0.01f, q.life), 0.0f, 1.0f);
        *sz = std::min(q.big, int(u / 0.4f * float(q.big + 1)));
        *lv = u < 0.55f ? 0 : std::min(kLevels - 1, int((u - 0.55f) / 0.45f * float(kLevels)));
    }
    // A free slot, or the oldest live one.
    int take() {
        int oldest = 0;
        double t0 = 1e300;
        for (int i = 0; i < kGasSlots; ++i) {
            if (!p_[size_t(i)].live) return i;
            if (p_[size_t(i)].born < t0) t0 = p_[size_t(i)].born, oldest = i;
        }
        return oldest;
    }
    static float hash3(int x, int y, int z, uint32_t salt) {
        uint32_t h = uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ uint32_t(z) * 83492791u ^ salt * 2654435761u;
        h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
        return float(h & 0xFFFFFFu) / float(0x1000000);
    }
    static float rnd() { return float(std::rand()) / float(RAND_MAX); }

    std::vector<P> p_ = std::vector<P>(size_t(kGasSlots));
    int model_[kSizes][kLevels] = {};
    bool ready_ = false;
};

}  // namespace v2
