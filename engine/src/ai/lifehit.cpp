// ---------------------------------------------------------------------------
// lifehit.cpp -- the BODIES of LifeHits's longer methods.
//
// Declared in ai/lifehit.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "ai/lifehit.h"
#include <cstring>

namespace v2 {

// THE SMALL LIFE, BY NAME (user 2026-12-07) -- one arrow kills it. The name's first word is matched ("mallard drake" is
// a mallard). The armadillo shut in its shell keeps its two (minShots).
static bool smallLifeKind(const char *name) {
    if (!name || !*name) return false;
    static const char *const kSmall[] = {
        "mouse", "rat", "vole", "shrew", "mole", "squirrel", "chipmunk", "rabbit", "bunny", "hare", "skunk", "weasel",
        "mink", "hedgehog", "raccoon", "possum", "opossum", "fox", "beaver", "marmot", "porcupine", "armadillo",
        "snake", "cobra", "rattlesnake", "lizard", "frog", "toad", "turtle", "crab", "scorpion", "spider", "tarantula",
        "bee", "butterfly", "fish", "salmon", "trout", "robin", "wren", "songbird", "bird", "owl", "raven", "crow",
        "eagle", "hawk", "goshawk", "duck", "duckling", "mallard", "drake", "hen", "chick", "chicken", "grouse",
        "quail", "pheasant", "turkey", "gull", "pigeon", "penguin"};
    // EVERY WORD OF THE NAME, not only the first (user 2026-12-08: "a bunny should die in one hit from the arrow" -- the
    // "snow bunny" was read as "snow" and took two)
    for (const char *w = name; *w;) {
        size_t n = 0;
        while (w[n] && w[n] != ' ' && w[n] != '_') ++n;
        for (const char *k : kSmall)
            if (n > 0 && std::strlen(k) == n && std::strncmp(k, w, n) == 0) return true;
        w += n;
        while (*w == ' ' || *w == '_') ++w;
    }
    return false;
}

float LifeHits::hitBox(const Vec3 &a, const Vec3 &b, const Vec3 &mid, const Vec3 &half) {
    float t0 = 0.0f, t1 = 1.0f;
    const float o[3] = {a.x, a.y, a.z};
    const float d[3] = {b.x - a.x, b.y - a.y, b.z - a.z};
    const float c[3] = {mid.x, mid.y, mid.z};
    const float h[3] = {half.x, half.y, half.z};
    for (int k = 0; k < 3; ++k) {
        const float lo = c[k] - h[k], hi = c[k] + h[k];
        if (d[k] > -1e-9f && d[k] < 1e-9f) {
            // Parallel to this pair of planes: it is either between them
            // for the whole segment or it never was.
            if (o[k] < lo || o[k] > hi) return -1.0f;
            continue;
        }
        float ta = (lo - o[k]) / d[k], tb = (hi - o[k]) / d[k];
        if (ta > tb) { const float sw = ta; ta = tb; tb = sw; }
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
        if (t0 > t1) return -1.0f;
    }
    return t0;
}

int LifeHits::aim(const World &w, const Vec3 &eye, const Vec3 &dir, int sticky) const {
    int hit = aimExact(w, eye, dir);
    if (hit >= 0) return hit;
    // PASS 2: the nearest miss, as a fraction of the slack it is allowed
    int best = -1;
    float bestK = 1.0f;
    for (int i = 0; i < kFlyerInstances; ++i) {
        if (!lifeAtSlot(i).alive()) continue;
        Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
        if (!w.flyerBox(i, &mid, &half)) continue;
        float t = 0.0f;
        // a big one by its body, looked for out to the slack at the far
        // end of reach; a small one by its box
        const float miss =
            bigBox(half) ? bodyMiss(w, i, eye, dir, kLifeReach3dM, mid, half,
                                    kNearMissM + kNearMissPerM * kLifeReach3dM, &t)
                         : missBox(eye, dir, kLifeReach3dM, mid, half, &t);
        if (!inReach(eye, dir, t)) continue;
        const float k = miss / (kNearMissM + kNearMissPerM * t);
        if (k < bestK) bestK = k, best = i;
    }
    if (best >= 0) return best;
    // PASS 3: the animal you clicked on, if it has only just slipped off
    if (sticky >= 0 && sticky < kFlyerInstances && lifeAtSlot(sticky).alive()) {
        Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
        if (w.flyerBox(sticky, &mid, &half)) {
            float t = 0.0f;
            const float miss = bigBox(half)
                                   ? bodyMiss(w, sticky, eye, dir, kLifeReach3dM, mid, half, kStickyM, &t)
                                   : missBox(eye, dir, kLifeReach3dM, mid, half, &t);
            if (miss <= kStickyM && inReach(eye, dir, t)) return sticky;
        }
    }
    return -1;
}

int LifeHits::aimExact(const World &w, const Vec3 &eye, const Vec3 &dir) const {
    const int body = aimBody(w, eye, dir);
    if (body >= 0) return body;
    int best = -1;
    float bestT = 1e30f;
    for (int i = 0; i < kFlyerInstances; ++i) {
        if (!lifeAtSlot(i).alive()) continue;
        Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
        if (!w.flyerBox(i, &mid, &half)) continue;   // not drawn: not there
        if (bigBox(half)) continue;   // by its body, in pass 0 -- see bigBox
        // A CHEAP CULL FIRST, on the centre with the box's own size added
        // back -- the real reach test is on the entry point, below.
        const float dx = mid.x - eye.x, dy = mid.y - eye.y, dz = mid.z - eye.z;
        const float hr = std::sqrt(half.x * half.x + half.z * half.z);
        const float dh = std::sqrt(dx * dx + dz * dz) - hr;
        const float d3 = std::sqrt(dx * dx + dy * dy + dz * dz) - hr - half.y;
        if (dh > kLifeReachM || d3 > kLifeReach3dM) continue;
        // NO 0.2 m FLOOR ANY MORE. It was there because the centre could be
        // inside the player and a zero-length vector has no direction; the
        // box test needs no direction to the animal at all, and an animal
        // standing on your boots is one you can hit.
        // NOT `far`: windows.h still defines it as an empty macro from the
        // near/far pointer days, so `const Vec3 far{...}` compiles to
        // `const Vec3 {...}` and the error names neither the word nor the
        // reason. The SIXTH time in this project -- app.h, poi.h, birds.h
        // and lake.h all carry the same note.
        const Vec3 tip{eye.x + dir.x * kLifeReach3dM, eye.y + dir.y * kLifeReach3dM,
                       eye.z + dir.z * kLifeReach3dM};
        const Vec3 grown{half.x + kAimForgiveM, half.y + kAimForgiveM,
                         half.z + kAimForgiveM};
        const float t = hitBox(eye, tip, mid, grown);
        if (t < 0.0f || t >= bestT) continue;
        if (!inReach(eye, dir, t * kLifeReach3dM)) continue;   // where it LANDS
        bestT = t;
        best = i;
    }
    return best;
}

int LifeHits::aimBody(const World &w, const Vec3 &eye, const Vec3 &dir) const {
    int best = -1;
    float bestD = 1e30f;
    const Vec3 tip{eye.x + dir.x * kLifeReach3dM, eye.y + dir.y * kLifeReach3dM,
                   eye.z + dir.z * kLifeReach3dM};
    for (int i = 0; i < kFlyerInstances; ++i) {
        if (!lifeAtSlot(i).alive()) continue;
        Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
        if (!w.flyerBox(i, &mid, &half)) continue;
        const float t0 = hitBox(eye, tip, mid, half);
        if (t0 < 0.0f) continue;
        const float d0 = t0 * kLifeReach3dM;
        if (d0 >= bestD) continue;
        // the exact voxel walk -- see World::flyerRayBody
        float th = 0.0f;
        if (!w.flyerRayBody(i, eye, tip, &th)) continue;
        const float d = th * kLifeReach3dM;
        if (d < bestD && inReach(eye, dir, d)) bestD = d, best = i;
    }
    return best;
}

int LifeHits::along(const World &w, const Vec3 &from, const Vec3 &to) const {
    int best = -1;
    float bestT = 1e30f;
    const bool still = (to.x - from.x) * (to.x - from.x) + (to.y - from.y) * (to.y - from.y) +
                           (to.z - from.z) * (to.z - from.z) < 1e-8f;
    // -- FIRST, EXACTLY: THE NEAREST ANIMAL WHOSE OWN VOXELS IT CROSSES ----
    //
    // (user 2026-09-30: "make sure all of the lifes hitboxes are accurate".)
    // The forgiving box below is what makes a fly or an ant hittable at all,
    // but where two creatures stand together it steals shots: V2_HITBOX_AUDIT
    // found a gecko whose every voxel answered as its neighbour, whose grown
    // box was nearer the eye. So a real hit on a body wins first, whatever
    // box is in front of it; the forgiveness is only for a shot that touched
    // no body at all.
    for (int i = 0; i < kFlyerInstances; ++i) {
        if (!lifeAtSlot(i).alive()) continue;
        Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
        if (!w.flyerBox(i, &mid, &half)) continue;
        const float t0 = hitBox(from, to, mid, half);
        if (t0 < 0.0f || t0 >= bestT) continue;
        float t = 0.0f;
        if (still ? w.flyerSolidAt(i, from) : w.flyerRayBody(i, from, to, &t))
            if (t < bestT) bestT = t, best = i;
    }
    if (best >= 0) return best;
    for (int i = 0; i < kFlyerInstances; ++i) {
        if (!lifeAtSlot(i).alive()) continue;
        Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
        if (!w.flyerBox(i, &mid, &half)) continue;
        // A BIG ANIMAL IS HIT BY ITS BODY, NOT ITS BOX (user 2026-09-28:
        // "the arrows still seem to just bounce off the bear"). A baked
        // animal's box is every frame of every clip laid over each other --
        // metres of air round the body -- and a shaft that crossed only the
        // air was counted a hit, found no body to stand in, and dropped
        // there: a bounce. So when the box is big, the step must reach one
        // of its voxels; a miss flies on past. The small ones keep the box
        // and its forgiveness, which is what makes a fly hittable at all.
        if (bigBox(half)) {
            const float t0 = hitBox(from, to, mid, half);
            if (t0 < 0.0f || t0 >= bestT) continue;
            float t = 0.0f;
            if (still ? w.flyerSolidAt(i, from) : w.flyerRayBody(i, from, to, &t))
                if (t < bestT) bestT = t, best = i;
            continue;
        }
        const Vec3 grown{half.x + kAimForgiveM, half.y + kAimForgiveM,
                         half.z + kAimForgiveM};
        const float t = hitBox(from, to, mid, grown);
        if (t < 0.0f || t >= bestT) continue;   // the first thing it reaches
        bestT = t;
        best = i;
    }
    if (best >= 0) return best;
    // ...AND A SHAFT THAT GRAZED ONE -- the crosshair's second pass, at a
    // fixed slack: an arrow is its own line and has no distance to scale by.
    const float sx = to.x - from.x, sy = to.y - from.y, sz = to.z - from.z;
    const float len = std::sqrt(sx * sx + sy * sy + sz * sz);
    if (len < 1e-4f) return -1;
    const Vec3 dir{sx / len, sy / len, sz / len};
    float bestM = kNearMissM;
    for (int i = 0; i < kFlyerInstances; ++i) {
        if (!lifeAtSlot(i).alive()) continue;
        Vec3 mid{0.0f, 0.0f, 0.0f}, half{0.0f, 0.0f, 0.0f};
        if (!w.flyerBox(i, &mid, &half)) continue;
        if (bigBox(half)) continue;   // by its body -- see above
        const float miss = missBox(from, dir, len, mid, half, nullptr);
        if (miss < bestM) bestM = miss, best = i;
    }
    return best;
}

auto LifeHits::strike(const World &w, int slot, const LifeKind &kind, bool oneBlow, double nowMs, bool arrow,
                bool certain, int arrowShots, int minShots) -> Blow {
    Blow b;
    b.slot = slot;
    b.kind = kind;
    if (slot < 0 || !kind.alive()) return b;
    Vec3 at{0.0f, 0.0f, 0.0f};
    float r = 0.0f;
    if (!w.flyerAt(slot, &at, &r)) return b;
    Wound &q = wound(slot);
    if (q.dying) return b;   // already flashing its way out -- v1's own guard
    b.landed = true;
    b.at = at;
    q.lastAt = at;
    // THE FLASH IS ON EVERY HIT, not just the first. v1: "gating this to
    // the first one made hits two and three look like misses."
    q.flashT0 = nowMs;
    // (oneBlow without `arrow` is the axe -- see App::strikeLife)
    // A RIFLE ROUND KILLS IN ONE -- see App::arrowKill -- EXCEPT THE BIG GAME
    // (user 2026-09-30: "make the moose 3 shot to kill. not 1. make a bear 3
    // shot to kill. make a deer 2 shot to kill"; the bear was 2 since
    // 2026-09-29). A buck is a deer; the cub is still one. See roundsToKill.
    // (the bunny's size, measured as drawn -- see bunnyR_)
    for (int i = 0; i < kBunnySlots; ++i) {
        Vec3 ba{0.0f, 0.0f, 0.0f};
        float br = 0.0f;
        if (w.flyerAt(kBunnySlot0 + i, &ba, &br) && br > bunnyR_) bunnyR_ = br;
    }
    const float smallR = std::max(kSmallLifeM, kBunnyAlikeR * bunnyR_);
    // THE BOW'S THREE (user 2026-10-20: "if the player holds the bow the longest time, it kills like in 1 shot. the
    // shortest time will take 3 shots to kill. make little one shot kill life ... then the middle value as well for 2
    // shots"): an arrow with a worth kills in that many -- 3, 2 or 1 by the draw -- and anything the bunny's size, or
    // frail, in one whatever the draw
    // ...THREE FOR THE BIGGER LIFE, WHATEVER THE DRAW (user 2026-10-26: "currently the bow one shots life. make the bow take
    // 3 shots to kill the bigger life. keep the smaller life one shot still"): kBigArrowHits; the little still one
    // ...NOW TWO (user 2026-10-28: "make an arrow take 2 shots to kill max instead of 3")
    constexpr int kBigArrowHits = 2;
    // ...AND SMALL BY WHAT IT IS, NOT ONLY BY ITS SIZE AS DRAWN (user 2026-12-07: "make all the small life a one shot kill
    // with the arrow. I just shot a mouse with an arrow once and it did not die" -- the mouse measures 0.47 m against
    // kSmallLifeM 0.48, and drawn a touch bigger it took two): every animal of these kinds dies to one arrow, any draw
    const bool little = kind.frail || r <= smallR || smallLifeKind(kind.name);
    // ...AND THE SPEAR ONE FOR EVERYTHING (user 2026-10-28: "the spear should one shot everything" -- kBigArrowHits had
    // caught it too, stabbed and thrown, both struck as a one-shot arrow): kSpearShots
    const int need0 = certain ? roundsToKill(kind.name)
                     : (arrow && arrowShots == kSpearShots) ? 1
                     : (arrow && arrowShots > 0)    ? (little ? 1 : kBigArrowHits)
                     : (arrow && kind.arrows > 0)   ? kind.arrows
                     : (oneBlow && !arrow && kind.axe > 0) ? kind.axe
                     : kind.tough > 0 ? (oneBlow ? (kind.tough + 1) / 2 : kind.tough)
                     : (oneBlow || kind.frail || (!arrow && r <= smallR)) ? 1 : kHitsToKill;
    // THE ARMADILLO'S SHELL (user 2026-11-21: "make the armadillo take 2 shots when its hiding in its shell"): a round or an
    // arrow needs at least minShots -- the spear (kSpearShots) still one for everything
    const bool shot = certain || (arrow && arrowShots != kSpearShots);
    const int need = shot ? std::max(need0, minShots) : need0;
    // A WOUND IS PARTS OF A KILL, kWoundWhole of them, and a blow is its weapon's share (kWoundWhole / need) -- so
    // blows of different worths add up: a short draw and a middling one kill what three short ones would. (Every
    // need there is -- 1 to 8 -- divides it.)
    q.hits += kWoundWhole / std::max(1, std::min(need, kWoundWhole));
    b.hits = (q.hits * need + kWoundWhole - 1) / kWoundWhole;
    b.needed = need;
    if (q.hits < kWoundWhole) return b;   // wounded, not dead
    q.dying = true;
    b.killed = true;
    return b;
}

}  // namespace v2
