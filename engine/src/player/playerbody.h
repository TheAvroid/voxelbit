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
#include <sstream>
#include <string>
#include <vector>

#include "voxel/vox.h"
#include "world/world.h"

namespace v2 {

// How far F5's outside views stand off the eye -- Minecraft's four blocks.
inline constexpr float kThirdPersonM = 4.0f;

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
    bool hand(float basis[9], float fist[3]) const {
        if (!handOk_) return false;
        for (int i = 0; i < 9; ++i) basis[i] = handB_[i];
        for (int i = 0; i < 3; ++i) fist[i] = handP_[i];
        return true;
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
            if (!kCyanArms && (pn.rfind("upperarm", 0) == 0 || pn.rfind("lowerarm", 0) == 0)) {
                bool used[256] = {};
                for (uint8_t v : mo.m) used[v] = true;
                for (int e = 1; e < 256; ++e) {
                    if (!used[e]) continue;
                    auto &c = mo.pal[size_t(e - 1)];
                    const int r = c[0], g = c[1], b = c[2];
                    if (b > 100 && g > 90 && r < 70 && b > r + 60)   // the shirt's cyan (not the skin)
                        c[0] = uint8_t(std::min(255, int(0.82f * float(b)))), c[1] = uint8_t(int(0.235f * float(g))),
                        c[2] = uint8_t(int(0.245f * float(b)));
                }
            }
            int sx = 0, sy = 0, sz = 0;
            const int id = world.addFlyerModel(mo, "player body", &sx, &sy, &sz);
            if (id < 0) {
                parts_.clear();
                return false;
            }
            parts_[p].model = id;
            // the part's own middle, in ITS .vox metres -- what the motion vector is measured at
            parts_[p].mid[0] = 0.5f * float(mo.sx) * VOXEL_M;   // (model space: m carries the scale)
            parts_[p].mid[1] = 0.5f * float(mo.sy) * VOXEL_M;   // (model space: m carries the scale)
            parts_[p].mid[2] = 0.5f * float(mo.sz) * VOXEL_M;   // (model space: m carries the scale)
        }
        applyEdit(world, dir);   // the head and torso as the user drew them, when there is a drawing
        if (int(parts_.size()) > kPlayerBodySlots) parts_.resize(size_t(kPlayerBodySlots));
        std::printf("  player   body: %zu rigid limbs at %.0f cm, %d clips -- idle %d / walk %d (%.2f m/s) / run %d (%.2f m/s) frames\n",
                    parts_.size(), double(voxM_ * 100.0f), clipCount(), clips_[kIdle].frames, clips_[kWalk].frames,
                    double(clips_[kWalk].speed), clips_[kRun].frames, double(clips_[kRun].speed));
        return true;
    }
    bool ready() const { return (grid_ || !parts_.empty()) && !clips_.empty() && clips_[kIdle].frames > 0; }

    // `feet` where he stands, `fwd` the way the camera looks (only its
    // horizontal part is used), `st` what he is doing, `show` false in first person.
    void publish(World &world, float dt, const Vec3 &feet, const Vec3 &fwd, const State &st, bool show) {
        if (!ready()) return;
        handOk_ = false;
        if (!show) {
            for (int s = 0; s < kPlayerBodySlots; ++s)
                world.setFlyerInstance(kPlayerBodySlot0 + s, 0, nullptr, 0, 0, 0, nullptr, false);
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
        if (st.dead && has(death)) {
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
            }
        }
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
                static const bool kLog = std::getenv("V2_BODY_LOG") != nullptr;
                if (kLog && u >= 0.5f && u - dt * actRate_ / std::fmax(0.05f, ac.seconds) < 0.5f)
                    std::printf("body: %s half way -- weight %.2f on %d of %zu parts\n", ac.name.c_str(), double(w), laid, np),
                        std::fflush(stdout);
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
            const float tx = feet.x + H[0] * pt[0] + H[1] * pt[1] + H[2] * pt[2];
            const float ty = feet.y + H[3] * pt[0] + H[4] * pt[1] + H[5] * pt[2];
            const float tz = feet.z + H[6] * pt[0] + H[7] * pt[1] + H[8] * pt[2];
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
        const float drop = (world.playerBodyShadowOnly && lowestY < 1e29f) ? std::fmax(0.0f, lowestY - feet.y) : 0.0f;
        for (size_t p = 0; p < np; ++p) {
            const PubSlot &pb = pubs_[p];
            if (parts_[p].model < 0 || (pb.lowLeg && world.playerBodyShadowOnly))   // (drawn away in the edit -- applyEdit)
                world.setFlyerInstance(kPlayerBodySlot0 + int(p), 0, nullptr, 0, 0, 0, nullptr, false);
            else {
                const float an[3] = {pb.anchor[0], pb.anchor[1] - drop, pb.anchor[2]};
                world.setFlyerInstance(kPlayerBodySlot0 + int(p), parts_[p].model, pb.m, pb.tx, pb.ty - drop, pb.tz, nullptr,
                                       true, nullptr, an);
            }
        }
    }

  private:
    struct PubSlot { float m[9]; float tx, ty, tz; float anchor[3]; bool lowLeg; };
    std::vector<PubSlot> pubs_;   // publish's per-part placements (the shadow's drop needs all of them first)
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
        world.setFlyerInstance(kPlayerBodySlot0, gridModel_[c][size_t(sub * cd.frames + f)], m, tx, ty, tz, nullptr, true,
                               nullptr, anchor);
        for (int s = 1; s < kPlayerBodySlots; ++s)
            world.setFlyerInstance(kPlayerBodySlot0 + s, 0, nullptr, 0, 0, 0, nullptr, false);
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
    float handB_[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, handP_[3] = {0, 0, 0};
    static constexpr int kGridYawsMax = 8;
    bool grid_ = false;                       // ON THE GRID (loadGrid)
    int gridYaws_ = 4;
    int gridDims_[kGridYawsMax][3] = {};      // each sub-heading's box, in the bake's x, y, z
    std::vector<int> gridModel_[kClips];      // [sub-heading * frames + frame]
    float voxM_ = VOXEL_M;   // the parts' voxel (rig.txt "voxel"; the 1 cm Rocketbox body, 2026-10-12)
    Vec3 prev_{0.0f, 0.0f, 0.0f};
    bool havePrev_ = false;
};

}  // namespace v2
