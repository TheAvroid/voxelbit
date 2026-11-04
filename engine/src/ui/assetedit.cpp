// ---------------------------------------------------------------------------
// assetedit.cpp -- the BODIES of AssetEdit's longer methods.
//
// Declared in ui/assetedit.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "ui/assetedit.h"
#ifndef _WIN32
#include <imgui.h>   // ImGui::SetClipboardText -- see toClipboard
#endif

namespace v2 {

void AssetEdit::enter(World &world, const Vec3 &at) {
    buildGizmos(world);
    at_ = at;
    on_ = true;
    gizmo_ = kGizNone;
    drag_ = kHitNone;
    subj_ = 0;
    strip_ = kEditSubjects[0];
    sel_ = 0;
    axis_ = 2;
    playing_ = true;
    clock_ = 0.0f;
    // THE SUBJECTS, NOT EVERY STRIP. A working copy of the rabbit's tables
    // would be three vectors nothing on this deck can reach, and dirty()
    // would then compare them for ever against a bake nobody edited.
    for (int k = 0; k < kEditSubjectCount; ++k) {
        const int s = kEditSubjects[k];
        const int n = buns_ ? buns_->frames(s) : 0;
        bake_[s].assign(size_t(n), BunnyBake{0, 0, 0, 0, 0, 0});
        // THE TABLE'S OWN LENGTH BOUNDS THE READ, not the strip's. They
        // agree today and the paste target is a fixed-size array -- so the
        // day somebody adds a twelfth .vox to the folder and forgets the
        // row, this leaves the extra slot at identity instead of reading
        // off the end of a constexpr array.
        const int m = mini(n, bunnyBakeCount(s));
        for (int i = 0; i < m; ++i) bake_[s][size_t(i)] = bunnyBake(s)[i];
        for (int i = m; i < n; ++i) bake_[s][size_t(i)].src = i;
    }
    std::printf("v2: asset editor -- %s, %d frames.  , . frame   <- -> reorder   "
                "R/V turn   ^ v nudge   G axis   B strip   K play   C copy   N reset\n",
                bunnyStripName(strip_), frameCount());
    std::fflush(stdout);
}

bool AssetEdit::key(const Falcor::KeyboardEvent &e) {
    if (!on_ || !buns_) return false;
    const bool shift = e.hasModifier(Input::Modifier::Shift);
    // A STRIP CAN BE EMPTY AND [B] HAS TO STILL WORK. loadStrip gives up on
    // the whole strip when one of its eleven files is missing, so the turns
    // can be absent while the hop is there -- and a tool that swallowed
    // every key on an empty strip would leave you standing on one with no
    // way off it, and with [R] silently starting a recording instead.
    const bool any = frameCount() > 0;
    switch (e.key) {
        case Input::Key::Comma: if (any) step(-1); return true;
        case Input::Key::Period: if (any) step(1); return true;
        case Input::Key::Left: if (any) reorder(-1); return true;
        case Input::Key::Right: if (any) reorder(1); return true;
        case Input::Key::Up: if (any) nudge(1); return true;
        case Input::Key::Down: if (any) nudge(-1); return true;
        // -- [E] THE MOVE ARROWS, [R] THE ROTATION RINGS ---------------
        //
        // v1's two keys and v1's two rules: each turns the other off, and
        // [R] works only on something already selected -- its note says
        // why, "an R press with nothing selected records instead (never
        // auto-selects)", which in v2 means a stray R on the deck must not
        // silently swallow the recorder's key AND do nothing visible.
        //
        // Both PAUSE, because a handle on a moving model cannot be aimed
        // at. That is the same identity click() relies on: selected is
        // paused.
        case Input::Key::E:
            if (!any) return true;
            pause();
            gizmo_ = (gizmo_ == kGizMove) ? kGizNone : kGizMove;
            drag_ = kHitNone;
            say(gizmo_ == kGizMove ? "move arrows -- drag one" : "handles off");
            return true;
        case Input::Key::R:
            if (!any || playing_) return false;   // nothing selected: let the recorder have it
            gizmo_ = (gizmo_ == kGizRot) ? kGizMove : kGizRot;
            drag_ = kHitNone;
            say(gizmo_ == kGizRot ? "rotation rings -- drag one" : "move arrows -- drag one");
            return true;
        // ...AND ONE QUARTER TURN WITHOUT THE RING. v1 has no keyboard
        // rotate at all, and a ring is the better tool for finding an
        // orientation -- but it costs kDragPxPerQuarter of travel per step,
        // so when you already know the answer is "a quarter the other way"
        // this is the shorter road to it.
        // V yaws, SHIFT+V pitches. ONE DIRECTION EACH is enough: a
        // quarter turn wraps at four, so the way back is three more
        // presses and a second binding buys nothing.
        case Input::Key::V: if (any) turn(shift ? 0 : 1, 1); return true;
        case Input::Key::G:
            if (!any) return true;
            axis_ = (axis_ + 1) % 3;
            say("nudge axis %c", "XYZ"[axis_]);
            return true;
        case Input::Key::B:
            // ROUND THE SUBJECT LIST -- the frog, then the bonsai.
            subj_ = (subj_ + 1) % kEditSubjectCount;
            strip_ = kEditSubjects[subj_];
            sel_ = 0;
            clock_ = 0.0f;
            say("%s -- %d frames", bunnyStripName(strip_), frameCount());
            return true;
        case Input::Key::K:
            if (!any) return true;
            playing_ = !playing_;
            say(playing_ ? "playing" : "paused on frame %d", sel_);
            return true;
        case Input::Key::C: copyOut(); return true;
        case Input::Key::N: clearStrip(); return true;
        default: return false;
    }
}

void AssetEdit::publish(World &world, int slot) {
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    auto hide = [&](int k) {
        world.setFlyerInstance(slot + k, 0, nullptr, 0, 0, 0, nullptr, false);
    };
    if (!on_ || !buns_ || frameCount() == 0) {
        for (int k = 0; k <= kGizSlots; ++k) hide(k);
        world.flushFlyerInstances();
        return;
    }
    const BunnyPose p = buns_->pose(strip_, sel_, 0.0f, 1.0f, at_, bake_[strip_].data());
    if (p.model < 0) {
        for (int k = 0; k <= kGizSlots; ++k) hide(k);
        world.flushFlyerInstances();
        return;
    }
    world.setFlyerInstance(slot, p.model, p.m, p.tx, p.ty, p.tz, nullptr, true);

    // -- THE HANDLES HANG OFF THE POSE'S OWN BOX ----------------------
    //
    // ONE MEASUREMENT, USED TWICE: the same numbers place the arrow and
    // size the box that picks it. v1 learned this the hard way -- its pick
    // box was derived separately from the frame's dims, so the moment a
    // bake made the frog march the drawn gizmo and the clickable one parted
    // company and "clicking the frog stopped selecting it". Here they come
    // out of the same loop or they come out of neither.
    layout(p);
    int k = 1;
    // HANDLES ONLY WHILE IT IS HELD STILL. v1 draws its ring and gizmos
    // inside `if (ED.paused)` and the reason is the same one that makes
    // selected and paused one state: a handle on a model that is animating
    // under it cannot be aimed at, so drawing it would only invite a click
    // that lands on the body behind it.
    if (playing_) gizmo_ = kGizNone;
    if (gizmo_ == kGizMove) {
        for (int a = 0; a < 3; ++a, ++k)
            if (arrow_[a] >= 0)
                world.setFlyerInstance(slot + k, arrow_[a], kI, gizAt_[a][0], gizAt_[a][1],
                                       gizAt_[a][2], nullptr, true);
            else
                hide(k);
    } else if (gizmo_ == kGizRot) {
        for (int r = 0; r < 2; ++r, ++k)
            if (ring_[subj_][r] >= 0)
                world.setFlyerInstance(slot + k, ring_[subj_][r], kI, gizAt_[3 + r][0],
                                       gizAt_[3 + r][1], gizAt_[3 + r][2], nullptr, true);
            else
                hide(k);
    }
    for (; k <= kGizSlots; ++k) hide(k);
    world.flushFlyerInstances();
}

void AssetEdit::layout(const BunnyPose &p) {
    const float c[3] = {0.5f * (p.lo[0] + p.hi[0]), 0.5f * (p.lo[1] + p.hi[1]),
                        0.5f * (p.lo[2] + p.hi[2])};
    c_[0] = c[0];
    c_[1] = c[1];
    c_[2] = c[2];
    body_.lo[0] = p.lo[0]; body_.lo[1] = p.lo[1]; body_.lo[2] = p.lo[2];
    body_.hi[0] = p.hi[0]; body_.hi[1] = p.hi[1]; body_.hi[2] = p.hi[2];

    const float gap = float(kGizGap) * VOXEL_M;
    const float pick = float(kGizPickVox) * VOXEL_M;
    const float slop = VOXEL_M;   // v1's one voxel of give at each end
    for (int a = 0; a < 3; ++a) {
        const float tail = p.hi[a] + gap;
        const float len = float(arrowDim_[a][a]) * VOXEL_M;
        for (int r = 0; r < 3; ++r) {
            const float half = 0.5f * float(arrowDim_[a][r]) * VOXEL_M;
            gizAt_[a][r] = (r == a) ? tail : (c[r] - half);
            arrowBox_[a].lo[r] = (r == a) ? (tail - slop) : (c[r] - pick);
            arrowBox_[a].hi[r] = (r == a) ? (tail + len + slop) : (c[r] + pick);
        }
    }
    const float rr = float(ringR_[subj_] + 1) * VOXEL_M;
    const float rpick = float(kRingPickVox) * VOXEL_M;
    for (int r = 0; r < 2; ++r) {
        const int thin = (r == 0) ? 1 : 0;   // yaw is flat in Y, pitch upright through X
        for (int q = 0; q < 3; ++q) {
            gizAt_[3 + r][q] = c[q] - 0.5f * float(ringDim_[subj_][r][q]) * VOXEL_M;
            const float h = (q == thin) ? rpick : rr;
            ringBox_[r].lo[q] = c[q] - h;
            ringBox_[r].hi[q] = c[q] + h;
        }
    }
}

bool AssetEdit::click(const Vec3 &o, const Vec3 &d) {
    if (!on_ || !buns_ || frameCount() == 0) return false;
    float best = 1e30f, t = 0.0f;
    int hit = kHitNone;
    if (!playing_ && gizmo_ == kGizMove)
        for (int a = 0; a < 3; ++a)
            if (arrow_[a] >= 0 && arrowBox_[a].hit(o, d, &t) && t < best) {
                best = t;
                hit = a;
            }
    // -- A RING IS GRABBED ON THE RING, NOT ANYWHERE IN ITS DISC -------
    //
    // The slab a ring picks with is a PLATE through the model's waist, so
    // it contains the model. v1 stops there and lives with the result:
    // with its rings up, a click on the body grabs the ring instead and
    // there is no way to deselect by clicking. One more test fixes it --
    // the hit has to land near the ring's own radius -- and it costs a
    // square root that runs once per click.
    if (!playing_ && gizmo_ == kGizRot)
        for (int r = 0; r < 2; ++r) {
            if (ring_[subj_][r] < 0 || !ringBox_[r].hit(o, d, &t) || t >= best) continue;
            const float hp[3] = {o.x + d.x * t, o.y + d.y * t, o.z + d.z * t};
            // The ring's two in-plane axes: yaw lies in XZ, pitch in YZ.
            const int u = (r == 0) ? 0 : 1, v = 2;
            const float du = hp[u] - c_[u], dv = hp[v] - c_[v];
            const float rad = sqrtf(du * du + dv * dv);
            if (fabsf(rad - float(ringR_[subj_]) * VOXEL_M) > float(kRingPickVox) * VOXEL_M)
                continue;
            best = t;
            hit = kHitYaw + r;
        }
    if (hit != kHitNone) {
        drag_ = hit;
        acc_ = 0.0f;
        return true;
    }
    // ...and otherwise the body, which TOGGLES. An AABB rather than the
    // voxels: v1 notes that an exact-voxel ray slips through the gaps of a
    // small sparse model, and a rabbit's ears are exactly that.
    if (!body_.hit(o, d, &t)) return false;
    select(playing_);
    return true;
}

void AssetEdit::dragBy(float rx, float ry, float yawDeg, float pitchDeg) {
    if (!on_ || drag_ == kHitNone) return;
    if (drag_ == kHitYaw || drag_ == kHitPitch) {
        acc_ += (drag_ == kHitYaw) ? rx : ry;
        while (acc_ >= kDragPxPerQuarter) {
            turn(drag_ == kHitYaw ? 1 : 0, 1);
            acc_ -= kDragPxPerQuarter;
        }
        while (acc_ <= -kDragPxPerQuarter) {
            turn(drag_ == kHitYaw ? 1 : 0, -1);
            acc_ += kDragPxPerQuarter;
        }
        return;
    }
    const Vec3 f = Camera::direction(yawDeg, pitchDeg);
    const Vec3 rgt = normalize(cross(f, Vec3(0.0f, 1.0f, 0.0f)));
    const Vec3 up = cross(rgt, f);
    const int a = drag_;
    const float ar = (a == 0) ? rgt.x : (a == 1) ? rgt.y : rgt.z;
    const float au = (a == 0) ? up.x : (a == 1) ? up.y : up.z;
    acc_ += (rx * ar + ry * au) * kDragVoxPerPx;
    while (acc_ >= 1.0f) {
        nudgeAxis(a, 1);
        acc_ -= 1.0f;
    }
    while (acc_ <= -1.0f) {
        nudgeAxis(a, -1);
        acc_ += 1.0f;
    }
}

std::string AssetEdit::bakeSource() const {
    // Indexed by STRIP, so a row here can never drift from the enum -- the
    // export names the variable you paste over, and naming the wrong one
    // is a paste that compiles and silently re-bakes a different animal.
    static const char *kVar[kBunnyStrips] = {"kBunnyHopBake", "kBunnyTurnLBake",
                                             "kBunnyTurnRBake", "kPorcupineWalkBake", "kFrogHopBake",
                                             "kBonsaiBake", "kToucanPerchBake"};
    static const char *kCount[kBunnyStrips] = {"kBunnyJumpFrames", "kBunnyTurnFrames",
                                               "kBunnyTurnFrames", "kPorcupineFrames", "kFrogHopFrames",
                                               "kBonsaiFrames", "kToucanPerchFrames"};
    std::string s;
    // ONLY WHAT THE DECK EDITS. Exporting the rabbit's three as well would
    // hand you a paste that reverts any bake committed since this build --
    // [C] would quietly undo somebody else's work.
    for (int k = 0; k < kEditSubjectCount; ++k) {
        const int st = kEditSubjects[k];
        char head[200];
        std::snprintf(head, sizeof(head), "inline constexpr BunnyBake %s[%s] = {\n", kVar[st],
                      kCount[st]);
        s += head;
        // A STRIP THAT DID NOT LOAD EXPORTS THE TABLE IT ALREADY HAS, not
        // an empty brace list. The paste target is a fixed-size array, so
        // `= {};` is legal C++ that zero-fills it -- which would silently
        // throw away a committed bake because one .vox happened to be
        // missing from a folder the day somebody pressed [C].
        const std::vector<BunnyBake> committed(bunnyBake(st),
                                               bunnyBake(st) + bunnyBakeCount(st));
        const std::vector<BunnyBake> &b = bake_[st].empty() ? committed : bake_[st];
        for (size_t i = 0; i < b.size(); ++i) {
            char row[160];
            // Four rows a line, which is what the file already does, so a
            // paste over the identity table produces a diff of the numbers
            // that changed rather than of the whole block.
            std::snprintf(row, sizeof(row), "%s{%d, %d, %d, %d, %d, %d},%s",
                          (i % 4 == 0) ? "    " : "  ", b[i].src, b[i].ox, b[i].oy, b[i].oz,
                          b[i].yaw, b[i].pitch, (i % 4 == 3 || i + 1 == b.size()) ? "\n" : "");
            s += row;
        }
        s += "};\n";
    }
    return s;
}

void AssetEdit::hudLines(std::vector<std::string> *out) const {
    out->clear();
    if (!on_ || !buns_) return;
    const int n = frameCount();
    char buf[200];
    // COUNTED FROM 0, as the files are (user 2026-10-04: "start off every
    // frame on 0, not 1 in the editor") -- frame 0..n-1 of n
    std::snprintf(buf, sizeof(buf), "%s   frame %d/%d%s", bunnyStripName(strip_),
                  n ? sel_ : 0, n ? n - 1 : 0, playing_ ? "" : "   PAUSED");
    out->push_back(buf);
    if (n <= 0) {
        out->push_back("no frames loaded");
        return;
    }
    const BunnyBake &b = bake_[strip_][size_t(sel_)];
    std::snprintf(buf, sizeof(buf), "plays %02d.vox   %+d %+d %+d vox   yaw %d  pitch %d",
                  b.src, b.ox, b.oy, b.oz, ((b.yaw % 4) + 4) % 4, ((b.pitch % 4) + 4) % 4);
    out->push_back(buf);
    std::snprintf(buf, sizeof(buf), "%s   nudge axis %c%s",
                  playing_        ? "click it to select"
                  : gizmo_ == kGizRot ? "ROTATION RINGS  [E] arrows"
                  : gizmo_ == kGizMove ? "MOVE ARROWS  [R] rings"
                                       : "selected  [E] arrows  [R] rings",
                  "XYZ"[axis_], dirty() ? "   * unexported" : "");
    out->push_back(buf);
    if (!msg_.empty()) out->push_back(msg_);
}

void AssetEdit::buildGizmos(World &world) {
    // -1 is "no ring" to every reader; 0 is a real model id.
    if (!gizBuilt_)
        for (auto &pr : ring_) pr[0] = pr[1] = -1;
    if (gizBuilt_ || !buns_) return;
    gizBuilt_ = true;

    // v1's colours, unchanged: X red, Y green, Z blue, yaw amber, pitch
    // violet. They are the colours every 3D tool uses for these handles,
    // which is the whole argument for them.
    static const uint8_t kArrowRgb[3][3] = {{240, 60, 55}, {70, 210, 70}, {80, 130, 255}};
    static const uint8_t kRingRgb[2][3] = {{255, 190, 40}, {180, 90, 255}};

    for (int a = 0; a < 3; ++a) {
        VoxModel mo = arrowModel(a, kArrowRgb[a]);
        int sx = 0, sy = 0, sz = 0;
        arrow_[a] = world.addFlyerModel(mo, "gizmo arrow", &sx, &sy, &sz);
        arrowDim_[a][0] = sx;
        arrowDim_[a][1] = sy;
        arrowDim_[a][2] = sz;
    }
    // THE RING IS SIZED ONCE, OFF THE BIGGEST FRAME OF ANY SUBJECT, and it
    // does NOT follow the pose. v1 rebuilds its rings every layout from the
    // current frame's footprint, which it can because they are stamped
    // voxels; here a per-frame radius is a per-frame BLAS. The fixed radius
    // is also the better tool: a handle that changes size as the animation
    // plays under it is a handle you have to re-find.
    //
    // THE SUBJECTS, NOT EVERY STRIP -- a ring sized round the rabbit would
    // be a ring sized round an animal that is not on this deck. The
    // porcupine is the shorter of the two, so measuring the rabbit would
    // leave the handles floating well clear of the body.
    //
    // ...AND ONE PAIR PER SUBJECT (2026-09-29), because the bonsai is 1.9 m
    // across and the frog is a hand's width: one ring sized off the
    // biggest would put a 2.4 m hoop round the frog. [B] swaps which pair
    // is up; two more ring BLASes is the whole cost.
    for (int k = 0; k < kEditSubjectCount; ++k) {
        const int st = kEditSubjects[k];
        int big = 1;
        for (int i = 0; i < buns_->frames(st); ++i) {
            const BunnyPose q = buns_->pose(st, i, 0.0f, 1.0f, Vec3(0, 0, 0), nullptr);
            for (int r = 0; r < 3; ++r)
                big = maxi(big, int((q.hi[r] - q.lo[r]) / VOXEL_M + 0.5f));
        }
        ringR_[k] = (big >> 1) + kRingPad;
        for (int r = 0; r < 2; ++r) {
            VoxModel mo = ringModel(r, ringR_[k], kRingRgb[r]);
            int sx = 0, sy = 0, sz = 0;
            ring_[k][r] = world.addFlyerModel(mo, "gizmo ring", &sx, &sy, &sz);
            ringDim_[k][r][0] = sx;
            ringDim_[k][r][1] = sy;
            ringDim_[k][r][2] = sz;
        }
        std::printf("  gizmo    %s: 2 rings r=%d\n", bunnyStripName(st), ringR_[k]);
    }
    std::printf("  gizmo    3 arrows %d long\n", kGizLen);
}

auto AssetEdit::arrowModel(int ax, const uint8_t *rgb) -> VoxModel {
    // Along the axis: kGizLen. Across it: the head's widest half-width is
    // kGizHead - 1, so five voxels covers it.
    const int wide = 2 * (kGizHead - 1) + 1;
    int dim[3] = {wide, wide, wide};
    dim[ax] = kGizLen;
    VoxModel mo = blank(dim, rgb);
    const int c = wide / 2;
    for (int i = 0; i < kGizLen; ++i) {
        // v1's head: the tip is one voxel and it widens back to the head's
        // base. r is 0 down the shaft, which is what makes the shaft one
        // voxel thick.
        const int tip = kGizLen - 1 - i;
        const int r = tip < kGizHead ? tip : 0;
        for (int a = -r; a <= r; ++a)
            for (int b = -r; b <= r; ++b) {
                // DIAMOND, not a square: the corners of each slice are cut
                // out, which is what makes it read as a cone rather than a
                // stack of blocks.
                if (abs(a) + abs(b) > r) continue;
                int w[3];
                w[ax] = i;
                w[(ax + 1) % 3] = c + a;
                w[(ax + 2) % 3] = c + b;
                setWorld(&mo, dim, w[0], w[1], w[2]);
            }
    }
    return mo;
}

#ifndef _WIN32
// LINUX (the native port, 2026-11-04): the clipboard through Dear ImGui, whose GLFW backend Falcor already wires to
// the X11 selection. It cannot report "busy" -- X11 has no such state -- so it always says it copied; the console
// print in copyOut stays the record either way.
bool AssetEdit::toClipboard(const std::string &s) {
    ImGui::SetClipboardText(s.c_str());
    return true;
}
#else
bool AssetEdit::toClipboard(const std::string &s) {
    if (!OpenClipboard(nullptr)) return false;
    bool ok = false;
    if (EmptyClipboard()) {
        // +1 for the terminator: CF_TEXT is a NUL-terminated block, and a
        // handle sized to strlen() hands every reader whatever follows it.
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, s.size() + 1);
        if (h) {
            if (void *p = GlobalLock(h)) {
                std::memcpy(p, s.c_str(), s.size() + 1);
                GlobalUnlock(h);
                // OWNERSHIP PASSES TO THE CLIPBOARD on success, so the
                // handle is freed here only when it does not.
                ok = SetClipboardData(CF_TEXT, h) != nullptr;
            }
            if (!ok) GlobalFree(h);
        }
    }
    CloseClipboard();
    return ok;
}
#endif

}  // namespace v2
