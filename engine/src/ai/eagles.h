// ===========================================================================
// ai/eagles.h -- THE BALD EAGLES OVER THE BIRCH
// ===========================================================================
//
// (user 2026-09-30, the birch overhaul: "remove any life that doesnt naturally
//  go there, and procedurally generate any life that does" -- the birch band is
//  the Boundary Waters, where bald eagles nest in the old white pines over the
//  lakes.)
//
// THREE, SOARING. An eagle here is what you see of one from the ground: a big
// dark bird wheeling in wide slow circles 45-80 m up, wings held flat, now and
// then a few deep beats, the circle drifting over the wood. Each rides a circle
// round a centre (25-55 m across, 8.5 m/s, banked into the turn as v^2/gr says)
// that wanders to a new spot every minute or so; born out of sight of the player
// over the birch only, and gone when the circle is left far behind.
//
// Grown by songgen::eagleFrame (5 cm voxels, drawn at 10 -- twice life, as the
// rest of the wood). HITTABLE (user 2026-09-30: "let the eagles be hit") --
// lifehit.h names its slots "eagle" and killSlot takes one down; another soars
// in over the birch half a minute later.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "ai/songgen.h"
#include "player/collide.h"
#include "voxel/vox.h"
#include "world/voxelworld.h"
#include "world/world.h"

namespace v2 {

class Eagles {
  public:
    std::function<float(float, float)> ground;    // the terrain's height
    std::function<uint8_t(float, float)> wood;    // VoxelTerrain::woodBit
    // RAVENS, NOT EAGLES (the Grand Canyon -- a .vbplace with 'life songbirds', user 2026-10-30: "crreate me raven in
    // game in the canyons"): the same soaring birds grown as common ravens (songgen::ravenFrame), on tighter circles,
    // beating quicker and more often, and held at about the PLAYER'S height and a little over -- wheeling along the rim
    // and out over the gorge -- not 45-80 m over whatever ground is under them (a 1,400 m deep canyon would carry them
    // down into the gorge and up again). Set before load. A SECOND population beside the eagles (ForestApp::ravens_ --
    // user, same day: "keep the bald eagles in the canyons"), so both soar there.
    bool ravens = false;
    // THE BAKED EAGLE (user 2026-11-17: "find a high quality 3d eagle and voxelize it. our current eagle is becoming
    // stale. the wings are stiff"): tools/bake_eagle.py's frames from a rigged, animated bald eagle (Asim3d's "animated
    // EAGLE", CC-BY) -- 00..15 one real wing beat in songgen::eagleFrame's layout (00 the glide, the beat ending on it),
    // 16..19 the glide's FLEX (the beat a hair either side of 00), which put() sways through while the bird glides so
    // its wings live instead of freezing. Set before load (the app: game/assets/life/eagle); empty, a missing frame, or
    // V2_EAGLE_GROWN=1: the grown eagle, as before. Not the ravens.
    std::string rigDir;

    bool load(World &world) {
        models_.clear();
        flex_ = 0;
        const char *grown = std::getenv("V2_EAGLE_GROWN");
        std::vector<VoxModel> rig;
        if (!ravens && !rigDir.empty() && !(grown && grown[0] == '1')) {
            for (int f = 0; f < kMaxFrames; ++f) {
                char nm[16];
                std::snprintf(nm, sizeof nm, "/%02d.vox", f);
                VoxModel mo;
                std::string err;
                if (!voxLoad(rigDir + nm, &mo, &err)) break;
                rig.push_back(std::move(mo));
            }
            if (int(rig.size()) < songgen::kEagleFrames) {
                if (!rig.empty())
                    std::fprintf(stderr, "v2: %s has %zu eagle frames, not %d -- the grown eagle\n", rigDir.c_str(), rig.size(),
                                 songgen::kEagleFrames);
                rig.clear();
            }
        }
        const int nf = rig.empty() ? songgen::kEagleFrames : int(rig.size());
        for (int f = 0; f < nf; ++f) {
            const VoxModel mo = !rig.empty() ? rig[size_t(f)] : ravens ? songgen::ravenFrame(f) : songgen::eagleFrame(f);
            int sx = 0, sy = 0, sz = 0;
            const int m = world.addFlyerModel(mo, ravens ? "raven" : "eagle", &sx, &sy, &sz, true, 1);
            if (m < 0) { models_.clear(); return false; }
            models_.push_back(m);
            hx_[f] = 0.5f * float(sx) * VOXEL_M, hy_[f] = 0.5f * float(sy) * VOXEL_M, hz_[f] = 0.5f * float(sz) * VOXEL_M;
        }
        baked_ = !rig.empty();
        flex_ = baked_ ? nf - songgen::kEagleFrames : 0;
        eagles_.assign(size_t(kEagleSlots), Eagle{});
        std::printf("  eagles   %d %s, %zu %s frames (a soar and a wing beat%s)\n", kEagleSlots,
                    ravens ? "common ravens" : "bald eagles", models_.size(), baked_ ? "BAKED (tools/bake_eagle.py)" : "grown",
                    flex_ > 0 ? ", the glide's flex" : "");
        return true;
    }
    bool ready() const { return !models_.empty(); }

    // THE TRAILER'S EAGLE (user 2026-12-10: "make the eagle more obvious in the clip" -- the west-slope take): the app
    // calls this every frame while V2_EAGLE_PIN is set (app_frame.cpp), with a centre that rides the camera, BEFORE
    // update(). Eagle i then wheels round it at its own soar (r m, dir, from phase ph0), grown from the first frame (no
    // fade-in), its height the centre's (not eased off the ground), never left behind or drifted. Off unless set: the
    // game never calls it.
    // FLAP (user 2026-12-10: "make the eagle flap its wings constantly in the clip as its going around in circles"):
    // flap != 0 -> it beats from its first frame and never stops to soar (no runs, no glide between).
    void pin(int i, float cx, float cy, float cz, float r, float dir, float ph0, bool flap = false) {
        if (!ready() || i < 0 || size_t(i) >= eagles_.size()) return;
        Eagle &e = eagles_[size_t(i)];
        if (!e.live || !e.pinned) {
            e = Eagle{};
            e.live = e.pinned = true;
            e.age = 10.0f;
            e.dir = dir < 0.0f ? -1.0f : 1.0f;
            e.ph = ph0;
            e.om = e.dir * kSoarMs / std::max(r, 1.0f);
            e.nextFlap = flap ? 1e30f : clock_ + 1.5f;
            if (flap) e.flapFrom = clock_, e.flapUntil = 1e30f;
            e.nextDrift = 1e30f;
            e.y = cy;
        }
        e.cx = e.tx = cx, e.cz = e.tz = cz, e.alt = cy, e.r = std::max(r, 1.0f);
    }

    void update(float dt, const Vec3 &player) {
        if (!ready() || !ground || !wood) return;
        clock_ += dt;
        for (size_t i = 0; i < eagles_.size(); ++i) {
            Eagle &e = eagles_[i];
            if (!e.live) {
                if (clock_ >= e.retry) spawn(&e, uint32_t(i), player);
                continue;
            }
            e.age += dt;
            // LEFT BEHIND: the circle, not the bird, is what is far
            const float cdx = e.cx - player.x, cdz = e.cz - player.z;
            if (!e.pinned && cdx * cdx + cdz * cdz > kGoneM * kGoneM) {
                e.live = false;
                e.retry = clock_ + 4.0f;
                continue;
            }
            // THE CIRCLE DRIFTS: every minute or so toward a new centre over the birch
            if (!e.pinned && clock_ >= e.nextDrift) {
                const float a = u01(uint32_t(i), 0xEA71u) * 6.2831853f, d = 30.0f + 50.0f * u01(uint32_t(i), 0xEA72u);
                const float tx = e.cx + std::sin(a) * d, tz = e.cz + std::cos(a) * d;
                if (wood(tx, tz) & kWoodBirch) e.tx = tx, e.tz = tz;
                e.nextDrift = clock_ + 45.0f + 60.0f * u01(uint32_t(i), 0xEA73u);
            }
            const float mx = e.tx - e.cx, mz = e.tz - e.cz, ml = std::sqrt(mx * mx + mz * mz);
            if (!e.pinned && ml > 0.5f) e.cx += mx / ml * kDriftMs * dt, e.cz += mz / ml * kDriftMs * dt;
            // ROUND THE CIRCLE -- and the heading and the bank are the CIRCLE'S,
            // worked out, not differenced off the last frame. The bank was
            // v.om/g with om = (the heading's change)/dt, and a frame time that
            // wobbled made the whole bird rock with it; on a steady circle the
            // turn rate is exactly dir.v/r, so the bank is a constant.
            e.ph += e.dir * kSoarMs / e.r * dt;
            e.x = e.cx + e.r * std::sin(e.ph), e.z = e.cz + e.r * std::cos(e.ph);
            e.th = std::atan2(e.dir * std::cos(e.ph), -e.dir * std::sin(e.ph));
            const float omWant = e.dir * kSoarMs / e.r;
            e.om += (omWant - e.om) * (1.0f - std::exp(-2.0f * dt));   // eased in after a birth
            // HIGH OVER THE GROUND UNDER IT, eased so a ridge does not jolt it
            // (a raven: about the player's height and a little over, never under 20 m off the ground -- see ravens)
            const float want = ravens ? std::max(std::max(ground(e.x, e.z), ground(e.cx, e.cz)) + 20.0f, player.y + e.alt)
                                      : std::max(ground(e.x, e.z), ground(e.cx, e.cz)) + e.alt;
            e.y = e.pinned ? e.alt : e.y + (want - e.y) * (1.0f - std::exp(-0.3f * dt));
            // A FEW BEATS now and then, else the soar: WHOLE beats, so the last
            // one ends on frame 0 -- the soar -- and the wings come to rest
            // without a jump (see songgen::eagleFrame)
            if (clock_ >= e.nextFlap) {
                e.flapFrom = clock_;
                // (the baked eagle beats more, in runs of 2..5 every 5-14 s -- "the wings are stiff": the grown one beat
                //  two or three times every 12-32 s and held its wings frozen between)
                e.flapUntil = clock_ + float(2 + int(u01(uint32_t(i), 0xEA7Du) * (ravens || baked_ ? 4.0f : 2.0f))) / beatHz();
                e.nextFlap = clock_ + (ravens ? 4.0f + 8.0f * u01(uint32_t(i), 0xEA74u)
                                       : baked_ ? 5.0f + 9.0f * u01(uint32_t(i), 0xEA74u) : 12.0f + 20.0f * u01(uint32_t(i), 0xEA74u));
            }
        }
    }

    // (slot0: the eagles' own run; the canyon's ravens -- a second Eagles -- ride the butterflies' run, see app_frame)
    void publish(World &world, int slot0 = kEagleSlot0) {
        if (!ready()) return;
        for (size_t i = 0; i < eagles_.size(); ++i) put(world, slot0 + int(i), eagles_[i]);
        world.flushFlyerInstances();
    }

    // A kill (App::killLifeAt): gone, and its slot is dealt again out of sight
    // after a while -- the same shape as every other population's.
    bool killSlot(int i) {
        if (i < 0 || size_t(i) >= eagles_.size() || !eagles_[size_t(i)].live) return false;
        eagles_[size_t(i)] = Eagle{};
        eagles_[size_t(i)].retry = clock_ + 30.0f;
        return true;
    }

    // For the life census (the calls) and /tp.
    void livePoints(std::vector<LifeAt> *out) const {
        for (const Eagle &e : eagles_)
            if (e.live) out->push_back({Vec3(e.x, e.y, e.z), ravens ? "raven" : "eagle", 1.0f, false, false});
    }
    bool nearest(const Vec3 &p, Vec3 *at, float *dist) const {
        float best = 1e30f;
        for (const Eagle &e : eagles_) {
            if (!e.live) continue;
            const float d = std::sqrt((e.x - p.x) * (e.x - p.x) + (e.z - p.z) * (e.z - p.z));
            if (d < best) best = d, *at = Vec3(e.x, e.y, e.z);
        }
        if (best > 1e29f) return false;
        *dist = best;
        return true;
    }

  private:
    struct Eagle {
        bool live = false, pinned = false;   // (pinned: the trailer's eagle -- see pin)
        float cx = 0, cz = 0, tx = 0, tz = 0;   // the circle's centre, and where it drifts to
        float r = 40.0f, ph = 0.0f, dir = 1.0f, alt = 60.0f;
        float x = 0, y = 0, z = 0, th = 0, om = 0;
        float age = 0.0f, retry = 0.0f, nextDrift = 0.0f, nextFlap = 0.0f, flapFrom = -1.0f, flapUntil = -1.0f;
    };
    static constexpr float kSoarMs = 8.5f, kDriftMs = 1.5f, kGoneM = 320.0f;
    static constexpr float kBeatHz = 1.1f;   // a slow deep beat -- 1.1 a second
    // (the baked eagle's real beat a little quicker than the grown one's 1.1)
    float beatHz() const { return ravens ? 2.2f : baked_ ? 1.35f : kBeatHz; }   // (a raven's beat is quicker and shallower in the eye)

    float u01(uint32_t i, uint32_t salt) const {
        uint32_t h = (i + 1u) * 2654435761u ^ salt * 2246822519u ^ uint32_t(clock_ * 97.0f) * 3266489917u;
        h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12;
        return float(h & 0xFFFFFFu) / 16777216.0f;
    }

    void spawn(Eagle *e, uint32_t i, const Vec3 &player) {
        e->retry = clock_ + 2.0f;
        // over the birch, out where it has not been watched arriving
        const float a = u01(i, 0xEA75u) * 6.2831853f, d = 70.0f + 110.0f * u01(i, 0xEA76u);
        const float cx = player.x + std::sin(a) * d, cz = player.z + std::cos(a) * d;
        if (!(wood(cx, cz) & kWoodBirch)) return;
        *e = Eagle{};
        e->live = true;
        e->cx = e->tx = cx, e->cz = e->tz = cz;
        e->r = ravens ? 15.0f + 25.0f * u01(i, 0xEA77u) : 25.0f + 30.0f * u01(i, 0xEA77u);
        e->dir = u01(i, 0xEA78u) < 0.5f ? -1.0f : 1.0f;
        e->alt = ravens ? 8.0f + 37.0f * u01(i, 0xEA79u) : 45.0f + 35.0f * u01(i, 0xEA79u);
        e->ph = u01(i, 0xEA7Au) * 6.2831853f;
        e->x = cx + e->r * std::sin(e->ph), e->z = cz + e->r * std::cos(e->ph);
        e->th = std::atan2(e->dir * std::cos(e->ph), -e->dir * std::sin(e->ph));
        e->om = e->dir * kSoarMs / e->r;
        e->y = ravens ? std::max(ground(cx, cz) + 20.0f, player.y + e->alt) : ground(cx, cz) + e->alt;
        e->nextDrift = clock_ + 30.0f + 40.0f * u01(i, 0xEA7Bu);
        e->nextFlap = clock_ + 5.0f + 15.0f * u01(i, 0xEA7Cu);
    }

    // The songbirds' own flight basis (birdflock.h put): heading, level, banked
    // into the turn by v.om/g -- and centred on the bird, not its box's corner.
    void put(World &world, int slot, const Eagle &e) const {
        if (!e.live) {
            world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
            return;
        }
        int f = songgen::kEagleSoar;
        if (clock_ < e.flapUntil && e.flapFrom >= 0.0f)
            f = int((clock_ - e.flapFrom) * beatHz() * float(songgen::kEagleFrames)) % songgen::kEagleFrames;
        else if (flex_ >= 4) {
            // THE GLIDE'S FLEX (the baked eagle): a slow sway through 16, 17, 00, 18, 19 and back -- the primaries
            // lifting and settling on the air, ~3.5 s a sway, each bird on its own phase
            static const int kSway[5] = {16, 17, 0, 18, 19};
            const float s = std::sin(clock_ * 1.8f + float(slot) * 2.3f);
            f = kSway[std::min(4, std::max(0, int(std::lround((s + 1.0f) * 2.0f))))];
        }
        const float Fx = std::sin(e.th), Fz = std::cos(e.th);
        const float ax = Fz, az = -Fx;
        const float bank = std::fmax(-0.6f, std::fmin(0.6f, kSoarMs * e.om / 9.81f));
        const float cb = std::cos(bank), sb = std::sin(bank);
        const float wx = ax * cb, wy = -sb, wz = az * cb;
        const float bx = ax * sb, by = cb, bz = az * sb;
        // the fade in: a speck growing out of the distance rather than a pop
        const float k = std::fmin(1.0f, e.age / 2.0f);
        const float m[9] = {wx * k, bx * k, -Fx * k, wy * k, by * k, 0.0f, wz * k, bz * k, -Fz * k};
        const float ox = m[0] * hx_[f] + m[1] * hy_[f] + m[2] * hz_[f];
        const float oy = m[3] * hx_[f] + m[4] * hy_[f] + m[5] * hz_[f];
        const float oz = m[6] * hx_[f] + m[7] * hy_[f] + m[8] * hz_[f];
        const float anchor[3] = {e.x, e.y, e.z};
        world.setFlyerInstance(slot, models_[size_t(f)], m, e.x - ox, e.y - oy, e.z - oz, nullptr, true, nullptr,
                               anchor);
    }

    std::vector<Eagle> eagles_;
    std::vector<int> models_;
    static constexpr int kMaxFrames = 24;   // (the grown 16, or the baked beat + its glide flex)
    float hx_[kMaxFrames] = {}, hy_[kMaxFrames] = {}, hz_[kMaxFrames] = {};
    bool baked_ = false;
    int flex_ = 0;
    float clock_ = 0.0f;
};

}  // namespace v2
