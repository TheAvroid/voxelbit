// ---------------------------------------------------------------------------
// world_bands.cpp -- World's the instance bands: drops, butterflies, flyers, debris slots, shared windows, the palette.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"
#include "platform/gpumark.h"   // (a name on each structure build for the crash report)

extern float gOarWorldM[9], gOarWorldT[3];   // (app_frame.cpp -- the first person's oar)
extern unsigned gOarWorldSeq;
extern unsigned char gBodyFPHide[16];   // (app_frame.cpp -- the first person's body)
extern int gBodyFPShow;
namespace v2 {

void World::setDropInstance(int slot, int model, const float *m, float tx, float ty, float tz,
                         bool show, const float *spin) {
    if (held_.empty() || dropBase_ < 0 || slot < 0 || slot >= kDropInstances) return;
    const size_t idx = size_t(dropBase_ + slot);
    if (idx >= instanceDescs_.size()) return;
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const bool ok = show && m && model >= 0 && model < int(held_.size());

    const size_t mi = size_t(ok ? model : 0);
    // Its half-box in the MODEL'S OWN UNITS -- a held-item mesh is one unit
    // per voxel and the transform carries VOXEL_M, so this is voxels. See
    // place(), which is where the motion vector comes from.
    // A DROP TURNS WHILE IT HOVERS, and a turn about its own axis is not
    // in its transform's translation -- which is all place() differences.
    // Same channel the songbirds use; see V6Instance::flapPad.
    // A SPIN WITH NO ANGLE IS NOT A SPIN -- see setFlyerInstance, where the
    // same hole cost the perched songbirds three frames in four. A drop
    // that happens to be at rest would otherwise publish its axis with a
    // zero angle, and the tracer reads that as a wing measurement.
    const bool spinning = ok && spin && spin[3] != 0.0f;
    instanceInfos_[idx].flap =
        spinning ? float3(spin[0], spin[1], spin[2]) : float3(0.0f, 0.0f, 0.0f);
    instanceInfos_[idx].flapPad = spinning ? spin[3] : 0.0f;
    place(idx, ok ? m : kI, tx, ty, tz, kMaskWorld, ok, 0.5f * float(held_[mi].sx),
          0.5f * float(held_[mi].sy), 0.5f * float(held_[mi].sz));
    instanceDescs_[idx].accelerationStructure = held_[mi].blas.as->getGpuAddress();
    instanceInfos_[idx].triOffset = held_[mi].tri;
    instanceInfos_[idx].matBase = held_[mi].matBase;
    dropsDirty_ = true;
}

// THE BITES IN FLIGHT ARE DRAWN AS THE HAND IS (user 2026-12-03: "when the voxels animate to the players mouth, they seem to
// change color"): flyer slots in [gHeldMaskSlot0, + gHeldMaskSlots) carry kMaskHeld while ui/app_room.cpp's tickBiteFlights
// has bites up -- the camera's held trace finds them and they are lit as the food they came off is, not as the world under
// the eye (the body's shadow). 0 slots when none fly (the bench's and the barrel's flights share those slots)
int gHeldMaskSlot0 = -1, gHeldMaskSlots = 0;
void World::setFlyerInstance(int slot, int model, const float *m, float tx, float ty, float tz,
                          const float *flap, bool show, const float *spin,
                          const float *anchor, bool zSweep) {
    if (flyers_.empty() || flyerBase_ < 0 || slot < 0 || slot >= kFlyerInstances) return;
    const size_t idx = size_t(flyerBase_ + slot);
    if (idx >= instanceDescs_.size()) return;
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    // Read BEFORE place() overwrites it: was this slot drawn last frame.
    const bool had = idx < wasShown_.size() && wasShown_[idx] != 0;
    // V2_FREEZE_POSE=1 (a diagnostic): a drawn creature keeps the mesh it
    // had, so it moves with no pose swaps at all.
    static const bool kFreeze = std::getenv("V2_FREEZE_POSE") != nullptr;
    if (kFreeze && had && show && model >= 0 && flyerModel_[size_t(slot)] >= 0)
        model = flyerModel_[size_t(slot)];
    // (a RELEASED model is drawn as nothing -- see releaseFlyerModel)
    const bool ok = show && m && model >= 0 && model < int(flyers_.size()) && !flyers_[size_t(model)].released;

    const size_t mi = size_t(ok ? model : 0);
    // METRES here, not voxels: a flyer is meshed at VOXEL_M so its object
    // space already is metres and its transform is a turn and a fade. See
    // addFlyerModel for why, and place() for what the half-box is for.
    // THE 3D MENUS ARE NEVER BEHIND THE WORLD (user 2026-10-18: "the esc menu and e menu, seems to be blocked by voxels.
    // can you make it where that the 3D menus show at all times? that the environments cant block it?"): their pieces
    // -- see uiSlot -- carry the held tool's mask, so the camera's held trace (Trace.cs.slang, depth 0) finds them and
    // wins the pixel whatever stands nearer, exactly as the axe does inside a trunk. Every bounce still sees them.
    const uint8_t fm = (playerBodyShadowOnly && slot >= kPlayerBodySlot0 && slot < kPlayerBodySlot0 + kPlayerBodySlots &&
                        (!::gBodyFPShow || ::gBodyFPHide[slot - kPlayerBodySlot0]))   // (first person: the head and arms -- app_frame.cpp gBodyFPHide)
                           ? kMaskShadow   // (first person: the body's shadow only -- kMaskShadow)
                           : uiSlot(slot) ? kMaskHeld
                           : (slot >= gHeldMaskSlot0 && slot < gHeldMaskSlot0 + gHeldMaskSlots) ? kMaskHeld   // (the bites -- above)
                           : slot == backdropSlot ? kMaskBackdrop   // (the vr showcase's studio)
                           // THE SMOKE TRAIL CASTS NO SHADOW (user 2026-11-17, v2_edit_009: "THERES BLACK GHosting voxels"):
                           // each white puff behind the jet threw a hard black square on the lake, and racing over still
                           // water the denoiser smeared those squares into dark trails. Smoke this thin shades nothing
                           // ...NOR A REFLECTION (the same day, "theres still black shadows coming off the of smoke voxels"):
                           // the lake's mirror ray drew each puff's unlit underside into the water -- kMaskCamOnly, the
                           // camera's own rays alone
                           : (slot >= kParticleSlot0 + kParticleTrailFirst && slot < kParticleSlot0 + kParticleSlots) ? kMaskCamOnly
                           : slot == shadowOnlySlot ? kMaskShadow   // (...and its shell that shuts out the sun)
                                                  : kMaskWorld;
    place(idx, ok ? m : kI, tx, ty, tz, fm, ok,
          0.5f * float(flyers_[mi].sx) * VOXEL_M, 0.5f * float(flyers_[mi].sy) * VOXEL_M,
          0.5f * float(flyers_[mi].sz) * VOXEL_M, true, ok ? anchor : nullptr);
    instanceDescs_[idx].accelerationStructure = flyers_[mi].blas.as->getGpuAddress();
    instanceInfos_[idx].triOffset = flyers_[mi].tri;
    instanceInfos_[idx].matBase = flyers_[mi].matBase;
    // -- THE TWO CHANNELS ARE EXCLUSIVE, AND THIS IS WHERE THAT IS MADE
    //    TRUE RATHER THAN ASSUMED ---------------------------------------
    //
    // `flap` carries ONE of two completely different readings and
    // `flapPad` is the discriminator: non-zero means "this instance spun by
    // this many radians and flap is the world AXIS", zero means "flap is a
    // wing measurement". Shared.slang says the two are exclusive by
    // construction; they were not.
    //
    // A PERCHED SONGBIRD PUBLISHES ITS AXIS EVERY FRAME AND TURNS ON ONE IN
    // FOUR. Its eleven frames step every 66 ms, so at 60 fps three frames
    // in four hold a pose and report dth = 0 -- and a zero angle left
    // flapPad at zero while flap still held the perch, which the tracer
    // then read as a wing step. The arithmetic of that is not subtle:
    //
    //     outAlong = |xObj - flap.z| / kVoxelM      flap.z is the perch's
    //                                               world Z, so this is
    //                                               thousands, not units
    //     rise     = flap.y                         ...which is the perch's
    //                                               world Y, in METRES
    //     h.moved.y += rise
    //
    // So on three frames in four every perched bird reported that it had
    // moved its own altitude -- tens of metres -- straight up. Ray
    // Reconstruction fetched history from somewhere off the screen, got
    // nothing usable, and rebuilt those pixels from whatever the current
    // frame had: at DLAA that is a full sample per pixel and it very nearly
    // gets away with it, at Balanced it is 42% of one. Reported twice as
    // "the birds are flickering", the second time as "it's like the SHADING
    // is flickering", which is exactly what a rejected history looks like.
    //
    // A spin with no angle is not a spin. One test, in the one place that
    // writes both fields, so no caller can get this wrong again.
    const bool spinning = ok && spin && spin[3] != 0.0f;
    instanceInfos_[idx].flap =
        spinning       ? float3(spin[0], spin[1], spin[2])
        : (ok && flap) ? float3(flap[0], flap[1], flap[2])
                       : float3(0.0f, 0.0f, 0.0f);
    instanceInfos_[idx].flapPad = spinning ? spin[3] : 0.0f;
    // WRITTEN EVERY TIME, INCLUDING THE ZERO: a flyer slot is recycled
    // between species, and a stale bit here would read one animal's flap
    // in another one's convention.
    instanceInfos_[idx].treeFlags = zSweep ? 1u : 0u;
    // bit 4: [B]'S COTTAGES -- their snow comes with the cover as a tree's does (treeSnowHidden, ForestApp::loadBuildHouse)
    if (slot >= kHouseSlot0 && slot < kHouseSlot0 + kHouseSlots) instanceInfos_[idx].treeFlags |= 16u;

    // -- ...AND HOW THE TRANSFORM ITSELF TURNED -------------------------
    //
    // (user 2026-09-24: "creatures are ghosting".)
    //
    // place() differences ONE POINT, so a turn of the transform was
    // described only where a caller remembered to hand in `spin` -- and
    // spin is a yaw about a vertical axis and nothing else. An audit of
    // every population found the rest going unsaid: the frog's 90-degree
    // snap mid-leap (~0.35 m at its extremity), the flock's bank and pitch,
    // the ladybug's and firefly's instant flee turns, the rabbit's heading
    // snapping at the start of a hop with dth zeroed, a fish's leap pitch,
    // and every dragonfly and duck turn. Ray Reconstruction was told those
    // surfaces held still and blended the old pose over the new one.
    //
    // So the turn is DERIVED here, from the 3x3 this slot had last time
    // against the one it has now -- the same move place() made for travel,
    // and for the same reason: a parameter that can be left out will be.
    // It rides the loose-body channel Trace.cs.slang already has for a
    // falling tree (flap = axis * angle, prevOffset = the ORIGIN's travel),
    // flagged by treeFlags bit 1 because on a flyer `flap` has two other
    // meanings. prevOffset is re-based from the anchor to the origin in
    // the one line below, so the anchor's job -- a point fixed to the
    // animal while the art changes size under it -- is kept exactly.
    //
    // NOT WHEN A CALLER SPINS OR FLAPS. The perched songbird turns INSIDE
    // its art with its transform stepping a quarter turn a cycle, so its
    // transform's turn is not the animal's; the butterfly's and the fly's
    // wings own `flap`. Those keep what they had.
    // V2_NO_FLYER_TURN=1 switches it off, for an A/B in one build.
    static const bool kNoTurn = std::getenv("V2_NO_FLYER_TURN") != nullptr;
    if (ok && had && !spinning && !flap && !kNoTurn) {
        const float3 rv = flyerTurn(flyerWasM_[size_t(slot)].data(), m);
        if (rv.x != 0.0f || rv.y != 0.0f || rv.z != 0.0f) {
            // The anchor place() just measured at, relative to the origin
            // the shader will rotate about.
            const float3 r = wasAt_[idx] - float3(tx, ty, tz);
            instanceInfos_[idx].prevOffset -= r - rotateBy(rv, r);
            instanceInfos_[idx].flap = rv;
            instanceInfos_[idx].treeFlags |= 2u;
        }
    }

    if (ok)
        for (int k = 0; k < 9; ++k) flyerWasM_[size_t(slot)][size_t(k)] = m[k];
    // -- ...AND WHAT THIS SLOT IS, WHICH NOTHING USED TO ASK ------------
    //
    // The band is the one place every animal in the world is drawn, which
    // makes it the one place to ask "what is under the crosshair" without
    // asking seven populations the same question seven ways. Two numbers
    // are all that takes: which model (so a kill can rebuild the body from
    // its voxels) and how big it is (so a ray can be tested against it).
    // WHERE it is needs nothing new -- place() already records the model's
    // world centre in wasAt_, because a motion vector needs exactly that.
    flyerModel_[size_t(slot)] = ok ? int16_t(model) : int16_t(-1);
    // (scaled by the instance: a 1 cm songbird is drawn at 0.1 -- see songgen)
    flyerR_[size_t(slot)] =
        ok ? (float(flyers_[mi].sx + flyers_[mi].sy + flyers_[mi].sz) * VOXEL_M / 6.0f *
              std::cbrt(std::fabs(m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) +
                                  m[2] * (m[3] * m[7] - m[4] * m[6]))))
           : 0.0f;
    // -- ...AND THE BOX IT IS DRAWN IN, WHICH IS NOT THE ANCHOR ABOVE ---
    //
    // See flyerMid_. The same arithmetic place() does when nobody hands it
    // an anchor -- the translation carried out through the transform by the
    // model's own half box -- kept here because place() no longer does it
    // for these callers and a hit test needs it.
    //
    // THE HALF EXTENT IS THE TURNED BOX'S, |m| * h, which is the AABB of an
    // oriented box and is exact whenever the turn is a quarter one. It also
    // carries whatever SCALE is in the matrix, which matters: a butterfly
    // fades in by being drawn small, and a hitbox that ignored that would
    // be a metre of thin air round a newborn one.
    if (ok) {
        const float hx = 0.5f * float(flyers_[mi].sx) * VOXEL_M;
        const float hy = 0.5f * float(flyers_[mi].sy) * VOXEL_M;
        const float hz = 0.5f * float(flyers_[mi].sz) * VOXEL_M;
        flyerMid_[size_t(slot)] = Vec3{tx + m[0] * hx + m[1] * hy + m[2] * hz,
                                       ty + m[3] * hx + m[4] * hy + m[5] * hz,
                                       tz + m[6] * hx + m[7] * hy + m[8] * hz};
        flyerHalf_[size_t(slot)] =
            Vec3{fabsf(m[0]) * hx + fabsf(m[1]) * hy + fabsf(m[2]) * hz,
                 fabsf(m[3]) * hx + fabsf(m[4]) * hy + fabsf(m[5]) * hz,
                 fabsf(m[6]) * hx + fabsf(m[7]) * hy + fabsf(m[8]) * hz};
    } else {
        flyerMid_[size_t(slot)] = Vec3{0, 0, 0};
        flyerHalf_[size_t(slot)] = Vec3{0, 0, 0};
    }
    flyersDirty_ = true;
}

int World::flyerVoxelSamples(int slot, std::vector<Vec3> *out, int maxN) const {
    float m[9], t[3];
    if (!flyerTransform(slot, m, t)) return 0;
    const int mi = flyerModel_[size_t(slot)];
    if (mi < 0 || mi >= int(flyers_.size())) return 0;
    const HeldModel &fm = flyers_[size_t(mi)];
    if (fm.vol.empty()) return 0;
    const size_t sx = size_t(fm.sx), sxz = size_t(fm.sx) * size_t(fm.sz);
    size_t solid = 0;
    for (uint8_t v : fm.vol) solid += v != 0;
    if (solid == 0) return 0;
    const size_t every = std::max<size_t>(1, solid / size_t(std::max(1, maxN)));
    size_t k = 0;
    int n = 0;
    for (size_t i = 0; i < fm.vol.size() && n < maxN; ++i) {
        if (!fm.vol[i] || (k++ % every) != 0) continue;
        const float lx = float(i % sx) + 0.5f, lz = float((i / sx) % size_t(fm.sz)) + 0.5f, ly = float(i / sxz) + 0.5f;
        const float x = lx * VOXEL_M, y = ly * VOXEL_M, z = lz * VOXEL_M;
        out->push_back(Vec3{t[0] + m[0] * x + m[1] * y + m[2] * z, t[1] + m[3] * x + m[4] * y + m[5] * z,
                            t[2] + m[6] * x + m[7] * y + m[8] * z});
        ++n;
    }
    return n;
}

bool World::flyerSolidNear(int slot, float l[3], int reach) const {
    if (slot < 0 || slot >= kFlyerInstances) return false;
    const int mi = flyerModel_[size_t(slot)];
    if (mi < 0 || mi >= int(flyers_.size())) return false;
    const HeldModel &fm = flyers_[size_t(mi)];
    if (fm.vol.empty()) return false;
    auto solid = [&](int x, int y, int z) {
        return x >= 0 && y >= 0 && z >= 0 && x < fm.sx && y < fm.sy && z < fm.sz &&
               fm.vol[size_t(x) + size_t(z) * size_t(fm.sx) + size_t(y) * size_t(fm.sx) * size_t(fm.sz)] != 0;
    };
    const int cx = int(floorf(l[0])), cy = int(floorf(l[1])), cz = int(floorf(l[2]));
    if (solid(cx, cy, cz)) return true;
    int best = INT_MAX, bx = 0, by = 0, bz = 0;
    for (int r = 1; r <= reach && best == INT_MAX; ++r)   // shell by shell: the first shell with one is nearest enough
        for (int z = cz - r; z <= cz + r; ++z)
            for (int y = cy - r; y <= cy + r; ++y)
                for (int x = cx - r; x <= cx + r; ++x) {
                    if (std::max({std::abs(x - cx), std::abs(y - cy), std::abs(z - cz)}) != r) continue;
                    if (!solid(x, y, z)) continue;
                    const int d = (x - cx) * (x - cx) + (y - cy) * (y - cy) + (z - cz) * (z - cz);
                    if (d < best) best = d, bx = x, by = y, bz = z;
                }
    if (best == INT_MAX) return false;
    l[0] = float(bx) + 0.5f, l[1] = float(by) + 0.5f, l[2] = float(bz) + 0.5f;
    return true;
}

bool World::flyerRayBody(int slot, const Vec3 &a, const Vec3 &b, float *tHit) const {
    int mi = -1;
    float la[3], lb[3];
    if (!flyerLocalVox(slot, a, la, &mi) || !flyerLocalVox(slot, b, lb, nullptr)) return false;
    const auto *fm = &flyers_[size_t(mi)];
    const int n[3] = {fm->sx, fm->sy, fm->sz};
    const float d[3] = {lb[0] - la[0], lb[1] - la[1], lb[2] - la[2]};
    float t0 = 0.0f, t1 = 1.0f;
    for (int k = 0; k < 3; ++k) {
        if (fabsf(d[k]) < 1e-9f) {
            if (la[k] < 0.0f || la[k] > float(n[k])) return false;
            continue;
        }
        float ta = (0.0f - la[k]) / d[k], tb = (float(n[k]) - la[k]) / d[k];
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta);
        t1 = std::min(t1, tb);
        if (t0 > t1) return false;
    }
    int v[3], step[3];
    float tMax[3], tDelta[3];
    for (int k = 0; k < 3; ++k) {
        const float p = la[k] + d[k] * t0;
        v[k] = std::clamp(int(floorf(p)), 0, n[k] - 1);
        if (d[k] > 1e-9f) {
            step[k] = 1;
            tDelta[k] = 1.0f / d[k];
            tMax[k] = t0 + (float(v[k] + 1) - p) / d[k];
        } else if (d[k] < -1e-9f) {
            step[k] = -1;
            tDelta[k] = -1.0f / d[k];
            tMax[k] = t0 + (float(v[k]) - p) / d[k];
        } else {
            step[k] = 0;
            tDelta[k] = tMax[k] = 1e30f;
        }
    }
    const size_t sx = size_t(n[0]), sxz = size_t(n[0]) * size_t(n[2]);
    float t = t0;
    for (int guard = n[0] + n[1] + n[2] + 3; guard > 0 && t <= t1; --guard) {
        if (fm->vol[size_t(v[0]) + size_t(v[2]) * sx + size_t(v[1]) * sxz] != 0) {
            if (tHit) *tHit = t;
            return true;
        }
        const int k = (tMax[0] < tMax[1]) ? (tMax[0] < tMax[2] ? 0 : 2) : (tMax[1] < tMax[2] ? 1 : 2);
        t = tMax[k];
        v[k] += step[k];
        if (v[k] < 0 || v[k] >= n[k]) break;
        tMax[k] += tDelta[k];
    }
    return false;
}

bool World::flyerBodyMid(int slot, Vec3 *out) const {
    float m[9], t[3];
    if (!flyerTransform(slot, m, t)) return false;
    const int mi = flyerModel_[size_t(slot)];
    if (mi < 0 || mi >= int(flyers_.size())) return false;
    const HeldModel &fm = flyers_[size_t(mi)];
    if (fm.vol.empty()) return false;
    double s[3] = {0, 0, 0};
    long n = 0;
    for (int y = 0; y < fm.sy; ++y)
        for (int z = 0; z < fm.sz; ++z)
            for (int x = 0; x < fm.sx; ++x)
                if (fm.vol[size_t(x) + size_t(z) * size_t(fm.sx) + size_t(y) * size_t(fm.sx) * size_t(fm.sz)] != 0)
                    s[0] += x + 0.5, s[1] += y + 0.5, s[2] += z + 0.5, ++n;
    if (n == 0) return false;
    const float l[3] = {float(s[0] / double(n)) * VOXEL_M, float(s[1] / double(n)) * VOXEL_M,
                        float(s[2] / double(n)) * VOXEL_M};
    *out = Vec3{m[0] * l[0] + m[1] * l[1] + m[2] * l[2] + t[0],
                m[3] * l[0] + m[4] * l[1] + m[5] * l[2] + t[1],
                m[6] * l[0] + m[7] * l[1] + m[8] * l[2] + t[2]};
    return true;
}

int World::flyerBoxCount(int slot, const Vec3 &lo, const Vec3 &hi, int cap) const {
    float m[9], t[3];
    if (!flyerTransform(slot, m, t)) return 0;
    int mi = -1;
    float l[3];
    // the box's eight corners in the model's grid: the cells it can reach
    float a[3] = {1e30f, 1e30f, 1e30f}, b[3] = {-1e30f, -1e30f, -1e30f};
    for (int k = 0; k < 8; ++k) {
        const Vec3 p((k & 1) ? hi.x : lo.x, (k & 2) ? hi.y : lo.y, (k & 4) ? hi.z : lo.z);
        if (!flyerLocalVox(slot, p, l, &mi)) return 0;
        for (int c = 0; c < 3; ++c) a[c] = std::min(a[c], l[c]), b[c] = std::max(b[c], l[c]);
    }
    const HeldModel &fm = flyers_[size_t(mi)];
    const int n[3] = {fm.sx, fm.sy, fm.sz};
    int i0[3], i1[3];
    for (int c = 0; c < 3; ++c) {
        i0[c] = std::max(0, int(floorf(a[c])) - 1);
        i1[c] = std::min(n[c] - 1, int(floorf(b[c])) + 1);
        if (i0[c] > i1[c]) return 0;
    }
    // a voxel's drawn edge, in metres (the instance can be scaled -- a fade-in is drawn small)
    const float cs[3] = {std::sqrt(m[0] * m[0] + m[3] * m[3] + m[6] * m[6]), std::sqrt(m[1] * m[1] + m[4] * m[4] + m[7] * m[7]),
                         std::sqrt(m[2] * m[2] + m[5] * m[5] + m[8] * m[8])};
    const float half = 0.5f * VOXEL_M * (cs[0] + cs[1] + cs[2]) / 3.0f;
    const size_t sx = size_t(n[0]), sxz = size_t(n[0]) * size_t(n[2]);
    int count = 0;
    for (int y = i0[1]; y <= i1[1]; ++y)
        for (int z = i0[2]; z <= i1[2]; ++z)
            for (int x = i0[0]; x <= i1[0]; ++x) {
                if (fm.vol[size_t(x) + size_t(z) * sx + size_t(y) * sxz] == 0) continue;
                const float px = (float(x) + 0.5f) * VOXEL_M, py = (float(y) + 0.5f) * VOXEL_M, pz = (float(z) + 0.5f) * VOXEL_M;
                const float wx = m[0] * px + m[1] * py + m[2] * pz + t[0];
                const float wy = m[3] * px + m[4] * py + m[5] * pz + t[1];
                const float wz = m[6] * px + m[7] * py + m[8] * pz + t[2];
                if (wx + half > lo.x && wx - half < hi.x && wy + half > lo.y && wy - half < hi.y && wz + half > lo.z &&
                    wz - half < hi.z && ++count >= cap)
                    return count;
            }
    return count;
}

float World::flyerBodyDist(int slot, const Vec3 &p, float maxM) const {
    int mi = -1;
    float l[3];
    if (!flyerLocalVox(slot, p, l, &mi)) return 1e30f;
    const auto *fm = &flyers_[size_t(mi)];
    const int r = int(ceilf(maxM / VOXEL_M)) + 1;
    const int n[3] = {fm->sx, fm->sy, fm->sz};
    const int c[3] = {int(floorf(l[0])), int(floorf(l[1])), int(floorf(l[2]))};
    const int lo[3] = {std::max(0, c[0] - r), std::max(0, c[1] - r), std::max(0, c[2] - r)};
    const int hi[3] = {std::min(n[0] - 1, c[0] + r), std::min(n[1] - 1, c[1] + r),
                       std::min(n[2] - 1, c[2] + r)};
    const size_t sx = size_t(n[0]), sxz = size_t(n[0]) * size_t(n[2]);
    float best2 = 1e30f;
    for (int y = lo[1]; y <= hi[1]; ++y)
        for (int z = lo[2]; z <= hi[2]; ++z)
            for (int x = lo[0]; x <= hi[0]; ++x) {
                if (fm->vol[size_t(x) + size_t(z) * sx + size_t(y) * sxz] == 0) continue;
                const float ex = std::max(0.0f, std::max(float(x) - l[0], l[0] - float(x + 1)));
                const float ey = std::max(0.0f, std::max(float(y) - l[1], l[1] - float(y + 1)));
                const float ez = std::max(0.0f, std::max(float(z) - l[2], l[2] - float(z + 1)));
                best2 = std::min(best2, ex * ex + ey * ey + ez * ez);
            }
    return best2 < 1e29f ? std::sqrt(best2) * VOXEL_M : 1e30f;
}

int World::shatterFlyer(Physics &ph, int slot, const Vec3 &awayFrom, double nowMs,
                     uint8_t takesAs, bool whole) {
    Vec3 at{0.0f, 0.0f, 0.0f};
    float r = 0.0f;
    if (!flyerAt(slot, &at, &r)) return 0;
    const int mi = flyerModel_[size_t(slot)];
    if (mi < 0 || size_t(mi) >= flyers_.size()) return 0;
    const HeldModel &fm = flyers_[size_t(mi)];
    if (fm.vol.empty()) return 0;   // a model loaded without its voxels -- see HeldModel::vol
    // ITS OWN SKIN, WHOLE (user 2026-10-24: "when the fish gets absorbed by the player, dont change the skin"): `vol`
    // holds the model's palette ENTRIES, which `ids` turns into materials (see voxKindMaterial) -- a corpse never
    // noticed, every voxel of it is recoloured meat; a whole one keeps its voxels, so they are mapped here, or entry
    // n was read as material n and the fish came out in some other thing's colours
    if (whole) {
        std::vector<uint8_t> own(fm.vol.size(), uint8_t(mat::AIR));
        for (size_t i = 0; i < own.size(); ++i) {
            const uint8_t e = fm.vol[i];
            if (e != 0 && e < fm.ids.size()) own[i] = fm.ids[e];
        }
        return shatterVolume(ph, own, fm.sx, fm.sy, fm.sz, fm.matBase, at, flyerYaw(slot), awayFrom, nowMs, takesAs,
                             kFellChunkVox, whole);
    }
    return shatterVolume(ph, fm.vol, fm.sx, fm.sy, fm.sz, fm.matBase, at, flyerYaw(slot), awayFrom, nowMs, takesAs,
                         kFellChunkVox, whole);
}

int World::shatterWreck(Physics &ph, int model, const Vec3 &at, float yaw, const Vec3 &vel, double nowMs) {
    if (model < 0 || size_t(model) >= flyers_.size()) return 0;
    const HeldModel &fm = flyers_[size_t(model)];
    if (fm.vol.empty()) return 0;   // (loaded without its voxels: a vehicle body is kept -- loadVehicleModels)
    // ITS OWN PAINT: `vol` holds palette ENTRIES, `ids` their materials (shatterFlyer's whole branch)
    std::vector<uint8_t> own(fm.vol.size(), uint8_t(mat::AIR));
    for (size_t i = 0; i < own.size(); ++i) {
        const uint8_t e = fm.vol[i];
        if (e != 0 && e < fm.ids.size()) own[i] = fm.ids[e];
    }
    // AT MOST ~kWreckPieces PIECES (user 2026-11-14: "when the jet crashed, it crashed the game"): the F-16's 36k voxels
    // (49k with its hollows filled) at the tree's chunk size were 1,248 bodies born in one knot at 90 m/s -- 89k CCD pairs,
    // PhysX steps of 3-9 SECONDS, the window hung. Bigger chunks for a bigger vehicle, and a slow fling (below)
    // ...AND HALF AS MANY AGAIN (the streaming core, 2026-11-15 -- "Physics budget. Wreck pieces merge ... with a cap on
    // active bodies"): at 140 the F-16 still came apart in 219 bodies once its lumps were split, and the solver's steps
    // round the wreck were 55-118 ms -- seven of a jet flight's ten worst frames (--hitch, the Rockies). 70 asks for
    // pieces twice the size. V2_CORE_OLD=1: 140, as before
    static const int kWreckPieces = std::getenv("V2_CORE_OLD") ? 140 : 70;
    long solid = 0;
    for (uint8_t v : own) solid += v != mat::AIR;
    const int chunk = std::max(kFellChunkVox, int((solid * 13) / (10 * kWreckPieces)));   // (x1.3: the filled hollows)
    // ...AND FLUNG SLOWLY: a third of the vehicle's own speed, at most kWreckFlingMs -- a crash's pieces carried at 90 m/s
    // are fast-moving bodies PhysX sweeps (CCD) against every other one
    constexpr float kWreckFlingMs = 30.0f;
    Vec3 v = vel;
    const float vl = length(v);
    if (vl > kWreckFlingMs / 0.35f) v = v * ((kWreckFlingMs / 0.35f) / vl);
    wreckVel_ = v;
    const int n = shatterVolume(ph, own, fm.sx, fm.sy, fm.sz, fm.matBase, at, yaw, at - vel, nowMs, kDebrisStone, chunk,
                                /*whole=*/false, /*wreck=*/true);
    wreckVel_ = Vec3{0.0f, 0.0f, 0.0f};
    return n;
}

// THE CORPSE ITSELF, out of any volume (user 2026-10-18: "when the player dies, have the exact same effect happen to
// the player as the animals on death" -- the player's posed body, baked into one volume, comes apart here exactly as
// an animal's model does): `vol` sx x sy x sz in a model's x + z*sx + y*sx*sz layout, its middle at `at`, turned by
// `yaw`; `volBase` its palette table.
// ONE PIECE, ONE LUMP (user 2026-10-21: "theres still one chunk of the player on death that seems to be tied to another
// chunk"): the partition grows each piece from a seed by distance, and on a thin body (an arm beside the chest) a piece
// can take voxels on BOTH sides of a gap -- two lumps flying as one rigid body, held a hand apart in the air. Each cut
// is flood-filled by its face-sharing voxels and every lump becomes its own piece (a lone voxel is not a chunk, as in
// the partition itself).
static void splitLumps(std::vector<World::ShatterCut> *cuts) {
    std::vector<World::ShatterCut> out;
    out.reserve(cuts->size() + 4);
    for (World::ShatterCut &c : *cuts) {
        const int sx = c.sx, sy = c.sy, sz = c.sz;
        const size_t n = c.vox.size();
        std::vector<int> lump(n, -1);
        std::vector<std::vector<uint32_t>> lumps;
        std::vector<uint32_t> stack;
        for (size_t s0 = 0; s0 < n; ++s0) {
            if (c.vox[s0] == mat::AIR || lump[s0] >= 0) continue;
            const int id = int(lumps.size());
            lumps.emplace_back();
            stack.assign(1, uint32_t(s0));
            lump[s0] = id;
            while (!stack.empty()) {
                const uint32_t q = stack.back();
                stack.pop_back();
                lumps.back().push_back(q);
                const int x = int(q % uint32_t(sx)), z = int((q / uint32_t(sx)) % uint32_t(sz)), y = int(q / (uint32_t(sx) * uint32_t(sz)));
                const int nb[6][3] = {{x - 1, y, z}, {x + 1, y, z}, {x, y - 1, z}, {x, y + 1, z}, {x, y, z - 1}, {x, y, z + 1}};
                for (const auto &p : nb) {
                    if (p[0] < 0 || p[0] >= sx || p[1] < 0 || p[1] >= sy || p[2] < 0 || p[2] >= sz) continue;
                    const size_t k = size_t(p[0]) + size_t(p[2]) * size_t(sx) + size_t(p[1]) * size_t(sx) * size_t(sz);
                    if (c.vox[k] == mat::AIR || lump[k] >= 0) continue;
                    lump[k] = id;
                    stack.push_back(uint32_t(k));
                }
            }
        }
        if (lumps.size() <= 1) {
            out.push_back(std::move(c));
            continue;
        }
        for (const std::vector<uint32_t> &L : lumps) {
            if (L.size() < 2) continue;
            int x0 = sx, x1 = -1, y0 = sy, y1 = -1, z0 = sz, z1 = -1;
            for (uint32_t q : L) {
                const int x = int(q % uint32_t(sx)), z = int((q / uint32_t(sx)) % uint32_t(sz)), y = int(q / (uint32_t(sx) * uint32_t(sz)));
                x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y), z0 = std::min(z0, z), z1 = std::max(z1, z);
            }
            World::ShatterCut d;
            d.sx = x1 - x0 + 1, d.sy = y1 - y0 + 1, d.sz = z1 - z0 + 1;
            d.n = int(L.size());
            d.wood = c.wood;
            d.off = Vec3{c.off.x + float(x0) * VOXEL_M, c.off.y + float(y0) * VOXEL_M, c.off.z + float(z0) * VOXEL_M};
            d.vox.assign(size_t(d.sx) * size_t(d.sy) * size_t(d.sz), mat::AIR);
            for (uint32_t q : L) {
                const int x = int(q % uint32_t(sx)), z = int((q / uint32_t(sx)) % uint32_t(sz)), y = int(q / (uint32_t(sx) * uint32_t(sz)));
                d.vox[size_t(x - x0) + size_t(z - z0) * size_t(d.sx) + size_t(y - y0) * size_t(d.sx) * size_t(d.sz)] = c.vox[q];
            }
            out.push_back(std::move(d));
        }
    }
    *cuts = std::move(out);
}

int World::shatterVolume(Physics &ph, const std::vector<uint8_t> &vol, int sx, int sy, int sz, uint32_t volBase,
                         const Vec3 &at, float yaw, const Vec3 &awayFrom, double nowMs, uint8_t takesAs, int chunkVox,
                         bool whole, bool wreck) {
    static const bool kKillProf = std::getenv("V2_KILL_PROF") != nullptr;
    const auto kt0 = std::chrono::steady_clock::now();
    killProfMesh_ = killProfBlas_ = killProfBody_ = 0.0;
    for (double &v : killProfSplit_) v = 0.0;
    struct KillProfOut {
        const bool on;
        const std::chrono::steady_clock::time_point t0;
        const double &mesh, &blas, &body;
        ~KillProfOut() {
            if (!on) return;
            std::printf("  killprof shatterFlyer %.2f ms: mesh %.2f  blas %.2f  body %.2f  (rest %.2f)%c",
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(),
                        mesh, blas, body,
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() -
                            mesh - blas - body, 10);
        }
    } killProfOut{kKillProf, kt0, killProfMesh_, killProfBlas_, killProfBody_};
    struct KillProfSplit {
        const bool on;
        const double *v;
        ~KillProfSplit() {
            if (on)
                std::printf("  killprof   blas = acquire %.2f  upload %.2f  prebuild %.2f  result %.2f  create %.2f%c",
                            v[0], v[1], v[2], v[3], v[4], 10);
        }
    } killProfSplitOut{kKillProf, killProfSplit_};
    lastDebrisMs_ = nowMs;
    if (vol.size() != size_t(sx) * size_t(sy) * size_t(sz)) return 0;
    const int n = maxi(maxi(sx, sy), sz);
    if (n < 2) return 0;
    // -- AND NOT ONE OF THEM IS BORN INSIDE THE GROUND -----------------
    //
    // (user 2026-09-15: "there is a peice of the life that gets launched
    // upwards".)
    //
    // THIS IS WHERE THE LAUNCH COMES FROM. The pieces are born about the
    // animal's CENTRE, and an animal stands ON the ground -- so the lower
    // octants start at or below the surface, which means they start inside
    // the collision height field. A solver's first duty to a body that is
    // already penetrating is to get it out, and it does that with an
    // impulse proportional to how deep it is: one piece leaves like a
    // rocket while its neighbours fall normally.
    //
    // It is also why they went THROUGH the floor -- a body that starts
    // below a height field is not resting on it, it is under it, and
    // nothing below a height field is ever pushed back up by contact.
    //
    // So the whole burst is lifted until the model's own box clears the
    // ground. A corpse coming apart half a voxel higher than the animal
    // stood is not a thing anybody can see; being fired into the sky is.
    Vec3 born = at;
    {
        TerrainMemo memo;
        const int gi = int(std::floor(born.x / VOXEL_M));
        const int gj = int(std::floor(born.z / VOXEL_M));
        const float ground = float(terrainTopAt(gi, gj, memo) + 1) * VOXEL_M;
        const float halfY = 0.5f * float(sy) * VOXEL_M;
        if (born.y - halfY < ground) born.y = ground + halfY;
    }
    // The model, centred in an n-cube. Rounded DOWN so the offset matches
    // the half-box setFlyerInstance hands place(), which is what put the
    // instance where it is.
    const int ox = (n - sx) / 2, oy = (n - sy) / 2, oz = (n - sz) / 2;
    const float cy = std::cos(yaw), sy2 = std::sin(yaw);
    // -- A BIG ANIMAL BREAKS LIKE A FELLED TREE (user 2026-09-29: "make
    //    the bear chunks on death smaller. it should be the same size as
    //    the tree chunks ... make sure the deer and every future larger
    //    animal breaks into the same consistent chunks") ---------------
    //
    // EIGHT OCTANTS ARE A FIXED COUNT, SO THEY GROW WITH THE ANIMAL: a
    // rabbit's are a handful of voxels, the size-2 bear's were ~365 each
    // and 1.7 m long. So anything holding at least two tree pieces' worth
    // (2 x kFellChunkVox) goes through the SAME partition a felled tree
    // does, at the same target -- one rule, so every larger animal that
    // is ever added comes apart in tree-sized pieces without being named.
    // Smaller animals keep the octants, which are already smaller than a
    // tree piece. Run on the frame: an animal is a few thousand voxels,
    // the partition is per-voxel, and the pieces must fly at the hit.
    std::vector<ShatterCut> cuts;
    // -- A BODY IS SOLID, SO ITS CHUNKS ARE LUMPS (user 2026-09-30: "make
    //    the camels death chunks smaller. all the chunks in the game should
    //    follow the same rule: chunks are all similar in size") ---------
    // The camel came apart in 8 pieces of ~161 voxels -- a tree piece's
    // count -- with a longest edge of 21 voxels, 2.1 m: its model is a
    // SHELL (1294 voxels round a 42-long box), so a count's worth of it is
    // a thin plate two metres across. A tree's sealed-in hollows are filled
    // at load (vox.h::fillCavities) for exactly this; the dead animal is
    // filled the same way before it is cut, with its own walls' colours,
    // so the partition cuts solid 175-voxel lumps like every other chunk.
    VoxAsset body;
    body.sx = sx, body.sy = sy, body.sz = sz;
    body.a = vol;   // same x + z*sx + y*sx*sz layout
    const int filled = fillCavities(&body);
    {
        int solid = 0;
        for (uint8_t v : body.a)
            if (v != mat::AIR) ++solid;
        const int room = mini(debrisFree() - kFellSlotsKeep, kFellSlotsShare);
        if (!whole && solid >= 2 * chunkVox && room >= 2) {
            ShatterJob j;
            j.vox = body.a;   // same x + z*sx + y*sx*sz layout shatterWork reads
            j.nx = sx; j.ny = sy; j.nz = sz;
            j.room = room;
            j.chunkVox = chunkVox;
            if (wreck) j.edgeMax = 40;   // (a wreck's plates may be 4 m long -- its wings halved the size back to 1,248 specks)
            ShatterDone done;
            shatterEven(j, &done);   // the one chunk rule -- see shatterEven
            if (!done.noBreak && done.cuts.size() >= 2) {
                cuts = std::move(done.cuts);
                splitLumps(&cuts);   // (a piece in two lumps is two pieces -- see splitLumps)
            }
        }
    }
    const int pieces = whole ? 1 : cuts.empty() ? 8 : int(cuts.size());   // (whole: the one body, all of it)
    // -- THE REPORT A TREE ALREADY PRINTS, for an animal: how many, how
    //    big, how long -- so "the camel's chunks are bigger" is a number.
    {
        int vmin = 1 << 30, vmax = 0, edge = 0;
        std::vector<int> vs;
        for (const ShatterCut &c : cuts) {
            vmin = mini(vmin, c.n), vmax = maxi(vmax, c.n);
            edge = maxi(edge, maxi(c.sx, maxi(c.sy, c.sz)));
            vs.push_back(c.n);
        }
        std::sort(vs.begin(), vs.end());
        int solidN = 0;
        for (uint8_t v : vol) solidN += v != mat::AIR;
        if (cuts.empty())
            std::printf("  shatter  life  %d voxels (+%d filled) in a %dx%dx%d box -> %s\n", solidN,
                        filled, sx, sy, sz, whole ? "whole" : "8 octants");
        else
            std::printf("  shatter  life  %d voxels (+%d filled) in a %dx%dx%d box -> %d pieces, %d..%d voxels "
                        "(p50 %d), longest edge %d\n",
                        solidN, filled, sx, sy, sz, pieces, vmin, vmax, vs[vs.size() / 2], edge);
        std::fflush(stdout);
    }
    // -- ONE WINDOW FOR THE WHOLE CORPSE (user 2026-10-07: "theres still some
    //    major hitching when killing life and the red chunks appear") ----------
    // Measured on a bear, 60 pieces: shatterFlyer 143.6 ms, 117 of it NOT the
    // mesh, BLAS or hull -- each piece cut its own 3.2 m window (every collider
    // within 40 m, sampled over 32^3 cells) and was copied through the whole
    // animal's 58^3 cube. Then a 108 ms solver step and a second of 15-40 ms ones:
    // sixty bodies against sixty overlapping copies of the same ground. So the
    // body's whole spread gets ONE shared window, every piece joins it (see
    // spawnPiece), and each piece goes out in a cube of its own size.
    int corpseWin = -1;
    if (!cuts.empty()) {
        const float reach = 0.5f * float(n) * VOXEL_M + 1.0f;   // the spread, and a metre
        const float halfY = 0.5f * float(sy) * VOXEL_M;
        Vec3 lo{born.x - reach, born.y - halfY - 0.5f, born.z - reach};
        const Vec3 hi{born.x + reach, born.y + halfY + 1.5f, born.z + reach};   // the pop
        corpseWin = buildSolidWindow(ph, lo, hi, /*skipTrees=*/false, /*reachGround=*/true, &lo);
        if (corpseWin >= 0) {
            winShared_[corpseWin] = SharedWin{lo, hi, nowMs};
            winRefs_[corpseWin] = 1;   // held by this loop until the last piece is in
            pieceWindow_ = corpseWin;
        } else {
            pieceWindow_ = -2;   // nothing near to stand on: the pieces need no window
        }
    }
    int made = 0;
    std::vector<uint8_t> cube;
    for (int q = 0; q < pieces; ++q) {
        int count = 0;
        // THE PIECE'S OWN CUBE, and where its middle is: an octant fills the
        // animal's n-cube, a cut piece a cube of its own longest edge, its middle
        // carried into the world by the same yaw spawnPiece turns the body by
        int m = n;
        Vec3 mid = born;
        if (!cuts.empty()) {
            const ShatterCut &c = cuts[size_t(q)];
            m = maxi(c.sx, maxi(c.sy, c.sz));
            const float ux = (std::lround(c.off.x / VOXEL_M) + ox + 0.5f * float(m) - 0.5f * float(n)) * VOXEL_M;
            const float uy = (std::lround(c.off.y / VOXEL_M) + oy + 0.5f * float(m) - 0.5f * float(n)) * VOXEL_M;
            const float uz = (std::lround(c.off.z / VOXEL_M) + oz + 0.5f * float(m) - 0.5f * float(n)) * VOXEL_M;
            mid = Vec3{born.x + ux * cy + uz * sy2, born.y + uy, born.z - ux * sy2 + uz * cy};
        }
        cube.assign(size_t(m) * size_t(m) * size_t(m), uint8_t(mat::AIR));
        // OUTWARD FROM THE ANIMAL'S OWN MIDDLE, turned into the world by
        // the same yaw the body is born with -- v1: "so the pieces open up
        // rather than all going one way". Its 7 and 6 voxels a second are
        // 0.7 and 0.6 m/s here. An octant goes out along its own corner; a
        // tree-sized piece along where its middle sits in the model.
        float mx = (q & 1) ? 1.0f : -1.0f, mz = (q & 4) ? 1.0f : -1.0f;
        if (!cuts.empty()) {
            const ShatterCut &c = cuts[size_t(q)];
            // off is the piece's corner in the model grid, in metres (oOff 0)
            const int gx = int(std::lround(c.off.x / VOXEL_M));
            const int gy = int(std::lround(c.off.y / VOXEL_M));
            const int gz = int(std::lround(c.off.z / VOXEL_M));
            for (int y = 0; y < c.sy; ++y)
                for (int z = 0; z < c.sz; ++z)
                    for (int x = 0; x < c.sx; ++x) {
                        const uint8_t v = c.vox[size_t(x) + size_t(z) * size_t(c.sx) +
                                                size_t(y) * size_t(c.sx) * size_t(c.sz)];
                        if (v == mat::AIR) continue;
                        cube[size_t(x) + size_t(z) * size_t(m) + size_t(y) * size_t(m) * size_t(m)] = v;
                        ++count;
                    }
            mx = clampf((float(gx) + 0.5f * float(c.sx)) / (0.5f * float(sx)) - 1.0f, -1.0f, 1.0f);
            mz = clampf((float(gz) + 0.5f * float(c.sz)) / (0.5f * float(sz)) - 1.0f, -1.0f, 1.0f);
        } else {
            for (int y = 0; y < sy; ++y)
                for (int z = 0; z < sz; ++z)
                    for (int x = 0; x < sx; ++x) {
                        const uint8_t v =
                            vol[size_t(x) + size_t(z) * size_t(sx) +
                                size_t(y) * size_t(sx) * size_t(sz)];
                        if (v == mat::AIR) continue;
                        const int oct = (x * 2 >= sx ? 1 : 0) | (y * 2 >= sy ? 2 : 0) |
                                        (z * 2 >= sz ? 4 : 0);
                        if (!whole && oct != q) continue;
                        cube[size_t(x + ox) + size_t(z + oz) * size_t(n) +
                             size_t(y + oy) * size_t(n) * size_t(n)] = v;
                        ++count;
                    }
        }
        if (count < 2) continue;
        const float wx = mx * cy + mz * sy2, wz = -mx * sy2 + mz * cy;
        // ...and the blow that killed it carries the whole body away from
        // whoever struck it, which is the other half of v1's creatureRagdoll.
        const float dx = at.x - awayFrom.x, dz = at.z - awayFrom.z;
        const float d = maxf(0.001f, std::sqrt(dx * dx + dz * dz));
        // -- AND THEY POP (user 2026-09-15: "have the red peices of the
        //    killed life bounce upwards slightly? it could be a nice
        //    effect", then "have the life pop up more upon death. its not
        //    really noticable") --------------------------------------
        //
        // v1's 6 + rand*4 voxels a second is 0.6-1.0 m/s, which against
        // this engine's gravity is a rise of FOUR CENTIMETRES -- the pieces
        // essentially fall apart in place. A rise is v*v/2g and that is
        // what has to be aimed at, not the speed: tripling the speed to
        // 1.9-2.9 bought 0.18-0.43 m, which is a hop you have to be looking
        // for, and being looked for is exactly what it failed at.
        //
        //     0.6-1.0 m/s   v1's own          0.02-0.05 m   invisible
        //     1.9-2.9 m/s   the first cut     0.18-0.43 m   "not really
        //                                                    noticable"
        //     3.8-5.1 m/s   here              0.74-1.32 m   a clear pop
        //
        // A METRE IS THE CEILING AND IT IS DELIBERATE: a piece that clears
        // the player's own height reads as debris thrown by an explosion,
        // and the thing this must never become again is the rocket the
        // birth-inside-the-ground bug produced -- that was metres, straight
        // up, one piece out of eight. --kill-test still watches for it.
        const Vec3 vel{wx * 0.7f + (dx / d) * 0.9f + jitter(0.4f),
                       3.8f + 1.3f * unitRand(),
                       wz * 0.7f + (dz / d) * 0.9f + jitter(0.4f)};
        const Vec3 spin{jitter(7.0f), jitter(7.0f), jitter(7.0f)};
        // fm.matBase, NOT 0. These are the animal's OWN voxels and a model's
        // volume holds global ids -- past step 3 some of those ids are
        // private to this model's table (the koi's orange, the skunk's
        // white and black), and read out of the wood's they are whatever
        // the wood happens to keep at 250 and 251. See Debris::matBase.
        // severed=false: an animal is not the static world, and these are
        // already its pieces -- the soft branch breaks them, not the clock.
        // QUEUED, NOT BUILT HERE -- see corpseQ_. Everything about the piece is decided now; its mesh,
        // structure and hull are made by pumpCorpse (below, and the next frames)
        CorpsePiece cp;
        cp.cube = cube;
        cp.m = m, cp.mid = mid, cp.vel = vel, cp.spin = spin, cp.yaw = yaw;
        cp.takesAs = takesAs;
        // fm.matBase, NOT 0. These are the animal's OWN voxels and a model's
        // volume holds global ids -- past step 3 some of those ids are
        // private to this model's table (the koi's orange, the skunk's
        // white and black), and read out of the wood's they are whatever
        // the wood happens to keep at 250 and 251. See Debris::matBase.
        cp.matBase = volBase;
        cp.win = cuts.empty() ? -1 : (corpseWin >= 0 ? corpseWin : -2);
        cp.killMs = nowMs;
        cp.ownColours = whole;
        cp.wreck = wreck;
        cp.meatLife = meatLifeOverride;
        if (wreck) {   // (A CRASH, not a death: a share of the vehicle's own speed, and a burst out of its middle)
            const float burst = (3.0f + 4.0f * unitRand()) * wreckBurst_;
            cp.vel = Vec3{wreckVel_.x * 0.35f + (wx * 0.7f + jitter(0.6f)) * burst, 4.0f + 5.0f * unitRand() + std::max(0.0f, -wreckVel_.y) * 0.15f,
                          wreckVel_.z * 0.35f + (wz * 0.7f + jitter(0.6f)) * burst};
            cp.spin = Vec3{jitter(12.0f), jitter(12.0f), jitter(12.0f)};
        }
        if (whole) {   // (it drops off the hook: a small hop, a slow turn -- no burst)
            cp.vel = Vec3{jitter(0.3f), 1.2f, jitter(0.3f)};
            cp.spin = Vec3{jitter(2.0f), jitter(2.0f), jitter(2.0f)};
        }
        corpseQ_.push_back(std::move(cp));
        ++made;
    }
    // the loop's own hold on the corpse's window passes to the QUEUE (corpseWinLeft_), which drops it
    // when its last piece is built; a corpse with nothing queued lets it go now
    pieceWindow_ = -1;
    if (corpseWin >= 0) {
        if (made > 0) corpseWinLeft_[corpseWin] += made;
        else dropWindow(ph, corpseWin);
    }
    // A SMALL ANIMAL ALL AT ONCE, as before; a big one as far as this frame's budget goes
    if (made <= 12) {
        while (!corpseQ_.empty()) {
            CorpsePiece cp = std::move(corpseQ_.front());
            corpseQ_.pop_front();
            spawnCorpsePiece(ph, cp, nowMs);
        }
    } else {
        pumpCorpse(ph, nowMs);
    }
    return made;
}

int World::spawnCorpsePiece(Physics &ph, CorpsePiece &cp, double nowMs) {
    pieceWindow_ = cp.win;
    // THE MEAT (see meatMaterial): every voxel of the piece the meat voxel's solid red, on its table
    uint8_t meatId = mat::AIR;
    uint32_t meatBase = 0;
    const bool recolour = !cp.ownColours && !cp.wreck && meatMaterial(&meatId, &meatBase);
    const bool meat = recolour || cp.ownColours || cp.wreck;   // (a whole one is loot as the meat is, in its own colours;
                                                                //  a wreck's piece is built as the meat's -- a tree piece's)
    // ...MARBLED (user 2026-10-12: "it needs more texture"): each voxel one of the meat's shades, dealt by a hash of
    // where it is -- lean red mostly, darker and brighter through it, a pale streak of fat here and there
    uint8_t shade[kMeatShades];
    uint32_t shadeBase = 0;
    const bool marbled = recolour && meatShades(shade, &shadeBase);
    if (recolour)
        for (size_t j = 0; j < cp.cube.size(); ++j) {
            uint8_t &v = cp.cube[j];
            if (v == mat::AIR) continue;
            if (!marbled) {
                v = meatId;
                continue;
            }
            const uint32_t h = hashU32(uint32_t(j) * 2654435761u, uint32_t(cp.killMs) ^ 0x3EA7u) % 100u;
            v = shade[h < 38u ? 0 : h < 62u ? 1 : h < 82u ? 2 : h < 92u ? 3 : 4];
        }
    // severed=false: an animal is not the static world, and these are
    // already its pieces -- the soft branch breaks them, not the clock.
    // ...AND THE MEAT IS BUILT AS A TREE'S PIECE IS (user 2026-10-13: "model the mechanics after them? there really
    // should be one shared physics system across the game"): makeLooseBody's boxes off its own voxels, not a hull --
    // a hull of a thin slab cooked to nothing and rolled on its rim -- with the pop as its birth velocity
    const int got = meat ? spawnLootBody(ph, cp, (cp.ownColours || cp.wreck) ? cp.matBase : marbled ? shadeBase : meatBase, nowMs)
                         : spawnDebris(ph, cp.cube, cp.m, cp.mid, cp.vel, cp.spin, nowMs, cp.yaw, nullptr, cp.takesAs, kAbsorbAnywhere,
                                       cp.matBase, /*severed=*/false);
    pieceWindow_ = -1;
    // the queue's hold on the corpse's window: gone with its last piece
    if (cp.win >= 0) {
        auto it = corpseWinLeft_.find(cp.win);
        if (it != corpseWinLeft_.end() && --it->second <= 0) {
            int w = cp.win;
            corpseWinLeft_.erase(it);
            dropWindow(ph, w);
        }
    }
    if (got < 0) return -1;
    // PROVE IT, DO NOT INFER IT. Whether a corpse kept the animal's table is
    // invisible unless the piece happens to be on screen AND wearing a private
    // id -- see the step-3 note in [[v2-per-object-palettes]].
    if (std::getenv("V2_PRIVATE_REPORT"))
        std::printf("  corpse   piece on table %5u%c", unsigned(debris_[size_t(got)].matBase), 10);
    // A CORPSE IS NOT LOOT -- v1's own words, and its own reason: "the
    // player seems to absorb the life when it breaks into chunks". This
    // is what that flag is for.
    if (meat) {
        // ...A FELLED TREE'S PIECE IN EVERY WAY BUT THE POP (user 2026-10-13: "give the red meat chunks from the life
        // the exact same mechanics as the tree when it falls and breaks into peices. the only difference I believe is
        // how the chunks "pop" up when killing life. keep that feature"): loot, the tree's reach, its life, no
        // breaking -- as shatterFelled's pieces. No red flash (hurtT0), no sinking away. A tree's pieces are born on
        // the ground, so the wait before a meat piece comes to you starts when it LANDS (restT0, set by updateDebris)
        Debris &d = debris_[size_t(got)];
        if (cp.wreck) {   // (A WRECK'S PIECE: a felled tree's in all but being loot -- lies there its minute, then goes)
            d.meat = false;
            d.loot = false;
            d.lifeMs = kFelledLifeMs;
            d.noBreak = true;
            d.hurtT0 = d.sinkT0 = d.restT0 = -1e9;
            d.absorbNow = false;
            markScenery(got);
            return got;
        }
        d.meat = true;
        d.loot = true;
        d.absorbR = kFellLootReachM;
        d.lifeMs = cp.meatLife > 0.0 ? cp.meatLife : kFelledLifeMs;   // (roadkill's short -- sinkExpiredMeat)
        d.noBreak = true;
        d.hurtT0 = -1e9;
        d.sinkT0 = -1e9;
        d.restT0 = -1e9;
        d.absorbNow = cp.ownColours;   // (a landed fish: taken the moment it comes off the hook)
        return got;
    }
    markScenery(got);
    // ...AND IT IS STILL BLEEDING, from the kill. See corpseFade.
    debris_[got].hurtT0 = cp.killMs;
    // ...AND ITS OWN CLOCKS START FROM NOTHING (user 2026-10-06: "now the
    // red pecies are dissapearing sometimes and sometiems are playing
    // correctly"). A slot that had held a corpse piece that sank away
    // still carried that piece's sink clock, long run out, so the next
    // piece born in it was retired on its first frame -- gone with no
    // landing and no sink. Which slot a piece got was luck: "sometimes".
    debris_[got].sinkT0 = -1e9;
    debris_[got].restT0 = -1e9;
    return got;
}

// A KILL'S MEAT AS A TREE'S PIECE (see spawnCorpsePiece): the cube trimmed to its voxels, a makeLooseBody at the
// cube's middle wearing the animal's heading, its pop for a velocity, and the corpse's one shared window (or none)
int World::spawnLootBody(Physics &ph, CorpsePiece &cp, uint32_t matBase, double nowMs) {
    const int n = cp.m;
    if (n < 1 || cp.cube.size() != size_t(n) * size_t(n) * size_t(n)) return -1;
    int slot = -1;
    for (int i = 0; i < kDebrisInstances; ++i)
        if (!debris_[i].live) { slot = i; break; }
    if (slot < 0) return -1;
    auto at = [&](int x, int y, int z) { return size_t(x) + size_t(z) * size_t(n) + size_t(y) * size_t(n) * size_t(n); };
    int x0 = n, x1 = -1, y0 = n, y1 = -1, z0 = n, z1 = -1;
    for (int y = 0; y < n; ++y)
        for (int z = 0; z < n; ++z)
            for (int x = 0; x < n; ++x)
                if (cp.cube[at(x, y, z)] != mat::AIR)
                    x0 = mini(x0, x), x1 = maxi(x1, x), y0 = mini(y0, y), y1 = maxi(y1, y), z0 = mini(z0, z), z1 = maxi(z1, z);
    if (x1 < 0) return -1;
    const int tx = x1 - x0 + 1, ty = y1 - y0 + 1, tz = z1 - z0 + 1;
    std::vector<uint8_t> trimmed(size_t(tx) * size_t(ty) * size_t(tz), mat::AIR);
    for (int y = 0; y < ty; ++y)
        for (int z = 0; z < tz; ++z)
            for (int x = 0; x < tx; ++x)
                trimmed[size_t(x) + size_t(z) * size_t(tx) + size_t(y) * size_t(tx) * size_t(tz)] = cp.cube[at(x + x0, y + y0, z + z0)];
    // the cube's middle is cp.mid and it wears the heading (spawnPiece's frame); the trimmed box's corner from it
    const Vec3 corner{(float(x0) - 0.5f * float(n)) * VOXEL_M, (float(y0) - 0.5f * float(n)) * VOXEL_M,
                      (float(z0) - 0.5f * float(n)) * VOXEL_M};
    const float q[4] = {0.0f, std::sin(cp.yaw * 0.5f), 0.0f, std::cos(cp.yaw * 0.5f)};
    if (!makeLooseBody(ph, slot, std::move(trimmed), tx, ty, tz, corner, cp.mid, q, cp.vel, cp.spin, /*felled=*/false,
                       /*scenery=*/false, cp.takesAs, float3{1.0f, 1.0f, 1.0f}, nowMs, nowMs, /*withWindow=*/false))
        return -1;
    Debris &d = debris_[size_t(slot)];
    d.matBase = matBase;
    d.voxSolid = d.voxels;
    // the corpse's window, shared as spawnPiece shares it -- or none (-2), or its own
    const auto cw = cp.win >= 0 ? winShared_.find(cp.win) : winShared_.end();
    if (cp.win == -2) {
        d.window = -1;
        d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};
    } else if (cw != winShared_.end()) {
        ++winRefs_[cp.win];
        d.window = cp.win;
        d.winLo = cw->second.lo;
        d.winHi = cw->second.hi;
    } else if (d.longBody) {
        d.winLo = Vec3{d.pos.x - d.halfM[0] - kStaticPadM, d.pos.y - d.halfM[1] - kStaticPadM, d.pos.z - d.halfM[2] - kStaticPadM};
        d.winHi = Vec3{d.pos.x + d.halfM[0] + kStaticPadM, d.pos.y + d.halfM[1] + kStaticPadM, d.pos.z + d.halfM[2] + kStaticPadM};
        d.window = buildSolidWindow(ph, d.winLo, d.winHi, false, /*reachGround=*/true, &d.winLo);
    } else {
        d.window = buildWindow(ph, d.pos);
        d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};
    }
    d.winCentre = d.pos;
    debrisDirty_ = true;
    return slot;
}

bool World::shatterWeb(Physics &ph, const VoxModel &vm, int model, float tx, float tz, float baseY, int turn, double nowMs, bool silk) {
    if (model < 0 || model >= int(flyers_.size())) return false;
    const HeldModel &wm = flyers_[size_t(model)];
    VoxAsset a = toWorldWhole(vm);
    if (a.sx != wm.sx || a.sy != wm.sy || a.sz != wm.sz || wm.ids.size() < 256) return false;
    for (uint8_t &v : a.a) v = v == 0 ? uint8_t(mat::AIR) : wm.ids[v];   // (its entries, as its drawn model means them)
    int slot = -1;
    for (int i = 0; i < kDebrisInstances; ++i)
        if (!debris_[i].live) { slot = i; break; }
    if (slot < 0) return false;
    // the slot's corner and quarter turn (TreeStream::fill): model +x is (c, -s), +z (s, c) -- a turn about y
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    const float c = kC[turn & 3], s = kS[turn & 3];
    const float hx = 0.5f * float(a.sx) * VOXEL_M, hy = 0.5f * float(a.sy) * VOXEL_M, hz = 0.5f * float(a.sz) * VOXEL_M;
    const Vec3 mid{tx + c * hx + s * hz, baseY + hy, tz - s * hx + c * hz};
    const float th = float(turn & 3) * 1.57079633f;
    const float q[4] = {0.0f, std::sin(0.5f * th), 0.0f, std::cos(0.5f * th)};
    const int sx = a.sx, sy = a.sy, sz = a.sz;
    if (!makeLooseBody(ph, slot, std::move(a.a), sx, sy, sz, Vec3{-hx, -hy, -hz}, mid, q, Vec3{0, 0, 0}, Vec3{0, 0, 0},
                       /*felled=*/true, /*scenery=*/false, kDebrisWood, float3{1.0f, 1.0f, 1.0f}, nowMs, nowMs))
        return false;
    Debris &d = debris_[size_t(slot)];
    d.matBase = wm.matBase;
    d.breakNow = true;      // no five seconds: it comes apart on the blow (a stump's rule)
    d.chunkVox = 24;        // ~10 pieces of a web's ~220 silk voxels
    // (a web that is not the trees' -- a cave's, its own model and table, so setWebSilkModel's id does not know it -- has
    //  every piece counted string outright: Debris::asString, which the shatter hands each piece)
    if (silk) d.asString = true;
    debrisDirty_ = true;
    return true;
}

extern const uint8_t *gLooseLeafIds;   // (world_loose.cpp -- makeLooseBody's leaves of a body whose colours are its own)

int World::fellDeckTree(Physics &ph, const VoxModel &vm, int model, const Vec3 &foot, int groundVox, float rho, float leanRad,
                        float dx, float dz, double nowMs) {
    if (model < 0 || model >= int(flyers_.size())) return -1;
    const HeldModel &wm = flyers_[size_t(model)];
    VoxAsset a = toWorldWhole(vm);
    if (a.sx != wm.sx || a.sy != wm.sy || a.sz != wm.sz || wm.ids.size() < 256) {
        std::printf("v2: deck fell -- the grown voxels (%d x %d x %d) are not the drawn model's (%d x %d x %d)\n", a.sx, a.sy, a.sz,
                    wm.sx, wm.sy, wm.sz);
        return -1;
    }
    // ITS LEAVES, BY ITS OWN COLOURS (the deck's model wears private ids the palette never marked -- the first take
    // counted 0 crown voxels, a 105 t cottonwood): VoxelPalette's own rule, green-dominant is a leaf, wolf lichen bark's
    uint8_t leafEntry[256] = {}, leafId[256] = {};
    for (int e = 1; e < 256; ++e) {
        const auto &c = vm.pal[size_t(e - 1)];
        const bool lichen = c[0] == 178 && c[1] == 212 && c[2] == 44;
        leafEntry[e] = (c[1] > c[0] && c[1] > c[2] && !lichen) ? 1u : 0u;
    }
    long wood = 0, crown = 0;
    for (uint8_t &v : a.a) {
        const uint8_t e = v;
        v = v == 0 ? uint8_t(mat::AIR) : wm.ids[v];   // (its entries, as its drawn model means them)
        if (v == mat::AIR) continue;
        if (leafEntry[e] || palette.isFoliage(v)) ++crown, leafId[v] = 1u;
        else ++wood;
    }
    if (wood + crown <= 0) return -1;
    int slot = -1;
    for (int i = 0; i < kDebrisInstances; ++i)
        if (!debris_[i].live) { slot = i; break; }
    if (slot < 0) return -1;
    // the deck draws the model with its corner at foot - (hx, gy, hz) (ForestApp::publishDeckTree): its middle, unturned
    const float hx = 0.5f * float(a.sx) * VOXEL_M, hy = 0.5f * float(a.sy) * VOXEL_M, hz = 0.5f * float(a.sz) * VOXEL_M;
    const float gy = float(groundVox) * VOXEL_M;
    const Vec3 mid{foot.x, foot.y - gy + hy, foot.z};
    const float q[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const int sx = a.sx, sy = a.sy, sz = a.sz;
    // (no window: the deck stands over nothing -- the caller lays the floor; see ForestApp::deckFell)
    // (its collider its WOOD, as a felled tree's: the leaves told to makeLooseBody's box filter -- gLooseLeafIds)
    gLooseLeafIds = leafId;
    const bool made = makeLooseBody(ph, slot, std::move(a.a), sx, sy, sz, Vec3{-hx, -hy, -hz}, mid, q, Vec3{0, 0, 0}, Vec3{0, 0, 0},
                       /*felled=*/true, /*scenery=*/false, kDebrisWood, float3{1.0f, 1.0f, 1.0f}, nowMs, nowMs,
                       /*withWindow=*/false);
    gLooseLeafIds = nullptr;
    if (!made) return -1;
    Debris &d = debris_[size_t(slot)];
    d.matBase = wm.matBase;
    d.voxSolid = int(wood + crown);
    const int k = maxi(2, mini((d.voxSolid + kFellChunkVox - 1) / kFellChunkVox, kFellSlotsShare));
    d.chunkVox = maxi(kFellChunkVox, (d.voxSolid + k - 1) / k);
    d.topples = true;   // (it goes over -- updateDebris' raw landing rules, as a streamed tree's)
    // ITS OWN WEIGHT (finishStreamFell's raw rule): the wood at its species' green density, the crown a fraction of it
    constexpr double kVoxM3 = double(VOXEL_M) * VOXEL_M * VOXEL_M;
    const double kg = double(wood) * kVoxM3 * rho + double(crown) * kVoxM3 * rho * double(kCrownSolidFrac);
    ph.setBodyMass(d.phys, float(kg));
    // ...ITS LEAN, AND NO SLEEP BEFORE IT GOES (finishStreamFell's: a tree coming over starts slow, under the sleep line)
    const float dl = std::sqrt(dx * dx + dz * dz);
    const float off = dl > 1e-4f ? ph.leanMass(d.phys, dx / dl, dz / dl, leanRad) : 0.0f;
    ph.allowSleep(d.phys, 1.0e-4f);
    ph.markFelled(d.phys, true);
    std::printf("v2: deck fell -- %ld wood + %ld crown voxels, %.1f t, %.1f deg lean (weight %.2f m off its foot), slot %d\n", wood,
                crown, kg / 1000.0, double(leanRad * 57.29578f), double(off), slot);
    std::fflush(stdout);
    debrisDirty_ = true;
    return slot;
}

int World::spawnSeveredBody(Physics &ph, std::vector<uint8_t> &&vox, int sx, int sy, int sz, const Vec3 &mid, uint32_t matBase,
                             uint8_t takesAs, double nowMs, const Vec3 &away) {
    int slot = -1;
    for (int i = 0; i < kDebrisInstances; ++i)
        if (!debris_[i].live) { slot = i; break; }
    if (slot < 0 || sx <= 0 || sy <= 0 || sz <= 0) return -1;
    int solid = 0;
    for (uint8_t v : vox) solid += v != mat::AIR;
    const float hx = 0.5f * float(sx) * VOXEL_M, hy = 0.5f * float(sy) * VOXEL_M, hz = 0.5f * float(sz) * VOXEL_M;
    const float q[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    if (!makeLooseBody(ph, slot, std::move(vox), sx, sy, sz, Vec3{-hx, -hy, -hz}, mid, q, Vec3{0, 0, 0}, Vec3{0, 0, 0},
                       /*felled=*/true, /*scenery=*/false, takesAs, float3{1.0f, 1.0f, 1.0f}, nowMs, nowMs))
        return -1;
    Debris &d = debris_[size_t(slot)];
    d.matBase = matBase;
    // ...AND IT BREAKS AS A FELLED TREE DOES: on the clock everything off the static world is on (severed), into the
    // tree's pieces -- fellStreamTree's own sizing, a share of the slots at most
    d.severed = true;
    d.voxSolid = solid;
    const int k = maxi(2, mini((solid + kFellChunkVox - 1) / kFellChunkVox, kFellSlotsShare));
    d.chunkVox = maxi(kFellChunkVox, (solid + k - 1) / k);
    // ...AND IT GOES OVER, as a felled tree does (fellStreamTree's tip): about its foot, away from the one who cut it --
    // cut level through its legs it otherwise sat down on its own stumps and broke there, standing
    const float al = sqrtf(away.x * away.x + away.z * away.z);
    if (al > 1e-4f) {
        d.topples = true;
        d.tipAxis = Vec3{away.z / al, 0.0f, -away.x / al};   // (this way round: measured, the other went over onto you)
        d.tipArmed = true;
    }
    debrisDirty_ = true;
    return slot;
}

namespace {
// quaternions as {x, y, z, w} (the debris' own): a * b, and v turned by q
void quatMul(const float *a, const float *b, float *o) {
    const float r[4] = {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                        a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    o[0] = r[0], o[1] = r[1], o[2] = r[2], o[3] = r[3];
}
Vec3 quatRot(const float *q, const Vec3 &v) {
    const float p[4] = {v.x, v.y, v.z, 0.0f}, c[4] = {-q[0], -q[1], -q[2], q[3]};
    float t[4], r[4];
    quatMul(q, p, t);
    quatMul(t, c, r);
    return Vec3{r[0], r[1], r[2]};
}
}  // namespace

bool World::rideHive(Physics &ph, const VoxModel &vm, int model, float tx, float tz, float baseY, int turn, int rideOn,
                     double nowMs) {
    if (model < 0 || model >= int(flyers_.size()) || rideOn < 0 || rideOn >= kDebrisInstances) return false;
    const Debris &host = debris_[size_t(rideOn)];
    if (!host.live || host.phys < 0) return false;
    const HeldModel &hm = flyers_[size_t(model)];
    VoxAsset a = toWorldWhole(vm);
    if (a.sx != hm.sx || a.sy != hm.sy || a.sz != hm.sz || hm.ids.size() < 256) return false;
    for (uint8_t &v : a.a) v = v == 0 ? uint8_t(mat::AIR) : hm.ids[v];
    int slot = -1;
    for (int i = 0; i < kDebrisInstances; ++i)
        if (!debris_[i].live) { slot = i; break; }
    if (slot < 0) return false;
    // where its slot drew it (shatterWeb's corner and quarter turn)
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    const float c = kC[turn & 3], s = kS[turn & 3];
    const float hx = 0.5f * float(a.sx) * VOXEL_M, hy = 0.5f * float(a.sy) * VOXEL_M, hz = 0.5f * float(a.sz) * VOXEL_M;
    const Vec3 mid{tx + c * hx + s * hz, baseY + hy, tz - s * hx + c * hz};
    const float th = float(turn & 3) * 1.57079633f;
    const float q[4] = {0.0f, std::sin(0.5f * th), 0.0f, std::cos(0.5f * th)};
    const int sx = a.sx, sy = a.sy, sz = a.sz;
    Vec3 hp;
    float hq[4];
    ph.poseOf(host.phys, &hp, hq);
    const int hostPhys = host.phys;
    const double hostGen = host.bornMs;
    if (!makeLooseBody(ph, slot, std::move(a.a), sx, sy, sz, Vec3{-hx, -hy, -hz}, mid, q, Vec3{0, 0, 0}, Vec3{0, 0, 0},
                       /*felled=*/true, /*scenery=*/false, kDebrisWood, float3{1.0f, 1.0f, 1.0f}, nowMs, nowMs))
        return false;
    Debris &d = debris_[size_t(slot)];
    d.matBase = hm.matBase;
    d.chunkVox = 24;
    // ON THE TREE: out of the solver (it sits against the bark, and a posed body would shove the tree it rides),
    // its place in the tree's frame kept
    ph.setSimulated(d.phys, false);
    const float inv[4] = {-hq[0], -hq[1], -hq[2], hq[3]};
    d.rideOn = rideOn, d.ridePhys = hostPhys, d.rideGen = hostGen;
    d.rideRel = quatRot(inv, Vec3{mid.x - hp.x, mid.y - hp.y, mid.z - hp.z});
    quatMul(inv, q, d.rideQ);
    d.rideVel = Vec3{0, 0, 0};
    debrisDirty_ = true;
    return true;
}

bool World::stepRide(Physics &ph, int i, double nowMs) {
    Debris &d = debris_[size_t(i)];
    if (d.rideOn < 0) return false;
    const Debris &t = debris_[size_t(d.rideOn)];
    if (t.live && t.phys >= 0 && t.phys == d.ridePhys && t.bornMs == d.rideGen && !t.absorbing) {
        Vec3 tp;
        float tq[4];
        ph.poseOf(t.phys, &tp, tq);
        const Vec3 r = quatRot(tq, d.rideRel);
        const Vec3 np{tp.x + r.x, tp.y + r.y, tp.z + r.z};
        if (debrisDt_ > 1e-4f)
            d.rideVel = Vec3{(np.x - d.pos.x) / debrisDt_, (np.y - d.pos.y) / debrisDt_, (np.z - d.pos.z) / debrisDt_};
        d.pos = np;
        quatMul(tq, d.rideQ, d.quat);
        ph.setPose(d.phys, d.pos, d.quat);
        d.bornMs = d.lastMs = nowMs;   // (its own clocks start when it is let go)
        setDebrisInstance(i, d.pos, d.quat);
        return true;
    }
    // THE TREE CAME APART (or went): the hive goes on alone, as fast as it was going, and falls and breaks as a felled body
    d.rideOn = -1;
    ph.setSimulated(d.phys, true);
    ph.setVelocity(d.phys, d.rideVel, Vec3{0, 0, 0});
    d.bornMs = nowMs;
    return false;
}

void World::pumpCorpse(Physics &ph, double nowMs) {
    if (corpseQ_.empty()) return;
    const auto t0 = std::chrono::steady_clock::now();
    int n = 0;
    while (!corpseQ_.empty()) {
        if (n >= kCorpseMinPerFrame &&
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() >= kCorpseBudgetMs)
            break;
        // ...AND NEVER PAST THE LOOSE RING'S SHARE (2026-11-14, the missile's crater: 94 pieces in a frame or two lapped the
        // 64-slot ring and wrote over the fire's freshly built structure -- the fireball vanished): each piece is a loose
        // build, and a frame's loose builds stay under kLooseBuildsPerFrame
        if (n >= 8) break;   // (8: with the dig's falling ground and the fire's own, 16 still lapped it)
        CorpsePiece cp = std::move(corpseQ_.front());
        corpseQ_.pop_front();
        spawnCorpsePiece(ph, cp, nowMs);
        ++n;
    }
    static const bool kProf = std::getenv("V2_KILL_PROF") != nullptr;
    if (kProf)
        std::printf("  corpse   %d piece(s) built in %.2f ms, %zu still queued%c", n,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(),
                    corpseQ_.size(), 10);
}

void World::setDebrisInstance(int slot, const Vec3 &p, const float *q) {
    if (debrisBase_ < 0 || slot < 0 || slot >= kDebrisInstances) return;
    const size_t idx = size_t(debrisBase_ + slot);
    if (idx >= instanceDescs_.size()) return;
    const Debris &d = debris_[slot];
    const bool own = d.blas.valid();
    // AN UNSEEN PIECE IS DRAWN THE WAY A DEAD SLOT IS -- see Debris::unseen.
    if (!d.live || d.unseen || (!own && !d.borrowAs)) {
        debrisCurXf_[size_t(slot)].valid = false;   // not drawn: no motion to carry
        instanceDescs_[idx].instanceMask = 0;
        // THE SAME REASON AS retireDebris, and the same one line. A
        // hidden slot is still parsed by every top-level build, so it
        // may not be left pointing at a structure that has gone -- and
        // `!own && !d.borrowAs` is precisely the case where the piece no
        // longer has one of its own. Unlike the retire path this branch
        // is reached every frame a piece is unseen, so the cost matters:
        // it is one 64-bit store into an array that is about to be
        // uploaded anyway.
        instanceDescs_[idx].accelerationStructure = debrisSafeAs_;
        debrisDirty_ = true;
        return;
    }
    // THE SOLVER'S OWN ROTATION, as a matrix. The piece tumbles freely now
    // -- three axes, not the single tilt the hand-written version had --
    // so there is no yaw to compose and nothing to keep in step: whatever
    // PhysX says the body is doing is what gets drawn.
    float m[9];
    quatMat3(q, m);
    const float ox = d.originOff.x, oy = d.originOff.y, oz = d.originOff.z;
    const float tx = p.x + (m[0] * ox + m[1] * oy + m[2] * oz);
    const float ty = p.y + (m[3] * ox + m[4] * oy + m[5] * oz);
    const float tz = p.z + (m[6] * ox + m[7] * oy + m[8] * oz);
    place(idx, m, tx, ty, tz, kMaskWorld, true, d.halfM[0], d.halfM[1], d.halfM[2]);
    // ...AND THE MOTION IT ACTUALLY HAD, TURN INCLUDED -- see SlotXf. This
    // replaces what place() just wrote, which was the box centre's travel
    // and nothing about the rotation.
    {
        SlotXf &cur = debrisCurXf_[size_t(slot)];
        const SlotXf &was = debrisDrawnXf_[size_t(slot)];
        float3 moved(0.0f, 0.0f, 0.0f), spin(0.0f, 0.0f, 0.0f);
        if (was.valid) {
            moved = float3(tx - was.t[0], ty - was.t[1], tz - was.t[2]);
            spin = rotationSince(was.m, m);
        }
        instanceInfos_[idx].prevOffset = moved;
        instanceInfos_[idx].flap = spin;
        instanceInfos_[idx].flapPad = 0.0f;
        for (int k = 0; k < 9; ++k) cur.m[k] = m[k];
        cur.t[0] = tx;
        cur.t[1] = ty;
        cur.t[2] = tz;
        cur.valid = true;
    }
    instanceDescs_[idx].accelerationStructure = own ? d.blas.as->getGpuAddress() : d.borrowAs;
    instanceInfos_[idx].triOffset = own ? d.triOffset : d.borrowTri;
    // See Debris::matBase -- a corpse keeps the table its model's ids mean
    // something in; anything cut out of the world stays 0 and follows the
    // place.
    instanceInfos_[idx].matBase = d.matBase;
    // A FELLED TREE IS STILL A TREE. KIND_LOOSE tells the device the shades
    // were resolved once and must not be re-rolled per world cell, which is
    // right for a chip cut out of a rock and wrong for a tree that was
    // meshed as scenery -- it would flatten the bark.
    instanceInfos_[idx].kind = d.felled ? KIND_TREE : KIND_LOOSE;
    // ...AND ITS OWN HUE. Every tree carries a few percent of its own,
    // which is what stops nine models over thousands of trees reading as a
    // repeat -- so a felled one has to keep the tint it was standing with,
    // or it changes colour as it goes over.
    instanceInfos_[idx].tint = d.tint;
    // -- ...AND A PIECE OF A CORPSE IS STILL RED WHILE IT FLIES ---------
    //
    // (user 2026-09-14: "when hitting life, it turns an emmisive red ...
    // when killing life, the life breaks apart into multiple pieces".)
    //
    // v1 IS EXPLICIT THAT THESE TWO OVERLAP, and it got there the same way:
    // "the chunks should play AS the red animation plays ... the chunks
    // should get the red emissive voxels". Its first cut shattered the body
    // when the flash ENDED, so the animal stayed whole for the whole half
    // second and burst into ordinary grey pieces afterwards -- the two
    // never shared a frame.
    //
    // Here the animal's own instance goes dark on the frame it dies -- it
    // is retired from its population -- so without this the flash is
    // something you can only see on a blow that does NOT kill. The pieces
    // carry it instead, on the same clock and the same fade, which is both
    // v1's picture and the only place left to put it.
    // (NOT A MEAT PIECE -- user 2026-11-10: "when the meat chunks sink into the floor, they change its material": it is
    //  born with no flash (spawnCorpsePiece), and its sink -- retireMeatOlderThan -- borrows the corpse branch through
    //  hurtT0, which put this red tint over it the moment it began to sink. Meat keeps its own colours to the end)
    instanceInfos_[idx].hurt = d.meat ? 0.0f : corpseFade(d.hurtT0, lastDebrisMs_);
    debrisDirty_ = true;
}

int World::testHitFelled(Physics &ph, double nowMs, int radiusVox) {
    int best = -1;
    for (int i = 0; i < kDebrisInstances; ++i) {
        const Debris &q = debris_[i];
        if (!q.live || !q.felled || q.absorbing || q.unseen || q.vox.empty()) continue;
        if (best < 0 || q.bornMs > debris_[best].bornMs) best = i;
    }
    if (best < 0) return -1;
    const Debris &d = debris_[best];
    int hx = -1, hy = -1, hz = -1;
    long bestD = LONG_MAX;
    for (int y = d.vsy / 4; y < mini(d.vsy, d.vsy / 4 + 30) && hx < 0; ++y)
        for (int z = 0; z < d.vsz; ++z)
            for (int x = 0; x < d.vsx; ++x) {
                if (d.vox[size_t(x) + size_t(z) * size_t(d.vsx) +
                          size_t(y) * size_t(d.vsx) * size_t(d.vsz)] == mat::AIR)
                    continue;
                const long dx = x - d.vsx / 2, dz = z - d.vsz / 2;
                if (dx * dx + dz * dz < bestD) { bestD = dx * dx + dz * dz; hx = x; hy = y; hz = z; }
            }
    if (hx < 0) return -1;
    DebrisHit h;
    h.slot = best;
    h.vox[0] = hx;
    h.vox[1] = hy;
    h.vox[2] = hz;
    h.takes = d.takesAs;
    return carveDebris(ph, h, radiusVox, nowMs) ? best : -1;
}

void World::felledCensus(Physics &ph, double nowMs, float x, float z, float r, std::string *out) const {
    int whole = 0, pieces = 0, unseen = 0, other = 0;
    std::string wholes;
    for (int i = 0; i < kDebrisInstances; ++i) {
        const Debris &d = debris_[i];
        if (!d.live) continue;
        Vec3 p = d.pos;
        float q[4];
        if (d.phys >= 0) ph.poseOf(d.phys, &p, q);
        const float dx = p.x - x, dz = p.z - z;
        if (dx * dx + dz * dz > r * r) continue;
        if (d.unseen) ++unseen;
        else if (d.loot) ++pieces;
        else if (d.felled) {
            ++whole;
            char b[160];
            // DRAWN is the instance as it will be uploaded: a body with no
            // mesh yet (a big fell's worker still has it) is drawn by nothing
            const size_t di = size_t(debrisBase_ + i);
            const bool drawn = debrisBase_ >= 0 && di < instanceDescs_.size() && instanceDescs_[di].instanceMask &&
                               (d.blas.valid() || d.borrowAs);
            std::snprintf(b, sizeof(b), " [slot %d, %d vox, age %.1f s%s%s%s, %s, tilt %d]", i, d.voxels,
                          (nowMs - d.bornMs) / 1000.0, d.noBreak ? ", noBreak" : "",
                          i == shatterParent_ ? ", PARENT" : "", i == shatterRetire_ ? ", RETIRING" : "",
                          drawn ? "DRAWN" : "NOT DRAWN", d.tilt);
            wholes += b;
        } else ++other;
    }
    int standNear = 0, standFar = 0;
    long standTris = -2;   // the standing slot's own mesh: -1 the pristine model
    for (const auto &kv : chunks_)
        for (const Solid &sl : kv.second.solids) {
            if (sl.decorSlot < 0 || size_t(sl.decorSlot) >= kv.second.decorDesc.size()) continue;
            if (kv.second.decorDesc[size_t(sl.decorSlot)].instanceMask == 0 || sl.modelKind != 0) continue;
            const float dx = sl.cx - x, dz = sl.cz - z;
            if (dx * dx + dz * dz < 1.5f * 1.5f) {
                ++standNear;
                const auto dit = damaged_.find({sl.ownerChunk, int(sl.decorSlot)});
                standTris = dit != damaged_.end() ? long(dit->second.tris) : -1;
            }
        }
    const int ccx = floorDiv(int(floorf(x / VOXEL_M)), CHUNK_VOX), ccz = floorDiv(int(floorf(z / VOXEL_M)), CHUNK_VOX);
    char buf[320];
    std::snprintf(buf, sizeof(buf), "whole %d, pieces %d, unseen %d, other %d; STANDING tree instances on the "
                  "spot %d, %ld tris (far chunk resident: %s, %d placements); parent %d retiring %d",
                  whole, pieces, unseen, other, standNear, standTris, "no", standFar,
                  shatterParent_, shatterRetire_);
    *out = std::string(buf) + wholes;
}

void World::applyThaws(Physics &ph) {
    if (thawQueue_.empty()) return;
    // -- EVERY WINDOW OVER THE CHANGE GOES, WHOEVER HOLDS IT ------------
    //
    // A window is a static actor and every static holds up everything, so
    // it is not enough to re-cut the windows of the bodies NEAR a dig: a
    // neighbour's window reaching over the hole still has the old ground in
    // it, and a thawed piece landed straight back on that -- measured, the
    // first version of this failed --fell-test's thaw arm in all three
    // woods with the piece "frozen again" at the height it started. So any
    // window whose box meets a change is struck off the join list and let
    // go by every holder, near or far; each re-cuts on its next pass (a
    // frozen piece needs none until it thaws).
    const float cubeHalf = 0.5f * float(kWindowCells) * VOXEL_M;
    for (int i = 0; i < kDebrisInstances; ++i) {
        Debris &d = debris_[i];
        if (!d.live || d.unseen || d.absorbing || d.window < 0) continue;
        const bool box = d.winHi.x > d.winLo.x;
        const Vec3 lo = box ? d.winLo
                            : Vec3{d.winCentre.x - cubeHalf, d.winCentre.y - cubeHalf,
                                   d.winCentre.z - cubeHalf};
        const Vec3 hi = box ? d.winHi
                            : Vec3{d.winCentre.x + cubeHalf, d.winCentre.y + cubeHalf,
                                   d.winCentre.z + cubeHalf};
        for (const ThawAt &t : thawQueue_) {
            if (!t.world || d.bornMs > t.t0) continue;   // nothing stale, or cut since
            const float cx = maxf(lo.x, minf(t.at.x, hi.x)) - t.at.x;
            const float cy = maxf(lo.y, minf(t.at.y, hi.y)) - t.at.y;
            const float cz = maxf(lo.z, minf(t.at.z, hi.z)) - t.at.z;
            if (cx * cx + cy * cy + cz * cz > t.r * t.r) continue;
            // -- GONE AT ONCE, BUT NOBODY IS WOKEN BY IT ----------------
            //
            // (user 2026-09-24: "in the arcade mode, when shooting, the
            //  chunks that are on the floor from the bullet impact, are
            //  flickering. they flicker everytime the player shoots.")
            //
            // A window's box reaches 1.6 m past its piece, so "the window
            // meets the change" is true of every piece in a pile a round
            // lands beside. Removing a static wakes whatever rests on it
            // (PhysX's wakeOnLostTouch), and this also woke each of them by
            // hand -- then the re-cut is budgeted at kWinRebuildsPerFrame,
            // so all but two spent a step or more AWAKE WITH NO FLOOR:
            // dropped through where it had been and shoved back out when
            // the window came. Up to 99 mm on one shot (--chip-hold-test),
            // on every trigger pull, and that pop is the flicker.
            //
            // A SLEEPING BODY WITH NO FLOOR DOES NOT FALL -- it is not
            // simulated at all -- so dropping the window quietly is enough
            // to hold the pile still until its turn to be re-floored comes.
            // What the change really reaches is woken in the second loop
            // and re-floored this same pass (Debris::winNow).
            //
            // KEEPING THE STALE WINDOW UP INSTEAD WAS TRIED AND IS WRONG:
            // every static holds up every body, so a neighbour's stale copy
            // kept the old ground under a thawed piece and it hung over the
            // hole (--fell-test's thaw arm) -- the reason this drops them
            // all in the first place.
            winShared_.erase(d.window);
            dropWindow(ph, d.window, /*wakeTouching=*/false);
            d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};
            d.winCentre = Vec3{d.pos.x + 1e4f, d.pos.y, d.pos.z};
            break;
        }
    }
    for (int i = 0; i < kDebrisInstances; ++i) {
        Debris &d = debris_[i];
        if (!d.live || d.unseen || d.absorbing) continue;
        const float ext = maxf(d.halfM[0], maxf(d.halfM[1], d.halfM[2]));
        for (const ThawAt &t : thawQueue_) {
            const float dx = d.pos.x - t.at.x, dy = d.pos.y - t.at.y, dz = d.pos.z - t.at.z;
            // A FROZEN PIECE TAKES THE WHOLE PAD, A LOOSE ONE ONLY THE
            // CHANGE. The pad is "a stack's worth above what changed", and
            // it is there for the frozen: a kinematic piece is never woken
            // by the solver, so one frozen on top of another has to be told.
            // A piece that is merely asleep is not in that position -- if
            // anything under it moves, PhysX wakes it with its island -- so
            // it is woken only when the change touches it. Waking the whole
            // pile every round was the arcade's flicker (see applyThaws'
            // first loop).
            const float rr = (d.frozen ? t.r : t.r - kThawPadM + kWakePadM) + ext;
            if (dx * dx + dy * dy + dz * dz > rr * rr) continue;
            if (d.bornMs > t.t0 && !d.frozen) continue;   // already cut from the new world
            if (d.frozen) {
                ph.setKinematic(d.phys, false);   // and wakes it
                d.frozen = false;
                --frozenNow_;
                ++thawedTotal_;
            }
            d.stillT0 = -1.0;
            // ...AND RE-FLOORED THIS PASS, past the budget: it is awake,
            // so a pass without a window is a pass spent falling.
            d.winNow = true;
            // A THAW THAT FROZE NOTHING STILL WAKES WHAT IS NEAR: a sleeping
            // body over a change is as stuck as a frozen one. Its window was
            // already dealt with above if the change was to the world.
            // (A frozen piece carries no window maintenance while frozen, so
            // one without a window is simply re-cut on its next pass.)
            ph.wake(d.phys);
            break;
        }
    }
    thawQueue_.clear();
}

// THE WINDOWS OVER A CHANGED BOX GO STALE (see the .h). A shared one is aged out at once, so shareWindow passes it by;
// every live body whose window reaches into the box is made to look outside its window (empty bounds, a far centre), so
// updateDebris cuts it a new one on its next turn -- and dropping the old one, last holder out, takes the snapshot out
// of the scene (waking what touched it). A window is a STATIC in the scene: it holds up every body, not just its holder.
// applyThaws' first loop, but for EVERY holder -- not only the bodies born before the change: a house's collapse makes its
// bodies (the lookout, its stubs, its barrel and bench) in the same call that changes it, each cutting a window from the
// house as it stood a moment before, and a piece joining a shared window is born after the cut it joins.
void World::staleWindowsIn(Physics &ph, const Vec3 &lo, const Vec3 &hi) {
    const auto meets = [&](const Vec3 &a, const Vec3 &b) {
        return a.x <= hi.x && b.x >= lo.x && a.y <= hi.y && b.y >= lo.y && a.z <= hi.z && b.z >= lo.z;
    };
    const float cubeHalf = 0.5f * float(kWindowCells) * VOXEL_M;   // (a cube window round its centre -- applyThaws)
    int bodies = 0;
    for (int i = 0; i < kDebrisInstances; ++i) {
        Debris &d = debris_[i];
        if (!d.live || d.absorbing || d.window < 0) continue;
        const bool boxed = d.winHi.x > d.winLo.x;
        const bool inBox = boxed ? meets(d.winLo, d.winHi)
                                 : meets(Vec3{d.winCentre.x - cubeHalf, d.winCentre.y - cubeHalf, d.winCentre.z - cubeHalf},
                                         Vec3{d.winCentre.x + cubeHalf, d.winCentre.y + cubeHalf, d.winCentre.z + cubeHalf});
        if (!inBox) continue;
        winShared_.erase(d.window);   // (joined by nobody from here on)
        dropWindow(ph, d.window, /*wakeTouching=*/false);
        d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};
        d.winCentre = Vec3{d.pos.x + 1e4f, d.pos.y, d.pos.z};
        d.winNow = true;   // (re-floored on its next pass, past the budget)
        ++bodies;
    }
    // ...and everything over it woken (a frozen piece thawed), as any change to the world does
    thawAt(Vec3{0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)},
           0.5f * std::sqrt((hi.x - lo.x) * (hi.x - lo.x) + (hi.y - lo.y) * (hi.y - lo.y) + (hi.z - lo.z) * (hi.z - lo.z)),
           /*world=*/true);
    if (bodies > 0) {
        static int said = 0;
        if (said++ < 30)
            std::printf("  window   a building changed: %d body(ies) let go of the window(s) over it, re-cut from it as it is now%c",
                        bodies, 10);
    }
}

bool World::shareWindow(Physics &ph, int slot, double nowMs, bool mayBuild) {
    Debris &d = debris_[slot];
    Vec3 lo{0, 0, 0}, hi{0, 0, 0};
    if (!ph.boundsOf(d.phys, &lo, &hi)) {
        const float r = sqrtf(d.halfM[0] * d.halfM[0] + d.halfM[1] * d.halfM[1] +
                              d.halfM[2] * d.halfM[2]);
        lo = Vec3{d.pos.x - r, d.pos.y - r, d.pos.z - r};
        hi = Vec3{d.pos.x + r, d.pos.y + r, d.pos.z + r};
    }
    for (auto &kv : winShared_) {
        const SharedWin &s = kv.second;
        if (nowMs - s.bornMs > kWinShareAgeMs) continue;
        if (lo.x < s.lo.x || lo.y < s.lo.y || lo.z < s.lo.z || hi.x > s.hi.x ||
            hi.y > s.hi.y || hi.z > s.hi.z)
            continue;
        if (d.window != kv.first) {
            ++winRefs_[kv.first];
            dropWindow(ph, d.window);   // a different actor: see the test
            d.window = kv.first;
            d.winNow = false;
        }
        d.winLo = s.lo;
        d.winHi = s.hi;
        d.winCentre = d.pos;
        ++winSharedJoined_;
        return true;
    }
    if (!mayBuild) return false;
    // -- A CUT THAT FOUND NOTHING IS STILL A CUT --------------------------
    //
    // (user 2026-09-27: "the hitching seems to happen when hitting the big
    //  trees with the axe".) A 72 m tree hung up in its neighbours breaks
    // 40-70 m in the air, and a piece that high has no ground in reach
    // (kWinGroundReachM): the cut comes back empty. It used to cost the
    // frame's budget only when it SUCCEEDED, so ~95 falling pieces each
    // cut an empty 0.75 ms window on every frame of their fall -- 70 ms
    // frames for two seconds, measured. Now an attempt spends the budget
    // and a failed piece waits kWinRetryMs, so the same few slots cannot
    // take the budget every frame while the rest wait behind them.
    if (nowMs < d.winRetryMs) return false;
    // ...AND ONE EMPTY CUT PER CELL PER FRAME: the reveal asks for all 880
    // pieces at once, and every piece in a cell that came back empty
    // would find the same nothing.
    const float c = kWinShareCellM;
    const long long cellKey = (long long)(std::floor(d.pos.x / c)) * 73856093LL ^
                              (long long)(std::floor(d.pos.y / c)) * 19349663LL ^
                              (long long)(std::floor(d.pos.z / c)) * 83492791LL;
    if (winFailAtMs_ != nowMs) {
        winFailAtMs_ = nowMs;
        winFailCells_.clear();
    }
    for (const long long k : winFailCells_)
        if (k == cellKey) {
            d.winRetryMs = nowMs + kWinRetryMs;
            return false;
        }
    ++winSharedTried_;
    // THE CELL THE PIECE IS IN, grown to hold the piece, plus the pad on
    // every side -- so a neighbour up to kStaticPadM outside the cell is
    // still inside the window, and joins it rather than cutting another.
    Vec3 wlo{std::floor(d.pos.x / c) * c, std::floor(d.pos.y / c) * c,
             std::floor(d.pos.z / c) * c};
    Vec3 whi{wlo.x + c, wlo.y + c, wlo.z + c};
    wlo = Vec3{minf(wlo.x, lo.x) - kStaticPadM, minf(wlo.y, lo.y) - kStaticPadM,
               minf(wlo.z, lo.z) - kStaticPadM};
    whi = Vec3{maxf(whi.x, hi.x) + kStaticPadM, maxf(whi.y, hi.y) + kStaticPadM,
               maxf(whi.z, hi.z) + kStaticPadM};
    // NOT skipTrees: a piece must still meet the standing wood. AND DOWN
    // TO THE GROUND -- pieces are shown wherever the tree's wood is, which
    // for an oak lying on its crown is well up in the air.
    const int w = buildSolidWindow(ph, wlo, whi, /*skipTrees=*/false,
                                   /*reachGround=*/true, &wlo, /*skipStumps=*/true);
    if (w < 0) {
        d.winRetryMs = nowMs + kWinRetryMs;
        winFailCells_.push_back(cellKey);
        return false;
    }
    winShared_[w] = SharedWin{wlo, whi, nowMs};
    winRefs_[w] = 1;
    dropWindow(ph, d.window);
    d.window = w;
    d.winNow = false;
    d.winLo = wlo;
    d.winHi = whi;
    d.winCentre = d.pos;
    ++winSharedBuilt_;
    return true;
}

void World::retireDebris(Physics &ph, int slot) {
    Debris &d = debris_[slot];
    d.borrowAs = 0;
    d.borrowTri = TriPool::kInvalid;
    d.tint = float3(1.0f, 1.0f, 1.0f);
    d.felled = false;
    d.scenery = false;
    // -- ...AND NEITHER MAY THESE THREE ------------------------------
    //
    // STATE THAT BELONGS TO THE LAST OCCUPANT AND MUST NOT OUTLIVE IT --
    // the same class of bug as the corpse's hurtT0, which spawnPiece has a
    // long note about: eight slots carried a stale flash from the last
    // rabbit and the next chip of stone cut in one of them was retired at
    // 500 ms, which looked like a completely different feature.
    //
    // `loot` waives kAbsorbSize and `lifeMs` overrides the kind's lifetime,
    // and neither is cleared by the two spawn paths: makeLooseBody assigns
    // a fresh `Debris{}` and is safe, but spawnPiece sets fields one at a
    // time -- so a slot that had held a piece of a felled tree would hand
    // the next chip of rock a half-hour life and a size exemption, and a
    // slot that had held a level chip would hand it kLevelChipLifeMs.
    // Clearing them at the one door every slot leaves by is what makes that
    // impossible rather than merely unlikely.
    d.loot = false;
    d.noBreak = false;
    // ...AND WHAT THE VOXEL MEMORY TAKES IT AS (2026-10-13): a dirt chip born in the slot a kill's meat had just left
    // was taken as meat (V2_VOXMEM_LOG caught the same leak with a web's silk)
    d.meat = false;
    d.wheat = false;
    d.asFoliage = false;
    d.asString = false;
    // ...and the piece size with them, or a slot that had held a felled
    // oak would break the next chip of rock into the oak's chunks.
    d.chunkVox = 0;
    d.breakNow = false;
    // ...AND THE BREAK CLOCK'S OWN TWO. A slot that had held a severed
    // hillside would otherwise hand the next chip of rock a 5 s break and
    // a size that is not its own -- the same class of bug the note above
    // is about, and the reason these are cleared at the one door rather
    // than at every birth. See Debris::severed.
    d.severed = false;
    d.sleepy = false;
    d.voxSolid = 0;
    d.absorbNow = false;
    d.lifeMs = -1.0;
    d.calmT0 = -1e9;
    d.fellPeak = 0.0f;
    d.hitT0 = -1e9;
    d.topples = false;   // see Debris::topples
    d.tipArmed = false;
    d.srcSlot = -1;
    d.winNow = false;   // see applyThaws
    // ...AND THE CORPSE'S TWO (the same class of bug once more): a sunk
    // piece's sink clock retired the next corpse piece in this slot on its
    // first frame. See the note where a corpse piece is born.
    d.sinkT0 = -1e9;
    d.restT0 = -1e9;
    // Structure and triangles both go back, once the device is done with
    // them -- a chunk that vanished this frame was still being drawn last
    // frame. See retireLoose.
    retireLoose(std::move(d.blas), d.triOffset, d.tris);
    d.triOffset = TriPool::kInvalid;
    d.tris = 0;
    // A COUPLE OF MEGABYTES ON A PINE -- the whole model box, most of it
    // air -- and a slot is reused the moment the next thing falls, so this
    // is the one place it has to go back.
    d.vox.clear();
    d.vox.shrink_to_fit();
    d.voxIx.reset();
    d.voxIxOf = nullptr;
    d.vsx = d.vsy = d.vsz = 0;
    d.boxes.clear();
    d.takesAs = kDebrisStone;
    if (d.phys >= 0) ph.releaseBody(d.phys);
    d.phys = -1;
    // ...and the stone that was standing by for it -- which may be shared
    // with the rest of its tree, see dropWindow.
    dropWindow(ph, d.window);
    d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};
    d.sharesWin = false;   // spawnPiece sets fields one at a time
    d.winRetryMs = -1e18;
    // ...AND WHATEVER WAS RESTING ON IT MAY NOT STAY FROZEN -- see thawNear.
    if (d.frozen || d.loot) thawAt(d.pos, maxf(d.halfM[0], maxf(d.halfM[1], d.halfM[2])));
    if (d.frozen) --frozenNow_;
    d.frozen = false;
    d.stillT0 = -1.0;
    d.leanStuckS = 0.0f;
    d.leanW = 0.0f;
    d.leanTurned = false;
    // ...AND THE NEXT OCCUPANT DID NOT MOVE FROM HERE -- see SlotXf.
    debrisCurXf_[size_t(slot)].valid = false;
    debrisDrawnXf_[size_t(slot)].valid = false;
    d.live = false;
    d.absorbing = false;
    if (debrisBase_ >= 0 && size_t(debrisBase_ + slot) < instanceDescs_.size()) {
        RtInstanceDesc &di = instanceDescs_[size_t(debrisBase_ + slot)];
        di.instanceMask = 0;
        // -- ...AND BACK TO A STRUCTURE THAT STILL EXISTS -------------
        //
        // (user 2026-09-21: "when killing a peice of life my game
        //  crashes", DXGI_ERROR_DEVICE_REMOVED.)
        //
        // MASKING A SLOT OFF IS NOT ENOUGH, and the note over the band's
        // reservation says why in its own words: "a slot with mask 0 is
        // never traversed, but the address still has to be valid for the
        // build". This left the address pointing at the piece's OWN
        // structure, which retireLoose then frees -- so from the next
        // sweep onward the top-level build was being handed a dangling
        // pointer once per retired slot.
        //
        // IT IS A MALFORMED COMMAND, NOT A BAD READ, which is exactly
        // what the device said: DRED reported 0x887A0007 DEVICE_RESET
        // with NO page fault and no faulting address. A freed buffer is
        // usually still mapped, so nothing faults -- the builder simply
        // parses rubbish where a structure header should be. That is
        // also why it was intermittent and why it hit hardest while
        // killing things: retiring is what debris does constantly.
        di.accelerationStructure = debrisSafeAs_;
    }
    debrisDirty_ = true;
}

// THE TOOL'S SHADOW IN THE BODY'S FIST (user 2026-10-13: "the hand held objects/hand does not match the shadow ...
// make the shadows correctly in relation to the players body. when it comes to the hand, leave it out of the
// shadow"): in first person the drawn tool is bolted to the CAMERA, so its shadow fell in front of the body, cut off
// from it. The shader's shadow rays no longer see MASK_HELD (traceOccluded), and this copy -- posed in the body's
// right fist by app_frame's heldInFist -- casts it instead: kMaskShadow, as the first-person body's own pieces, in
// the body's spare flyer slot (15 parts and a spare). The empty hand has no copy: the body's own arm is the arm.
// Set by app_frame before each setHeldInstance; file scope so a live reload could add it.
float gHeldFistM[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
float gHeldFistT[3] = {0, 0, 0};
bool gHeldFistOn = false;
static bool gHeldFistWas = false;

void World::setHeldInstance(int model, const float *m, float tx, float ty, float tz, bool show, bool inWorld) {
    if (held_.empty() || !tlas_ || instanceDescs_.empty()) return;
    // (FIRST PERSON'S OAR IN THE CANOE, as the body's fist holds it -- app_frame.cpp oarAimed, gOarWorldSeq: a pose made
    //  this frame, drawn in the world in place of the camera's)
    static unsigned oarSeen = 0;
    if (!inWorld && show && ::gOarWorldSeq != oarSeen) {
        oarSeen = ::gOarWorldSeq;
        m = ::gOarWorldM, tx = ::gOarWorldT[0], ty = ::gOarWorldT[1], tz = ::gOarWorldT[2];
        inWorld = true;
    }
    if (model < 0 || model >= int(held_.size())) show = false;
    {
        const bool on = gHeldFistOn && show && !inWorld;
        const int fs = kPlayerBodySlot0 + kPlayerBodySlots - 1;
        const size_t fi = size_t(flyerBase_ + fs);
        if ((on || gHeldFistWas) && flyerBase_ >= 0 && fs < kFlyerInstances && fi < instanceDescs_.size()) {
            const size_t fm = size_t(model >= 0 && model < int(held_.size()) ? model : 0);
            place(fi, gHeldFistM, gHeldFistT[0], gHeldFistT[1], gHeldFistT[2], kMaskShadow, on,
                  0.5f * float(held_[fm].sx), 0.5f * float(held_[fm].sy), 0.5f * float(held_[fm].sz));
            instanceDescs_[fi].accelerationStructure = held_[fm].blas.as->getGpuAddress();
            instanceInfos_[fi].triOffset = held_[fm].tri;
            instanceInfos_[fi].matBase = held_[fm].matBase;
            instanceInfos_[fi].flap = float3(0.0f, 0.0f, 0.0f);
            instanceInfos_[fi].flapPad = 0.0f;
            instanceInfos_[fi].treeFlags = 0u;
            flyerModel_[size_t(fs)] = int16_t(-1);   // not a flyers_ model: nothing may hit-test it as one
            flyerR_[size_t(fs)] = 0.0f;
            flyerMid_[size_t(fs)] = Vec3{0, 0, 0};
            flyerHalf_[size_t(fs)] = Vec3{0, 0, 0};
            flyersDirty_ = true;   // (app_frame flushes the band again after this)
        }
        gHeldFistWas = on;
    }

    // NO MOTION TRACKED FOR THE TOOL, and that is not an omission: it is
    // bolted to the camera, so its world point moves with the eye while its
    // PIXEL does not move at all. The tracer says so where it writes the
    // guide -- a held primary gets a zero motion vector outright -- and
    // leaving prevOffset at zero here means the two agree instead of one
    // quietly computing a number the other throws away.
    // ...EXCEPT IN THE FIST (inWorld, F5): there it is a thing in the world that moves with the body, so it is
    // tracked like a shaft -- at its box's middle -- and seen by the world's rays, not the camera's held trace.
    const bool kindChanged = inWorld != heldInWorld_;
    heldInWorld_ = inWorld;
    const size_t mi = size_t(model >= 0 && model < int(held_.size()) ? model : 0);
    if (inWorld)
        place(0, m, tx, ty, tz, kMaskWorld, show, 0.5f * float(held_[mi].sx), 0.5f * float(held_[mi].sy),
              0.5f * float(held_[mi].sz));
    else
        place(0, m, tx, ty, tz, kMaskHeld, show, 0.0f, 0.0f, 0.0f, /*track*/ false);
    instanceInfos_[0].kind = inWorld ? KIND_FLYER : KIND_HELD;
    if (inWorld || kindChanged)   // (the motion, every frame it is in the world; the kind, when it changes)
        ctx_->updateBuffer(instanceInfo_.get(), &instanceInfos_[0], 0, sizeof(V6Instance));
    RtInstanceDesc &inst = instanceDescs_[0];
    // WHICH MODEL IS IN THE SLOT, AND WHY AN UPDATE MAY CHANGE IT. A
    // top-level update is allowed to rewrite the instance descriptors; what
    // it may not change is how MANY there are. So swapping tools -- and the
    // bow stepping through its draw frames -- is the same 64-byte write as
    // moving the tool, and costs the same refit. The instance's triOffset
    // lives in a separate buffer that the structure never reads, so it is
    // updated alongside rather than through the build.
    // -- THE ATTRIBUTES FOLLOW THE MODEL, NOT THE VISIBILITY ------------
    //
    // (user 2026-09-20: "the green steak voxels appear during the eating
    //  animation".)
    //
    // THIS WAS GATED ON `show` AND THE BLAS BELOW IS NOT. So on any frame
    // where the model changed while show was false, the acceleration
    // structure became the new bite frame while triOffset still pointed at
    // the PREVIOUS frame's slice of the triangle pool -- the geometry of
    // one model wearing another model's material ids. A steak read out of
    // whatever sits at that offset, which is where the green came from.
    //
    // It is a one-frame window, which is exactly why it showed as a flash
    // DURING the animation and never on a steak standing still in the hand.
    //
    // Updating a hidden instance's attributes costs one 64-byte write and
    // is harmless: nothing reads them while the mask is off, and they are
    // correct the moment it comes back on.
    // -- ...OR WHENEVER THE INSTANCE AND THE MODEL DISAGREE -----------
    //
    // (user 2026-09-21: "the hand held wheat is still turning light blue
    //  where the red voxel is", the fourth time.)
    //
    // THIS FIRED ONLY ON A MODEL CHANGE and that is one of the two ways
    // the hand ended up reading the wood's table. assignModelTables runs
    // AFTER the first rebuildTlas and after the kit loads, so at the
    // moment the held slot was first pushed every matBase in held_ was
    // still 0 -- and the startup tool never "changes", so the write that
    // would have corrected it never happened. The hand kept a zero base
    // for the whole session unless you happened to scroll.
    //
    // Asking whether the INSTANCE matches the MODEL covers that, the
    // swap, and a rebuild that pushed a base from before the tables
    // existed -- one comparison a frame against a value already in hand,
    // and the upload still happens only when something actually moved.
    const bool heldStale =
        model >= 0 && model < int(held_.size()) &&
        (instanceInfos_[0].matBase != held_[size_t(model)].matBase ||
         instanceInfos_[0].triOffset != held_[size_t(model)].tri);
    if (model >= 0 && model < int(held_.size()) && (model != heldModel_ || heldStale)) {
        // WHAT THE HAND JUST SWAPPED TO. V2_HELD_PROBE=1 prints every
        // change of held model with the palette table it resolves its
        // colours against -- which is the one question "a voxel went grey"
        // asks: a table of 0, or one that was never uploaded, renders flat
        // mid-grey (see uploadMaterials).
        if (std::getenv("V2_HELD_PROBE"))
            std::printf("[held] model %d -> %d   matBase %u   tri %u\n", heldModel_, model,
                        held_[size_t(model)].matBase, held_[size_t(model)].tri);
        heldModel_ = model;
        instanceInfos_[0].triOffset = held_[size_t(model)].tri;
        instanceInfos_[0].matBase = held_[size_t(model)].matBase;
        ctx_->updateBuffer(instanceInfo_.get(), &instanceInfos_[0], 0, sizeof(V6Instance));
    }
    inst.accelerationStructure =
        held_[size_t(model >= 0 && model < int(held_.size()) ? model : 0)]
            .blas.as->getGpuAddress();
    ctx_->updateBuffer(instanceDescBuf_.get(), &inst, 0, sizeof(RtInstanceDesc));
}

void World::setArrowInstance(int slot, int model, const float *m, float tx, float ty, float tz,
                          bool show, bool fresh) {
    if (held_.empty() || !tlas_ || slot < 0 || slot >= kArrowInstances) return;
    const size_t idx = size_t(1 + slot);
    if (idx >= instanceDescs_.size()) return;
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const size_t mi = size_t(model >= 0 && model < int(held_.size()) ? model : 0);

    // Voxels, like the dropped tools above and for the same reason: a shaft
    // is a held-item mesh with VOXEL_M in its transform.
    place(idx, m ? m : kI, tx, ty, tz, kMaskWorld, show && m, 0.5f * float(held_[mi].sx),
          0.5f * float(held_[mi].sy), 0.5f * float(held_[mi].sz), /*track=*/!fresh);
    RtInstanceDesc &inst = instanceDescs_[idx];
    if (model >= 0 && model < int(held_.size()))
        inst.accelerationStructure = held_[mi].blas.as->getGpuAddress();

    // THE INFO RECORD GOES UP EVERY FRAME THE SHAFT IS IN THE AIR, not only
    // when the model changes. It used to be written on a triOffset change
    // alone, which was true while the record held nothing that moved -- a
    // shaft keeps one model for its whole flight, so that test was false on
    // every frame of it and the motion vector place() just worked out would
    // never have reached the GPU.
    instanceInfos_[idx].triOffset = held_[mi].tri;
    instanceInfos_[idx].matBase = held_[mi].matBase;
    ctx_->updateBuffer(instanceInfo_.get(), &instanceInfos_[idx], idx * sizeof(V6Instance),
                       sizeof(V6Instance));
    ctx_->updateBuffer(instanceDescBuf_.get(), &inst, idx * sizeof(RtInstanceDesc),
                       sizeof(RtInstanceDesc));
}

void World::setOffHandInstance(int model, const float *m, float tx, float ty, float tz, bool show) {
    if (held_.empty() || !tlas_ || offHandIdx_ < 0 || size_t(offHandIdx_) >= instanceDescs_.size()) return;
    const size_t idx = size_t(offHandIdx_);
    if (model < 0 || model >= int(held_.size())) show = false;
    const size_t mi = size_t(model >= 0 && model < int(held_.size()) ? model : 0);
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    place(idx, m ? m : kI, tx, ty, tz, kMaskHeld, show && m, 0.5f * float(held_[mi].sx), 0.5f * float(held_[mi].sy),
          0.5f * float(held_[mi].sz));
    RtInstanceDesc &inst = instanceDescs_[idx];
    inst.accelerationStructure = held_[mi].blas.as->getGpuAddress();
    // the info record every frame: place() just wrote this frame's motion into it (see setArrowInstance)
    instanceInfos_[idx].triOffset = held_[mi].tri;
    instanceInfos_[idx].matBase = held_[mi].matBase;
    ctx_->updateBuffer(instanceInfo_.get(), &instanceInfos_[idx], idx * sizeof(V6Instance), sizeof(V6Instance));
    ctx_->updateBuffer(instanceDescBuf_.get(), &inst, idx * sizeof(RtInstanceDesc), sizeof(RtInstanceDesc));
}

void World::setLinePieceInstance(int slot, int model, const float *m, float tx, float ty, float tz, bool show,
                                 bool inWorld) {
    if (held_.empty() || !tlas_ || linePieceIdx_ < 0 || slot < 0 || slot >= kLinePieceInstances) return;
    const size_t idx = size_t(linePieceIdx_ + slot);
    if (idx >= instanceDescs_.size()) return;
    if (model < 0 || model >= int(held_.size())) show = false;
    const size_t mi = size_t(model >= 0 && model < int(held_.size()) ? model : 0);
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    place(idx, m ? m : kI, tx, ty, tz, inWorld ? kMaskWorld : kMaskHeld, show && m, 0.5f * float(held_[mi].sx),
          0.5f * float(held_[mi].sy), 0.5f * float(held_[mi].sz));
    RtInstanceDesc &inst = instanceDescs_[idx];
    inst.accelerationStructure = held_[mi].blas.as->getGpuAddress();
    // the info record every frame: place() just wrote this frame's motion into it (see setArrowInstance)
    instanceInfos_[idx].triOffset = held_[mi].tri;
    instanceInfos_[idx].matBase = held_[mi].matBase;
    // (sent up by flushLinePieces, the whole band in two writes -- a cast is a few hundred of these)
}

void World::flushLinePieces(int n) {
    if (held_.empty() || !tlas_ || linePieceIdx_ < 0 || n <= 0) return;
    n = std::min(n, kLinePieceInstances);
    const size_t idx = size_t(linePieceIdx_);
    if (idx + size_t(n) > instanceDescs_.size() || idx + size_t(n) > instanceInfos_.size()) return;
    ctx_->updateBuffer(instanceInfo_.get(), &instanceInfos_[idx], idx * sizeof(V6Instance), size_t(n) * sizeof(V6Instance));
    ctx_->updateBuffer(instanceDescBuf_.get(), &instanceDescs_[idx], idx * sizeof(RtInstanceDesc),
                       size_t(n) * sizeof(RtInstanceDesc));
}

void World::refitTlas() {
    flushFlyerInstancesNow();   // (the band's one upload a frame -- see flushFlyerInstances)
    // A REBUILD ASKED FOR THIS FRAME IS DONE HERE, after every band has
    // been published -- and it uploads all of them, so there is nothing
    // left for a refit to do. See rebuildTlas.
    // -- ...AND ONE IS TAKEN ANYWAY AFTER ~4 s OF REFITS ALONE (user 2026-10-07: "my
    //    fps also goes down when inside the settings menus") ----------------------
    // A refit keeps the tree the last build made and only moves its boxes. While
    // you walk, chunks stream and the tree is rebuilt every few seconds. Standing
    // still -- in a menu, most of all -- nothing asks, the birds and butterflies
    // fly on, and their leaves' boxes stretch from where the build put them to
    // wherever they are now, until every ray wades through them. Measured standing
    // at the pine spot, 4,800 frames, menu closed: camera 8.5 -> 12.8 ms and the fog
    // 1.1 -> 1.8 ms, DLSS-RR flat. A rebuild is ~2 ms of main thread and ~1 ms of
    // GPU; one every 240 refits is the price. V2_TLAS_REFRESH=0 turns it off.
    // THE FAR BUILD IN THE BACKGROUND (farAsync_, world.h): one finished on the compute queue is swapped in here, first
    if (farInFlight_ && !farKickPending_) farAsyncPoll(/*wait=*/false);
    static const bool kRefresh = !(std::getenv("V2_TLAS_REFRESH") && std::atoi(std::getenv("V2_TLAS_REFRESH")) == 0);
    if (kRefresh && refitsSinceBuild_ >= 240) rebuildTlas("refresh after 240 refits");
    // THE NEAR TREES' SET follows the eye (the split, world.h): the anchor moved kNearHyst -> taken again at this
    // frame's rebuild (tlasRescanNear, after the pack)
    ++farFramesSince_;
    {   // (the frame's length, smoothed: farEvery turns its seconds into frames with it)
        static std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
        const auto now = std::chrono::steady_clock::now();
        const float ms = std::chrono::duration<float, std::milli>(now - last).count();
        last = now;
        if (ms > 0.5f && ms < 500.0f) farFrameMs_ += (ms - farFrameMs_) * 0.1f;
    }
    if (farLo_ < farHi_ && !treeDescs_.empty() && !level_ && !stage_) {
        const float ax = eyeX_ - anchorX_, az = eyeZ_ - anchorZ_;
        if (!(ax * ax + az * az <= kNearHyst * kNearHyst)) {
            anchorX_ = eyeX_, anchorZ_ = eyeZ_;
            reanchorPending_ = true;
            rebuildTlas("the near trees' set");
        }
    }
    // (a far build due with ghosts to write first -- finalizeFarGhosts: through the rebuild, which uploads them)
    if (!farGhosts_.empty() && farDue()) rebuildTlas("the far trees' ghosts");
    if (tlasWanted_) {
        rebuildTlasNow();
        return;
    }
    ++refitsSinceBuild_;
    // EITHER MOVER IS ENOUGH. This used to ask only whether a tool was
    // loaded, which was the whole truth while the tool was the only thing
    // in this world that moved. `--noaxe` with a flock in the air is now a
    // world with nothing in the hand and sixty-four instances that move
    // every frame, and refusing the refit there would have left every
    // butterfly frozen at the origin.
    if ((held_.empty() && flyers_.empty()) || !tlas_ || instanceDescs_.empty() ||
        !tlasUpdateScratch_ || tlasCount_ == 0)
        return;

    uploadNearCopies(false);   // the near trees' copies: the sway moved them (the split, world.h)
    // ...and far trees that came since the far structure's last build, when their wait is up
    if (farNow_ || (tlasFar_ && farDue())) buildFarTlas();   // (world.h -- the frame's slice asked too)
    // (its build scratch -- half the structure's own size, ~470 MB at 4.6 M trees -- let go once nothing has asked
    //  for a build in a while; the next build makes it again)
    // ...ONLY UNDER VRAM PRESSURE NOW (the 11-23 hitch push: let go after 900 quiet frames, it was made again IN PLAY the
    // moment the far trees streamed after a pause -- a 200-280 MB create, 30-90 ms on the 4070, and grown again after).
    // World::shedVram lets it go when the guard says the budget is tight (hard); V2_FAR_SCRATCH_IDLE_FREE=1: as before
    static const bool kIdleFree = std::getenv("V2_FAR_SCRATCH_IDLE_FREE") != nullptr;
    if (kIdleFree && tlasFarScratch_ && farFramesSince_ > 900 && !farSoft_ && !farNow_ && !farLazy_) tlasFarScratch_ = nullptr;
    RtAccelerationStructureBuildInputs inputs = {};
    inputs.kind = RtAccelerationStructureKind::TopLevel;
    inputs.flags = RtAccelerationStructureBuildFlags::PreferFastTrace |
                   RtAccelerationStructureBuildFlags::AllowUpdate |
                   RtAccelerationStructureBuildFlags::PerformUpdate;
    inputs.descCount = tlasCount_;   // the prefix AND the kept tree band (world_tlas.cpp)
    inputs.instanceDescs = instanceDescBuf_->getGpuAddress();
    // THE INSTANCE DATA MUST HAVE ARRIVED BEFORE THE BUILD READS IT -- see
    // the same barrier in rebuildTlas, and why it was missing.
    ctx_->resourceBarrier(instanceDescBuf_.get(), Falcor::Resource::State::NonPixelShader);

    RtAccelerationStructure::BuildDesc bd = {};
    bd.inputs = inputs;
    // IN PLACE: source and destination are the same structure, which the
    // API allows for an update and which is what makes this cost one pass
    // over the tree rather than a copy of it.
    bd.source = tlas_.get();
    bd.dest = tlas_.get();
    bd.scratchData = tlasUpdateScratch_->getGpuAddress();
    v2::gpuMark(ctx_, L"v2 build: near TLAS refit (refitTlas)");
    ctx_->buildAccelerationStructure(bd, 0, nullptr);
    ctx_->uavBarrier(tlasBuffer_.get());
}

// -- THE TABLE AS IT LAST WENT UP (uploadMaterials) -----------------------------------------------------------------------
// So a few new models' tables can go up ON THEIR OWN (uploadMaterialsGrow, 2026-11-12, earth.bat's hitches: each cave going
// live rebuilt and re-sent the whole table -- ~13,500 models x the palette, ~110 MB -- in one 46 ms frame). A blink reload
// empties it (a file static), which only sends the next call down the full path.
static std::vector<V6Material> gMatsHost;
static V6Material toV6(const MaterialLook &m) {
    V6Material v{};
    v.albedo = float3(m.albedo.x, m.albedo.y, m.albedo.z);
    v.roughness = m.roughness;
    v.specular = m.specular;
    v.translucency = m.translucency;
    v.alpha = m.alpha;
    v.ior = m.ior;
    return v;
}
static bool sameV6(const V6Material &a, const V6Material &b) {
    return a.albedo.x == b.albedo.x && a.albedo.y == b.albedo.y && a.albedo.z == b.albedo.z && a.roughness == b.roughness &&
           a.specular == b.specular && a.translucency == b.translucency && a.alpha == b.alpha && a.ior == b.ior;
}

// THE NEW TABLES ONLY, when nothing else could have moved: the wood's and the level's halves exactly as last sent (a colour
// minted since changes every model's copy -- the full path), no desert / arctic / tropics table among the new, no probe, no
// batch open, room in the buffer. Each new table (and each released one handed out again) is the wood's copy with its model's
// own colours over the top -- what the full path writes there -- and only those ranges go up. False: call uploadMaterials.
bool World::uploadMaterialsGrow(uint32_t oldTables, const std::vector<uint32_t> &reused) {
    static int told = 0;   // (WHY the full path, the first few times -- the log)
    auto no = [&](const char *why) {
        if (told < 12) ++told, std::printf("v2: materials -- the full table (%s)\n", why);
        return false;
    };
    if (matBatch_ > 0) return false;   // (the batch's end uploads)
    if (!materials_ || std::getenv("V2_TABLE_MAGENTA") || std::getenv("V2_MAT_FULL")) return no("no buffer / a switch");
    const std::vector<MaterialLook> &wood = palette.table();
    const size_t half = wood.size();
    const size_t oldN = half * (2 + size_t(oldTables)), n = half * (2 + size_t(modelTables_));
    if (half == 0 || gMatsHost.size() != oldN || n < oldN) return no("the host copy is not the last upload's");
    if (materials_->getElementCount() < n) {
        char why[160];
        std::snprintf(why, sizeof why, "the buffer is full: %u -> %u tables, room for %u", oldTables, modelTables_,
                      uint32_t(materials_->getElementCount() / half) - 2u);
        return no(why);
    }
    const bool haveLevel = palette.hasLevelTable();
    for (size_t i = 0; i < half; ++i) {
        if (!sameV6(gMatsHost[i], toV6(wood[i]))) return no("the wood's palette changed");
        const MaterialLook &lv = (haveLevel && palette.levelOwns(uint8_t(i))) ? palette.levelTable()[i] : wood[i];
        if (!sameV6(gMatsHost[half + i], toV6(lv))) return no("the level's palette changed");
    }
    for (const uint32_t t : {desertTable_, arcticTable_, tropicsTable_})
        if (t != 0u && size_t(t) >= oldN) return no("a new ground table");
    for (const uint32_t r : reused)
        if (r == 0u || size_t(r) + half > oldN || (size_t(r) % half) != 0u) return no("an odd reused table");
    gMatsHost.resize(n);
    auto fillWood = [&](size_t base) {
        for (size_t i = 0; i < half; ++i) gMatsHost[base + i] = toV6(wood[i]);
    };
    for (size_t b = oldN; b < n; b += half) fillWood(b);
    for (const uint32_t r : reused) fillWood(size_t(r));
    // (the reused tables AS A SET: asked once a model -- ~20,000 of them -- against a cave's ~2,700 reused tables, the list
    //  was ~54 M compares in one frame, the cave's 25-104 ms "assignModelTables" -- 2026-11-13, the frame-budget pass)
    const std::unordered_set<uint32_t> reusedSet(reused.begin(), reused.end());
    auto fresh = [&](uint32_t mb) {
        if (mb == 0u) return false;
        if (size_t(mb) >= oldN) return true;
        return reusedSet.count(mb) != 0;
    };
    auto layPrivate = [&](uint32_t mb, const std::vector<std::pair<uint8_t, MaterialLook>> &priv) {
        if (!fresh(mb)) return;
        for (const auto &p : priv)
            if (size_t(mb) + p.first < n) gMatsHost[size_t(mb) + p.first] = toV6(p.second);
    };
    for (const std::vector<ModelTemplate> *v : {&pines_, &rocks_, &flowers_, &mushrooms_, &pinecones_, &cacti_, &shrubs_, &hives_,
                                                &fruit_, &chaparral_, &structures_})
        for (const ModelTemplate &t : *v) layPrivate(t.matBase, t.priv);
    for (const HeldModel &h : held_) layPrivate(h.matBase, h.priv);
    for (const HeldModel &h : flyers_) layPrivate(h.matBase, h.priv);
    if (n > oldN)
        ctx_->updateBuffer(materials_.get(), gMatsHost.data() + oldN, oldN * sizeof(V6Material), (n - oldN) * sizeof(V6Material));
    // (the reused ones as RUNS -- a cave's ~2,800 tables were handed out side by side and come back so: one call a run, not
    //  one a table -- 27 ms of 2,800 calls, 2026-11-12)
    std::vector<uint32_t> rs(reused);
    std::sort(rs.begin(), rs.end());
    for (size_t k = 0; k < rs.size();) {
        size_t e = k + 1;
        while (e < rs.size() && size_t(rs[e]) == size_t(rs[e - 1]) + half) ++e;
        ctx_->updateBuffer(materials_.get(), gMatsHost.data() + rs[k], size_t(rs[k]) * sizeof(V6Material),
                           (e - k) * half * sizeof(V6Material));
        k = e;
    }
    return true;
}

void World::uploadMaterials() {
    // INSIDE A BATCH IT ONLY MARKS THE TABLE STALE -- see
    // beginMaterialBatch. The upload at the batch's end is this same
    // function, so what reaches the device is what it always was.
    if (matBatch_ > 0) {
        matPending_ = true;
        return;
    }
    const std::vector<MaterialLook> &wood = palette.table();
    const size_t half = wood.size();
    // THE PLACES FIRST, THEN ONE TABLE PER MODEL. The wood and the arcade
    // are still entries 0 and half, exactly where they were and read by
    // exactly the same V6Params::matBase; everything past 2 * half is a
    // model's own table, indexed by V6Instance::matBase.
    //
    // modelTables_ IS 0 UNTIL assignModelTables HAS RUN, so every upload
    // during the load is the two-table buffer this function has always
    // built, and the capacity changes exactly once.
    std::vector<V6Material> mats(half * (2 + size_t(modelTables_)));
    auto put = [&](size_t dst, const MaterialLook &m) {
        // -- BOUNDS, BECAUSE THE INDEX IS COMPUTED NOW ------------------
        //
        // It used to be `i` and `half + i` and could not be wrong. Since
        // the per-model tables it is `matBase + localId`, where matBase
        // comes off a model and the buffer is sized from modelTables_ --
        // two numbers that are set at different times. A model holding a
        // base from before the buffer was sized writes PAST THE END of a
        // std::vector here, which is not a crash at the write: it is heap
        // corruption that surfaces later, somewhere else, on whatever the
        // player did next. Say so instead.
        if (dst >= mats.size()) {
            static bool told = false;
            if (!told) {
                told = true;
                std::fprintf(stderr,
                             "v2: material table write out of range -- dst %zu of %zu. "
                             "A model's matBase is stale against modelTables_ (%u). "
                             "Dropping the write; the entry renders as the wood's.\n",
                             dst, mats.size(), unsigned(modelTables_));
            }
            return;
        }
        mats[dst].albedo = float3(m.albedo.x, m.albedo.y, m.albedo.z);
        mats[dst].roughness = m.roughness;
        mats[dst].specular = m.specular;
        mats[dst].translucency = m.translucency;
        mats[dst].alpha = m.alpha;
        // See V6Material::ior -- 0 for everything that is not the smoke.
        mats[dst].ior = m.ior;
    };
    const bool haveLevel = palette.hasLevelTable();
    for (size_t i = 0; i < half; ++i) {
        put(i, wood[i]);
        // -- AN ENTRY THE LEVEL NEVER MINTED IS THE WOOD'S, AND LIVE -----
        //
        // Not the frozen copy beginLevelTable took. Everything drawn in
        // BOTH places has to agree: the held kit that walks through the
        // door with you, the fixed mat:: band the map borrows for its
        // lawns, the wood's flower models that dressLevel stamps into it.
        // Reading the wood's CURRENT entry wherever the level did not mint
        // one makes all of that agree by construction, and leaves the two
        // halves differing in exactly the places the level paid for.
        put(half + i, (haveLevel && palette.levelOwns(uint8_t(i))) ? palette.levelTable()[i]
                                                                   : wood[i]);
    }
    // -- AND A COPY OF THE WOOD'S TABLE FOR EVERY MODEL -----------------
    //
    // IDENTITY, DELIBERATELY. A model's table is byte-for-byte the wood's
    // at this point, so its ids resolve to the colours they always did and
    // the frame is unchanged -- which is the whole point of this step: the
    // allocation, the upload, the per-instance base and the shader read
    // all come up together, and a difference on screen can only be a bug
    // in one of them. The step that makes a model mint into its OWN table
    // is the next one, and it is the first one that may change a pixel.
    //
    // REGENERATED HERE RATHER THAN SNAPSHOTTED, for the reason the level's
    // half two lines above is: a colour minted after the copy was taken
    // would be frozen out of it. uploadMaterials rewrites the whole buffer
    // on every call, so every model's table follows the wood's for free
    // and there is no staleness to reason about.
    // A BISECTION PROBE. With V2_TABLE_MAGENTA set, every per-model table
    // is magenta throughout -- so ANY instance whose matBase is non-zero
    // and whose shade is read through it turns magenta. It isolates the
    // plumbing from the contents: the step-2 render was identical because
    // every model table was a COPY of the wood's, which is equally what a
    // dead inst.matBase would produce.
    const bool tableProbe = std::getenv("V2_TABLE_MAGENTA") != nullptr;
    for (size_t m = 0; m < size_t(modelTables_); ++m) {
        const size_t base = half * (2 + m);
        for (size_t i = 0; i < half; ++i) put(base + i, wood[i]);
        if (tableProbe)
            for (size_t i = 0; i < half; ++i)
                mats[base + i].albedo = float3(1.0f, 0.0f, 1.0f);
    }
    // -- ...AND THE COLOURS THE WOOD COULD NOT HOLD, OVER THE TOP --------
    //
    // The only place a model's table differs from the wood's. Laid over
    // the copy rather than written instead of it, so every id the model
    // did NOT claim still resolves to the wood's live entry -- which is
    // what keeps the fixed mat:: band, the emitters and the firefly's glow
    // meaning the same thing in every table in the buffer.
    //
    // AFTER the copy loop above and not inside it, because the copy is
    // what it is overriding.
    // COUNTED, BECAUSE "the frame did not change" DOES NOT DISTINGUISH
    // an entry that was never uploaded from one that was uploaded onto a
    // model that is not on screen. This is the host-side half of that
    // question and privateLaid_ is reported at start-up.
    privateLaid_ = 0;
    privateModels_ = 0;
    auto layPrivate = [&](uint32_t matBase,
                          const std::vector<std::pair<uint8_t, MaterialLook>> &priv) {
        if (matBase == 0u || priv.empty()) return;
        ++privateModels_;
        for (const auto &p : priv) {
            put(size_t(matBase) + p.first, p.second);
            ++privateLaid_;
        }
    };
    for (const std::vector<ModelTemplate> *v : {&pines_, &rocks_, &flowers_, &mushrooms_,
                                                &pinecones_, &cacti_, &shrubs_, &hives_,
                                                &fruit_, &chaparral_, &structures_})
        for (const ModelTemplate &t : *v) layPrivate(t.matBase, t.priv);
    for (const HeldModel &h : held_) layPrivate(h.matBase, h.priv);
    for (const HeldModel &h : flyers_) layPrivate(h.matBase, h.priv);
    // THE DESERT'S OWN GROUND RAMP over its copy -- see desertTable_.
    if (desertTable_ != 0u) {
        if (const VoxelTerrain::JoinRamp *r = terrain.joinRamp("desert")) {
            for (int k = 0; k < int(mat::GROUND_COUNT); ++k) {
                MaterialLook m = wood[size_t(mat::GROUND_0 + k)];
                // THE PHOTO'S SHADOWS ARE NOT A GROUND COLOUR. NAIP's
                // shaded slopes land in the ramp as near-black (#191b1d)
                // and the tracer shades them a second time, so the Ajo
                // slopes drew black. Anything darker than luma 70 is
                // pulled toward a varnished volcanic brown by how dark it is.
                float c[3] = {float(r->rgb[k * 3]), float(r->rgb[k * 3 + 1]), float(r->rgb[k * 3 + 2])};
                const float luma = 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
                if (luma < 70.0f) {
                    static const float kVarnish[3] = {96.0f, 80.0f, 66.0f};
                    const float t = (70.0f - luma) / 70.0f;
                    for (int q = 0; q < 3; ++q) c[q] = c[q] * (1.0f - t) + kVarnish[q] * t;
                }
                m.albedo = Vec3{srgbToLinearF(c[0] / 255.0f), srgbToLinearF(c[1] / 255.0f),
                                srgbToLinearF(c[2] / 255.0f)};
                put(size_t(desertTable_) + size_t(mat::GROUND_0 + k), m);
            }
        }
    }
    // THE ARCTIC'S OWN GROUND RAMP over its copy -- see arcticTable_. Its
    // darkest entries (wet peat between tussocks, Toolik 2026-09-29) are
    // lifted toward a dark olive-brown, not a grey: this is tundra, not rock.
    if (arcticTable_ != 0u) {
        if (const VoxelTerrain::JoinRamp *r = terrain.joinRamp("arctic")) {
            for (int k = 0; k < int(mat::GROUND_COUNT); ++k) {
                MaterialLook m = wood[size_t(mat::GROUND_0 + k)];
                float c[3] = {float(r->rgb[k * 3]), float(r->rgb[k * 3 + 1]), float(r->rgb[k * 3 + 2])};
                const float luma = 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
                if (luma < 70.0f) {
                    static const float kSlate[3] = {96.0f, 88.0f, 80.0f};   // Svalbard's shale grey-brown
                    const float t = (70.0f - luma) / 70.0f;
                    for (int q = 0; q < 3; ++q) c[q] = c[q] * (1.0f - t) + kSlate[q] * t;
                }
                // ...AND LESS MUTED: a ten-colour ramp clustered over a whole
                // block of tundra comes out ten near-identical olives. 1.4x
                // saturation about the luma sends them greener and redder.
                {
                    const float l = 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
                    for (int q = 0; q < 3; ++q) c[q] = clampf(l + (c[q] - l) * 1.15f, 0.0f, 255.0f);
                }
                m.albedo = Vec3{srgbToLinearF(c[0] / 255.0f), srgbToLinearF(c[1] / 255.0f),
                                srgbToLinearF(c[2] / 255.0f)};
                put(size_t(arcticTable_) + size_t(mat::GROUND_0 + k), m);
            }
        }
    }
    // THE ISLAND'S OWN GROUND RAMP over its copy -- see tropicsTable_. The
    // sidecar's `ramp island` line is already the floor (seven leaf-litter to
    // sandy-soil tones, three of beach sand), so it goes in as it is.
    if (tropicsTable_ != 0u) {
        if (const VoxelTerrain::JoinRamp *r = terrain.joinRamp("tropics")) {
            for (int k = 0; k < int(mat::GROUND_COUNT); ++k) {
                MaterialLook m = wood[size_t(mat::GROUND_0 + k)];
                m.albedo = Vec3{srgbToLinearF(float(r->rgb[k * 3]) / 255.0f), srgbToLinearF(float(r->rgb[k * 3 + 1]) / 255.0f),
                                srgbToLinearF(float(r->rgb[k * 3 + 2]) / 255.0f)};
                put(size_t(tropicsTable_) + size_t(mat::GROUND_0 + k), m);
            }
            // -- ...AND THE BEACH IS GRAINS, NOT ONE FLAT GOLD (user 2026-10-04:
            //    "on the sand beaches in hawaii, can you add texture like you did
            //    with the dirt") -- the pine floor's SOIL is four shades of one
            //    brown, 0.74x to 1.22x, spread per voxel on the device. The DRY
            //    beach (entry 8) is now mat::SAND (see topMaterial), which the
            //    device spreads over SAND_0..3 the same way, so this copy's four
            //    grains are entry 8's gold at the soil's spread, blue swinging a
            //    little wider (damp grains lose blue first). The WET beach (entry
            //    9) has no family to spread it, so topMaterial picks per column
            //    between two shades of it, laid over slots 8 and 9 here -- nothing
            //    reads slot 8 as the dry gold any more.
            const auto lin = [&](int e, int q) { return srgbToLinearF(float(r->rgb[e * 3 + q]) / 255.0f); };
            const Vec3 dry{lin(8, 0), lin(8, 1), lin(8, 2)};
            const Vec3 wet{lin(9, 0), lin(9, 1), lin(9, 2)};
            const float grain[mat::SAND_COUNT] = {0.78f, 0.93f, 1.07f, 1.22f};
            for (int i = 0; i < int(mat::SAND_COUNT); ++i) {
                MaterialLook m = wood[size_t(mat::SAND_0 + i)];
                const float f = grain[i], fb = 1.0f + (f - 1.0f) * 1.3f;
                m.albedo = Vec3{dry.x * f, dry.y * f, dry.z * fb};
                put(size_t(tropicsTable_) + size_t(mat::SAND_0 + i), m);
            }
            for (int i = 0; i < 2; ++i) {
                MaterialLook m = wood[size_t(mat::GROUND_0 + 8 + i)];
                const float f = i == 0 ? 0.84f : 1.16f, fb = 1.0f + (f - 1.0f) * 1.3f;
                m.albedo = Vec3{wet.x * f, wet.y * f, wet.z * fb};
                put(size_t(tropicsTable_) + size_t(mat::GROUND_0 + 8 + i), m);
            }
        }
    }
    // -- IN PLACE IF IT CAN BE, AND IT ALWAYS CAN ------------------------
    //
    // THIS USED TO REPLACE THE BUFFER EVERY TIME AND THAT IS A BUG THE
    // MOMENT ANYTHING CALLS IT AFTER START-UP. V2Tracer binds
    // `gMaterials = world_->materialBuffer()` when it sets its program
    // vars, so a NEW buffer object here leaves every one of those bindings
    // pointing at the old one -- the host's table is right, the device's is
    // whatever it was.
    //
    // It went unnoticed for as long as it did because every previous caller
    // ran while the world was loading, before the tracer had bound
    // anything.
    //
    // The buffer is 2 * mat::COUNT entries from the first upload onward --
    // the capacity never changes with what is in it, so the update is
    // always a straight overwrite and the in-place branch always wins.
    const uint32_t n = uint32_t(mats.size());
    // (2026-11-12: ROOM TO GROW -- 2048 tables spare, ~16 MB -- so a cave's new models fit in place and uploadMaterialsGrow
    //  sends only them; a buffer that has the room is overwritten in place as before)
    if (materials_ && materials_->getElementCount() >= n) {
        ctx_->updateBuffer(materials_.get(), mats.data(), 0, n * sizeof(V6Material));
        gMatsHost = std::move(mats);
        return;
    }
    // (the spare: HALF the tables again, at least 4096 -- a cave going live takes ~2,700 at once (662 tiles, 2048 swaying
    //  plants, its life), past the first 2048 spare every time: earth.log 11-12 "the full table (the buffer is full)" on
    //  each; ~55 MB at Diablo's ~13,500. A cave's tables come back to freeTables_ when it goes, so the count settles)
    // (...AND TWO CAVES AT ONCE: the next goes live before the last one's tables come back -- 10,615 at load, +2,777,
    //  +2,797 = 16,933 against room for 15,922 at "half again" (earth.log 11-12) -- so as many again, at least 8192:
    //  ~80 MB more on Diablo, of ~10 GB)
    // (...ONLY WITH THE CAVES ON since 2026-11-28, the optimisation pass: caves are off by default (app_cave.cpp, V2_CAVES=1),
    //  and without them play adds ~440 tables after the load's ~14,900 (earth.log) -- the "as many again" was ~115 MB of
    //  a card ~1 GB over its budget. 4096 spare without them, ~32 MB; a run past it takes the full rebuild, as before)
    static const bool kCavesOn = std::getenv("V2_CAVES") && std::atoi(std::getenv("V2_CAVES")) == 1;
    const uint32_t spare = kCavesOn ? std::max(8192u, modelTables_) : 4096u;
    const uint32_t cap = n + uint32_t(palette.table().size()) * spare;
    materials_ = device_->createStructuredBuffer(sizeof(V6Material), cap,
                                                 ResourceBindFlags::ShaderResource,
                                                 Falcor::MemoryType::DeviceLocal, nullptr);
    materials_->setName("v2::materials");
    ctx_->updateBuffer(materials_.get(), mats.data(), 0, n * sizeof(V6Material));   // (no padded copy: the spare stays as made)
    gMatsHost = std::move(mats);
}

}  // namespace v2
