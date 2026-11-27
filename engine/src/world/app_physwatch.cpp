// ---------------------------------------------------------------------------
// app_physwatch.cpp -- THE PHYSICS WATCH (V2_PHYS_WATCH=1; physics.bat sets it).
//
// (user 2026-11-26: "could you also setup the watcher for physics.bat and watch the game to observe everything going
//  on" -- after "some chunks are floating" and "theres still a peice thats spassing out".)
//
// Every frame, every loose piece the player can see. Two faults are named in the log THE MOMENT they happen, once per
// piece (a re-used slot is a new piece):
//   physwatch FLOATING  a piece at rest more than kFloatM over the body ground under any part of it -- with what the
//                       solver says holds it up (supportBelow: static / frozen piece / moving piece / nothing; the
//                       shape straight under it: a window's box, the ground patch, a rock's hull) and its window
//   physwatch SPAZZING  a piece that in one second travelled kSpazPathM but ended within kSpazNetM of where it started,
//                       or turned more than kSpazTurn radians without going anywhere -- jitter, not motion
// ...and a summary every 5 s: pieces shown, awake / frozen / absorbing, floating and spazzing now, the solver's cost.
// Text only; nothing is changed. The engine's name is in the summary (PhysX / Jolt) so A/B logs say which they are.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace v2 {

namespace {
constexpr float kFloatM = 0.5f;     // over the ground at rest: floating
constexpr float kRestMs = 0.08f;    // m/s: "at rest"
constexpr float kSpazPathM = 0.6f;  // travelled in a second...
constexpr float kSpazNetM = 0.15f;  // ...and ended this close: jitter
constexpr float kSpazTurn = 6.0f;   // radians turned in a second with no net travel
struct Track {
    double born = -1.0;
    Vec3 start{0, 0, 0}, last{0, 0, 0};
    float path = 0.0f, turn = 0.0f;
    double t0 = 0.0;
    bool saidFloat = false, saidSpaz = false;
    float restT = 0.0f;   // seconds it has been at rest
};
std::vector<Track> gTrack;
double gNextSum = 0.0, gSolverAt = 0.0;
int gFloatNow = 0, gSpazNow = 0, gFloatSaid = 0, gSpazSaid = 0;
const char *supportName(int s) {
    return s == 1 ? "a static" : s == 3 ? "a frozen piece" : s == 2 ? "a MOVING piece" : s == 0 ? "NOTHING" : "?";
}
const char *kindName(int t) {
#if V2_HAS_PHYSX
    if (t == int(physx::PxGeometryType::eBOX)) return "a box (a window / a building)";
    if (t == int(physx::PxGeometryType::eHEIGHTFIELD)) return "the ground patch / a model's height field";
    if (t == int(physx::PxGeometryType::eCONVEXMESH)) return "a rock's hull";
    if (t == int(physx::PxGeometryType::eTRIANGLEMESH)) return "a mesh";
#endif
    return t < 0 ? "nothing within 3 m" : "another shape";
}
}  // namespace

void ForestApp::tickPhysWatch(const WalkWorld &ww) {
    static const bool on = [] { const char *e = std::getenv("V2_PHYS_WATCH"); return e && *e == '1'; }();
    if (!on || !physics_.available()) return;
    if (gTrack.size() != size_t(kDebrisInstances)) gTrack.assign(size_t(kDebrisInstances), Track{});
    const double now = simMs_;
    auto groundAt = [&](float x, float z) {
        if (world_.terrain.bodyGroundTopVox && !world_.levelOn())
            return float(world_.terrain.bodyGroundTopVox(int(floorf(x / VOXEL_M)), int(floorf(z / VOXEL_M))) + 1) * VOXEL_M;
        return walkGroundM(ww, x, z);
    };
    int shown = 0, awake = 0, frozen = 0, absorbing = 0;
    gFloatNow = 0, gSpazNow = 0;
    world_.forEachLiveDebris([&](int slot, const Vec3 &pos, double born) {
        ++shown;
        Track &t = gTrack[size_t(slot)];
        if (t.born != born) t = Track{}, t.born = born, t.start = t.last = pos, t.t0 = now;
        const int h = world_.debrisBody(slot);
        Vec3 lin{0, 0, 0}, ang{0, 0, 0};
        if (h >= 0) physics_.velocityOf(h, &lin, &ang);
        const int st = h >= 0 ? physics_.stateOf(h) : -1;
        const bool isFrozen = world_.debrisFrozen(slot);
        frozen += isFrozen;
        awake += st >= 0 && !(st & 1) && !(st & 2);
        if (world_.debrisAbsorbing(slot)) { ++absorbing; return; }
        const float dt = 1.0f / 60.0f;
        const float sp = std::sqrt(lin.x * lin.x + lin.y * lin.y + lin.z * lin.z);
        const float w = std::sqrt(ang.x * ang.x + ang.y * ang.y + ang.z * ang.z);
        const Vec3 d{pos.x - t.last.x, pos.y - t.last.y, pos.z - t.last.z};
        t.path += std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        t.turn += w * dt;
        t.last = pos;
        // -- SPAZZING: a second's motion that went nowhere
        if (now - t.t0 >= 1000.0) {
            const Vec3 n{pos.x - t.start.x, pos.y - t.start.y, pos.z - t.start.z};
            const float net = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
            const bool spaz = net < kSpazNetM && (t.path > kSpazPathM || t.turn > kSpazTurn);
            if (spaz) {
                ++gSpazNow;
                if (!t.saidSpaz) {
                    t.saidSpaz = true, ++gSpazSaid;
                    Vec3 lo{0, 0, 0}, hi{0, 0, 0};
                    world_.debrisBounds(physics_, slot, &lo, &hi);
                    float dist = 0.0f;
                    const int kind = physics_.typeBelow(Vec3{pos.x, lo.y + 0.02f, pos.z}, 3.0f, &dist);
                    std::printf("physwatch SPAZZING slot %d (%d vox, %.0f s old) at (%.2f %.2f %.2f): went %.2f m and turned %.1f rad "
                                "in 1 s but ended %.2f m from where it began; now %.2f m/s %.1f rad/s, %s%s; on %s, under it %s "
                                "%.2f m down; window %d; %d awake round it\n",
                                slot, world_.debrisVoxels(slot), (now - born) * 0.001, double(pos.x), double(pos.y), double(pos.z),
                                double(t.path), double(t.turn), double(net), double(sp), double(w),
                                isFrozen ? "FROZEN" : (st & 2) ? "kinematic" : (st & 1) ? "asleep" : "awake",
                                world_.debrisFrozen(slot) ? "" : "", supportName(world_.debrisSupport(physics_, slot)),
                                kindName(kind), double(dist), world_.debrisWindow(slot), physics_.activeDynamics());
                    std::fflush(stdout);
                }
            }
            t.start = pos, t.path = 0.0f, t.turn = 0.0f, t.t0 = now;
        }
        // -- FLOATING: at rest, well over the ground under all of it
        t.restT = sp < kRestMs ? t.restT + dt : 0.0f;
        if (t.restT > 0.5f) {
            Vec3 lo{0, 0, 0}, hi{0, 0, 0};
            if (!world_.debrisBounds(physics_, slot, &lo, &hi)) return;
            float g = groundAt(lo.x, lo.z);
            g = std::max(g, groundAt(hi.x, lo.z));
            g = std::max(g, groundAt(lo.x, hi.z));
            g = std::max(g, groundAt(hi.x, hi.z));
            g = std::max(g, groundAt(0.5f * (lo.x + hi.x), 0.5f * (lo.z + hi.z)));
            const float over = lo.y - g;
            if (over > kFloatM) {
                ++gFloatNow;
                if (!t.saidFloat) {
                    t.saidFloat = true, ++gFloatSaid;
                    float dist = 0.0f;
                    const int kind = physics_.typeBelow(Vec3{0.5f * (lo.x + hi.x), lo.y + 0.02f, 0.5f * (lo.z + hi.z)}, 3.0f, &dist);
                    std::printf("physwatch FLOATING slot %d (%d vox, %.1f x %.1f x %.1f m) at (%.2f %.2f %.2f): underside %.2f m over the "
                                "ground, %s; held by %s; under it %s %.2f m down; window %d\n",
                                slot, world_.debrisVoxels(slot), double(hi.x - lo.x), double(hi.y - lo.y), double(hi.z - lo.z),
                                double(pos.x), double(pos.y), double(pos.z), double(over),
                                isFrozen ? "FROZEN" : (st & 2) ? "kinematic" : (st & 1) ? "asleep" : "awake",
                                supportName(world_.debrisSupport(physics_, slot)), kindName(kind), double(dist), world_.debrisWindow(slot));
                    // ...AND WHAT IT TRULY TOUCHES, for one asleep: the ray down the middle misses a piece on an edge or a
                    // branch (Physics::printTouching -- every body/static whose bounds come within 3 cm of it)
                    if (st >= 0 && (st & 1) && h >= 0) physics_.printTouching(h, 0.03f, 4);
                    std::fflush(stdout);
                }
            }
        }
    });
    // -- THE SUMMARY, every 5 s while anything is loose
    if (now >= gNextSum) {
        gNextSum = now + 5000.0;
        const double solver = physics_.stepSumMs() - gSolverAt;
        gSolverAt = physics_.stepSumMs();
        if (shown > 0 || gFloatSaid || gSpazSaid)
            std::printf("physwatch %s: %d pieces shown, %d awake, %d frozen, %d being absorbed; floating now %d (%d said), "
                        "spazzing now %d (%d said); solver %.1f ms in 5 s, %d statics, %d bodies\n",
                        physics_.onJolt() ? "JOLT" : "PHYSX", shown, awake, frozen, absorbing, gFloatNow, gFloatSaid, gSpazNow,
                        gSpazSaid, solver, physics_.liveStatics(), physics_.liveBodies());
        std::fflush(stdout);
    }
}

}  // namespace v2
