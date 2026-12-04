// ===========================================================================
// player/playerbody.h -- THE PLAYER'S OWN BODY, SEEN FROM OUTSIDE
// ===========================================================================
//
// (user 2026-10-12: "voxelize a rigged character model for our game. make sure
//  that f5 lets us go in 3rd person, then front facing person, then back to
//  first person. similar to how minecraft does it" -> Quaternius' stylized man
//  -> "can you research how teardown does their player models? maybe we should
//  try to rotate the joints and limbs off the grid" -> "build it")
//
// RIGID LIMBS, TEARDOWN'S WAY. The body is fifteen voxel models -- head, chest,
// hips, and each arm's upper, lower and hand, each leg's thigh, calf and foot --
// cut out of ONE voxelisation of the man in his bind pose (tools/bake_player.py
// rig; game/assets/player/parts/NN.vox). Nothing is re-voxelised as he moves:
// each frame every part is only TURNED and PLACED, at any angle, off the grid.
// A part is drawn at scale 1 as every other model is, so the 10 cm rule holds;
// only its orientation is free, as an animal's heading always was.
//
// THE CLIPS ARE TRANSFORMS (game/assets/player/rig.txt): a 3x4 [R | t] a part a
// frame, in the bake's own space -- .vox metres, x, y and z up, the feet on z = 0,
// facing -y. Between two frames the rotation is slerped and the position lerped,
// so the stride is as smooth as the frame rate, not as the bake; a clip change
// cross-fades over kBlendS rather than snapping the pose.
//
// THE CLIP FOLLOWS THE GROUND SPEED, measured off the feet's own travel rather
// than read from the input: a shove, a slide and a clamp all move him. The
// clips were animated at about 1.1 m/s (walk) and 3.1 m/s (jog) and the player
// walks at 5 and sprints at 9, so the jog plays faster by the square root of the
// ratio -- a longer stride is what a real runner does with the rest.
//
// kPlayerBodySlots FLYER SLOTS from kPlayerBodySlot0, one a part. Hidden in
// first person (the camera is inside his head); the app decides.
// ---------------------------------------------------------------------------
#pragma once

#include <cstring>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <array>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include "voxel/vox.h"
#include "world/world.h"

namespace v2 {

// How far F5's outside views stand off the eye -- Minecraft's four blocks.
inline constexpr float kThirdPersonM = 4.0f;

// THE WIND-UP AND THROW CLOCKS ARE THE FISHING ROD'S CAST this frame (app_frame.cpp sets it before publish): poseSpear on
// the rod's angles (kRodBack...). A global rather than a State field or a member -- neither the body nor the app changes
// its layout, so a running game takes it on a code swap (blink)
inline bool gBodyRodCast = false;
// IN A CANOE (user 2026-12-01, a shot from under the water: "feet appear through the boat"): the riding pose let his legs
// down either side of a horse -- through the hull's floor, 15 cm under the water. Set by app_frame.cpp; see poseRide
inline bool gBodyCanoe = false;
// WALK AND RUN: THE CLIPS OR SWUNG (user 2026-12-03: the swing, "keep them behind a switch" -- then "restore my character
// person": the clips are the default again): -1 not read yet, 1 (or 0) the baked walk / run / sprint clips, 2 the swing
// (PlayerBody::poseStride). V2_WALK_SWING=1 at launch, or /stride clips | swing.
// (constant-initialised: blink can take it into a running game)
inline int gBodyWalkClips = -1;

class PlayerBody {
  public:
    // idle, walk and run are always the first three; the rest of rig.txt's clips follow by name (see readRig)
    enum Clip { kIdle, kWalk, kRun, kClips };

    // -- WHAT HE IS DOING, for the clip (user 2026-10-12: "add all of those animations to the player model") -------
    // The whole of Quaternius' Universal Animation Library is baked (42 clips, tools/bake_player.py); the state
    // picks the one that fits it, and act() / emote() lay the rest over it.
    struct State {
        bool airborne = false;   // off the ground, not flying
        bool flying = false;
        bool swimming = false;
        bool dead = false;
        float crouch = 0.0f;     // 0 standing .. 1 crouched (prone counts as crouched)
        bool gun = false;        // the rifle in the hand...
        bool aiming = false;     // ...and down its sights
        bool bow = false;        // the bow in the hand (poseBow)...
        float draw = 0.0f;       // ...and how far its string is back, 0..1 (HeldItem::bowDraw)
        float swing = -1.0f;     // a tool's swing, 0..1 through it (HeldItem::swingT), < 0 or >= 1 none (poseSwing)
        bool riding = false;     // on a horse: `feet` is then the SADDLE, and he sits on it (poseRide)
        float spearCock = -1.0f;   // the spear wound up, 0..1 (the hand's own wind-up), < 0 none (poseSpear)
        float spearThrow = -1.0f;  // ...and thrown, 0..1 through the throw, < 0 or >= 1 none
        bool zombie = false;       // a zombie's shamble: leaning in, head lolled, both arms out in front (poseZombie)...
        float claw = -1.0f;        // ...and a swipe at you, 0..1 through it, < 0 or >= 1 none
        float rise = -1.0f;        // ...and climbing out of the ground, 0..1 through it, < 0 or >= 1 none (arms clawing up)
        float paddle = -1.0f;      // the oar's stroke in the canoe, 0..1 round it, < 0 none (posePaddle)...
        float paddleW = 0.0f;      // ...and how far into it he has eased, 0..1
    };

    // A ONE-SHOT laid over whatever he is doing: a punch, a swing, the shot, a flinch. `upper`: the arms, head and
    // chest only -- the legs keep walking. `seconds` > 0 plays it over that long (a swing matches the hand's).
    bool act(const char *name, bool upper, float seconds = 0.0f) {
        const int i = find(name);
        static const bool kLog = std::getenv("V2_BODY_LOG") != nullptr;   // a TEST knob: every one-shot, as it starts
        if (kLog) std::printf("body: act %s%s\n", name, i < 0 ? " (no such clip)" : upper ? " (upper body)" : ""), std::fflush(stdout);
        if (i < 0) return false;
        act_ = i, actT_ = 0.0f, actUpper_ = upper;
        actRate_ = seconds > 0.0f ? clips_[size_t(i)].seconds / seconds : 1.0f;
        return true;
    }
    // ...AND ANY CLIP ON ASK (/anim <name>): played whole-body while he stands still -- moving, jumping or swimming
    // ends it. A "_enter" goes on into its "_idle" (sitting_enter -> sitting_idle). nullptr or "stop" ends one.
    bool emote(const char *name) {
        emote_ = -1;
        if (!name || std::string(name) == "stop") return true;
        const int i = find(name);
        if (i < 0) return false;
        emote_ = i, emoteT_ = 0.0f;
        return true;
    }
    // THE RIGHT FIST, as publish() left it this frame (user 2026-10-12: "the hand held items dont show in third
    // person" -> "make sure the hand is connected to the hand held items"): `fist` the world point in the middle of
    // the forearm rod's end voxel, `basis` row-major with the body's right, up and forward as its COLUMNS -- turned
    // with the forearm, so it is the body's own frame while the arm hangs as in idle. False when he is not drawn.
    // ...AND HOW FAR THE SPEAR IS IN ITS THROW'S HOLD, 0..1 (poseSpear): the fist points it where he looks at 1
    float spearHold() const { return spearHold_; }
    // (a part's index by name, for the app -- first person's body, which parts stay a shadow: app_sun.cpp)
    int partOf(const char *nm) const { return partIndex(nm); }
    bool hand(float basis[9], float fist[3]) const {
        if (!handOk_) return false;
        for (int i = 0; i < 9; ++i) basis[i] = handB_[i];
        for (int i = 0; i < 3; ++i) fist[i] = handP_[i];
        return true;
    }
    // THE BOW'S FIST, his LEFT (lowerarm_r -- the mirror, see hand()), and the way the bow arm aims, in the world --
    // while poseBow has his arms this frame. False otherwise.
    bool bowFist(float fist[3], float aim[3]) const {
        if (!bowOn_ || !handLOk_) return false;
        for (int i = 0; i < 3; ++i) fist[i] = handLP_[i], aim[i] = bowAimW_[i];
        return true;
    }

    // -- THE RAGDOLL (user 2026-10-18: "can you implement a ragdoll on death. then when the player starts floating
    //    upwards, the camera is looking at the body") -----------------------------------------------------------------
    // On the death the body lets go of its clip and FALLS as it stood: every rigid limb a tetrahedron of four
    // particles at alternate corners of its box (held rigid by its six edges), the limbs pinned to each other at the
    // joint they share (a ball joint, the point fixed in both), gravity, and the ground under every corner of every
    // box. Verlet at 120 Hz, the constraints relaxed ten times a step -- the cloth way, no solver to tune. It stays
    // where it fell while the camera rises off it (the app looks at ragdollCentre), and it goes with the respawn.
    // `ground` is the app's: the top of the ground at a world (x, z).
    std::function<float(float, float)> ground;
    // From the pose last published, every part moving at `vel` plus `push` scaled by its height off the lowest (a
    // topple, so a body standing balanced on its feet goes over). False with no posed body (the grid bake, none yet).
    bool startRagdoll(const Vec3 &vel, const Vec3 &push) {
        rag_ = false;
        ragSinkM = 0.0f;
        const size_t np = parts_.size();
        if (grid_ || np == 0 || pubs_.size() != np) return false;
        rx_.assign(np * 4, Vec3(0.0f, 0.0f, 0.0f));
        rBox_.assign(np, std::array<float, 3>{0.0f, 0.0f, 0.0f});
        rRest_.assign(np * 6, 0.0f);
        float low = 1e30f, top = -1e30f;
        for (size_t p = 0; p < np; ++p) {
            const PubSlot &pb = pubs_[p];
            const float *md = parts_[p].mid;
            const float X = 2.0f * md[0], Y = 2.0f * md[2], Z = 2.0f * md[1];   // the model's own box (P mid, doubled)
            rBox_[p] = {X, Y, Z};
            const float q[4][3] = {{0, 0, 0}, {X, Y, 0}, {X, 0, Z}, {0, Y, Z}};
            for (int k = 0; k < 4; ++k) {
                Vec3 &x = rx_[p * 4 + size_t(k)];
                x = Vec3(pb.tx + pb.m[0] * q[k][0] + pb.m[1] * q[k][1] + pb.m[2] * q[k][2],
                         pb.ty + pb.m[3] * q[k][0] + pb.m[4] * q[k][1] + pb.m[5] * q[k][2],
                         pb.tz + pb.m[6] * q[k][0] + pb.m[7] * q[k][1] + pb.m[8] * q[k][2]);
                low = std::fmin(low, x.y), top = std::fmax(top, x.y);
            }
            for (int e = 0; e < 6; ++e) rRest_[p * 6 + size_t(e)] = dist(rx_[p * 4 + size_t(kEdge[e][0])], rx_[p * 4 + size_t(kEdge[e][1])]);
        }
        // THE JOINTS: each limb to the one it hangs from, at the point of the child's box nearest the parent's middle
        // (the shoulder end of an upper arm, the top of a thigh, the top of a foot under its calf)
        static const char *kJoint[][2] = {{"head", "chest"},          {"hips", "chest"},           {"upperarm_l", "chest"},
                                          {"upperarm_r", "chest"},    {"lowerarm_l", "upperarm_l"}, {"lowerarm_r", "upperarm_r"},
                                          {"thigh_l", "hips"},        {"thigh_r", "hips"},          {"calf_l", "thigh_l"},
                                          {"calf_r", "thigh_r"},      {"foot_l", "calf_l"},         {"foot_r", "calf_r"}};
        rJoint_.clear();
        const float vs2 = (voxM_ / VOXEL_M) * (voxM_ / VOXEL_M);
        const auto local = [&](size_t p, const Vec3 &w, float L[3]) {   // world -> the part's model space (m = vs R)
            const PubSlot &pb = pubs_[p];
            const float d[3] = {w.x - pb.tx, w.y - pb.ty, w.z - pb.tz};
            for (int j = 0; j < 3; ++j) L[j] = (pb.m[0 * 3 + j] * d[0] + pb.m[1 * 3 + j] * d[1] + pb.m[2 * 3 + j] * d[2]) / vs2;
        };
        for (const auto &jn : kJoint) {
            const int b = find_part(jn[0]), a = find_part(jn[1]);
            if (a < 0 || b < 0) continue;
            float L[3];
            local(size_t(b), centre(size_t(a)), L);
            const std::array<float, 3> &bb = rBox_[size_t(b)];
            for (int j = 0; j < 3; ++j) L[j] = std::fmax(0.0f, std::fmin(bb[size_t(j)], L[j]));
            const PubSlot &pb = pubs_[size_t(b)];
            const Vec3 P(pb.tx + pb.m[0] * L[0] + pb.m[1] * L[1] + pb.m[2] * L[2], pb.ty + pb.m[3] * L[0] + pb.m[4] * L[1] + pb.m[5] * L[2],
                         pb.tz + pb.m[6] * L[0] + pb.m[7] * L[1] + pb.m[8] * L[2]);
            RagJoint J;
            J.a = a, J.b = b;
            tetW(size_t(b), L, J.wb);
            float La[3];
            local(size_t(a), P, La);
            tetW(size_t(a), La, J.wa);
            rJoint_.push_back(J);
        }
        // NO LIMB FOLDS FLAT (the first ragdoll fell into a knot, the legs through the hips): along each chain of three
        // the outer two keep at least kRagFold of their standing distance -- a knee, an elbow, the waist bend but
        // never close up
        static const char *kChain[][2] = {{"chest", "lowerarm_l"}, {"chest", "lowerarm_r"}, {"hips", "calf_l"},
                                          {"hips", "calf_r"},      {"thigh_l", "foot_l"},    {"thigh_r", "foot_r"},
                                          {"chest", "thigh_l"},    {"chest", "thigh_r"},     {"head", "hips"}};
        rFold_.clear();
        for (const auto &ch : kChain) {
            const int a = find_part(ch[0]), b = find_part(ch[1]);
            if (a >= 0 && b >= 0) rFold_.push_back({a, b, kRagFold * dist(centre(size_t(a)), centre(size_t(b)))});
        }
        // ...AND NO LIMB THROUGH ANOTHER: each part a capsule down its box's longest axis; every pair that is not
        // jointed and does not already touch standing up is kept apart (rCollide_)
        rCollide_.clear();
        for (size_t a = 0; a < np; ++a)
            for (size_t b = a + 1; b < np; ++b) {
                bool joined = false;
                for (const RagJoint &J : rJoint_) joined = joined || (size_t(J.a) == a && size_t(J.b) == b) || (size_t(J.a) == b && size_t(J.b) == a);
                if (joined) continue;
                Vec3 a0, a1, b0, b1;
                float ra, rb;
                capsule(a, &a0, &a1, &ra);
                capsule(b, &b0, &b1, &rb);
                Vec3 pa, pb;
                segClosest(a0, a1, b0, b1, &pa, &pb);
                if (dist(pa, pb) > ra + rb) rCollide_.push_back({int(a), int(b)});
            }
        // THE START: last frame's pose, moving at vel, the top of him pushed (a topple) -- prev = now - v h
        rp_.resize(rx_.size());
        for (size_t i = 0; i < rx_.size(); ++i) {
            const float k = top > low ? (rx_[i].y - low) / (top - low) : 0.0f;
            rp_[i] = Vec3(rx_[i].x - (vel.x + push.x * k) * kRagH, rx_[i].y - (vel.y + push.y * k) * kRagH,
                          rx_[i].z - (vel.z + push.z * k) * kRagH);
        }
        ragAcc_ = 0.0f;
        rag_ = true;
        return true;
    }
    bool ragdollOn() const { return rag_; }
    // SINKING INTO THE GROUND (user 2026-11-13: "when the zombies die, have them sink into the ground after 5 seconds"):
    // the ragdoll DRAWN this far under where it lies -- its own simulation keeps it on the floor (stepRagdoll)
    float ragSinkM = 0.0f;

    // -- ...OR THE MEAT (user 2026-10-18: "keep the ragdoll physics in memory, but I want you to try another system.
    //    when the player dies, have the exact same effect happen to the player as the animals on death. the player
    //    should break apart into red meat chunks, just like the life") ------------------------------------------------
    // THE BODY AS ONE VOLUME, posed as it was last drawn: every part's voxels carried into the world by its placement,
    // then back into the body's own frame (its heading, the animals' convention -- World::shatterVolume) on the 10 cm
    // grid. Each voxel lands as its eight sub-points (a turned part's cells would leave holes sampled at their middles
    // alone). `vol` in a model's x + z*sx + y*sx*sz layout, `at` its middle in the world, `yaw` its turn. False with
    // no posed body.
    bool bakeVolume(std::vector<uint8_t> *vol, int *sx, int *sy, int *sz, Vec3 *at, float *yaw) const {
        const size_t np = parts_.size();
        if (grid_ || np == 0 || pubs_.size() != np || partVox_.size() != np) return false;
        const float cy = std::cos(yaw_), sy0 = std::sin(yaw_);
        const Vec3 ref(pubs_[0].tx, pubs_[0].ty, pubs_[0].tz);   // any point: the frame's origin
        std::vector<std::array<int, 3>> cells;
        for (size_t p = 0; p < np; ++p) {
            if (parts_[p].model < 0) continue;
            const PubSlot &pb = pubs_[p];
            const VoxModel &mo = partVox_[p];
            for (int z = 0; z < mo.sz; ++z)
                for (int y = 0; y < mo.sy; ++y)
                    for (int x = 0; x < mo.sx; ++x) {
                        if (!mo.m[size_t(x) + size_t(y) * size_t(mo.sx) + size_t(z) * size_t(mo.sx) * size_t(mo.sy)]) continue;
                        for (int s = 0; s < 8; ++s) {
                            // the model's own layout is the .vox's with y and z swapped (toWorldWhole)
                            const float L[3] = {(float(x) + ((s & 1) ? 0.75f : 0.25f)) * VOXEL_M,
                                                (float(z) + ((s & 2) ? 0.75f : 0.25f)) * VOXEL_M,
                                                (float(y) + ((s & 4) ? 0.75f : 0.25f)) * VOXEL_M};
                            const float wx = pb.tx + pb.m[0] * L[0] + pb.m[1] * L[1] + pb.m[2] * L[2] - ref.x;
                            const float wy = pb.ty + pb.m[3] * L[0] + pb.m[4] * L[1] + pb.m[5] * L[2] - ref.y;
                            const float wz = pb.tz + pb.m[6] * L[0] + pb.m[7] * L[1] + pb.m[8] * L[2] - ref.z;
                            // world -> the body's frame: model x is (cy, 0, -sy), model z is (sy, 0, cy)
                            const float ux = cy * wx - sy0 * wz, uz = sy0 * wx + cy * wz;
                            cells.push_back({int(std::floor(ux / VOXEL_M)), int(std::floor(wy / VOXEL_M)),
                                             int(std::floor(uz / VOXEL_M))});
                        }
                    }
        }
        if (cells.empty()) return false;
        int lo[3] = {1 << 30, 1 << 30, 1 << 30}, hi[3] = {-(1 << 30), -(1 << 30), -(1 << 30)};
        for (const auto &c : cells)
            for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], c[size_t(a)]), hi[a] = std::max(hi[a], c[size_t(a)]);
        *sx = hi[0] - lo[0] + 1, *sy = hi[1] - lo[1] + 1, *sz = hi[2] - lo[2] + 1;
        vol->assign(size_t(*sx) * size_t(*sy) * size_t(*sz), 0);
        for (const auto &c : cells)   // (any solid id: the meat is dealt its own shades -- World::spawnCorpsePiece)
            (*vol)[size_t(c[0] - lo[0]) + size_t(c[2] - lo[2]) * size_t(*sx) + size_t(c[1] - lo[1]) * size_t(*sx) * size_t(*sz)] = 1;
        // the box's middle, back into the world
        const float mx = 0.5f * float(lo[0] + hi[0] + 1) * VOXEL_M, my = 0.5f * float(lo[1] + hi[1] + 1) * VOXEL_M,
                    mz = 0.5f * float(lo[2] + hi[2] + 1) * VOXEL_M;
        *at = Vec3(ref.x + mx * cy + mz * sy0, ref.y + my, ref.z - mx * sy0 + mz * cy);
        *yaw = yaw_;
        return true;
    }
    // ...AND THEN HE IS GONE: nothing drawn while dead, the meat is all there is of him. `at` is where the camera
    // looks (deadFocus) as the eye rises.
    void shattered(const Vec3 &at) { gone_ = true, goneAt_ = at; }
    // dead and not standing there: the ragdoll lying, or the meat
    bool deadShown() const { return rag_ || gone_; }
    Vec3 deadFocus() const { return rag_ ? ragdollCentre() : goneAt_; }
    // where the camera looks while he lies there: the chest's middle (every part's, without one)
    Vec3 ragdollCentre() const {
        const int c = find_part("chest");
        if (c >= 0 && size_t(c) * 4 + 3 < rx_.size()) return centre(size_t(c));
        Vec3 s(0.0f, 0.0f, 0.0f);
        for (const Vec3 &x : rx_) s = s + x;
        return rx_.empty() ? s : s * (1.0f / float(rx_.size()));
    }

    // every clip's name, for /anim with nothing after it
    std::string clipNames() const {
        std::string s;
        for (const ClipData &c : clips_)
            if (c.frames > 0) s += (s.empty() ? "" : ", ") + c.name + (c.once ? "*" : "");
        return s;
    }
    int clipCount() const {
        int n = 0;
        for (const ClipData &c : clips_) n += c.frames > 0;
        return n;
    }

    bool load(World &world, const std::string &dir) {
        parts_.clear();
        clips_.assign(size_t(kClips), ClipData{});
        act_ = emote_ = -1;
        voxM_ = VOXEL_M;
        grid_ = false;
        for (auto &g : gridModel_) g.clear();
        // ON THE GRID when the bake says so (grid.txt -- see loadGrid)
        if (loadGrid(world, dir)) return true;
        if (!readRig(dir + "/rig.txt")) return false;
        for (size_t p = 0; p < parts_.size(); ++p) {
            char path[600];
            std::snprintf(path, sizeof(path), "%s/parts/%02d.vox", dir.c_str(), int(p));
            VoxModel mo;
            std::string err;
            if (!voxLoad(path, &mo, &err)) {
                std::fprintf(stderr, "v2: player body %s: %s -- skipped\n", path, err.c_str());
                parts_.clear();
                return false;
            }
            // THE LUMBERJACK'S RED SLEEVES (user 2026-10-14: "retexture the arms to be red instead of cyan. keep the cyan arms
            // in memory"): the arms' cyan shirt is turned to the red of the drawn lumberjack (edit/head_torso.vox "new" --
            // 32,143,167 -> 134,34,41 and so on, its own pairs), shade for shade; skin and the rest untouched. The part
            // files stay cyan: V2_PLAYER_CYAN_ARMS=1 wears them as they are.
            static const bool kCyanArms = std::getenv("V2_PLAYER_CYAN_ARMS") != nullptr;
            const std::string &pn = parts_[p].name;
            if (!kCyanArms && (!steve_ || lime_) && (pn.rfind("upperarm", 0) == 0 || pn.rfind("lowerarm", 0) == 0)) {
                bool used[256] = {};
                for (uint8_t v : mo.m) used[v] = true;
                for (int e = 1; e < 256; ++e) {
                    if (!used[e]) continue;
                    auto &c = mo.pal[size_t(e - 1)];
                    const int r = c[0], g = c[1], b = c[2];
                    if (b > 100 && g > 90 && r < 70 && b > r + 60) {   // the shirt's cyan (not the skin)
                        // (the bot's lime: the same shade the red would have been -- toLime)
                        if (lime_) toLime(&c[0], &c[1], &c[2], uint8_t(std::min(255, int(0.82f * float(b)))));
                        else
                            c[0] = uint8_t(std::min(255, int(0.82f * float(b)))), c[1] = uint8_t(int(0.235f * float(g))),
                            c[2] = uint8_t(int(0.245f * float(b)));
                    }
                }
            }
            if (zombie_) {
                zombify(&mo, uint32_t(p) + 1u);   // (the zombie: rotten skin, filthy torn clothes, blood)
                if (pn == kZombieBareFoot)        // ...and one shoe gone: the foot green (zombify's skins 1 and 2)
                    for (int z = 0; z < mo.sz; ++z)
                        for (int y = 0; y < mo.sy; ++y)
                            for (int x = 0; x < mo.sx; ++x) {
                                uint8_t &v = mo.m[size_t(x) + size_t(y) * size_t(mo.sx) + size_t(z) * size_t(mo.sx) * size_t(mo.sy)];
                                if (v) v = uint8_t((zhash(x, y, z, 0xF007u) & 1u) ? 1 : 2);
                            }
            }
            int sx = 0, sy = 0, sz = 0;
            // (ITS VOXELS KEPT -- user 2026-11-01: "make sure that the bot has a hitbox compared to the player. make sure
            //  players have hitboxes between eachother": the walk's body walls count them, World::flyerBoxCount, and a
            //  model without its volume counts as empty. The other players' bodies are copies of this one -- asPeer)
            const int id = world.addFlyerModel(mo, zombie_ ? "zombie body" : steve_ ? "bot body" : "player body", &sx, &sy, &sz,
                                               /*keepVoxels=*/true);
            if (id < 0) {
                parts_.clear();
                return false;
            }
            parts_[p].model = id;
            partVox_.resize(parts_.size());
            partVox_[p] = mo;   // (its voxels, for the death's meat -- bakeVolume)
            // the part's own middle, in ITS .vox metres -- what the motion vector is measured at
            parts_[p].mid[0] = 0.5f * float(mo.sx) * VOXEL_M;   // (model space: m carries the scale)
            parts_[p].mid[1] = 0.5f * float(mo.sy) * VOXEL_M;   // (model space: m carries the scale)
            parts_[p].mid[2] = 0.5f * float(mo.sz) * VOXEL_M;   // (model space: m carries the scale)
        }
        if (!steve_ || lime_ || zombie_) applyEdit(world, dir);   // the head and torso as the user drew them, when there is a drawing
        if (int(parts_.size()) > kPlayerBodySlots) parts_.resize(size_t(kPlayerBodySlots));
        partVox_.resize(parts_.size());
        std::printf("  %s body: %zu rigid limbs at %.0f cm, %d clips -- idle %d / walk %d (%.2f m/s) / run %d (%.2f m/s) frames\n",
                    zombie_ ? "zombie  " : steve_ ? "bot     " : "player  ", parts_.size(), double(voxM_ * 100.0f), clipCount(), clips_[kIdle].frames,
                    clips_[kWalk].frames, double(clips_[kWalk].speed), clips_[kRun].frames, double(clips_[kRun].speed));
        // V2_BODY_CLIPS=1 (a MEASURING print): each clip's hips and chest at its first frame and half way, bake space z
        if (std::getenv("V2_BODY_CLIPS") && !zombie_ && !steve_) {
            const int hp = partIndex("hips"), ch = partIndex("chest"), ft = partIndex("foot_l");
            for (size_t c = 0; c < clips_.size(); ++c) {
                if (clips_[c].frames <= 0 || hp < 0 || ch < 0) continue;
                for (const float u : {0.0f, 0.5f}) {
                    shown_.resize(parts_.size());
                    for (size_t p = 0; p < parts_.size(); ++p) shown_[p] = take(clips_[c], u, p);
                    std::printf("  body clip %-22s u %.1f  hips t.z %.3f  chest t.z %.3f  foot_l t.z %.3f  hips-chest %.3f\n",
                                clips_[c].name.c_str(), double(u), double(shown_[size_t(hp)].t[2]), double(shown_[size_t(ch)].t[2]),
                                ft >= 0 ? double(shown_[size_t(ft)].t[2]) : 0.0, double(shown_[size_t(ch)].t[2] - shown_[size_t(hp)].t[2]));
                }
            }
            shown_.clear();
        }
        return true;
    }
    // THE BOT'S BODY (user 2026-10-30: "make this bot the bot steve with the cyan shirt"): a second PlayerBody drawn in
    // its own kBotSlots from kBotSlot0 -- the parts as baked (cyan tee, jeans), without the lumberjack's drawing (applyEdit)
    // or his red sleeves, and never the first person's shadow-only body. Call before load().
    // ...NOW THE PLAYER'S OWN MAN IN LIME (user 2026-10-31: "make the bot the same as hack the main character, but just
    // change his red shirt to a lime green shirt. make the hat lime green as well. keep the beards and everything else"):
    // the drawing, the beard and the hands as the player's (applyEdit), the shirt's and hat's reds and the sleeves lime
    // (toLime). V2_BOT_STEVE=1: the cyan Steve he was.
    void asBot() {
        slot0_ = kBotSlot0, steve_ = true;
        lime_ = std::getenv("V2_BOT_STEVE") == nullptr;
    }
    // THE ZOMBIE'S BODY (user 2026-11-13: "create another npc that uses the same build as the character but can you
    // texture it too look like a zombie"): the player's own man -- his parts, his drawing, his beard, his clips -- loaded
    // once with every colour turned (zombify): grey-green rotting skin with bruises, blood and bone showing; the red shirt
    // and the sleeves a filthy faded tan, torn to the skin and soaked in blood; the jeans dark with dirt; the hair matted;
    // the eyes red. Drawn in kZombieSlots, each zombie a copy of this one (asPeer). Call before load().
    void asZombie() {
        slot0_ = kZombieSlot0, steve_ = true, zombie_ = true;
        lime_ = false;
    }
    bool isZombie() const { return zombie_; }
    // ANOTHER PLAYER (networking stage 1 -- ForestApp::tickNet): a copy of YOUR body, loaded, drawn whole in its own
    // kPlayerBodySlots from slot0 -- whatever it was doing as yours left behind
    void asPeer(int slot0) {
        slot0_ = slot0, steve_ = true;
        rag_ = gone_ = false;
        act_ = emote_ = -1;
        havePrev_ = false;
        clip_ = kIdle, phase_ = 0.0f, speed_ = 0.0f, blend_ = 1.0f;
    }
    // the drawing's shirt and hat red (134..202 red, a quarter of it green and blue -- not the skin, the beard or the belt)
    static bool isShirtRed(int r, int g, int b) { return r >= 90 && g < 0.4f * r && b < 0.45f * r; }
    // a red of strength `red` -> the lime of the same strength (lime green, 50 205 50 at full)
    static void toLime(uint8_t *r, uint8_t *g, uint8_t *b, uint8_t red) {
        const float s = std::min(1.25f, float(red) / 175.0f);
        *r = uint8_t(std::min(255.0f, 105.0f * s)), *g = uint8_t(std::min(255.0f, 205.0f * s)), *b = uint8_t(std::min(255.0f, 35.0f * s));
    }
    // -- THE ZOMBIE'S COLOURS (asZombie) -------------------------------------------------------------------------------
    // Every colour of the model sorted into what it was (skin, shirt, jeans, hair and beard and shoes, the eyes, the
    // mouth) by the player's own palette families, then each VOXEL given a zombie's shade of it -- by a hash of where it
    // is, so the blood lies in splotches (2-voxel cells) and the rot and bruises are scattered, not one flat colour a
    // family. The palette is rewritten whole: 14 shades, entries 1..14.
    // THE EYES GLOW (user 2026-11-13: "make the zombies eyes a glowing orange color, just like the spark voxels"): a
    // colour no other model wears, which app_load sends straight to the sparks' own material (World::forceModelColour,
    // behaviourMtl(0) -- the owl's eyes' way) while the zombie's body loads: they are spark voxels, lit and glowing
    // (...A DARKER ORANGE, user 2026-11-13: "have the zombies eyes be a darker orange" -- was 251, 131, 17; its glow, app_load's
    //  kZombieEyeEmit, deeper and dimmer with it. Still a colour no other model wears)
    static constexpr uint8_t kZombieEyeRgb[3] = {196, 82, 12};
    static constexpr float kZombieEyeEmit[3] = {6.0f, 2.1f, 0.25f};   // (the sparks' 5 / 2.6 / 0.45: redder, ~0.6 of the old 2x)
    // ONE SHOE GONE (user 2026-11-13: "recolor one of the shoes to just be green"): this foot is bare -- the skin's greens
    static constexpr const char *kZombieBareFoot = "foot_l";
    static uint32_t zhash(int x, int y, int z, uint32_t s) {
        uint32_t h = uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ uint32_t(z) * 83492791u ^ s * 2654435761u;
        h ^= h >> 13, h *= 0x5BD1E995u, h ^= h >> 15;
        return h;
    }
    static void zombify(VoxModel *mo, uint32_t salt) {
        enum Cls : uint8_t { kAir, kSkin, kShirt, kPants, kHair, kEye, kMouth, kOther, kClsN };
        static const uint8_t Z[15][3] = {
            {0, 0, 0},         // (0: air)
            {100, 136, 80},    // 1 skin, sickly grey-green (darker than it looks: the day's exposure lifts it)
            {84, 116, 66},     // 2 skin
            {66, 90, 52},      // 3 skin, rotting
            {96, 82, 94},      // 4 a bruise
            {124, 22, 20},     // 5 blood
            {74, 12, 12},      // 6 old blood
            {98, 86, 68},      // 7 the shirt, faded and filthy
            {72, 62, 50},      // 8 ...in the shade of its folds
            {60, 66, 78},      // 9 the jeans, dark with dirt
            {44, 48, 58},      // 10 ...darker
            {80, 66, 46},      // 11 dirt
            {44, 40, 35},      // 12 matted hair, the beard, the shoes
            {kZombieEyeRgb[0], kZombieEyeRgb[1], kZombieEyeRgb[2]},   // 13 the eyes: THE SPARKS' GLOWING ORANGE (see kZombieEyeRgb)
            {196, 188, 156},   // 14 bone
        };
        uint8_t cls[256] = {};
        float lum[256] = {}, lo[kClsN], hi[kClsN];
        for (int k = 0; k < kClsN; ++k) lo[k] = 1e9f, hi[k] = -1e9f;
        bool used[256] = {};
        for (uint8_t v : mo->m) used[v] = true;
        for (int e = 1; e < 256; ++e) {
            if (!used[e]) continue;
            const auto &c = mo->pal[size_t(e - 1)];
            const int r = c[0], g = c[1], b = c[2];
            uint8_t k;
            if (r < 24 && g < 24 && b < 24) k = kEye;
            else if (r > 200 && g > 140 && b > 190) k = kMouth;
            else if (isShirtRed(r, g, b) || (b > 100 && g > 90 && r < 70 && b > r + 60)) k = kShirt;   // (and the cyan sleeves)
            else if (b > r + 40 && b >= g) k = kPants;
            else if (r >= g && g >= b && r - b > 40 && r >= 135) k = kSkin;
            else if (r >= g && g >= b && r < 135) k = kHair;
            else k = kOther;
            cls[e] = k;
            lum[e] = 0.30f * float(r) + 0.59f * float(g) + 0.11f * float(b);
            lo[k] = std::fmin(lo[k], lum[e]), hi[k] = std::fmax(hi[k], lum[e]);
        }
        for (int z = 0; z < mo->sz; ++z)
            for (int y = 0; y < mo->sy; ++y)
                for (int x = 0; x < mo->sx; ++x) {
                    uint8_t &v = mo->m[size_t(x) + size_t(y) * size_t(mo->sx) + size_t(z) * size_t(mo->sx) * size_t(mo->sy)];
                    if (!v) continue;
                    const uint8_t k = cls[v];
                    const bool light = lum[v] >= 0.5f * (lo[k] + hi[k]);
                    const uint32_t n = zhash(x, y, z, salt) % 100u;
                    const uint32_t blot = zhash(x >> 1, y >> 1, z >> 1, salt + 7u) % 100u;   // (2-voxel cells: splotches)
                    uint8_t o;
                    switch (k) {
                    case kSkin: o = n < 5 ? 5 : n < 9 ? 4 : n < 12 ? 14 : light ? 1 : (n % 3 == 0 ? 3 : 2); break;
                    case kShirt: o = blot < 22 ? (n & 1 ? 5 : 6) : n < 14 ? 2 : n < 26 ? 11 : light ? 7 : 8; break;
                    case kPants: o = blot < 12 ? 6 : n < 25 ? 11 : light ? 9 : 10; break;
                    case kHair: o = 12; break;
                    case kEye: o = 13; break;
                    case kMouth: o = 6; break;
                    default: o = 8; break;
                    }
                    v = o;
                }
        for (int i = 1; i < 15; ++i) mo->pal[size_t(i - 1)] = {Z[i][0], Z[i][1], Z[i][2], 255};
    }
    // ...AND HIS CAP TAKEN OFF (user 2026-11-13: "remove the hat from the zombie"): in the head's rows (z0..z1) the
    // drawing's cap is its red family (isShirtRed -- the shirt's red is in the chest rows, never these). A cap voxel
    // with the head under it (the voxel below is not cap and not air) is his scalp: matted hair, bare in patches (the
    // drawing's own hair colour and a skin colour, by a hash -- zombify turns both). Every other cap voxel -- the bill out
    // in front, the crown on top of the cap -- is gone.
    static void dehat(VoxModel *e, int z0, int z1) {
        int hairE = 0, skinE = 0;
        bool hat[256] = {};
        for (int i = 1; i < 256; ++i) {
            const auto &c = e->pal[size_t(i - 1)];
            const int r = c[0], g = c[1], b = c[2];
            hat[i] = isShirtRed(r, g, b);
        }
        for (uint8_t v : e->m) {   // the head's own hair and skin entries, as the drawing has them
            if (!v || hat[v]) continue;
            const auto &c = e->pal[size_t(v - 1)];
            const int r = c[0], g = c[1], b = c[2];
            if (!hairE && r >= g && g >= b && r < 135 && r > 40) hairE = v;
            if (!skinE && r >= g && g >= b && r - b > 40 && r >= 135) skinE = v;
        }
        z0 = std::max(0, z0), z1 = std::min(e->sz, z1);
        const auto at = [&](int x, int y, int z) -> uint8_t & {
            return e->m[size_t(x) + size_t(y) * size_t(e->sx) + size_t(z) * size_t(e->sx) * size_t(e->sy)];
        };
        int kept = 0, gone = 0;
        for (int z = z1 - 1; z >= z0; --z)   // (top down: the crown goes before the band under it is judged)
            for (int y = 0; y < e->sy; ++y)
                for (int x = 0; x < e->sx; ++x) {
                    uint8_t &v = at(x, y, z);
                    if (!v || !hat[v]) continue;
                    const uint8_t below = z > 0 ? at(x, y, z - 1) : uint8_t(0);
                    if (below && !hat[below] && (hairE || skinE)) {
                        const bool bare = skinE && (zhash(x, y, z, 0xBA1Du) % 100u) < 35u;
                        v = uint8_t(bare || !hairE ? skinE : hairE);
                        ++kept;
                    } else {
                        v = 0;
                        ++gone;
                    }
                }
        std::printf("  zombie   no hat: %d cap voxels his scalp, %d gone\n", kept, gone);
    }
    // every slot of his off (unsummoned)
    void hide(World &world) {
        for (int s = 0; s < kPlayerBodySlots; ++s) world.setFlyerInstance(slot0_ + s, 0, nullptr, 0, 0, 0, nullptr, false);
        havePrev_ = false;
    }
    bool ready() const { return (grid_ || !parts_.empty()) && !clips_.empty() && clips_[kIdle].frames > 0; }

    // `feet` where he stands, `fwd` the way the camera looks (only its
    // horizontal part is used), `st` what he is doing, `show` false in first person.
    void publish(World &world, float dt, const Vec3 &feet, const Vec3 &fwd, const State &st, bool show) {
        if (!ready()) return;
        handOk_ = false, handLOk_ = false;
        // THE RAGDOLL HAS HIM while he is dead (startRagdoll) -- and lets go with the respawn
        if (rag_ && !st.dead) rag_ = false;
        // ...OR HE IS MEAT (shattered): nothing of him drawn until he gets up
        if (gone_ && !st.dead) gone_ = false;
        if (gone_) {
            for (int s = 0; s < kPlayerBodySlots; ++s)
                world.setFlyerInstance(slot0_ + s, 0, nullptr, 0, 0, 0, nullptr, false);
            havePrev_ = false;
            return;
        }
        if (rag_) {
            stepRagdoll(world, dt);
            return;
        }
        if (!show) {
            for (int s = 0; s < kPlayerBodySlots; ++s)
                world.setFlyerInstance(slot0_ + s, 0, nullptr, 0, 0, 0, nullptr, false);
            havePrev_ = false;
            return;
        }
        const bool airborne = st.airborne;
        // THE GROUND SPEED, off the feet's own travel, eased so a frame
        // that hitched does not flick him from run to idle
        if (dt > 0.0f && havePrev_) {
            const float dx = feet.x - prev_.x, dz = feet.z - prev_.z;
            const float v = std::sqrt(dx * dx + dz * dz) / dt;
            speed_ += (std::fmin(v, 40.0f) - speed_) * (1.0f - std::exp(-10.0f * dt));
        }
        prev_ = feet, havePrev_ = true;
        // HEADING: the look's, eased -- a flick of the mouse turns him, not snaps him
        const float fl = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
        if (fl > 1e-4f) {
            const float want = std::atan2(-fwd.x / fl, -fwd.z / fl);
            float d = want - yaw_;
            while (d > 3.14159265f) d -= 6.2831853f;
            while (d < -3.14159265f) d += 6.2831853f;
            yaw_ += d * (1.0f - std::exp(-14.0f * dt));
        }
        // -- THE CLIP FOR WHAT HE IS DOING, AND HOW FAST IT PLAYS ------------------------------------------------
        const auto has = [&](int i) { return i >= 0 && clips_[size_t(i)].frames > 0; };
        const auto paced = [&](int i, float floorSpeed) {   // a travelling clip, sped to the ground speed
            return std::sqrt(speed_ / std::fmax(floorSpeed, clips_[size_t(i)].speed));
        };
        // the jump: off the ground, and how long -- a hop down a step is not a landing
        if (airborne) airT_ += dt;
        if (!airborne && wasAir_ && airT_ > 0.35f && !st.swimming && speed_ < kRunFrom) act("jump_land", false, 0.55f);
        if (airborne && !wasAir_) act("jump_start", false, 0.35f);
        if (!airborne) airT_ = 0.0f;
        wasAir_ = airborne;
        int c = kIdle;
        float rate = 1.0f;
        const int jump = find("jump"), swimF = find("swim_fwd"), swimI = find("swim_idle"), death = find("death01");
        const int crouchF = find("crouch_fwd"), crouchI = find("crouch_idle"), sprint = find("sprint");
        // RIDING (user 2026-10-20: "make the 3rd person model looks right when riding the horse"): the library's own
        // sitting_idle, whatever the ground speed -- the horse is doing the walking -- with his legs opened round the
        // horse's barrel (poseRide) and his hips set down on the saddle (see the placement below)
        const int sitIdle = find("sitting_idle");
        if (st.riding && !st.dead && has(sitIdle)) {
            c = sitIdle;
            emote_ = -1;
        } else if (st.dead && has(death)) {
            c = death;
        } else if (st.swimming && has(swimI)) {
            c = speed_ > kWalkFrom && has(swimF) ? swimF : swimI;
            if (c == swimF) rate = std::fmax(0.6f, std::fmin(1.6f, speed_ / 2.0f));   // (a stroke has no stride to match)
        } else if (airborne) {
            if (has(jump)) c = jump;
            else c = kRun, rate = 0.0f;   // the jog's stride held, legs apart -- not a run in mid-air
        } else if (st.crouch > 0.5f && has(crouchI)) {
            c = speed_ > kWalkFrom && has(crouchF) ? crouchF : crouchI;
            if (c == crouchF) rate = paced(crouchF, 0.3f);
        } else if (speed_ > kSprintFrom && has(sprint)) {
            c = sprint, rate = paced(sprint, 1.0f);
        } else if (speed_ > kRunFrom && clips_[kRun].frames > 0) {
            c = kRun, rate = paced(kRun, 0.5f);
        } else if (speed_ > kWalkFrom && clips_[kWalk].frames > 0) {
            c = kWalk, rate = paced(kWalk, 0.3f);
        } else if (st.gun) {
            const int aim = find("pistol_aim_neutral"), hold = find("pistol_idle");
            if (st.aiming && has(aim)) c = aim;
            else if (has(hold)) c = hold;
        }
        // ...UNLESS AN EMOTE IS UP (/anim), and only while he stands still on the ground
        if (emote_ >= 0) {
            if (st.dead || airborne || st.swimming || speed_ > kWalkFrom || st.crouch > 0.5f) {
                emote_ = -1;
            } else {
                const ClipData &ec = clips_[size_t(emote_)];
                emoteT_ += dt;
                // "_enter" goes on into its "_idle" when it is done
                if (ec.once && emoteT_ >= ec.seconds && ec.name.size() > 6 &&
                    ec.name.compare(ec.name.size() - 6, 6, "_enter") == 0) {
                    const int next = find((ec.name.substr(0, ec.name.size() - 6) + "_idle").c_str());
                    if (next >= 0) emote_ = next, emoteT_ = 0.0f;
                }
                c = emote_;
            }
        }
        if (grid_ && c >= kClips) c = kIdle;   // (the grid bake has only the first three)
        if (c != clip_) {
            // THE CROSS-FADE STARTS FROM WHAT IS ON SCREEN, not from the old clip's next frame
            from_ = shown_;
            blend_ = 0.0f;
            // walk <-> run <-> sprint keep their place in the stride; anything else starts over
            const bool stride = (c == kWalk || c == kRun || c == sprint) && (clip_ == kWalk || clip_ == kRun || clip_ == sprint);
            if (!stride) phase_ = 0.0f;
            if (c == kRun && rate == 0.0f) phase_ = 0.25f;
            clip_ = c;
        }
        const ClipData &cd = clips_[size_t(c)];
        phase_ += dt * rate / std::fmax(0.05f, cd.seconds);
        // A ONE-SHOT HOLDS ITS LAST FRAME (the death stays down); a loop wraps
        phase_ = cd.once ? std::fmin(phase_, 1.0f) : phase_ - std::floor(phase_);
        blend_ = std::fmin(1.0f, blend_ + dt / kBlendS);
        if (grid_) {
            publishGrid(world, Clip(c), feet);
            return;
        }
        // THE POSE: between two baked frames, each part slerped and lerped
        const size_t np = parts_.size();
        shown_.resize(np);
        for (size_t p = 0; p < np; ++p) {
            Pose q = take(cd, phase_, p);
            if (blend_ < 1.0f && from_.size() == np) q = mix(from_[p], q, smooth(blend_));
            shown_[p] = q;
        }
        // -- THE STRIDE, SWUNG (user 2026-12-03: port "the players movement animations" from BitClient -- "just do
        //    walking and running", the clips kept "behind a switch"): walk, jog and sprint are not played off the
        //    clips any more but SWUNG -- see poseStride. /stride clips puts the baked clips back (gBodyWalkClips)
        if (walkSwung() && (c == kWalk || c == kRun || c == sprint) && !airborne && !st.swimming && !st.riding && !st.dead &&
            st.crouch <= 0.5f && emote_ < 0)
            poseStride(phase_);
        // -- THE GUN, HELD AND AIMED WHERE HE LOOKS (user 2026-10-13: "fix the third person model when aiming the gun,
        //    it doesnt aim right"): the pistol clips on his arms, head and chest whatever the legs are doing -- they
        //    were the standing clip only, so walking dropped the aim -- and, down the sights, neutral blended toward
        //    pistol_aim_up / _down by the look's pitch (full at kAimFullPitch). Mirrored onto his right (see take)
        if (st.gun && !st.dead && !st.swimming) {
            const int aim = find("pistol_aim_neutral"), hold = find("pistol_idle");
            const int up = find("pistol_aim_up"), down = find("pistol_aim_down");
            const float pitch = std::atan2(fwd.y, std::fmax(fl, 1e-4f));
            const int g = st.aiming && has(aim) ? aim : has(hold) ? hold : -1;
            if (g >= 0) {
                const int tilt = pitch > 0.0f ? up : down;
                const float tw = std::fmin(1.0f, std::fabs(pitch) / kAimFullPitch);
                for (size_t p = 0; p < np; ++p) {
                    if (!upper(p)) continue;
                    Pose q = take(clips_[size_t(g)], 0.0f, p);
                    if (g == aim && has(tilt)) q = mix(q, take(clips_[size_t(tilt)], 0.0f, p), tw);
                    shown_[p] = q;
                }
                glueUpper(clips_[size_t(g)], 0.0f, 1.0f);
            }
        }
        // -- THE BOW (user 2026-10-20: "theres no animation in 3rd person. so create a correct bow/draw back animation")
        bowOn_ = st.bow && !st.dead && !st.swimming;
        bowW_ = bowOn_ ? std::fmin(1.0f, bowW_ + dt / kBowInS) : 0.0f;
        bowUp_ += ((st.draw > 0.0f ? 1.0f : 0.0f) - bowUp_) * (1.0f - std::exp(-(st.draw > 0.0f ? 14.0f : 5.0f) * dt));
        if (st.riding && !st.dead) poseRide();
        spearHold_ = 0.0f;
        if (bowOn_) poseBow(fwd, st.draw);
        else if (st.paddle >= 0.0f && st.paddleW > 0.0f && !st.dead && !st.swimming) posePaddle(st.paddle, st.paddleW);
        // (THE ROD'S CAST rides the same two clocks on its own angles -- gBodyRodCast, set by app_frame.cpp: the spear's
        //  wind-up takes the arm back and up, which swings a rod held forward DOWN; a cast lifts it UP and back first --
        //  user 2026-11-28: "your moving the rod downwards, it should be moving upwards")
        else if (st.spearThrow >= 0.0f && st.spearThrow < 1.0f && !st.dead && !st.swimming)
            gBodyRodCast ? poseSpear(1.0f, st.spearThrow, kRodBack, kRodThrough, kRodTwist, kRodTwistThrough)
                         : poseSpear(1.0f, st.spearThrow);
        else if (st.spearCock > 0.0f && !st.dead && !st.swimming)
            gBodyRodCast ? poseSpear(st.spearCock, -1.0f, kRodBack, kRodThrough, kRodTwist, kRodTwistThrough)
                         : poseSpear(st.spearCock, -1.0f);
        else if (st.swing >= 0.0f && st.swing < 1.0f && !st.dead && !st.swimming) poseSwing(st.swing, fwd);
        if (st.zombie && !st.dead && !st.swimming && !st.riding) poseZombie(st.claw, st.rise);
        // -- ...AND THE ONE-SHOT OVER IT (act): eased in and out, on the upper body alone or the whole of him ------
        if (act_ >= 0) {
            const ClipData &ac = clips_[size_t(act_)];
            actT_ += dt * actRate_;
            if (actT_ >= ac.seconds || st.dead) {
                act_ = -1;
            } else {
                const float w = smooth(std::fmin(1.0f, std::fmin(actT_ / 0.08f, (ac.seconds - actT_) / 0.15f)));
                const float u = actT_ / std::fmax(0.05f, ac.seconds);
                int laid = 0;
                for (size_t p = 0; p < np; ++p)
                    if (!actUpper_ || upper(p)) shown_[p] = mix(shown_[p], take(ac, u, p), w), ++laid;
                if (actUpper_) glueUpper(ac, u, w);
                static const bool kLog = std::getenv("V2_BODY_LOG") != nullptr;
                if (kLog && u >= 0.5f && u - dt * actRate_ / std::fmax(0.05f, ac.seconds) < 0.5f)
                    std::printf("body: %s half way -- weight %.2f on %d of %zu parts\n", ac.name.c_str(), double(w), laid, np),
                        std::fflush(stdout);
            }
        }
        // ...SEATED: `feet` is the saddle, and the hips' underside goes on it -- the whole of him let down by where
        // the sitting clip has his hips over its own floor
        Vec3 base = feet;
        if (st.riding && !st.dead) {
            const int hp = partIndex("hips");
            if (hp >= 0) {
                const float vs0 = voxM_ / VOXEL_M;
                const float *md = parts_[size_t(hp)].mid;
                base.y -= placed(hp, Vec3(md[0] * vs0, md[1] * vs0, 0.0f)).z;
            }
        }
        // INTO THE WORLD: the bake's space is .vox (x, y, z up) and the model's is
        // the engine's (x, y up, z) -- the swap P on both sides of the turn -- and
        // then the heading H about y, and the feet.
        const float cy = std::cos(yaw_), sy = std::sin(yaw_);
        // (times the part's voxel over the world's: the 1 cm body's models are meshed at VOXEL_M a voxel, as every
        //  flyer is, and drawn a tenth that size -- rig.txt's "voxel" line)
        const float vs = voxM_ / VOXEL_M;
        const float H[9] = {cy * vs, 0.0f, sy * vs, 0.0f, vs, 0.0f, -sy * vs, 0.0f, cy * vs};
        // each part's placement, published after the loop (the first-person shadow's drop is known only once all are)
        pubs_.resize(np);
        float lowestY = 1e30f;   // the bottom of the lowest part the shadow keeps (not a shoe or a calf)
        for (size_t p = 0; p < np; ++p) {
            float R[9];
            toMat(shown_[p].q, R);
            // P R P: rows and columns 1 and 2 swapped
            const float PRP[9] = {R[0], R[2], R[1], R[6], R[8], R[7], R[3], R[5], R[4]};
            float m[9];
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    m[i * 3 + j] = H[i * 3 + 0] * PRP[0 + j] + H[i * 3 + 1] * PRP[3 + j] + H[i * 3 + 2] * PRP[6 + j];
            // (an edited part's box sits off the baked one's corner by `off`, in the bake's space: turned with it)
            const float *o = parts_[p].off;
            const float t[3] = {shown_[p].t[0] + R[0] * o[0] + R[1] * o[1] + R[2] * o[2],
                                shown_[p].t[1] + R[3] * o[0] + R[4] * o[1] + R[5] * o[2],
                                shown_[p].t[2] + R[6] * o[0] + R[7] * o[1] + R[8] * o[2]};
            const float pt[3] = {t[0] / vs, t[2] / vs, t[1] / vs};   // P t (metres -- H carries vs, so not scaled)
            const float tx = base.x + H[0] * pt[0] + H[1] * pt[1] + H[2] * pt[2];
            const float ty = base.y + H[3] * pt[0] + H[4] * pt[1] + H[5] * pt[2];
            const float tz = base.z + H[6] * pt[0] + H[7] * pt[1] + H[8] * pt[2];
            // the motion anchor: the part's own middle, where it is this frame
            const float *md = parts_[p].mid;
            const float ml[3] = {md[0], md[2], md[1]};   // P mid -- the model's own layout
            const float anchor[3] = {tx + m[0] * ml[0] + m[1] * ml[1] + m[2] * ml[2],
                                     ty + m[3] * ml[0] + m[4] * ml[1] + m[5] * ml[2],
                                     tz + m[6] * ml[0] + m[7] * ml[1] + m[8] * ml[2]};
            // THE RIGHT FIST, for what the hand holds (see hand()): the middle of the forearm rod's last voxel, and a
            // frame turned with the forearm from where it hangs at rest in idle. LOWERARM_L, AND THAT IS NOT A SLIP:
            // the bake's z-up space reaches the engine's y-up one through P, a swap of two axes -- a MIRROR -- so the
            // bake's left arm (+x) is the one on his right on screen (checked from behind in F5: the axe was in his
            // left hand with _r). That rod reaches out along +x, so its hand end is its box's far x.
            if (parts_[p].name == "lowerarm_l") {
                const float lp[3] = {2.0f * ml[0] - 0.5f * VOXEL_M, ml[1], ml[2]};
                for (int i = 0; i < 3; ++i)
                    handP_[i] = (i == 0 ? tx : i == 1 ? ty : tz) + m[i * 3 + 0] * lp[0] + m[i * 3 + 1] * lp[1] + m[i * 3 + 2] * lp[2];
                float R0[9];
                toMat(clips_[kIdle].pose[p].q, R0);   // idle, frame 0
                // Rrel = R R0^T, in the bake's space: how far the forearm has turned from hanging
                float Rr[9];
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j)
                        Rr[i * 3 + j] = R[i * 3 + 0] * R0[j * 3 + 0] + R[i * 3 + 1] * R0[j * 3 + 1] + R[i * 3 + 2] * R0[j * 3 + 2];
                // the body's right, up and forward ON SCREEN, in the bake's space: +x (the mirror above), z up, -y
                static const float kAxes[3][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, -1.0f, 0.0f}};
                for (int a = 0; a < 3; ++a) {
                    const float *v = kAxes[a];
                    const float b[3] = {Rr[0] * v[0] + Rr[1] * v[1] + Rr[2] * v[2], Rr[3] * v[0] + Rr[4] * v[1] + Rr[5] * v[2],
                                        Rr[6] * v[0] + Rr[7] * v[1] + Rr[8] * v[2]};
                    // ...turned, then into the world: P (y and z swapped), then the heading
                    const float e[3] = {b[0], b[2], b[1]};
                    handB_[0 * 3 + a] = cy * e[0] + sy * e[2];
                    handB_[1 * 3 + a] = e[1];
                    handB_[2 * 3 + a] = -sy * e[0] + cy * e[2];
                }
                handOk_ = parts_[p].model >= 0;
            }
            // ...AND THE LEFT FIST, the bow's (bowFist): lowerarm_r reaches out along -x, so its hand end is its box's
            // NEAR x -- the middle of its first voxel
            if (parts_[p].name == "lowerarm_r") {
                const float lp[3] = {0.5f * VOXEL_M, ml[1], ml[2]};
                for (int i = 0; i < 3; ++i)
                    handLP_[i] = (i == 0 ? tx : i == 1 ? ty : tz) + m[i * 3 + 0] * lp[0] + m[i * 3 + 1] * lp[1] + m[i * 3 + 2] * lp[2];
                handLOk_ = parts_[p].model >= 0;
            }
            // FIRST PERSON (shadow only): no shoes or calves -- an unseen block standing on the ground darkens the ground
            // under it to black, two black shoe prints at your feet (user 2026-10-13: "dark feet shadow artifact")
            const bool lowLeg = parts_[p].name.rfind("foot_", 0) == 0 || parts_[p].name.rfind("calf_", 0) == 0;
            PubSlot &pb = pubs_[p];
            std::memcpy(pb.m, m, sizeof pb.m);
            pb.tx = tx, pb.ty = ty, pb.tz = tz, pb.lowLeg = lowLeg;
            std::memcpy(pb.anchor, anchor, sizeof pb.anchor);
            if (!lowLeg && parts_[p].model >= 0)   // its box's lowest corner (0 .. 2 mid on each of its own axes)
                for (int k = 0; k < 8; ++k) {
                    const float cx = (k & 1) ? 2.0f * ml[0] : 0.0f, cyy = (k & 2) ? 2.0f * ml[1] : 0.0f, cz = (k & 4) ? 2.0f * ml[2] : 0.0f;
                    lowestY = std::fmin(lowestY, ty + m[3] * cx + m[4] * cyy + m[5] * cz);
                }
        }
        // -- ...AND THAT SHADOW STANDS ON THE GROUND (user 2026-10-18: "can you move the shadow further underneath the
        //    feet") -- with its shoes and calves gone the shadow's lowest part was the knee, half a metre up, so the
        //    sun laid its shadow down that far off the feet (further the lower the sun). In first person the body the
        //    shadow is cast by is let down until its lowest kept part meets the ground: the shadow starts at your
        //    feet. Only the shadow -- third person draws him as he is.
        // (not on a horse: he is up there on purpose, and his shadow with him)
        const float drop = (shadowOnly(world) && !st.riding && lowestY < 1e29f) ? std::fmax(0.0f, lowestY - feet.y) : 0.0f;
        // ...AND THE FISTS COME DOWN WITH IT (user 2026-10-20: "when walking, the tools shadow is not connected to the
        // player"): the tool's shadow is placed at hand() (heldInFist -> gHeldFist*), and the drop -- which changes
        // with every stride as the knees swing -- had let the body's shadow down without it
        handP_[1] -= drop, handLP_[1] -= drop;
        for (size_t p = 0; p < np; ++p) {
            const PubSlot &pb = pubs_[p];
            if (parts_[p].model < 0 || (pb.lowLeg && shadowOnly(world)))   // (drawn away in the edit -- applyEdit)
                world.setFlyerInstance(slot0_ + int(p), 0, nullptr, 0, 0, 0, nullptr, false);
            else {
                const float an[3] = {pb.anchor[0], pb.anchor[1] - drop, pb.anchor[2]};
                world.setFlyerInstance(slot0_ + int(p), parts_[p].model, pb.m, pb.tx, pb.ty - drop, pb.tz, nullptr,
                                       true, nullptr, an);
            }
        }
    }

  private:
    struct PubSlot { float m[9]; float tx, ty, tz; float anchor[3]; bool lowLeg; };
    std::vector<PubSlot> pubs_;   // publish's per-part placements (the shadow's drop needs all of them first)

    // -- THE RAGDOLL'S INSIDES (see startRagdoll) ----------------------------------------------------------------------
    // A part's four particles sit at its box's corners (0,0,0), (X,Y,0), (X,0,Z), (0,Y,Z) in its model space -- a
    // regular tetrahedron for a cube, and every point of the box is a fixed affine mix of the four (tetW).
    static constexpr float kRagH = 1.0f / 120.0f;   // the step
    static constexpr float kRagDamp = 0.998f;       // the air's drag a step
    static constexpr float kRagFriction = 0.55f;    // what of its sideways speed a part on the ground keeps a step
    static constexpr int kRagIters = 10;
    static constexpr int kEdge[6][2] = {{0, 1}, {0, 2}, {0, 3}, {1, 2}, {1, 3}, {2, 3}};
    struct RagJoint {
        int a = -1, b = -1;       // the parent and the child
        float wa[4], wb[4];       // the joint as a mix of each one's four particles
    };
    std::vector<Vec3> rx_, rp_;                   // the particles, now and a step ago (4 a part)
    std::vector<std::array<float, 3>> rBox_;      // each part's box in its model space
    std::vector<float> rRest_;                    // each part's six edge lengths
    std::vector<RagJoint> rJoint_;
    std::vector<float> rGround_;                  // the ground under each part's eight corners, this step
    static constexpr float kRagFold = 0.62f;      // the least of a chain's standing span it may fold to
    struct RagFold { int a, b; float min; };
    std::vector<RagFold> rFold_;
    struct RagPair { int a, b; };
    std::vector<RagPair> rCollide_;
    bool rag_ = false;
    float ragAcc_ = 0.0f;
    std::vector<VoxModel> partVox_;   // each part's voxels as worn (load, applyEdit) -- the death's meat (bakeVolume)
    bool gone_ = false;               // dead and broken into meat (shattered)
    Vec3 goneAt_ = Vec3(0.0f, 0.0f, 0.0f);

    static float dist(const Vec3 &a, const Vec3 &b) { return std::sqrt(dot(b - a, b - a)); }
    Vec3 centre(size_t p) const { return (rx_[p * 4] + rx_[p * 4 + 1] + rx_[p * 4 + 2] + rx_[p * 4 + 3]) * 0.25f; }
    int find_part(const char *name) const {
        for (size_t p = 0; p < parts_.size(); ++p)
            if (parts_[p].name == name) return int(p);
        return -1;
    }
    // the weights of a point of part p's box (model space L) on its four particles
    void tetW(size_t p, const float L[3], float w[4]) const {
        const std::array<float, 3> &b = rBox_[p];
        tetWUnit(L[0] / b[0], L[1] / b[1], L[2] / b[2], w);
    }
    static void tetWUnit(float u, float v, float s, float w[4]) {
        const float a = 0.5f * (u + v - s), b = 0.5f * (u - v + s), c = 0.5f * (-u + v + s);
        w[0] = 1.0f - a - b - c, w[1] = a, w[2] = b, w[3] = c;
    }
    Vec3 mixOf(size_t p, const float w[4]) const {
        return rx_[p * 4] * w[0] + rx_[p * 4 + 1] * w[1] + rx_[p * 4 + 2] * w[2] + rx_[p * 4 + 3] * w[3];
    }
    // move the point (weights w) of part p by d, through its particles
    void nudge(size_t p, const float w[4], const Vec3 &d, float s) {
        for (int i = 0; i < 4; ++i) rx_[p * 4 + size_t(i)] += d * (w[i] / s);
    }
    // part p as a capsule: the segment down its box's longest axis, the radius half its thinnest side
    void capsule(size_t p, Vec3 *s0, Vec3 *s1, float *r) const {
        const Vec3 &x0 = rx_[p * 4], &x1 = rx_[p * 4 + 1], &x2 = rx_[p * 4 + 2], &x3 = rx_[p * 4 + 3];
        const std::array<float, 3> &b = rBox_[p];
        const float vs = voxM_ / VOXEL_M;
        const Vec3 ax[3] = {(x1 + x2 - x3 - x0) * 0.5f, (x1 + x3 - x2 - x0) * 0.5f, (x2 + x3 - x1 - x0) * 0.5f};   // full edges
        const int L = b[0] >= b[1] && b[0] >= b[2] ? 0 : (b[1] >= b[2] ? 1 : 2);
        const float thin = std::fmin(b[(L + 1) % 3], b[(L + 2) % 3]) * vs;
        *r = 0.5f * thin;
        const float len = b[size_t(L)] * vs;
        const float k = len > thin ? 0.5f * (len - thin) / len : 0.0f;   // the axis less a radius at each end
        const Vec3 c = centre(p);
        *s0 = c - ax[L] * k;
        *s1 = c + ax[L] * k;
    }
    // the nearest points of two segments
    static void segClosest(const Vec3 &p1, const Vec3 &q1, const Vec3 &p2, const Vec3 &q2, Vec3 *c1, Vec3 *c2) {
        const Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
        const float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
        float s = 0.0f, t = 0.0f;
        if (a <= 1e-8f && e <= 1e-8f) {
        } else if (a <= 1e-8f) {
            t = std::fmin(1.0f, std::fmax(0.0f, f / e));
        } else {
            const float c = dot(d1, r);
            if (e <= 1e-8f) {
                s = std::fmin(1.0f, std::fmax(0.0f, -c / a));
            } else {
                const float bb = dot(d1, d2), den = a * e - bb * bb;
                s = den > 1e-8f ? std::fmin(1.0f, std::fmax(0.0f, (bb * f - c * e) / den)) : 0.0f;
                t = (bb * s + f) / e;
                if (t < 0.0f) t = 0.0f, s = std::fmin(1.0f, std::fmax(0.0f, -c / a));
                else if (t > 1.0f) t = 1.0f, s = std::fmin(1.0f, std::fmax(0.0f, (bb - c) / a));
            }
        }
        *c1 = p1 + d1 * s;
        *c2 = p2 + d2 * t;
    }
    // shift a whole part (its four particles alike)
    void shift(size_t p, const Vec3 &d) {
        for (int i = 0; i < 4; ++i) rx_[p * 4 + size_t(i)] += d;
    }

    void ragStep() {
        const size_t np = parts_.size();
        const float h = kRagH;
        for (size_t i = 0; i < rx_.size(); ++i) {
            const Vec3 v = (rx_[i] - rp_[i]) * kRagDamp;
            rp_[i] = rx_[i];
            rx_[i] = rx_[i] + v + Vec3(0.0f, -9.81f * h * h, 0.0f);
        }
        // the eight corners' weights (the same for every box) and the ground under each, once a step
        static float cw[8][4];
        static bool cwOk = false;
        if (!cwOk) {
            for (int k = 0; k < 8; ++k) tetWUnit(float(k & 1), float((k >> 1) & 1), float((k >> 2) & 1), cw[k]);
            cwOk = true;
        }
        rGround_.resize(np * 8);
        for (size_t p = 0; p < np; ++p)
            for (int k = 0; k < 8; ++k) {
                const Vec3 c = mixOf(p, cw[k]);
                rGround_[p * 8 + size_t(k)] = ground ? ground(c.x, c.z) : -1e30f;
            }
        for (int it = 0; it < kRagIters; ++it) {
            // each limb rigid: its tetrahedron's six edges at their length
            for (size_t p = 0; p < np; ++p)
                for (int e = 0; e < 6; ++e) {
                    Vec3 &a = rx_[p * 4 + size_t(kEdge[e][0])], &b = rx_[p * 4 + size_t(kEdge[e][1])];
                    const Vec3 d = b - a;
                    const float len = std::sqrt(dot(d, d));
                    if (len < 1e-6f) continue;
                    const Vec3 c = d * (0.5f * (len - rRest_[p * 6 + size_t(e)]) / len);
                    a += c;
                    b -= c;
                }
            // the joints: the point each pair shares, where both say it is
            for (const RagJoint &J : rJoint_) {
                const Vec3 d = mixOf(size_t(J.b), J.wb) - mixOf(size_t(J.a), J.wa);
                float s = 0.0f;
                for (int i = 0; i < 4; ++i) s += J.wa[i] * J.wa[i] + J.wb[i] * J.wb[i];
                nudge(size_t(J.a), J.wa, d, s);
                nudge(size_t(J.b), J.wb, d * -1.0f, s);
            }
            // no chain folded flat
            for (const RagFold &F : rFold_) {
                const Vec3 ca = centre(size_t(F.a)), cb = centre(size_t(F.b));
                const Vec3 d = cb - ca;
                const float len = std::sqrt(dot(d, d));
                if (len >= F.min || len < 1e-6f) continue;
                const Vec3 c = d * (0.5f * (F.min - len) / len);
                shift(size_t(F.a), c * -1.0f);
                shift(size_t(F.b), c);
            }
            // no limb through another
            for (const RagPair &P : rCollide_) {
                Vec3 a0, a1, b0, b1, pa, pb;
                float ra, rb;
                capsule(size_t(P.a), &a0, &a1, &ra);
                capsule(size_t(P.b), &b0, &b1, &rb);
                segClosest(a0, a1, b0, b1, &pa, &pb);
                const Vec3 d = pb - pa;
                const float len = std::sqrt(dot(d, d));
                if (len >= ra + rb || len < 1e-6f) continue;
                const Vec3 c = d * (0.5f * (ra + rb - len) / len);
                shift(size_t(P.a), c * -1.0f);
                shift(size_t(P.b), c);
            }
            // the ground: no corner of any box under it
            for (size_t p = 0; p < np; ++p)
                for (int k = 0; k < 8; ++k) {
                    const float gy = rGround_[p * 8 + size_t(k)];
                    const float cy = mixOf(p, cw[k]).y;
                    if (cy >= gy) continue;
                    float s = 0.0f;
                    for (int i = 0; i < 4; ++i) s += cw[k][i] * cw[k][i];
                    nudge(p, cw[k], Vec3(0.0f, gy - cy, 0.0f), s);
                }
        }
        // ...and what lies on it drags: a part with a corner on the ground keeps kRagFriction of its sideways speed
        for (size_t p = 0; p < np; ++p) {
            bool touch = false;
            for (int k = 0; k < 8 && !touch; ++k) touch = mixOf(p, cw[k]).y < rGround_[p * 8 + size_t(k)] + 0.02f;
            if (!touch) continue;
            for (int i = 0; i < 4; ++i) {
                const size_t q = p * 4 + size_t(i);
                rp_[q].x = rx_[q].x - (rx_[q].x - rp_[q].x) * kRagFriction;
                rp_[q].z = rx_[q].z - (rx_[q].z - rp_[q].z) * kRagFriction;
            }
        }
    }

    // step it to now and put every limb where its four particles say -- turned by its tetrahedron's frame
    void stepRagdoll(World &world, float dt) {
        ragAcc_ += std::fmin(std::fmax(dt, 0.0f), 0.1f);
        for (int n = 0; ragAcc_ >= kRagH && n < 12; ++n) {
            ragAcc_ -= kRagH;
            ragStep();
        }
        if (ragAcc_ >= kRagH) ragAcc_ = 0.0f;   // (a long hitch is not caught up)
        const float vs = voxM_ / VOXEL_M;
        for (size_t p = 0; p < parts_.size(); ++p) {
            if (parts_[p].model < 0) {
                world.setFlyerInstance(slot0_ + int(p), 0, nullptr, 0, 0, 0, nullptr, false);
                continue;
            }
            const Vec3 &x0 = rx_[p * 4], &x1 = rx_[p * 4 + 1], &x2 = rx_[p * 4 + 2], &x3 = rx_[p * 4 + 3];
            const std::array<float, 3> &b = rBox_[p];
            // the box's three edges out of its corners: x1+x2-x3-x0 = 2 X e0, and so on
            const Vec3 c0 = (x1 + x2 - x3 - x0) * (0.5f / b[0]);
            const Vec3 c1 = (x1 + x3 - x2 - x0) * (0.5f / b[1]);
            Vec3 e0 = c0 * (1.0f / std::fmax(1e-6f, std::sqrt(dot(c0, c0))));
            Vec3 e1 = c1 - e0 * dot(c1, e0);
            e1 = e1 * (1.0f / std::fmax(1e-6f, std::sqrt(dot(e1, e1))));
            const Vec3 e2(e0.y * e1.z - e0.z * e1.y, e0.z * e1.x - e0.x * e1.z, e0.x * e1.y - e0.y * e1.x);
            const float m[9] = {vs * e0.x, vs * e1.x, vs * e2.x, vs * e0.y, vs * e1.y, vs * e2.y, vs * e0.z, vs * e1.z, vs * e2.z};
            const Vec3 C = centre(p);
            const float hx = 0.5f * b[0], hy = 0.5f * b[1], hz = 0.5f * b[2];
            const float tx = C.x - (m[0] * hx + m[1] * hy + m[2] * hz);
            const float ty = C.y - (m[3] * hx + m[4] * hy + m[5] * hz);
            const float tz = C.z - (m[6] * hx + m[7] * hy + m[8] * hz);
            const float anchor[3] = {C.x, C.y - ragSinkM, C.z};
            world.setFlyerInstance(slot0_ + int(p), parts_[p].model, m, tx, ty - ragSinkM, tz, nullptr, true, nullptr, anchor);
        }
    }
    // -- ON THE GRID (user 2026-10-12: "rebake the man at 5cm" -> "make sure its aligned to the grid") ---------------
    // tools/bake_player.py rocketbox5cmgrid: every clip frame voxelised afresh on an axis-aligned grid at kGridYaws
    // sub-headings (game/assets/player5cm/grid/<clip>/<yaw>_<frame>.vox). Drawn the songbirds' gridLock way: the
    // heading quantised to 4 x kGridYaws, the sub-heading baked into the voxels, the rest a WHOLE quarter turn of the
    // instance, and the box's corner snapped to the voxel lattice -- so every voxel of him sits on the world's grid
    // (the 10 cm grid's points are all 5 cm points) at every moment. A frame is shown as it is: a blend between two
    // would be a turn off the grid.
    bool loadGrid(World &world, const std::string &dir) {
        std::vector<uint8_t> raw;
        std::string err;
        if (!voxReadFile(dir + "/grid.txt", &raw, &err) || raw.empty()) return false;
        std::istringstream in(std::string(raw.begin(), raw.end()));
        std::string l;
        int yaws = 0;
        float vm = 0.0f;
        while (std::getline(in, l)) {
            if (l.empty() || l[0] == '#') continue;
            char name[64] = {};
            int a = 0, b = 0, cc = 0, dd = 0;
            float sec = 1.0f, spd = 0.0f;
            if (std::sscanf(l.c_str(), "voxel %f", &vm) == 1) continue;
            if (std::sscanf(l.c_str(), "yaws %d", &yaws) == 1) continue;
            if (std::sscanf(l.c_str(), "yaw %d %d %d %d", &a, &b, &cc, &dd) == 4) {
                if (a >= 0 && a < kGridYawsMax) gridDims_[a][0] = b, gridDims_[a][1] = cc, gridDims_[a][2] = dd;
                continue;
            }
            if (std::sscanf(l.c_str(), "clip %63s %d %f %f", name, &a, &sec, &spd) == 4) {
                const std::string nm = name;
                const int ci = nm == "idle" ? kIdle : nm == "walk" ? kWalk : kRun;
                clips_[ci].frames = a, clips_[ci].seconds = sec, clips_[ci].speed = spd;
            }
        }
        if (!(vm > 0.0f) || yaws <= 0 || yaws > kGridYawsMax) return false;
        static const char *kNames[kClips] = {"idle", "walk", "run"};
        for (int ci = 0; ci < kClips; ++ci) {
            const int n = clips_[ci].frames;
            for (int y = 0; y < yaws; ++y)
                for (int f = 0; f < n; ++f) {
                    char path[600];
                    std::snprintf(path, sizeof(path), "%s/grid/%s/%d_%02d.vox", dir.c_str(), kNames[ci], y, f);
                    VoxModel mo;
                    int sx = 0, sy = 0, sz = 0;
                    const int id = voxLoad(path, &mo, &err) ? world.addFlyerModel(mo, "player body", &sx, &sy, &sz) : -1;
                    if (id < 0) {
                        std::fprintf(stderr, "v2: player body %s: %s -- not on the grid\n", path, err.c_str());
                        for (auto &g : gridModel_) g.clear();
                        for (auto &c : clips_) c = ClipData{};
                        return false;
                    }
                    gridModel_[ci].push_back(id);   // [yaw * frames + frame]
                }
        }
        voxM_ = vm, gridYaws_ = yaws, grid_ = true;
        std::printf("  player   body: ON THE GRID at %.0f cm, %d headings, idle %d / walk %d (%.2f m/s) / run %d (%.2f m/s) "
                    "frames\n", double(voxM_ * 100.0f), 4 * yaws, clips_[kIdle].frames, clips_[kWalk].frames,
                    double(clips_[kWalk].speed), clips_[kRun].frames, double(clips_[kRun].speed));
        return true;
    }
    void publishGrid(World &world, Clip c, const Vec3 &feet) {
        const ClipData &cd = clips_[c];
        const int f = std::min(cd.frames - 1, int(phase_ * float(cd.frames)));
        // the heading, to the nearest of 4 x gridYaws_: the sub-heading picks the bake, the quarter turns the instance
        const int nh = 4 * gridYaws_;
        int idx = int(std::lround(yaw_ / (6.2831853f / float(nh))));
        idx = ((idx % nh) + nh) % nh;
        const int sub = idx % gridYaws_, quarter = idx / gridYaws_;
        static const float kC[4] = {1.0f, 0.0f, -1.0f, 0.0f}, kS[4] = {0.0f, 1.0f, 0.0f, -1.0f};   // cos, sin of q * 90
        const float vs = voxM_ / VOXEL_M;
        const float co = kC[quarter] * vs, si = kS[quarter] * vs;
        const float m[9] = {co, 0.0f, si, 0.0f, vs, 0.0f, -si, 0.0f, co};   // PlayerBody's H, a whole quarter turn
        const int *dm = gridDims_[sub];
        // the feet at the box's middle (x, and the bake's y -- the model's z), its bottom
        const float rl[3] = {0.5f * float(dm[0]) * VOXEL_M, 0.0f, 0.5f * float(dm[1]) * VOXEL_M};
        const auto snap = [&](float v) { return std::round(v / voxM_) * voxM_; };
        const float tx = snap(feet.x - (m[0] * rl[0] + m[1] * rl[1] + m[2] * rl[2]));
        const float ty = snap(feet.y - (m[3] * rl[0] + m[4] * rl[1] + m[5] * rl[2]));
        const float tz = snap(feet.z - (m[6] * rl[0] + m[7] * rl[1] + m[8] * rl[2]));
        const float ml[3] = {0.5f * float(dm[0]) * VOXEL_M, 0.5f * float(dm[2]) * VOXEL_M, 0.5f * float(dm[1]) * VOXEL_M};
        const float anchor[3] = {tx + m[0] * ml[0] + m[1] * ml[1] + m[2] * ml[2],
                                 ty + m[3] * ml[0] + m[4] * ml[1] + m[5] * ml[2],
                                 tz + m[6] * ml[0] + m[7] * ml[1] + m[8] * ml[2]};
        world.setFlyerInstance(slot0_, gridModel_[c][size_t(sub * cd.frames + f)], m, tx, ty, tz, nullptr, true,
                               nullptr, anchor);
        for (int s = 1; s < kPlayerBodySlots; ++s)
            world.setFlyerInstance(slot0_ + s, 0, nullptr, 0, 0, 0, nullptr, false);
    }

    struct Pose {
        float q[4] = {1, 0, 0, 0};   // w x y z
        float t[3] = {0, 0, 0};
    };
    struct Part {
        int model = -1;
        float mid[3] = {0, 0, 0};
        std::string name;                // rig.txt's
        float corner[3] = {0, 0, 0};     // its box's corner at rest (the bake's space, metres)
        float off[3] = {0, 0, 0};        // an edited box's corner from that one (applyEdit)
    };

  public:   // app_load.cpp reads the first-person arm out of the same file
    // -- ONLY THE OBJECT AT THE FILE'S CENTRE (user 2026-10-13: "I added another model to the playermodel vox file. its
    //    red. keep the file in the file but remove the red one from the game") ----------------------------------------
    // voxLoad composes EVERY object of a file into one grid, and the bands run the grid's whole width -- so a spare
    // drawn beside the body (the red one, _t 33 0 7) was worn too. The edit is the one object standing nearest the
    // file's centre in x/y (the body, _t 0 0 7), in its own frame -- the frame head_torso.txt's boxes were drawn in.
    // Move another object to the centre (and this one off it) to wear that instead.
    static bool loadEdit(const std::string &path, VoxModel *out, std::string *err) {
        std::vector<uint8_t> raw;
        VoxScene sc;
        if (!voxReadFile(path, &raw, err) || !voxParseScene(raw, &sc, err)) return false;
        size_t best = 0;
        long long bestD = -1;
        for (size_t i = 0; i < sc.pieces.size(); ++i) {
            const VoxScene::Piece &p = sc.pieces[i];
            const long long cx = 2 * p.ox + p.sx, cy = 2 * p.oy + p.sy, d = cx * cx + cy * cy;   // twice the centre
            if (bestD < 0 || d < bestD) bestD = d, best = i;
        }
        if (bestD < 0) {
            if (err) *err = "no models in file";
            return false;
        }
        // ...UNLESS ONE IS NAMED "new" (user 2026-10-14: "i also updated the player model to a red lumberjack" -> "just use
        // the new player model vs the old one"): the object called new in MagicaVoxel is worn wherever it stands -- the
        // old one can stay beside it in the file
        for (size_t i = 0; i < sc.pieces.size(); ++i)
            if (sc.pieces[i].name == "new") { best = i; break; }
        const VoxScene::Piece &p = sc.pieces[best];
        out->sx = p.sx, out->sy = p.sy, out->sz = p.sz;
        out->pal = sc.pal;
        out->m.assign(size_t(p.sx) * size_t(p.sy) * size_t(p.sz), 0);
        for (size_t q = 0; q + 4 <= p.voxelBytes; q += 4) {
            const int x = p.voxels[q], y = p.voxels[q + 1], z = p.voxels[q + 2];
            if (x < p.sx && y < p.sy && z < p.sz) out->m[size_t(x) + size_t(y) * p.sx + size_t(z) * p.sx * p.sy] = p.voxels[q + 3];
        }
        return true;
    }

  private:
    // -- A BROWN LUMBERJACK BEARD (user 2026-10-17: "can you add a brown lumberjack beard to the red character in game?")
    //    -- grown onto the worn edit in code, the user's head_torso.vox untouched. FOUND FROM THE FACE, not from fixed
    //    cells: the two black eyes in the head band [z0, z1) (their row ey, the face one row in front of them at
    //    ey - 1 -- the file faces -y, the nose standing out there), so it follows the head if the head is redrawn. The
    //    chin and the jaw under the eyes turn brown, sideburns behind the eyes, and a beard grows down over the top of
    //    the chest to a point: three free palette entries, a full beard's browns. Nothing when no two eyes are found.
    static void addBeard(VoxModel *e, int z0, int z1) {
        std::vector<std::array<int, 3>> eyes;
        for (int z = std::max(0, z0); z < std::min(e->sz, z1); ++z)
            for (int y = 0; y < e->sy; ++y)
                for (int x = 0; x < e->sx; ++x)
                    if (const uint8_t c = e->at(x, y, z)) {
                        const auto &p = e->pal[size_t(c - 1)];
                        if (p[0] < 24 && p[1] < 24 && p[2] < 24) eyes.push_back({x, y, z});
                    }
        if (eyes.size() != 2 || eyes[0][1] != eyes[1][1] || eyes[0][2] != eyes[1][2]) {
            std::printf("  player   beard: no pair of eyes in the head (%zu dark voxels) -- none grown%c", eyes.size(), 10);
            return;
        }
        // three palette entries no voxel of the file uses
        bool used[256] = {};
        for (uint8_t c : e->m) used[c] = true;
        uint8_t ent[3] = {0, 0, 0};
        int got = 0;
        for (int i = 255; i >= 1 && got < 3; --i)
            if (!used[i]) ent[got++] = uint8_t(i);
        if (got < 3) return;
        static const uint8_t kBrown[3][3] = {{104, 66, 38}, {88, 55, 31}, {120, 78, 45}};   // the beard, its shade, a lighter strand
        for (int k = 0; k < 3; ++k) e->pal[size_t(ent[k] - 1)] = {kBrown[k][0], kBrown[k][1], kBrown[k][2], 255};
        const int xa = std::min(eyes[0][0], eyes[1][0]), xb = std::max(eyes[0][0], eyes[1][0]);
        const int ey = eyes[0][1], ez = eyes[0][2], fy = ey - 1, cx = (xa + xb) / 2;
        auto in = [&](int x, int y, int z) { return x >= 0 && y >= 0 && z >= 0 && x < e->sx && y < e->sy && z < e->sz; };
        auto at = [&](int x, int y, int z) -> uint8_t & { return e->m[size_t(x) + size_t(y) * e->sx + size_t(z) * e->sx * e->sy]; };
        // paint: over the skin (onto a drawn voxel only); grow: into the air only
        auto paint = [&](int x, int y, int z, int k) { if (in(x, y, z) && at(x, y, z)) at(x, y, z) = ent[k]; };
        auto grow = [&](int x, int y, int z, int k) { if (in(x, y, z) && !at(x, y, z)) at(x, y, z) = ent[k]; };
        // the jaw: the row under the eyes, from the face back to the eyes' row, brown
        for (int x = xa; x <= xb; ++x)
            for (int y = fy; y <= ey; ++y) paint(x, y, ez - 1, (x + y) % 3 == 0 ? 2 : 0);
        // sideburns, behind each eye
        paint(xa, ey + 1, ez, 1), paint(xb, ey + 1, ez, 1);
        // ...the beard out in front of the jaw, full across
        for (int x = xa; x <= xb; ++x) grow(x, fy, ez - 1, x == cx ? 0 : 1);
        // ...hanging over the top of the chest, full, then to a point
        for (int x = xa; x <= xb; ++x) grow(x, fy, ez - 2, x == cx ? 2 : 0);
        grow(cx, fy, ez - 3, 1);
        int n = 0;
        for (const uint8_t c : e->m) n += c == ent[0] || c == ent[1] || c == ent[2];
        std::printf("  player   beard: %d brown voxels under the eyes at row %d, height %d%c", n, ey, ez, 10);
    }
    // -- THE HEAD AND TORSO, AS THE USER DREW THEM (user 2026-10-12: "can you create me a .vox file to edit the head" ->
    //    "let me edit the torso too from the editor. in the same file as the head") -----------------------------------
    // <dir>/edit/head_torso.vox (tools/player_edit.py writes it from the bake) and head_torso.txt: where its voxel
    // (0,0,0) stands at rest and which rows are which part. Each band's voxels, cropped to their own box, replace that
    // part's baked model; `off` keeps them where they were drawn whatever the box grew to. Absent: the baked parts.
    void applyEdit(World &world, const std::string &dir) {
        std::vector<uint8_t> txt;
        std::string err;
        VoxModel e;
        if (!voxReadFile(dir + "/edit/head_torso.txt", &txt, &err) || txt.empty()) return;
        if (!loadEdit(dir + "/edit/head_torso.vox", &e, &err)) {
            std::fprintf(stderr, "v2: player body edit: %s -- the baked parts\n", err.c_str());
            return;
        }
        // THE BOT IN LIME (asBot): his shirt's and hat's reds -- one family in the drawing -- turned lime, shade for shade
        if (lime_)
            for (auto &c : e.pal)
                if (isShirtRed(c[0], c[1], c[2])) toLime(&c[0], &c[1], &c[2], c[0]);
        // -- ...AND THE ARMS (user 2026-10-13: "can you give me the hand model in the same vox file as the torso and
        //    head?"): "box <part> x0 x1 y0 y1 z0 z1" -- a part that is a box of the file, not whole rows of it (the arms
        //    stand at the chest's height, out to the sides). A band leaves out whatever is in a box.
        float org[3] = {0, 0, 0};
        struct Region {
            std::string name;
            int b[6];   // x0 x1 y0 y1 z0 z1, half-open
            bool box;
        };
        std::vector<Region> regions;
        {
            std::istringstream in(std::string(txt.begin(), txt.end()));
            std::string l;
            while (std::getline(in, l)) {
                char nm[64] = {};
                int b[6] = {};
                if (std::sscanf(l.c_str(), "origin %f %f %f", &org[0], &org[1], &org[2]) == 3) continue;
                if (std::sscanf(l.c_str(), "box %63s %d %d %d %d %d %d", nm, &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) == 7)
                    regions.push_back({nm, {b[0], b[1], b[2], b[3], b[4], b[5]}, true});
                // THE FIRST-PERSON ARM's box (app_load.cpp bareArmVox, tools/player_edit.py --add-hand): no part of
                // the body -- a box named for nothing, so the bands leave it out
                else if (std::sscanf(l.c_str(), "hand %d %d %d %d %d %d", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) == 6)
                    regions.push_back({"", {b[0], b[1], b[2], b[3], b[4], b[5]}, true});
                else if (std::sscanf(l.c_str(), "band %63s %d %d", nm, &b[4], &b[5]) == 3)
                    regions.push_back({nm, {0, e.sx, 0, e.sy, b[4], b[5]}, false});
            }
        }
        for (const Region &r : regions)
            if (!r.box && r.name == "head") addBeard(&e, r.b[4], r.b[5]);
        // ...THE ZOMBIE (asZombie): NO HAT (user 2026-11-13: "remove the hat from the zombie") -- then the drawing
        // turned, voxel by voxel, before it is cut into his head, torso and arms
        if (zombie_) {
            for (const Region &r : regions)
                if (!r.box && r.name == "head") dehat(&e, r.b[4], r.b[5]);
            zombify(&e, 0x5EEDu);
            // ...AND HIS HANDS GREEN, NO GORE (user 2026-11-13: "remove the red and white voxels at the tip of the
            // zombies hand and make it green"): the drawn arm's (the "hand" box) top three layers -- the hand, the arm's
            // tip as both rods are cut from it -- the zombie's two lighter skins only, no blood, bone or cuff
            for (const Region &r : regions) {
                if (!(r.box && r.name.empty())) continue;
                int top = -1;
                for (int z = std::max(0, r.b[4]); z < std::min(e.sz, r.b[5]); ++z)
                    for (int y = std::max(0, r.b[2]); y < std::min(e.sy, r.b[3]); ++y)
                        for (int x = std::max(0, r.b[0]); x < std::min(e.sx, r.b[1]); ++x)
                            if (e.at(x, y, z)) top = std::max(top, z);
                for (int z = std::max(std::max(0, r.b[4]), top - 2); z <= top; ++z)
                    for (int y = std::max(0, r.b[2]); y < std::min(e.sy, r.b[3]); ++y)
                        for (int x = std::max(0, r.b[0]); x < std::min(e.sx, r.b[1]); ++x) {
                            uint8_t &v = e.m[size_t(x) + size_t(y) * size_t(e.sx) + size_t(z) * size_t(e.sx) * size_t(e.sy)];
                            if (v) v = uint8_t((zhash(x, y, z, 0x4A9Du) & 1u) ? 1 : 2);   // (zombify's skins 1 and 2)
                        }
            }
        }
        const auto inBox = [&](int x, int y, int z) {
            for (const Region &r : regions)
                if (r.box && x >= r.b[0] && x < r.b[1] && y >= r.b[2] && y < r.b[3] && z >= r.b[4] && z < r.b[5]) return true;
            return false;
        };
        int used = 0;
        for (const Region &rg : regions) {
            size_t p = 0;
            while (p < parts_.size() && parts_[p].name != rg.name) ++p;
            if (p == parts_.size()) continue;
            const int x0 = std::max(0, rg.b[0]), x1 = std::min(e.sx, rg.b[1]), y0 = std::max(0, rg.b[2]),
                      y1 = std::min(e.sy, rg.b[3]), z0 = std::max(0, rg.b[4]), z1 = std::min(e.sz, rg.b[5]);
            const auto mine = [&](int x, int y, int z) { return x >= x0 && x < x1 && y >= y0 && y < y1 && z >= z0 && z < z1 &&
                                                                e.at(x, y, z) && (rg.box || !inBox(x, y, z)); };
            // the region's voxels, and their box
            int lo[3] = {e.sx, e.sy, e.sz}, hi[3] = {-1, -1, -1};
            for (int z = z0; z < z1; ++z)
                for (int y = y0; y < y1; ++y)
                    for (int x = x0; x < x1; ++x)
                        if (mine(x, y, z)) {
                            const int c[3] = {x, y, z};
                            for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], c[a]), hi[a] = std::max(hi[a], c[a]);
                        }
            if (hi[0] < 0) {   // drawn away: the part is not worn
                parts_[p].model = -1;
                continue;
            }
            VoxModel m;
            m.sx = hi[0] - lo[0] + 1, m.sy = hi[1] - lo[1] + 1, m.sz = hi[2] - lo[2] + 1;
            m.pal = e.pal;
            m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
            for (int z = 0; z < m.sz; ++z)
                for (int y = 0; y < m.sy; ++y)
                    for (int x = 0; x < m.sx; ++x)
                        m.m[size_t(x) + size_t(y) * m.sx + size_t(z) * m.sx * m.sy] =
                            mine(x + lo[0], y + lo[1], z + lo[2]) ? e.at(x + lo[0], y + lo[1], z + lo[2]) : uint8_t(0);
            int sx = 0, sy = 0, sz = 0;
            const int id = world.addFlyerModel(m, "player body", &sx, &sy, &sz);
            if (id < 0) continue;
            Part &pa = parts_[p];
            pa.model = id;
            if (p < partVox_.size()) partVox_[p] = m;
            pa.mid[0] = 0.5f * float(m.sx) * VOXEL_M, pa.mid[1] = 0.5f * float(m.sy) * VOXEL_M, pa.mid[2] = 0.5f * float(m.sz) * VOXEL_M;
            for (int a = 0; a < 3; ++a) pa.off[a] = org[a] + float(lo[a]) * voxM_ - pa.corner[a];
            ++used;
        }
        // -- ...AND HIS ARMS ARE THE ARM YOU DRAW (user 2026-10-18: "I modified the hand ... make the character have these
        //    hands as well") ------------------------------------------------------------------------------------------
        // The "hand" box is the first-person arm, stood up with the hand at the top (app_load.cpp bareArmVox builds it
        // from these same rods: forearm + upper arm, sharing the elbow voxel). The body's four rods are cut back out of
        // it -- exactly that build undone: the right forearm's hand at its x 0 and its upper arm's elbow at x 0; the
        // left arm mirrored (its hand at the forearm's far x, the bake's +x). Only when the drawing is the rods' own size
        // (2 x 2 across, forearm + upper - 1 long): anything else is left as baked and said so, never stretched.
        for (const Region &rg : regions) {
            if (!(rg.box && rg.name.empty())) continue;   // (the hand box)
            int lo3[3] = {1 << 30, 1 << 30, 1 << 30}, hi3[3] = {-1, -1, -1};
            for (int z = std::max(0, rg.b[4]); z < std::min(e.sz, rg.b[5]); ++z)
                for (int y = std::max(0, rg.b[2]); y < std::min(e.sy, rg.b[3]); ++y)
                    for (int x = std::max(0, rg.b[0]); x < std::min(e.sx, rg.b[1]); ++x)
                        if (e.at(x, y, z)) {
                            const int c[3] = {x, y, z};
                            for (int a = 0; a < 3; ++a) lo3[a] = std::min(lo3[a], c[a]), hi3[a] = std::max(hi3[a], c[a]);
                        }
            if (hi3[0] < 0) break;
            const int ax = hi3[0] - lo3[0] + 1, ay = hi3[1] - lo3[1] + 1, n = hi3[2] - lo3[2] + 1;   // across, across, long
            const auto partIndex = [&](const char *nm) {
                for (size_t p = 0; p < parts_.size(); ++p)
                    if (parts_[p].name == nm) return int(p);
                return -1;
            };
            const int fr = partIndex("lowerarm_r"), ur = partIndex("upperarm_r"), fl = partIndex("lowerarm_l"), ul = partIndex("upperarm_l");
            if (fr < 0 || ur < 0 || fl < 0 || ul < 0) break;
            VoxModel bf, bu;   // the baked right rods: their sizes are the arm's
            char pth[32];
            std::snprintf(pth, sizeof pth, "/parts/%02d.vox", fr);
            const bool okF = voxLoad(dir + pth, &bf, &err);
            std::snprintf(pth, sizeof pth, "/parts/%02d.vox", ur);
            if (!okF || !voxLoad(dir + pth, &bu, &err)) break;
            const int lf = bf.sx, lu = bu.sx;
            if (ax != bf.sy || ay != bf.sz || n != lf + lu - 1) {
                std::printf("  player   arms: the drawn arm is %dx%dx%d, the rods want %dx%dx%d -- arms left as baked\n", ax, ay, n, bf.sy,
                            bf.sz, lf + lu - 1);
                break;
            }
            // one rod out of the drawing: `len` voxels along x, from arm length l = l0 + (mirror ? len-1-x : x).
            // THE ARM'S TURN ABOUT ITS LENGTH (user 2026-10-18: "rotate the arm on the character model 90 degrees on
            // both sides" ... "they should be mirrored, so the fingers are on the sides" ... "the fingers are located on
            // the backside currently" ... "now rotate the arms 2 more times 90 degrees"): rod (y, z) reads the drawing's
            // (y, z). The drawn fingers stand on the drawing's y 1 half, so they land on the rod's z 1 face -- the
            // T-pose top, which the hanging arm turns OUT from the body's side. (Rod +y is the back: the rig faces -y.
            // A quarter turn put the fingers there; a half turn from here puts them on the inside.) A turn in the
            // across plane commutes with the left arm's mirror along x, so both arms stay each other's mirror. The bare
            // first-person arm (app_load.cpp bareArmVox) is the drawing as drawn, unturned.
            const auto rod = [&](int len, int l0, bool mirror) {
                VoxModel m;
                m.sx = len, m.sy = ax, m.sz = ay, m.pal = e.pal;
                m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
                for (int x = 0; x < len; ++x) {
                    const int l = l0 + (mirror ? len - 1 - x : x);   // from the hand
                    const int zd = lo3[2] + (n - 1 - l);              // the drawing's row (the hand at the top)
                    for (int y = 0; y < m.sy; ++y)
                        for (int z = 0; z < m.sz; ++z)
                            m.m[size_t(x) + size_t(y) * m.sx + size_t(z) * m.sx * m.sy] =
                                e.at(lo3[0] + y, lo3[1] + z, zd);
                }
                return m;
            };
            const struct { int p; VoxModel m; } arms[4] = {{fr, rod(lf, 0, false)}, {ur, rod(lu, lf - 1, false)},
                                                         {fl, rod(lf, 0, true)}, {ul, rod(lu, lf - 1, true)}};
            int made = 0;
            for (const auto &a : arms) {
                int sx = 0, sy = 0, sz = 0;
                const int id = world.addFlyerModel(a.m, "player arm", &sx, &sy, &sz);
                if (id < 0) continue;
                parts_[size_t(a.p)].model = id;   // the rod's own size: its box, middle and placement stay the bake's
                if (size_t(a.p) < partVox_.size()) partVox_[size_t(a.p)] = a.m;
                ++made;
            }
            std::printf("  player   arms: %d rod(s) cut from the drawn arm (%dx%dx%d) in %s/edit/head_torso.vox\n", made, ax, ay, n,
                        dir.c_str());
            break;
        }
        if (used) std::printf("  player   body: %d part(s) as drawn in %s/edit/head_torso.vox\n", used, dir.c_str());
    }
    struct ClipData {
        std::string name;
        int frames = 0;
        float seconds = 1.0f, speed = 0.0f;
        bool once = false;        // rig.txt "once": plays through and holds its last frame
        std::vector<Pose> pose;   // frames x parts
    };

    // a clip by its rig.txt name, -1 if there is none
    int find(const char *name) const {
        for (size_t i = 0; i < clips_.size(); ++i)
            if (clips_[i].frames > 0 && clips_[i].name == name) return int(i);
        return -1;
    }
    // part p of clip `cd` at `u` through it (0..1): a loop wraps round to its first frame, a one-shot stops on its last
    Pose sample(const ClipData &cd, float u, size_t p) const {
        const size_t np = parts_.size();
        if (cd.once) {
            const float ff = std::fmin(1.0f, std::fmax(0.0f, u)) * float(cd.frames - 1);
            const int f0 = std::min(cd.frames - 1, int(ff)), f1 = std::min(cd.frames - 1, f0 + 1);
            return mix(cd.pose[size_t(f0) * np + p], cd.pose[size_t(f1) * np + p], ff - float(f0));
        }
        const float ff = u * float(cd.frames);
        const int f0 = int(ff) % cd.frames, f1 = (f0 + 1) % cd.frames;
        return mix(cd.pose[size_t(f0) * np + p], cd.pose[size_t(f1) * np + p], ff - std::floor(ff));
    }
    // -- THE TOOL ARM IS HIS RIGHT (user 2026-10-13: "the players model when swinging the axe is the wrong side.
    //    switch the side the player swings an axe (or any tool)"): the library's sword and pistol clips work the arm
    //    the bake calls _r, which P's mirror puts on his LEFT on screen -- and the tool is in his right fist
    //    (lowerarm_l, see hand()). So those clips are played MIRRORED: each part takes its partner's pose (_l <-> _r)
    //    reflected through the bake's x = 0 plane. A turn R becomes M R M (M = diag(-1, 1, 1): quaternion w, x, -y,
    //    -z); a part's box is the reflection of its partner's, so the corner moves by c = -(its corner + the
    //    partner's) along the partner's own x. Checked against rig.txt: every joint (elbow, shoulder, hip, knee)
    //    still meets at the drawn part's own joint point, within 0.8 cm, over sword_attack, idle, walk and punch_jab.
    static bool rightHanded(const ClipData &cd) {
        return cd.name.rfind("sword", 0) == 0 || cd.name.rfind("pistol", 0) == 0;
    }
    size_t partnerOf(size_t p) const {
        const std::string &n = parts_[p].name;
        if (n.size() < 2 || n[n.size() - 2] != '_' || (n.back() != 'l' && n.back() != 'r')) return p;
        std::string m = n;
        m.back() = n.back() == 'l' ? 'r' : 'l';
        for (size_t i = 0; i < parts_.size(); ++i)
            if (parts_[i].name == m) return i;
        return p;
    }
    Pose take(const ClipData &cd, float u, size_t p) const {
        if (!rightHanded(cd)) return sample(cd, u, p);
        const size_t q = partnerOf(p);
        const Pose s = sample(cd, u, q);
        float R[9];
        toMat(s.q, R);
        const float c = -(parts_[p].corner[0] + parts_[q].corner[0]);
        Pose r;
        r.q[0] = s.q[0], r.q[1] = s.q[1], r.q[2] = -s.q[2], r.q[3] = -s.q[3];
        r.t[0] = -(s.t[0] + c * R[0]);
        r.t[1] = s.t[1] + c * R[3];
        r.t[2] = s.t[2] + c * R[6];
        return r;
    }
    static constexpr float kAimFullPitch = 0.8f;   // radians of look up or down at which aim_up / aim_down is whole

    // -- THE ARCHER (user 2026-10-20: "theres no animation in 3rd person. so create a correct bow/draw back animation")
    // The library has no bow clip, so his arms are POSED: two bones each, solved to two points, over whatever the
    // legs and chest are doing. All in the bake's space (x his right on screen -- the mirror, see hand() -- -y
    // forward, z up), from the shoulders where the clip has them this frame:
    //   THE BOW ARM, his left (_r): straight out along the aim, the fist on the ARROW'S LINE -- the line from his
    //     cheek along the aim -- so the arrow runs from the bow to his face as a drawn arrow does, not off to his left.
    //   THE DRAW ARM, his right (_l): its fist on the string, kBowStringM behind the bow at rest and back to the cheek
    //     at a full pull (HeldItem::bowDraw -- the draw frames' own clock, so the hand and the string move as one).
    // Not drawing, the aim is let down to kBowLowPitch below level (bowUp_): the bow carried low in front of him,
    // still nocked, until the pull raises it to the look.
    static constexpr float kBowInS = 0.15f;        // the pose's ease in over the clip's arms
    static constexpr float kBowLowPitch = -0.75f;  // radians: the aim while he only carries it
    static constexpr float kBowStringM = 0.16f;    // the string at rest, behind the riser
    static constexpr float kBowCheekUpM = 0.20f;   // the anchor (his cheek) over the shoulders' middle...
    static constexpr float kBowCheekOutM = 0.10f;  // ...and out to the draw side (0.05 ran the string through his head)
    static constexpr float kBowReach = 0.96f;      // of the arm's whole length: the bow arm not quite locked
    int partIndex(const char *nm) const {
        for (size_t i = 0; i < parts_.size(); ++i)
            if (parts_[i].name == nm) return int(i);
        return -1;
    }
  public:
    // ...and the flyer slot it is drawn in (-1: no such part) -- where the world says it stands (World::flyerAt)
    int partSlot(const char *nm) const {
        const int p = partIndex(nm);
        return p < 0 ? -1 : slot0_ + p;
    }

  private:
    // a limb's own end, in its box (real metres, before `off`): the inner end (the joint it hangs from) or the outer;
    // an _l limb reaches along +x, an _r one along -x
    Vec3 limbEnd(int p, bool inner) const {
        const float vs = voxM_ / VOXEL_M;
        const float *md = parts_[size_t(p)].mid;
        const bool left = parts_[size_t(p)].name.back() == 'l';
        const float x = (left == inner) ? 0.0f : 2.0f * md[0];
        return Vec3(x * vs, md[1] * vs, md[2] * vs);
    }
    // THE UPPER BODY KEPT ON THE HIPS (user 2026-11-14, fps.bat, F5: "the lower portion of the body is moving away from
    // the top portion"): the gun's clips -- and an upper-body one-shot -- lay the head, chest and arms where THEIR clip
    // has them, which is a man standing still; the hips and legs are the run's or the sprint's, lower and further
    // forward, so the torso floated off the belt. The top of the hips is found twice -- where the legs' clip has it now
    // and where `src` at `u` had it -- and every upper part moved by the difference (times `w`, an eased-in one-shot's
    // weight): the same arms and aim, on this frame's hips
    void glueUpper(const ClipData &src, float u, float w) {
        const int hp = partIndex("hips");
        if (hp < 0 || size_t(hp) >= shown_.size()) return;
        const float vs0 = voxM_ / VOXEL_M;
        const float *md = parts_[size_t(hp)].mid;
        const Vec3 top(md[0] * vs0, md[1] * vs0, 2.0f * md[2] * vs0);
        const Vec3 now = placed(hp, top);
        const Pose keep = shown_[size_t(hp)];
        shown_[size_t(hp)] = take(src, u, size_t(hp));
        const Vec3 was = placed(hp, top);
        shown_[size_t(hp)] = keep;
        const Vec3 d = (now - was) * w;
        for (size_t p = 0; p < shown_.size(); ++p)
            if (upper(p)) shown_[p].t[0] += d.x, shown_[p].t[1] += d.y, shown_[p].t[2] += d.z;
    }
    Vec3 placed(int p, const Vec3 &local) const {   // a point of part p, where shown_ has it (the bake's space)
        float R[9];
        toMat(shown_[size_t(p)].q, R);
        const float *o = parts_[size_t(p)].off;
        const Vec3 l = local + Vec3(o[0], o[1], o[2]);
        const float *t = shown_[size_t(p)].t;
        return Vec3(t[0] + R[0] * l.x + R[1] * l.y + R[2] * l.z, t[1] + R[3] * l.x + R[4] * l.y + R[5] * l.z,
                    t[2] + R[6] * l.x + R[7] * l.y + R[8] * l.z);
    }
    // part p laid along `dir` with its inner joint at `joint`, its flat side kept to the up (z) where it can be
    Pose limbPose(int p, const Vec3 &joint, const Vec3 &dir) const {
        const bool left = parts_[size_t(p)].name.back() == 'l';
        const Vec3 ex = left ? dir : dir * -1.0f;
        Vec3 up(0.0f, 0.0f, 1.0f);
        if (std::fabs(dot(ex, up)) > 0.95f) up = Vec3(0.0f, -1.0f, 0.0f);
        const Vec3 ez = normalize(up - ex * dot(ex, up)), ey = cross(ez, ex);
        const float R[9] = {ex.x, ey.x, ez.x, ex.y, ey.y, ez.y, ex.z, ey.z, ez.z};
        Pose r;
        fromMat(R, r.q);
        const float *o = parts_[size_t(p)].off;
        const Vec3 l = limbEnd(p, true) + Vec3(o[0], o[1], o[2]);
        r.t[0] = joint.x - (R[0] * l.x + R[1] * l.y + R[2] * l.z);
        r.t[1] = joint.y - (R[3] * l.x + R[4] * l.y + R[5] * l.z);
        r.t[2] = joint.z - (R[6] * l.x + R[7] * l.y + R[8] * l.z);
        return r;
    }
    // two bones from the shoulder `s` to the fist `want`, the elbow bent toward `pole`
    void poseArm(int upper, int lower, const Vec3 &s, const Vec3 &want, const Vec3 &pole, float w) {
        const float vs = voxM_ / VOXEL_M;
        const float l1 = 2.0f * parts_[size_t(upper)].mid[0] * vs;
        const float l2 = (2.0f * parts_[size_t(lower)].mid[0] - 0.5f * VOXEL_M) * vs;   // elbow to the fist (hand())
        const Vec3 d = want - s;
        const float len = std::fmax(1e-4f, length(d));
        const Vec3 n = d * (1.0f / len);
        const float reach = std::fmin(std::fmax(len, std::fabs(l1 - l2) + 1e-3f), (l1 + l2) * 0.999f);
        const float ca = std::fmax(-1.0f, std::fmin(1.0f, (l1 * l1 + reach * reach - l2 * l2) / (2.0f * l1 * reach)));
        const float sa = std::sqrt(std::fmax(0.0f, 1.0f - ca * ca));
        Vec3 bend = pole - n * dot(pole, n);
        bend = length(bend) > 1e-4f ? normalize(bend) : Vec3(0.0f, 0.0f, -1.0f);
        const Vec3 elbow = s + n * (l1 * ca) + bend * (l1 * sa);
        const Vec3 fist = s + n * reach;
        const Pose pu = limbPose(upper, s, normalize(elbow - s));
        const Pose pl = limbPose(lower, elbow, normalize(fist - elbow));
        shown_[size_t(upper)] = w < 1.0f ? mix(shown_[size_t(upper)], pu, smooth(w)) : pu;
        shown_[size_t(lower)] = w < 1.0f ? mix(shown_[size_t(lower)], pl, smooth(w)) : pl;
    }
    void poseBow(const Vec3 &fwd, float draw) {
        const int ul = partIndex("upperarm_l"), fl = partIndex("lowerarm_l"), ur = partIndex("upperarm_r"),
                  fr = partIndex("lowerarm_r");
        if (ul < 0 || fl < 0 || ur < 0 || fr < 0) return;
        // the look in the bake's space: the heading undone, then P (y and z swapped)
        const float cy = std::cos(yaw_), sy = std::sin(yaw_);
        Vec3 look(cy * fwd.x - sy * fwd.z, sy * fwd.x + cy * fwd.z, fwd.y);
        look = length(look) > 1e-4f ? normalize(look) : Vec3(0.0f, -1.0f, 0.0f);
        const float hl = std::sqrt(look.x * look.x + look.y * look.y);
        const float hx = hl > 1e-4f ? look.x / hl : 0.0f, hy = hl > 1e-4f ? look.y / hl : -1.0f;
        const float pitch = kBowLowPitch + (std::atan2(look.z, hl) - kBowLowPitch) * smooth(bowUp_);
        const Vec3 aim(hx * std::cos(pitch), hy * std::cos(pitch), std::sin(pitch));
        // the shoulders, where the clip put them, and the cheek over them
        const Vec3 sl = placed(ul, limbEnd(ul, true)), sr = placed(ur, limbEnd(ur, true));
        const Vec3 cheek = (sl + sr) * 0.5f + Vec3(kBowCheekOutM, 0.0f, kBowCheekUpM);
        // THE BOW FIST: on the arrow's line (cheek + aim d), the bow arm's reach from his left shoulder
        const float vs = voxM_ / VOXEL_M;
        const float armR =
            (2.0f * parts_[size_t(ur)].mid[0] + 2.0f * parts_[size_t(fr)].mid[0] - 0.5f * VOXEL_M) * vs * kBowReach;
        const Vec3 cs = cheek - sr;
        const float b = dot(aim, cs), c = dot(cs, cs) - armR * armR, disc = b * b - c;
        const float along = disc > 0.0f ? std::fmax(0.2f, -b + std::sqrt(disc)) : 0.5f;
        const Vec3 bowFist = cheek + aim * along;
        // THE STRING FIST: at rest a string's width behind the bow, at a full pull at the cheek
        const float k = smooth(std::fmin(1.0f, std::fmax(0.0f, draw)));
        const Vec3 rest = bowFist - aim * kBowStringM;
        const Vec3 drawFist = rest + (cheek - aim * 0.02f - rest) * k;
        poseArm(ur, fr, sr, bowFist, Vec3(-1.0f, 0.0f, -0.6f), bowW_);   // the elbow out to his left and down
        poseArm(ul, fl, sl, drawFist, Vec3(1.0f, 0.6f, -0.1f), bowW_);   // the elbow out to his right and back
        // ...and that aim into the world, for the bow itself (bowFist): P, then the heading
        const Vec3 e(aim.x, aim.z, aim.y);
        bowAimW_[0] = cy * e.x + sy * e.z, bowAimW_[1] = e.y, bowAimW_[2] = -sy * e.x + cy * e.z;
    }
    // -- THE TOOL'S SWING, MINECRAFT'S (user 2026-10-20: "the swing animation is still terrible, try again to match the
    //    first person swing. better yet try to match the minecraft swing") -- ModelBiped's own arithmetic, f the swing
    //    0..1 on the first-person hand's clock (HeldItem::swingT over kSwingMs, so the two stay in step):
    //      the BODY turns   sin(sqrt(f) 2pi) * 0.2 about the up axis -- the tool side back, then through
    //      the ARM rises     sin(pi (1 - (1-f)^4)) * 1.2  +  sin(pi f) (pitch + 0.7) 0.75   forward about the shoulder
    //                        (up fast, down slow; higher the more he looks up -- `pitch` the look's, up positive)
    //      ...turns          the body's turn again (Minecraft's arm takes twice the body's)
    //      ...and rolls in   sin(pi f) * 0.4 across his front
    //    The arm is turned WHOLE about its shoulder -- upper and lower as one, Minecraft's one-piece arm -- over what the
    //    clip has it doing, and the turn of the body carries the chest, head and both arms about the waist with it, so
    //    nothing comes apart. (The two cuts before were solved arm IK: a wind-up over the shoulder, then a push.)
    static constexpr float kSwingRaise = 1.2f, kSwingLook = 0.75f, kSwingTwist = 0.2f, kSwingRoll = 0.4f;
    // -- ASTRIDE (see State::riding): the sitting clip has his thighs straight out in front, knees together, as on a
    //    chair. Each leg -- thigh, calf and foot as one, about the top of its thigh -- is opened kRideSplay round the
    //    vertical (the knee out to his side: either side of the horse) and let down kRideDrop (the leg hangs round the
    //    barrel instead of lying along its back)
    static constexpr float kRideSplay = 0.50f, kRideDrop = 0.60f;
    // (...IN A CANOE, SAT LOW WITH HIS KNEES UP -- gBodyCanoe: the legs lifted kCanoeLift about the hips instead of let down,
    //  the knees a little apart -- the feet on the hull's floor in front of him, inside it)
    static constexpr float kCanoeLift = -0.85f, kCanoeSplay = 0.15f;
    void poseRide() {
        const float vs = voxM_ / VOXEL_M;
        // down: a forward (-y) thigh toward -z is +drop about +x
        const float drop = gBodyCanoe ? kCanoeLift : kRideDrop, splay = gBodyCanoe ? kCanoeSplay : kRideSplay;
        const float cb = std::cos(drop), sb = std::sin(drop);
        const float Mx[9] = {1.0f, 0.0f, 0.0f, 0.0f, cb, -sb, 0.0f, sb, cb};
        for (int side = 0; side < 2; ++side) {
            const int th = partIndex(side ? "thigh_r" : "thigh_l"), ca = partIndex(side ? "calf_r" : "calf_l"),
                      ft = partIndex(side ? "foot_r" : "foot_l");
            if (th < 0) continue;
            const float *md = parts_[size_t(th)].mid;
            const Vec3 hip = placed(th, Vec3(md[0] * vs, md[1] * vs, 2.0f * md[2] * vs));   // the top of the thigh
            // out: the bake's +x is his right on screen; a forward (-y) thigh turns toward +x by +splay about +z (_l),
            // toward -x by -splay (_r)
            const float a = side ? -splay : splay, c = std::cos(a), sn = std::sin(a);
            const float Mz[9] = {c, -sn, 0.0f, sn, c, 0.0f, 0.0f, 0.0f, 1.0f};
            float M[9];
            mul3(Mz, Mx, M);
            for (int q : {th, ca, ft})
                if (q >= 0) turnAbout(q, M, hip);
        }
    }
    // the turn M about the point c, laid onto part p's pose (the bake's space): R' = M R, t' = M (t - c) + c
    void turnAbout(int p, const float *M, const Vec3 &c) {
        Pose &q = shown_[size_t(p)];
        float R[9], N[9];
        toMat(q.q, R);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) N[i * 3 + j] = M[i * 3 + 0] * R[0 + j] + M[i * 3 + 1] * R[3 + j] + M[i * 3 + 2] * R[6 + j];
        fromMat(N, q.q);
        const float d[3] = {q.t[0] - c.x, q.t[1] - c.y, q.t[2] - c.z};
        q.t[0] = c.x + M[0] * d[0] + M[1] * d[1] + M[2] * d[2];
        q.t[1] = c.y + M[3] * d[0] + M[4] * d[1] + M[5] * d[2];
        q.t[2] = c.z + M[6] * d[0] + M[7] * d[1] + M[8] * d[2];
    }
    static void mul3(const float *A, const float *B, float *out) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) out[i * 3 + j] = A[i * 3 + 0] * B[0 + j] + A[i * 3 + 1] * B[3 + j] + A[i * 3 + 2] * B[6 + j];
    }
    void poseSwing(float f, const Vec3 &look) {
        const int ul = partIndex("upperarm_l"), fl = partIndex("lowerarm_l"), ch = partIndex("chest");
        if (ul < 0 || fl < 0) return;
        const float pi = 3.14159265f;
        const float lookPitch = std::atan2(look.y, std::fmax(1e-4f, std::sqrt(look.x * look.x + look.z * look.z)));
        const float twist = std::sin(std::sqrt(f) * 2.0f * pi) * kSwingTwist;
        const float e = 1.0f - std::pow(1.0f - f, 4.0f);
        const float raise = std::sin(e * pi) * kSwingRaise + std::sin(f * pi) * std::fmax(0.0f, lookPitch + 0.7f) * kSwingLook;
        const float roll = std::sin(f * pi) * kSwingRoll;
        // (the bake's space: +x his right -- the tool side -- -y forward, +z up)
        // THE BODY'S TURN, about the up axis through the chest's foot: + takes his right shoulder BACK (+y)
        const float ct = std::cos(twist), st = std::sin(twist);
        const float Mz[9] = {ct, -st, 0.0f, st, ct, 0.0f, 0.0f, 0.0f, 1.0f};
        if (ch >= 0) {
            const float *md = parts_[size_t(ch)].mid;
            const float vs = voxM_ / VOXEL_M;
            const Vec3 waist = placed(ch, Vec3(md[0] * vs, md[1] * vs, 0.0f));
            for (size_t p = 0; p < parts_.size(); ++p)
                if (upper(p)) turnAbout(int(p), Mz, waist);
        }
        // THE ARM, whole, about its shoulder (where the turn just put it): forward (a hanging arm's -z toward -y is a
        // turn of -raise about +x), rolled in across him (+roll about +y takes the right arm's -z toward -x), turned
        // with the body again
        const float cr = std::cos(-raise), sr = std::sin(-raise);
        const float Mx[9] = {1.0f, 0.0f, 0.0f, 0.0f, cr, -sr, 0.0f, sr, cr};
        const float cl = std::cos(roll), sl = std::sin(roll);
        const float My[9] = {cl, 0.0f, sl, 0.0f, 1.0f, 0.0f, -sl, 0.0f, cl};
        float A[9], M[9];
        mul3(My, Mx, A);
        mul3(Mz, A, M);
        const Vec3 s = placed(ul, limbEnd(ul, true));
        turnAbout(ul, M, s);
        turnAbout(fl, M, s);
    }

    // -- THE SPEAR (user 2026-10-25: "THERES NO animation for the spear being thrown by the player in 3rd person fix this")
    //    -- poseSwing's way, the tool arm turned WHOLE about its shoulder and the body about its waist, on the hand's own
    //    clocks: WOUND UP (`cock` 0..1, the right button held -- the first person's spear rises over the shoulder) the arm
    //    goes up and back, over and behind the shoulder (kSpearBack about +x: a hanging arm's -z toward +y and up), the
    //    tool shoulder turned back (kSpearTwist); THROWN (`thr` 0..1 over kSpearThrowMs, the release) it whips over the top
    //    and through to forward and a little down (kSpearThrough), quick out of the wind-up and easing at the end, the body
    //    turning through with it
    static constexpr float kSpearBack = 2.5f, kSpearThrough = -1.4f, kSpearTwist = 0.35f, kSpearTwistThrough = -0.25f;
    // THE ROD'S CAST (gBodyRodCast): the arm the OTHER way round -- forward and up (-1.3 rad: a rod held out in front comes
    // up and over his shoulder, its tip back), then flicked down through to a little under level (+0.35) -- the body
    // turning less than for a throw
    static constexpr float kRodBack = -1.3f, kRodThrough = 0.35f, kRodTwist = 0.15f, kRodTwistThrough = -0.10f;
    void poseSpear(float cock, float thr, float back = kSpearBack, float through = kSpearThrough, float twistBack = kSpearTwist,
                   float twistThrough = kSpearTwistThrough) {
        const int ul = partIndex("upperarm_l"), fl = partIndex("lowerarm_l"), ch = partIndex("chest");
        if (ul < 0 || fl < 0) return;
        float angle, twist;
        if (thr >= 0.0f) {
            const float e = 1.0f - std::pow(1.0f - std::fmin(1.0f, thr), 3.0f);
            angle = back + (through - back) * e;
            twist = twistBack + (twistThrough - twistBack) * e;
            // (let back to the clip's arms over the throw's last fifth)
            const float out = smooth(std::fmax(0.0f, (thr - 0.8f) / 0.2f));
            angle *= 1.0f - out, twist *= 1.0f - out;
            spearHold_ = 1.0f - out;
        } else {
            const float w = smooth(std::fmin(1.0f, std::fmax(0.0f, cock)));
            angle = back * w, twist = twistBack * w;
            spearHold_ = w;
        }
        // THE BODY'S TURN, about the up axis through the chest's foot: + takes his right shoulder BACK (+y)
        const float ct = std::cos(twist), st = std::sin(twist);
        const float Mz[9] = {ct, -st, 0.0f, st, ct, 0.0f, 0.0f, 0.0f, 1.0f};
        if (ch >= 0) {
            const float *md = parts_[size_t(ch)].mid;
            const float vs = voxM_ / VOXEL_M;
            const Vec3 waist = placed(ch, Vec3(md[0] * vs, md[1] * vs, 0.0f));
            for (size_t p = 0; p < parts_.size(); ++p)
                if (upper(p)) turnAbout(int(p), Mz, waist);
        }
        // THE ARM, whole, about its shoulder: + angle about +x takes a hanging arm back and up, - forward -- in the
        // TURNED body's frame (Mz Mx Mz^T: the arm already wears the twist above; Mz Mx alone twisted it twice)
        const float ca = std::cos(angle), sa = std::sin(angle);
        const float Mx[9] = {1.0f, 0.0f, 0.0f, 0.0f, ca, -sa, 0.0f, sa, ca};
        const float MzT[9] = {ct, st, 0.0f, -st, ct, 0.0f, 0.0f, 0.0f, 1.0f};
        float A[9], M[9];
        mul3(Mz, Mx, A);
        mul3(A, MzT, M);
        const Vec3 s = placed(ul, limbEnd(ul, true));
        turnAbout(ul, M, s);
        turnAbout(fl, M, s);
    }

    // -- THE PADDLE (user 2026-11-29: "create a canoing animation in third person and first person when the user presses
    //    w"): the oar's stroke, round and round while W (or S) is held in the canoe (app_frame.cpp's clock), poseSpear's way
    //    -- the tool arm whole about its shoulder in the twisted body's frame. THE CATCH: the lower (tool) arm reaching
    //    forward and down (kPaddleCatch), the tool shoulder turned forward; THE PULL (the stroke's first kPaddlePull) back
    //    along the hull to past his hip (kPaddleFinish), the body unwinding with it; THE RECOVERY lifts it out and away to
    //    his side (kPaddleOut) and carries it forward to the catch again. The other (top) hand stays up in front of his
    //    chest over the shaft (kPaddleTop), pushing forward a little on the pull. `w` eases all of it in and out
    static constexpr float kPaddlePull = 0.6f, kPaddleCatch = -1.05f, kPaddleFinish = 0.30f, kPaddleOut = 0.35f;
    static constexpr float kPaddleTwistCatch = -0.28f, kPaddleTwistFinish = 0.22f, kPaddleTop = -1.45f, kPaddleTopPush = -0.30f;
    void posePaddle(float ph, float w) {
        const int ul = partIndex("upperarm_l"), fl = partIndex("lowerarm_l"), ch = partIndex("chest");
        const int ur = partIndex("upperarm_r"), fr = partIndex("lowerarm_r");
        if (ul < 0 || fl < 0) return;
        const float pi = 3.14159265f;
        float angle, twist, out = 0.0f, push;
        if (ph < kPaddlePull) {
            const float s = smooth(ph / kPaddlePull);
            angle = kPaddleCatch + (kPaddleFinish - kPaddleCatch) * s;
            twist = kPaddleTwistCatch + (kPaddleTwistFinish - kPaddleTwistCatch) * s;
            push = kPaddleTopPush * std::sin(s * pi);
        } else {
            const float r = smooth((ph - kPaddlePull) / (1.0f - kPaddlePull));
            angle = kPaddleFinish + (kPaddleCatch - kPaddleFinish) * r;
            twist = kPaddleTwistFinish + (kPaddleTwistCatch - kPaddleTwistFinish) * r;
            out = kPaddleOut * std::sin(r * pi);
            push = 0.0f;
        }
        angle *= w, twist *= w, out *= w;
        // THE BODY'S TURN, about the up axis through the chest's foot: + takes his right shoulder BACK (+y)
        const float ct = std::cos(twist), st = std::sin(twist);
        const float Mz[9] = {ct, -st, 0.0f, st, ct, 0.0f, 0.0f, 0.0f, 1.0f};
        if (ch >= 0) {
            const float *md = parts_[size_t(ch)].mid;
            const float vs = voxM_ / VOXEL_M;
            const Vec3 waist = placed(ch, Vec3(md[0] * vs, md[1] * vs, 0.0f));
            for (size_t p = 0; p < parts_.size(); ++p)
                if (upper(p)) turnAbout(int(p), Mz, waist);
        }
        const float MzT[9] = {ct, st, 0.0f, -st, ct, 0.0f, 0.0f, 0.0f, 1.0f};
        // THE TOOL ARM: forward/back about +x (- forward), out to his side about +y (- takes the right arm's -z to +x)
        {
            const float ca = std::cos(angle), sa = std::sin(angle);
            const float Mx[9] = {1.0f, 0.0f, 0.0f, 0.0f, ca, -sa, 0.0f, sa, ca};
            const float co = std::cos(-out), so = std::sin(-out);
            const float My[9] = {co, 0.0f, so, 0.0f, 1.0f, 0.0f, -so, 0.0f, co};
            float A[9], B[9], M[9];
            mul3(My, Mx, A);
            mul3(Mz, A, B);
            mul3(B, MzT, M);
            const Vec3 s = placed(ul, limbEnd(ul, true));
            turnAbout(ul, M, s);
            turnAbout(fl, M, s);
        }
        // THE TOP HAND: up in front of his chest, over the shaft
        if (ur >= 0 && fr >= 0) {
            const float a2 = (kPaddleTop + push) * w;
            const float ca = std::cos(a2), sa = std::sin(a2);
            const float Mx[9] = {1.0f, 0.0f, 0.0f, 0.0f, ca, -sa, 0.0f, sa, ca};
            float A[9], M[9];
            mul3(Mz, Mx, A);
            mul3(A, MzT, M);
            const Vec3 s = placed(ur, limbEnd(ur, true));
            turnAbout(ur, M, s);
            turnAbout(fr, M, s);
        }
    }

    // -- THE ZOMBIE'S SHAMBLE (user 2026-11-13: "give it the same behaviors as a zombie"): the library has no zombie
    //    clip, so its walk is the walk clip under this -- the upper body leaned in about the waist (kZombieLean), the
    //    head lolled to one side, and BOTH ARMS LAID STRAIGHT OUT IN FRONT, a little in toward each other, bobbing with
    //    the stride (opposite arms, like the legs). The CLAW (`claw` 0..1) is both arms flung up over the head, slashed
    //    down across the front, and back out -- the right a beat behind the left.
    static constexpr float kZombieLean = 0.24f, kZombieHeadTilt = 0.30f, kZombieArmIn = 0.13f, kZombieArmDroop = 0.18f;
    static constexpr float kZombieClawUp = 0.95f, kZombieClawDown = -0.80f;
    // ...CLIMBING OUT OF THE GROUND (`rise` 0..1 -- user 2026-11-13: "can you have the zombies spawn by crawling out of the
    // ground"): both arms reaching up over his head and clawing at the edge by turns, then, the last quarter, down to the
    // shamble's arms out in front
    void poseZombie(float claw, float rise = -1.0f) {
        const int ul = partIndex("upperarm_l"), fl = partIndex("lowerarm_l"), ur = partIndex("upperarm_r"),
                  fr = partIndex("lowerarm_r"), ch = partIndex("chest"), hd = partIndex("head");
        if (ul < 0 || fl < 0 || ur < 0 || fr < 0) return;
        const float vs = voxM_ / VOXEL_M, pi = 3.14159265f;
        // (the bake's space: +x his right on screen, -y forward, +z up)
        // LEANED IN: the upper body about the chest's foot, its top toward -y (+ about +x)
        if (ch >= 0) {
            const float c = std::cos(kZombieLean), s = std::sin(kZombieLean);
            const float Mx[9] = {1.0f, 0.0f, 0.0f, 0.0f, c, -s, 0.0f, s, c};
            const float *md = parts_[size_t(ch)].mid;
            const Vec3 waist = placed(ch, Vec3(md[0] * vs, md[1] * vs, 0.0f));
            for (size_t p = 0; p < parts_.size(); ++p)
                if (upper(p)) turnAbout(int(p), Mx, waist);
        }
        // THE HEAD LOLLED over to one side, about the neck (+ about the forward axis y)
        if (hd >= 0) {
            const float c = std::cos(kZombieHeadTilt), s = std::sin(kZombieHeadTilt);
            const float My[9] = {c, 0.0f, s, 0.0f, 1.0f, 0.0f, -s, 0.0f, c};
            const float *md = parts_[size_t(hd)].mid;
            turnAbout(hd, My, placed(hd, Vec3(md[0] * vs, md[1] * vs, 0.0f)));
        }
        // THE ARMS, laid out from where the lean put the shoulders: upper arm along `e` (its rise over level), forearm
        // drooping a little more
        const float bob = 0.07f * std::sin(phase_ * 2.0f * pi);
        for (int side = 0; side < 2; ++side) {
            const int up = side ? ur : ul, lo = side ? fr : fl;
            float e = -0.04f + (side ? -bob : bob);
            float in = kZombieArmIn;
            if (rise >= 0.0f && rise < 1.0f) {
                // up, hauling by turns (each arm's own beat, three a climb), then down to the shamble's
                const float haul = 1.15f + 0.35f * std::sin(rise * 2.0f * pi * 3.0f + (side ? pi : 0.0f));
                const float w = smooth(std::fmin(1.0f, std::fmax(0.0f, (rise - 0.72f) / 0.28f)));
                e = haul + (e - haul) * w;
                in = 0.04f + (kZombieArmIn - 0.04f) * w;
            }
            if (claw >= 0.0f && claw < 1.0f) {
                const float u = std::fmin(1.0f, std::fmax(0.0f, claw - (side ? 0.08f : 0.0f)) / 0.92f);
                const float rest = e;
                e = u < 0.35f   ? rest + (kZombieClawUp - rest) * smooth(u / 0.35f)
                    : u < 0.6f  ? kZombieClawUp + (kZombieClawDown - kZombieClawUp) * smooth((u - 0.35f) / 0.25f)
                                : kZombieClawDown + (rest - kZombieClawDown) * smooth((u - 0.6f) / 0.4f);
                in = kZombieArmIn + 0.25f * std::sin(std::fmin(1.0f, u / 0.6f) * pi);   // (the slash crosses in front)
            }
            const float sx = side ? 1.0f : -1.0f;   // (in toward the middle: _l is at +x, so in is -x)
            const auto dirAt = [&](float rise) {
                return normalize(Vec3(sx * std::sin(in) * std::cos(rise), -std::cos(in) * std::cos(rise), std::sin(rise)));
            };
            const Vec3 s = placed(up, limbEnd(up, true));
            const Vec3 d1 = dirAt(e), d2 = dirAt(e - kZombieArmDroop);
            const Vec3 elbow = s + d1 * (2.0f * parts_[size_t(up)].mid[0] * vs);
            shown_[size_t(up)] = limbPose(up, s, d1);
            shown_[size_t(lo)] = limbPose(lo, elbow, d2);
        }
    }

    // -- THE STRIDE, SWUNG (see publish; user 2026-12-03 "just do walking and running"): the way a blocky game walks its
    //    man, written fresh for ours -- no clip, each limb turned WHOLE about its joint, fore and aft, on one sine:
    //      the LEGS   +-A sin(2 pi u)  (thigh, calf and foot as one, about the top of the thigh -- knees straight)
    //      the ARMS   the other way, kStrideArm of the legs' swing (upper and forearm as one, about the shoulder)
    //    everything else -- head, chest, hips -- stands as idle's first frame has it. u is the clip's own phase, so the
    //    beat still follows the ground speed (paced) and walk -> jog -> sprint keep their place in the stride; A grows
    //    with the speed, a stroll's small swing to a sprint's wide one. Swung rigid, both feet rise off the ground as the
    //    legs open (L (1 - cos a)), so the whole of him is let down by that much -- the planted foot stays ON the ground
    //    (nothing floats) and he dips at each long step, rises as the legs pass. Cross-fades from what was on screen.
    static constexpr float kStrideA0 = 0.22f;     // radians of leg swing at a standstill...
    static constexpr float kStrideAPer = 0.065f;  // ...and more per m/s of ground speed (walk 5 -> 0.55, sprint 9 -> 0.81)
    static constexpr float kStrideAMax = 0.85f;
    static constexpr float kStrideArm = 0.75f;    // the arms' swing, of the legs'
    void poseStride(float u) {
        const int th[2] = {partIndex("thigh_l"), partIndex("thigh_r")}, ca[2] = {partIndex("calf_l"), partIndex("calf_r")},
                  ft[2] = {partIndex("foot_l"), partIndex("foot_r")};
        const int ua[2] = {partIndex("upperarm_l"), partIndex("upperarm_r")},
                  la[2] = {partIndex("lowerarm_l"), partIndex("lowerarm_r")}, ha[2] = {partIndex("hand_l"), partIndex("hand_r")};
        if (th[0] < 0 || th[1] < 0 || clips_[kIdle].frames <= 0) return;
        const size_t np = parts_.size();
        const float vs = voxM_ / VOXEL_M, pi = 3.14159265f;
        // stood as idle stands
        for (size_t p = 0; p < np; ++p) shown_[p] = take(clips_[kIdle], 0.0f, p);
        const float A = std::fmin(kStrideAMax, kStrideA0 + kStrideAPer * speed_);
        const float s = std::sin(u * 2.0f * pi);
        // the hip's height over the floor, before the swing: the legs' length
        const float *tmd = parts_[size_t(th[0])].mid;
        const float legL = std::fmax(0.1f, placed(th[0], Vec3(tmd[0] * vs, tmd[1] * vs, 2.0f * tmd[2] * vs)).z);
        // (the bake's space: +x his right on screen, -y forward, +z up; + about +x takes a hanging limb BACK, +y)
        const auto turnX = [&](float a, float *M) {
            const float c = std::cos(a), sn = std::sin(a);
            const float R[9] = {1.0f, 0.0f, 0.0f, 0.0f, c, -sn, 0.0f, sn, c};
            std::memcpy(M, R, sizeof R);
        };
        for (int side = 0; side < 2; ++side) {
            const float sg = side ? -1.0f : 1.0f;
            // the leg, about the top of its thigh
            const float *md = parts_[size_t(th[side])].mid;
            const Vec3 hip = placed(th[side], Vec3(md[0] * vs, md[1] * vs, 2.0f * md[2] * vs));
            float M[9];
            turnX(sg * A * s, M);
            for (int q : {th[side], ca[side], ft[side]})
                if (q >= 0) turnAbout(q, M, hip);
            // the arm, about its shoulder, against its own side's leg
            if (ua[side] < 0) continue;
            const Vec3 sh = placed(ua[side], limbEnd(ua[side], true));
            turnX(-sg * A * kStrideArm * s, M);
            for (int q : {ua[side], la[side], ha[side]})
                if (q >= 0) turnAbout(q, M, sh);
        }
        // let down onto the planted foot
        const float drop = legL * (1.0f - std::cos(A * s));
        for (size_t p = 0; p < np; ++p) shown_[p].t[2] -= drop;
        // ...cross-faded from what was on screen when the clip changed
        if (blend_ < 1.0f && from_.size() == np)
            for (size_t p = 0; p < np; ++p) shown_[p] = mix(from_[p], shown_[p], smooth(blend_));
    }
    // the switch: the baked clips (DEFAULT again -- user 2026-12-03 "restore my character person in voxelbit"), or the
    // swing -- /stride swing, or V2_WALK_SWING=1 at launch. (2 = swung: a running game had already read 0 for "swung")
    static bool walkSwung() {
        if (gBodyWalkClips < 0) gBodyWalkClips = std::getenv("V2_WALK_SWING") != nullptr ? 2 : 1;
        return gBodyWalkClips == 2;
    }

    // the upper body, for an act() that leaves the legs to the clip under it
    bool upper(size_t p) const {
        const std::string &n = parts_[p].name;
        return n == "head" || n == "chest" || n.rfind("upperarm", 0) == 0 || n.rfind("lowerarm", 0) == 0 ||
               n.rfind("hand", 0) == 0;
    }

    static float smooth(float u) { return u * u * (3.0f - 2.0f * u); }

    static Pose mix(const Pose &a, const Pose &b, float u) {
        Pose r;
        float d = a.q[0] * b.q[0] + a.q[1] * b.q[1] + a.q[2] * b.q[2] + a.q[3] * b.q[3];
        const float s = d < 0.0f ? -1.0f : 1.0f;   // the short way round
        d = std::fabs(d);
        float wa = 1.0f - u, wb = u;
        if (d < 0.9995f) {
            const float th = std::acos(d), st = std::sin(th);
            wa = std::sin((1.0f - u) * th) / st, wb = std::sin(u * th) / st;
        }
        float n = 0.0f;
        for (int i = 0; i < 4; ++i) r.q[i] = wa * a.q[i] + wb * s * b.q[i], n += r.q[i] * r.q[i];
        n = 1.0f / std::sqrt(std::fmax(n, 1e-12f));
        for (float &v : r.q) v *= n;
        for (int i = 0; i < 3; ++i) r.t[i] = a.t[i] + (b.t[i] - a.t[i]) * u;
        return r;
    }
    static void fromMat(const float *R, float *q) {   // row-major 3x3 -> w x y z
        const float tr = R[0] + R[4] + R[8];
        if (tr > 0.0f) {
            const float s = std::sqrt(tr + 1.0f) * 2.0f;
            q[0] = 0.25f * s, q[1] = (R[7] - R[5]) / s, q[2] = (R[2] - R[6]) / s, q[3] = (R[3] - R[1]) / s;
        } else if (R[0] > R[4] && R[0] > R[8]) {
            const float s = std::sqrt(1.0f + R[0] - R[4] - R[8]) * 2.0f;
            q[0] = (R[7] - R[5]) / s, q[1] = 0.25f * s, q[2] = (R[1] + R[3]) / s, q[3] = (R[2] + R[6]) / s;
        } else if (R[4] > R[8]) {
            const float s = std::sqrt(1.0f + R[4] - R[0] - R[8]) * 2.0f;
            q[0] = (R[2] - R[6]) / s, q[1] = (R[1] + R[3]) / s, q[2] = 0.25f * s, q[3] = (R[5] + R[7]) / s;
        } else {
            const float s = std::sqrt(1.0f + R[8] - R[0] - R[4]) * 2.0f;
            q[0] = (R[3] - R[1]) / s, q[1] = (R[2] + R[6]) / s, q[2] = (R[5] + R[7]) / s, q[3] = 0.25f * s;
        }
    }
    static void toMat(const float *q, float *R) {
        const float w = q[0], x = q[1], y = q[2], z = q[3];
        R[0] = 1 - 2 * (y * y + z * z), R[1] = 2 * (x * y - w * z), R[2] = 2 * (x * z + w * y);
        R[3] = 2 * (x * y + w * z), R[4] = 1 - 2 * (x * x + z * z), R[5] = 2 * (y * z - w * x);
        R[6] = 2 * (x * z - w * y), R[7] = 2 * (y * z + w * x), R[8] = 1 - 2 * (x * x + y * y);
    }

    // rig.txt is the bake's own: "parts N", N "part <name> x y z", then per clip
    // "clip <name> <frames> <seconds> <speed>" and a line a frame of 12 numbers a part
    bool readRig(const std::string &path) {
        std::vector<uint8_t> raw;
        std::string err;
        if (!voxReadFile(path, &raw, &err) || raw.empty()) {
            std::fprintf(stderr, "v2: player body: no %s -- no body\n", path.c_str());
            return false;
        }
        const std::string s(raw.begin(), raw.end());
        const char *c = s.c_str();
        auto line = [&]() -> std::string {
            while (*c == '\n' || *c == '\r') ++c;
            const char *b = c;
            while (*c && *c != '\n') ++c;
            return std::string(b, size_t(c - b));
        };
        int np = 0;
        for (std::string l = line(); !l.empty() || *c; l = line()) {
            if (l.empty() || l[0] == '#') continue;
            char word[64] = {}, name[64] = {};
            if (std::sscanf(l.c_str(), "%63s", word) != 1) continue;
            const std::string w = word;
            if (w == "voxel") {   // the parts' voxel, metres (absent: 10 cm)
                voxM_ = std::strtof(l.c_str() + 5, nullptr);
                if (!(voxM_ > 0.0f)) voxM_ = VOXEL_M;
            } else if (w == "parts") {
                np = std::atoi(l.c_str() + 5);
            } else if (w == "part") {
                parts_.push_back(Part{});
                std::sscanf(l.c_str(), "part %63s %f %f %f", name, &parts_.back().corner[0], &parts_.back().corner[1],
                            &parts_.back().corner[2]);
                parts_.back().name = name;
            } else if (w == "clip") {
                int n = 0;
                float sec = 1.0f, spd = 0.0f;
                char flag[16] = {};
                const int got = std::sscanf(l.c_str(), "clip %63s %d %f %f %15s", name, &n, &sec, &spd, flag);
                if (got < 4 || np <= 0) return false;
                const std::string nm = name;
                // idle, walk and run in their fixed places; every other clip after them, by name
                size_t ci = nm == "idle" ? size_t(kIdle) : nm == "walk" ? size_t(kWalk) : nm == "run" ? size_t(kRun) : clips_.size();
                if (ci == clips_.size()) clips_.push_back(ClipData{});
                ClipData &cd = clips_[ci];
                cd.name = nm;
                cd.once = got == 5 && std::string(flag) == "once";
                cd.frames = n, cd.seconds = sec, cd.speed = spd;
                cd.pose.assign(size_t(n) * size_t(np), Pose{});
                for (int f = 0; f < n; ++f) {
                    const std::string fl = line();
                    const char *q = fl.c_str();
                    for (int p = 0; p < np; ++p) {
                        float v[12];
                        for (float &e : v) e = std::strtof(q, const_cast<char **>(&q));
                        Pose &po = cd.pose[size_t(f) * size_t(np) + size_t(p)];
                        fromMat(v, po.q);
                        po.t[0] = v[9], po.t[1] = v[10], po.t[2] = v[11];
                    }
                }
            }
        }
        return np > 0 && int(parts_.size()) == np;
    }

    static constexpr float kWalkFrom = 0.4f;   // m/s -- under it he stands
    static constexpr float kRunFrom = 2.6f;    // the player's walk is 5: it is a jog
    static constexpr float kSprintFrom = 6.8f; // ...and his sprint 9.2: the library's sprint
    static constexpr float kBlendS = 0.2f;     // a clip change cross-fades this long

    std::vector<Part> parts_;
    std::vector<ClipData> clips_ = std::vector<ClipData>(size_t(kClips));   // [kIdle, kWalk, kRun, then by name]
    std::vector<Pose> shown_, from_;
    int clip_ = kIdle;
    float phase_ = 0.0f, speed_ = 0.0f, yaw_ = 0.0f, blend_ = 1.0f;
    int act_ = -1;                 // the one-shot over him (act), -1 none
    float actT_ = 0.0f, actRate_ = 1.0f;
    bool actUpper_ = false;
    int emote_ = -1;               // /anim's clip, -1 none
    float emoteT_ = 0.0f;
    bool wasAir_ = false;          // the jump's take-off and landing
    float airT_ = 0.0f;
    bool handOk_ = false;          // the right fist this frame (hand())
    bool handLOk_ = false;         // ...and the left, the bow's (bowFist)
    float handLP_[3] = {0, 0, 0};
    bool bowOn_ = false;           // poseBow has his arms this frame
    float bowW_ = 0.0f;            // its weight over the clip's arms, eased in over kBowInS
    float bowUp_ = 0.0f;           // 0 the bow held low, 1 raised to the look (eased, up while drawing)
    float bowAimW_[3] = {0, 0, -1};   // the bow arm's aim, in the world (bowFist)
    float handB_[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, handP_[3] = {0, 0, 0};
    float spearHold_ = 0.0f;   // see spearHold
    static constexpr int kGridYawsMax = 8;
    bool grid_ = false;                       // ON THE GRID (loadGrid)
    int gridYaws_ = 4;
    int gridDims_[kGridYawsMax][3] = {};      // each sub-heading's box, in the bake's x, y, z
    std::vector<int> gridModel_[kClips];      // [sub-heading * frames + frame]
    float voxM_ = VOXEL_M;   // the parts' voxel (rig.txt "voxel"; the 1 cm Rocketbox body, 2026-10-12)
    Vec3 prev_{0.0f, 0.0f, 0.0f};
    bool havePrev_ = false;
    int slot0_ = kPlayerBodySlot0;   // the first of his kPlayerBodySlots flyer slots (the bot's: kBotSlot0 -- asBot)
    bool steve_ = false;             // the bot (asBot): the baked parts as they are, drawn whole in every view
    bool lime_ = false;              // ...in the player's own drawing, his reds lime (asBot)
    bool zombie_ = false;            // the zombie (asZombie): his colours turned (zombify)
    // first person's shadow-only body is the player's alone
    bool shadowOnly(const World &world) const { return world.playerBodyShadowOnly && !steve_; }
};

}  // namespace v2
