// ---------------------------------------------------------------------------
// app_cinema.cpp -- the BODIES of the ForestApp methods declared in ui/app_cinema.inl.
//
// The class is still declared in platform/app.h with ui/app_cinema.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"

namespace v2 {

void ForestApp::toggleCinema() {
    cinema_ = !cinema_;
    // At once, not next frame: a cobra strike later this same frame must
    // already find the player out of reach. See Vitals::frozen.
    vitals_.frozen = cinema_;
    if (!cinema_) {
        cinemaRelease();
        // ...AND THE MOUSE IS TAKEN BACK: out of cinema is back in play
        if (!looking_ && !menuOpen_ && !pauseOpen_) setCapture(true);
    }
    // THE ASSET EDITOR'S ANIMAL, AT ONCE (asseteditor.bat, user 2026-11-18: "let me be able to walk around as the player
    // but also press c to observe the animals in cinema mode"): the cinema follows the deck's animal (kBunnySlot0 --
    // publishDeckCow) the moment it starts, stood off by its size as the trees were (publishDeckVr keeps that distance)
    if (cinema_ && deckCow() && cinemaFollow(kBunnySlot0)) {
        const float h = std::max(2.0f, std::max(deckCowH_, 0.75f * deckCowL_));
        cineBaseDist_ = 0.72f * h + 2.0f;
        cineLookUp_ = 0.0f;
        cineZoom_ = cineZoomSm_ = 1.667f;
        cineSteered_ = true;   // (held: W/S/A/D and the wheel move it, as on vr.bat)
    }
    std::printf("v2: cinema %s\n", cinema_ ? "ON -- click life to follow it, right click to let go"
                                           : "off");
    std::fflush(stdout);
}

int ForestApp::cinemaAimSlot() {
    const Vec3 eye = pos_, dir = forward();
    const Vec3 tip = eye + dir * kCinePickM;
    int best = -1;
    float bestT = 1e30f;
    for (int i = 0; i < kFlyerInstances; ++i) {
        if (!cineFollowable(i)) continue;
        Vec3 mid{0, 0, 0}, half{0, 0, 0};
        if (!world_.flyerBox(i, &mid, &half)) continue;
        // FORGIVENESS THAT GROWS WITH DISTANCE: a 15 cm songbird at 60 m is a
        // pixel or two, and a test as tight as a swing's would make it
        // unclickable. 1.5 cm per metre is about three pixels at 1080p.
        const float d = length(mid - eye);
        const float g = maxf(kAimForgiveM, d * 0.015f);
        const Vec3 grown{half.x + g, half.y + g, half.z + g};
        const float t = LifeHits::hitBox(eye, tip, mid, grown);
        if (t < 0.0f || t >= bestT) continue;
        bestT = t;
        best = i;
    }
    return best;
}

void ForestApp::tickCinemaRetarget() {
    if (cineRetargetFrames_ <= 0) return;
    if (!cinema_) { cineRetargetFrames_ = 0; return; }
    --cineRetargetFrames_;
    int best = -1;
    float bestD = 8.0f;   // (it has walked a few metres since, at most)
    for (int i = 0; i < kFlyerInstances; ++i) {
        if (!lifeAtSlot(i).alive()) continue;
        Vec3 mid{0, 0, 0}, half{0, 0, 0};
        if (!world_.flyerBox(i, &mid, &half)) continue;
        const float dx = mid.x - cineRetargetAt_.x, dz = mid.z - cineRetargetAt_.z;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d < bestD) bestD = d, best = i;
    }
    if (best >= 0 && cinemaFollow(best)) {
        std::printf("v2: cinema -- /tp, now following %s\n", lifeKindAt(best).name);
        std::fflush(stdout);
        cineRetargetFrames_ = 0;
    }
}

bool ForestApp::cinemaFollow(int best) {
    Vec3 mid{0, 0, 0}, half{0, 0, 0};
    world_.flyerBox(best, &mid, &half);
    if (!cineRig_) {
        // THE RIG STARTS AT THE EYE, so taking the camera is a move and not a cut.
        cineCam_ = pos_;
        cineLook_ = pos_ + forward() * length(mid - pos_);
        cineCamVel_ = cineLookVel_ = Vec3(0, 0, 0);
    }
    cineSlot_ = best;
    cineRig_ = true;
    cinePrev_ = mid;
    // THE PLANE YOU ARE FLYING FLIES LEVEL while it is filmed: it steers to where you look (tickPlane), the look is held
    // for the shot, and the chase view looks a little down onto it -- held, that is a slow dive into the ground
    if (best == kCarSlot0 && car_.on && car_.air) pitch_ = 0.0f;
    // THE DISTANCE IS DECIDED HERE, ONCE -- see the follow. The middle
    // half-extent, not the largest: a box is drawn round the whole pose, and a
    // butterfly's wings or a snake's length would put the camera back as if for
    // something three times the size.
    {
        const float lo = minf(half.x, minf(half.y, half.z));
        const float hi = maxf(half.x, maxf(half.y, half.z));
        const float s = half.x + half.y + half.z - lo - hi;
        cineBaseDist_ = best == kCarSlot0 ? clampf(1.0f + 2.6f * s, 6.0f, 90.0f)   // (a plane or a car: see cineFollowable)
                                          : clampf(0.6f + 3.2f * s, 1.4f, 12.0f);
        cineLookUp_ = half.y * 0.3f;
    }
    cineAnchor_ = mid;
    cineAnchorVel_ = Vec3(0, 0, 0);
    cineZoomSm_ = cineZoom_;
    cineZoomVel_ = 0.0f;
    cineLift_ = cineLiftVel_ = 0.0f;
    cineArrived_ = false;
    cineSteered_ = false;
    cineVel_ = Vec3(0, 0, 0);
    // (a vehicle is followed from the speed it has, not from rest: the eased velocity takes ~1 s to reach a plane's)
    if (best == kCarSlot0) cineVel_ = carForward() * car_.speed + Vec3(0.0f, car_.vy, 0.0f);
    cineAz_ = atan2f(cineCam_.x - mid.x, cineCam_.z - mid.z);
    cineAzGoal_ = cineAz_;
    cineAzVel_ = 0.0f;
    std::printf("v2: cinema -- following %s (slot %d, %.1f m, box %.2f x %.2f x %.2f)\n",
                cineName(best).c_str(), best, double(length(mid - pos_)), double(half.x * 2.0f),
                double(half.y * 2.0f), double(half.z * 2.0f));
    std::fflush(stdout);
    return true;
}

void ForestApp::setCineName(const Vec3 &camPos, const Vec3 &camDir, float dt) {
    for (int i = 0; i < kHoloNames; ++i) tracer_.holo[kHoloName0 + i] = V2Holo{};
    if (!cinema_ || !cineNameOn_ || cineSlot_ < 0 || pauseOpen_ || menuOpen_) {
        cineNameSlot_ = -1;
        return;
    }
    Vec3 mid{0, 0, 0}, half{0, 0, 0};
    if (!world_.flyerBox(cineSlot_, &mid, &half)) return;
    if (!cineFollowable(cineSlot_)) return;
    const std::string name = cineName(cineSlot_);
    // THE BOX BREATHES WITH THE POSE -- see "NOTHING HERE CHANGES THE DISTANCE
    // BUT YOU" -- so its top is sprung, or the word bobs on every hop.
    if (cineNameSlot_ != cineSlot_) {
        cineNameSlot_ = cineSlot_;
        cineNamePopT0_ = simMs_;
        cineNameTop_ = half.y;
        cineNameTopVel_ = 0.0f;
    }
    cineNameTop_ = cineDamp(cineNameTop_, half.y, &cineNameTopVel_, 0.4f, clampf(dt, 1e-4f, 0.1f));
    const Vec3 at = mid + Vec3(0.0f, cineNameTop_ + kCineNameGapM, 0.0f);
    const Vec3 side = cross(camDir, Vec3(0.0f, 1.0f, 0.0f));
    if (lengthSq(side) < 1e-6f) return;   // straight down: no "right" to read along
    const Vec3 rt = normalize(side);
    const Vec3 up = cross(rt, camDir);
    float cellM = maxf(0.006f, kCineNameCellPerM * length(at - camPos));
    {
        const float u = float((simMs_ - cineNamePopT0_) * 0.001) / kStackPopSec;
        if (u >= 0.0f && u < 1.0f) cellM *= 1.0f + kStackPopSwell * sinf(PI * u);
    }
    // ONE LINE OVER TWO SLOTS, end to end: the first twelve glyphs in one and
    // the rest in the next, each centred where it falls in the whole word.
    const int n = int(name.size());
    const float wholeW = float(maxi(0, n * kHoloAdvance - (kHoloAdvance - kHoloCols))) * cellM;
    const Vec3 left = at - rt * (0.5f * wholeW);
    const float3 tint(kLabelNits, kLabelNits, kLabelNits);
    for (int k = 0; k < kHoloNames; ++k) {
        const int from = k * kHoloMaxGlyphs;
        if (from >= n) break;
        const std::string part = name.substr(size_t(from), size_t(kHoloMaxGlyphs));
        const Vec3 m = left + rt * ((float(from * kHoloAdvance) + 0.5f * float(holoWidthCells(part))) * cellM);
        holoSetWord(tracer_.holo[kHoloName0 + k], part, float3(m.x, m.y, m.z), float3(rt.x, rt.y, rt.z),
                    float3(up.x, up.y, up.z), cellM, tint);
    }
}

// -- THE FOLLOW DOES NOT LET GO ON A BLINK (user 2026-10-05: "sometimes in
//    cinema mode when Im following a life form, it breaks up the camera and I
//    lose it completely. prevent this from happening") ---------------------
// Three things dropped it, none of them the animal going away:
//   * ONE FRAME UNDRAWN released at once -- a pose swap, a culled frame, a
//     fish turning at the bank. Now the camera holds where it was for up to
//     kCineGraceS and picks the animal back up when it reappears.
//   * THE 15 m JUMP was measured on the CLAMPED dt, so a stalled frame (100+ ms)
//     let a bird or a dolphin at speed cross it. Now it is the real frame time,
//     against the animal's own speed with room to spare.
//   * THE LEASH. The body stayed where you clicked, and 160 m from it the follow
//     was dropped -- any bird or dolphin that swims or flies away was lost. Now
//     the body COMES ALONG, kCineCarryM behind the camera, set on the ground (or
//     afloat), so the world keeps streaming round the animal.
// File-level so the change reloads into a running game.
namespace {
constexpr float kCineGraceS = 1.0f, kCineCarryM = 100.0f;
float gCineGone = 0.0f;                            // seconds the followed animal has been undrawn
std::chrono::steady_clock::time_point gCineLast{};   // the real frame clock, for the jump test
}   // namespace

void ForestApp::tickCinema(float dt, Vec3 *camPos, Vec3 *camDir) {
    tickCinemaRetarget();
    if (!cineRig_) return;
    const auto nowT = std::chrono::steady_clock::now();
    const float rawDt = gCineLast.time_since_epoch().count() == 0
                            ? dt
                            : clampf(std::chrono::duration<float>(nowT - gCineLast).count(), 1e-4f, 2.0f);
    gCineLast = nowT;
    dt = clampf(dt, 1e-4f, 0.1f);
    if (cineSlot_ >= 0) {
        Vec3 mid{0, 0, 0}, half{0, 0, 0};
        const bool drawn = cineFollowable(cineSlot_) && world_.flyerBox(cineSlot_, &mid, &half);
        const bool ownRide = cineSlot_ == kCarSlot0 && car_.on;   // (the plane or car you are in: you are already with it)
        // THE VR SHOWCASE'S CAMERA HOLDS STILL (user 2026-11-06: "the headset bobbing up and down and making the entire
        // camera shake with it"): it frames the headset's RESTING middle (vrCamAnchor_), not the bobbing box
        if (deckVr() && drawn) mid = vrCamAnchor_;
        // A JUMP IS A DIFFERENT ANIMAL: the population recycled the slot to a
        // new site. Measured on the REAL frame time, against its own speed.
        const float reach = maxf(25.0f, (3.0f * length(cineVel_) + 40.0f) * rawDt);
        bool jumped = drawn && length(mid - cinePrev_) > reach;
        // ...BUT A VEHICLE IS ALWAYS THE SAME ONE: its jump is the clip's re-base (every 4,096 m -- a plane crosses one a
        // minute) or a teleport, so the whole rig moves with it instead of letting go
        if (jumped && cineSlot_ == kCarSlot0) {
            const Vec3 j = mid - cinePrev_;
            cineCam_ = cineCam_ + j, cineLook_ = cineLook_ + j, cineAnchor_ = cineAnchor_ + j, cinePrev_ = mid;
            jumped = false;
        }
        gCineGone = drawn ? 0.0f : gCineGone + rawDt;
        // THE BODY COMES ALONG -- see kCineCarryM
        {
            const Vec3 eye = player_.eyePosition();
            Vec3 d = cineCam_ - eye;
            d.y = 0.0f;
            const float away = length(d);   // (not `far`: a Windows macro)
            if (away > kCineCarryM && !ownRide) {
                const float k = (away - kCineCarryM) / away;
                const float wx = player_.pos.x + d.x * k, wz = player_.pos.z + d.z * k;
                float gy = walkGroundM(groundWorld(), wx, wz);
                TerrainMemo tm;
                const int wl = world_.terrain.lakeLineAt(wx, wz, tm);
                if (wl != VoxelTerrain::kNoWaterVox) gy = maxf(gy, float(wl + 1) * VOXEL_M - 0.5f * player_.eye);
                player_.pos = Vec3(wx, gy, wz);
                player_.vy = 0.0f;
            }
        }
        if (jumped || gCineGone > kCineGraceS || (!ownRide && length(cineCam_ - player_.eyePosition()) > kCineLeashM)) {
            gCineGone = 0.0f;
            cinemaRelease();
        } else if (!drawn) {
            // a blink: hold the camera where it is and wait for the animal
            if (camPos) *camPos = cineCam_;
            if (camDir) *camDir = normalize(cinePrev_ - cineCam_);
            return;
        } else {
            // Its velocity, eased so a hop or a wing beat does not swing the camera.
            const Vec3 v = (mid - cinePrev_) * (1.0f / dt);
            cinePrev_ = mid;
            cineVel_ = cineVel_ + (v - cineVel_) * (1.0f - expf(-dt / 0.4f));
            // -- NOTHING HERE CHANGES THE DISTANCE BUT YOU -------------------
            //
            // (user 2026-09-23: "you also keep zooming in and out randomly,
            //  prevent this.") Three things were moving it, none of them asked:
            //
            //   * THE BOX. flyerBox is drawn round the POSE, so it breathes with
            //     every hop and wing beat -- a rabbit measured 0.59 m deep on
            //     one frame and 0.93 on another -- and the distance was worked
            //     out from it every frame. It is worked out ONCE now, at the
            //     click (cineBaseDist_), and only the wheel moves it after that.
            //   * THE LAG. The camera chased the animal on a spring, so a run
            //     stretched the gap and a stop closed it. Now it frames an
            //     ANCHOR -- the animal on a light spring -- at the set distance,
            //     so the gap to what it is framing does not change at all.
            //   * THE GROUND. A line from the animal to the camera clips every
            //     rise it crosses, and each clip pulled the camera in and let it
            //     back out: a pump. The ground is now answered by going UP (see
            //     cineLift_), which keeps the distance.
            //
            // (user 2026-10-02: "stop zooming in and out of the camera when in
            //  cinema mode. keep the camera at a steady distance. no matter if
            //  they are objects obstructing or not.") Three more, gone:
            //
            //   * TRUNKS AND ROCKS pulled the camera in and let it back out
            //     over 1.5 s. Nothing pulls it in now; it films through them.
            //   * THE ANCHOR'S LAG. A 0.3 s spring trails a running deer by a
            //     couple of metres, so every start and stop was a zoom. It is
            //     led by the animal's eased velocity now, so the spring only
            //     takes the hop and pose jitter out, not the run.
            //   * THE CAMERA'S SPRING. Once it has arrived the camera sits
            //     exactly at the set distance from the anchor; every input to
            //     that point is already sprung on its own.
            cineAnchor_ = cineDamp(cineAnchor_ + cineVel_ * dt, mid, &cineAnchorVel_, 0.3f, dt);
            cineZoomSm_ = cineDamp(cineZoomSm_, cineZoom_, &cineZoomVel_, 0.3f, dt);
            const float dist = cineBaseDist_ * cineZoomSm_;
            const float speedH = sqrtf(cineVel_.x * cineVel_.x + cineVel_.z * cineVel_.z);
            // THREE-QUARTERS BEHIND when it goes somewhere; a slow orbit when it
            // does not -- a camera that sits dead still on a grazing rabbit
            // reads as a paused game. Unless you have placed it: see cineSteered_.
            // NO AUTOMATIC TURN AT ALL (user 2026-11-18: "in cinema mode stop the camera from auto rotating"): the slow
            // orbit round a still animal is gone everywhere; in the asset editor, whose animals play in place, the swing
            // behind a heading goes too (a clip's box shifting read as a walk) -- only A/D and the mouse turn it there
            if (speedH > 0.4f && !deckCow())
                cineAzAuto_ = atan2f(-cineVel_.x, -cineVel_.z) + 0.5f;
            // -- WASD: round it and up and down -- see kCineSteerRad. D moves
            // the camera to ITS right, which is +azimuth: d(pos)/d(az) is
            // (cos az, 0, -sin az), camRight()'s own formula for this view.
            // (NOT ON ASSET.BAT since 2026-11-28 -- user: "let me rotate the objects with the mouse, not the wasds": its room
            //  turns with a left-drag, app_input.cpp; vr.bat's showcase keeps these)
            // (...NOR IN THE GAME'S CINEMA since 2026-12-09 -- user: "when in cinema mode, let me drag the camera with the left
            //  mouse click/hold. not wasds": a left-drag goes round it and over it, applyMouseLook; only vr.bat's showcase and
            //  V2_CINEMA_TEST's held keys still steer here)
            const bool keysSteer = deckVr() ? !vrTrees() : cineTestKeys_ != 0u;
            // (the left button held in a followed shot: the drag is answered at once, as a key was -- no lazy swing)
            const bool dragOrbit = !deckVr() && cinemaHoldsPlayer() && getInputState().isMouseButtonDown(Input::MouseButton::Left);
            const float steer = !keysSteer ? 0.0f : (cineKey(Input::Key::D, 2u) ? 1.0f : 0.0f) -
                                                        (cineKey(Input::Key::A, 1u) ? 1.0f : 0.0f);
            const float lift = !keysSteer ? 0.0f : (cineKey(Input::Key::W, 4u) ? 1.0f : 0.0f) -
                                                       (cineKey(Input::Key::S, 8u) ? 1.0f : 0.0f);
            if (steer != 0.0f) {
                cineAzUser_ += steer * kCineSteerRad * dt;
                cineSteered_ = true;
            }
            // THE VR SHOWCASE: W and S go UP AND OVER it and back down (user 2026-11-06: "make the w and [s] keys move
            // around the headset on the y axis. instead, make the zooming in and out using the scroll wheel") -- eye
            // level to kVrElevMax; A and D round it, as everywhere; the wheel the zoom (app_input.cpp)
            if (lift != 0.0f && deckVr())
                cineElevGoal_ = clampf(cineElevGoal_ + lift * kCineLiftRad * dt, kVrElevMin, kVrElevMax);
            else if (lift != 0.0f)
                cineElevGoal_ =
                    clampf(cineElevGoal_ + lift * kCineLiftRad * dt, kCineElevMin, kCineElevMax);
            cineAzGoal_ = cineAzAuto_ + cineAzUser_;
            // A key held is answered at once; the automatic framing keeps its
            // long, lazy swing.
            cineAz_ = cineDampAngle(cineAz_, cineAzGoal_, &cineAzVel_,
                                    deckVr() ? 0.07f : dragOrbit ? 0.12f : steer != 0.0f ? 0.25f : kCineAzSmooth, dt);   // (vr.bat: with the mouse, no drift)
            cineElev_ = cineDamp(cineElev_, cineElevGoal_, &cineElevVel_, deckVr() ? 0.07f : 0.25f, dt);
            // (vr.bat's loop take -- vrLoopSec: the turn exactly where the loop's clock puts it, no spring on the wall's dt)
            if (deckVr() && vrLoopSec() > 0.0) cineAz_ = cineAzGoal_, cineAzVel_ = 0.0f;
            // A LITTLE AHEAD OF IT when it moves -- a subject framed dead
            // centre while it runs reads as the camera being dragged.
            Vec3 lead = Vec3(cineVel_.x, 0.0f, cineVel_.z) * 0.2f;
            // (a plane's 0.2 s is 14 m -- more than the Cessna's whole framing distance: the shot drifted to 17 m from an
            //  11 m mark. A vehicle leads by a fifth of the distance at most)
            if (cineSlot_ == kCarSlot0 && length(lead) > 0.2f * dist) lead = lead * (0.2f * dist / length(lead));
            const Vec3 look = cineAnchor_ + Vec3(0.0f, cineLookUp_, 0.0f) + lead;
            const WalkWorld ww = walkWorld();
            auto dirOf = [&](float el) {
                return Vec3(cosf(el) * sinf(cineAz_), sinf(el), cosf(el) * cosf(cineAz_));
            };
            // -- THE GROUND: GO UP, NOT IN ---------------------------------
            // The least extra elevation that clears the ground (and a metre
            // over it at the camera end -- the grass is knee high), up to
            // about 55 degrees more. It rises quickly and settles slowly, so a
            // bump the line grazed for a frame does not bob the camera.
            auto groundBlocks = [&](float el) {
                const Vec3 d = dirOf(el);
                const float step = maxf(0.2f, dist / 60.0f);
                for (float t = 0.3f; t <= dist + 1e-3f; t += step) {
                    const Vec3 p = look + d * minf(t, dist);
                    const float clear = t >= dist - step ? 1.0f : 0.2f;
                    if (p.y < walkGroundM(ww, p.x, p.z) + clear) return true;
                    if (t >= dist - step && p.y < waterTopAt(p.x, p.z) + 0.5f) return true;
                }
                return false;
            };
            float need = 0.0f;
            // (not in the vr showcase: its floor is the cove's, not the world's ground -- a lift there tipped the view
            //  up over the headset on its own)
            while (!deckVr() && need < 0.96f && groundBlocks(cineElev_ + need)) need += 0.08f;
            cineLift_ = cineDamp(cineLift_, need, &cineLiftVel_, need > cineLift_ ? 0.2f : 1.2f, dt);
            const Vec3 dir = dirOf(minf(cineElev_ + cineLift_, 1.5f));
            const Vec3 want = look + dir * dist;
            // THE SWOOP OUT, and then held: on the way to it, a spring that
            // lengthens with the gap so a creature 50 m off is a flight of two
            // or three seconds rather than a jump; once there, the camera RIDES
            // the anchor at the set distance and only what was left of the gap
            // at arrival eases away (cineCamOff_), so it never trails a run.
            const float gap = length(cineCam_ - want);
            // ARRIVED once it is within a quarter of the distance: a moving
            // animal keeps any fixed gap from closing, and the swoop's long
            // spring would otherwise stay on for as long as it walks.
            if (!cineArrived_ && gap < maxf(0.3f, 0.25f * dist)) {
                cineArrived_ = true;
                cineCamOff_ = cineCam_ - want;
                cineCamVel_ = Vec3(0, 0, 0);
            }
            if (cineArrived_) {
                cineCamOff_ = cineDamp(cineCamOff_, Vec3(0, 0, 0), &cineCamVel_, 0.4f, dt);
                cineCam_ = want + cineCamOff_;
            } else {
                // A VEHICLE'S SWOOP RIDES WITH IT: at a plane's 72 m/s a spring of 0.35-0.7 s trails it by ~30 m and
                // never arrives (measured: the Cessna's follow did not arrive in 600 frames) -- so the camera is carried
                // at its speed and the spring only closes the gap
                if (cineSlot_ == kCarSlot0) cineCam_ = cineCam_ + cineVel_ * dt;
                cineCam_ = cineDamp(cineCam_, want, &cineCamVel_,
                                    clampf(kCineCamSmooth + gap * 0.008f, kCineCamSmooth, 0.7f), dt);
            }
            cineLook_ = cineDamp(cineLook_, look, &cineLookVel_, kCineLookSmooth, dt);
        }
    }
    if (cineSlot_ < 0) {
        // -- HOME AGAIN -------------------------------------------------------
        const Vec3 eye = player_.eyePosition();
        const Vec3 at = eye + forward() * 5.0f;
        // (IN A FLYING PLANE the eye moves at its speed: carried along, the spring only closes the gap -- else it trailed
        //  20 m behind for the 3 s and then cut)
        if (car_.on) {
            const Vec3 v = carForward() * car_.speed + Vec3(0.0f, car_.vy, 0.0f);
            cineCam_ = cineCam_ + v * dt, cineLook_ = cineLook_ + v * dt;
        }
        cineCam_ = cineDamp(cineCam_, eye, &cineCamVel_, kCineReturnSmooth, dt);
        cineLook_ = cineDamp(cineLook_, at, &cineLookVel_, kCineReturnSmooth, dt);
        cineHomeT_ += dt;
        // -- ...AND IT ALWAYS GETS THERE (user 2026-09-29: "when I watch a
        //    animal in c, then return from c, my cursor cant lock back") -----
        // The rig held the view and the walk (cinemaHoldsPlayer) until the
        // spring put the camera within 2 cm of the eye -- and the ground/water
        // clamp below could hold it short of an eye under that line (a
        // swimmer's, one in a hollow), or a bobbing eye kept moving the goal:
        // the camera never arrived, and the mouse and the keys stayed the
        // rig's. Close enough, or three seconds, and the eye has it back.
        if ((length(cineCam_ - eye) < 0.12f && length(cineLook_ - at) < 0.3f) || cineHomeT_ > 3.0f) {
            cineRig_ = false;   // the eye has the camera again
            cineHomeT_ = 0.0f;
            return;
        }
    } else {
        cineHomeT_ = 0.0f;
    }
    // -- AND THE CAMERA ITSELF NEVER GOES UNDER --------------------------------
    // The clamp above keeps the DESTINATION out of the ground; the spring then
    // flies a straight line to it, and a straight line from the player to a
    // rabbit 50 m off goes through whatever dune is between them -- measured,
    // a frame of solid black. So the flown position is lifted too, every frame,
    // and loses its downward speed when it is.
    if (cineSlot_ >= 0) {   // (not on the way home: the eye is where it lands, whatever is under it)
        const float gy = maxf(walkGroundM(walkWorld(), cineCam_.x, cineCam_.z) + 0.5f,
                              waterTopAt(cineCam_.x, cineCam_.z) + 0.3f);
        if (cineCam_.y < gy) {
            cineCam_.y = gy;
            if (cineCamVel_.y < 0.0f) cineCamVel_.y = 0.0f;
        }
    }
    const Vec3 d = cineLook_ - cineCam_;
    if (lengthSq(d) < 1e-8f) return;
    *camPos = cineCam_;
    *camDir = normalize(d);
    moving_ = true;   // a flown camera is a moving one: see the path-depth rule
}

void ForestApp::tickWheelTest() {
    static const bool on = std::getenv("V2_WHEEL_TEST") != nullptr;
    if (!on) return;
    const int f = ++wheelTestFrame_ - 200;
    if (f < 0 || f % 15 || f / 15 >= 16) return;
    const float before = player_.flySpeedMul;
    Falcor::MouseEvent ev;
    ev.type = Falcor::MouseEvent::Type::Wheel;
    ev.pos = Falcor::float2(0.5f, 0.5f);
    ev.wheelDelta = Falcor::float2(0.0f, f / 15 < 6 ? 1.0f : -1.0f);
    static_cast<Falcor::Window::ICallbacks *>(this)->handleMouseEvent(ev);
    std::printf("v2: wheel test -- notch %+d: fly %d, gui wants mouse %d, x%.2f -> x%.2f, speed %.1f m/s\n",
                int(ev.wheelDelta.y), int(player_.fly), int(ImGui::GetIO().WantCaptureMouse), double(before),
                double(player_.flySpeedMul), double(player_.speed()));
    std::fflush(stdout);
}

void ForestApp::tickCubCryTest() {
    static const bool on = std::getenv("V2_CUB_CRY_TEST") != nullptr;
    static int frame = 0, tears = 0;
    if (!on) return;
    ++frame;
    if (frame == 600) {
        // V2_CUB_CRY_TEST=gorilla: a gorilla mother, her infant's tears (2026-10-02)
        const bool ape = std::getenv("V2_CUB_CRY_TEST")[0] == 'g';
        const int i = bunnies_.nearestMotherBear(player_.pos, ape);
        const bool ok = i >= 0 && killLifeAt(kMarchSlot0 + i);
        std::printf("v2: cub cry test -- killed mother %s %d: %s\n", ape ? "gorilla" : "bear", i, ok ? "yes" : "NO MOTHER");
    }
    if (frame > 600 && frame <= 600 + 360) {
        tears += int(bunnies_.cubTearsThisTick().size());
        if ((frame - 600) % 60 == 0) std::printf("v2: cub cry test -- %.0f s: %d tear(s) so far\n", double(frame - 600) / 60.0, tears);
    }
    std::fflush(stdout);
}

void ForestApp::tickHitboxAudit() {
    static const int at = std::getenv("V2_HITBOX_AUDIT") ? std::atoi(std::getenv("V2_HITBOX_AUDIT")) : 0;
    static int frame = 0;
    static const bool rear = std::getenv("V2_BEAR_REAR") != nullptr;
    if (at > 0 && rear && frame < at) bunnies_.holdBearsUp();   // see Bunnies::holdBearsUp
    if (at <= 0 || ++frame != at) return;
    struct Row { int animals = 0, tried = 0, hit = 0, blocked = 0, missed = 0; };
    std::map<std::string, Row> rows;
    int ghosts = 0;
    std::vector<Vec3> pts;
    for (int i = 0; i < kFlyerInstances; ++i) {
        Vec3 mid{0, 0, 0}, half{0, 0, 0};
        if (!world_.flyerBox(i, &mid, &half)) continue;
        const LifeKind lk = lifeKindAt(i);
        if (!lk.alive()) continue;
        // V2_BEAR_REAR: the bears wherever they are, each from an eye 12 m off
        // its side at chest height -- the player need not be near one
        const bool bearOnly = rear;
        if (bearOnly && !(lk.name && std::string(lk.name) == "bear")) continue;
        if (!bearOnly && length(mid - pos_) > 60.0f) continue;
        const Vec3 eye = bearOnly ? Vec3(mid.x + 12.0f, mid.y + 0.2f, mid.z + 3.0f) : pos_;
        Row &r = rows[lk.name ? lk.name : "?"];
        ++r.animals;
        if (bearOnly)
            std::printf("v2: hitbox audit -- bear slot %d, box %.2f x %.2f x %.2f m (tall %s)\n", i, 2.0 * half.x,
                        2.0 * half.y, 2.0 * half.z, half.y > 1.0f ? "yes" : "no");
        pts.clear();
        world_.flyerVoxelSamples(i, &pts, 32);
        for (const Vec3 &p : pts) {
            const Vec3 d = normalize(p - eye);
            const int s = lifeHits_.along(world_, eye, p + d * 0.3f);
            ++r.tried;
            if (s == i) ++r.hit;
            else if (s >= 0) ++r.blocked;
            else ++r.missed;
        }
    }
    std::printf("v2: hitbox audit at %.0f %.0f -- per species: animals, voxels asked, hit / blocked by other life / MISSED\n",
                double(pos_.x), double(pos_.z));
    for (const auto &kv : rows)
        std::printf("  %-14s %3d  %4d  %4d / %3d / %3d%s\n", kv.first.c_str(), kv.second.animals, kv.second.tried,
                    kv.second.hit, kv.second.blocked, kv.second.missed, kv.second.missed ? "   <== MISSES" : "");
    (void)ghosts;
    std::fflush(stdout);
}

void ForestApp::tickHuntTest() {
    static const bool on = std::getenv("V2_HUNT_TEST") != nullptr;
    static int frame = 0, shots = 0;
    if (!on || huntTool_ < 0) return;
    ++frame;
    if (frame == 240) {
        std::printf("v2: hunt test -- the wheel holds:");
        for (int i = 0; i < held_.count(); ++i)
            if (held_.tool(i).carried) std::printf(" [%s]", held_.tool(i).name);
        std::printf("\n");
        held_.select(huntTool_);
        std::fflush(stdout);
    }
    static const int maxShots = std::getenv("V2_HUNT_KIND") ? 5 : 8;   // a kind test skips the ground shots
    if (frame < 300 || (frame - 300) % 90 || shots >= maxShots) return;
    // SHOTS 6-8: INTO THE GROUND 4 m AHEAD, and what each round dug is printed
    // the next time round (the crater is drained a frame after the hit)
    if (shots >= 5) {
        if (shots > 5)
            std::printf("v2: hunt test -- ground shot %d dug %d voxels\n", shots - 5, lastChipN_);
        if (shots == 7) { ++shots; std::fflush(stdout); return; }
        held_.cancelReload();
        huntAmmo_ = kHuntMag;
        pitch_ = -30.0f;
        lastChipN_ = 0;
        const bool fired = fireGun();
        ++shots;
        std::printf("v2: hunt test -- ground shot %d %s\n", shots - 5, fired ? "FIRED" : "did not fire");
        std::fflush(stdout);
        return;
    }
    int best = -1;
    float bestD = std::getenv("V2_HUNT_KIND") ? 140.0f : 80.0f;   // a kind test follows a herd that ran
    Vec3 at{0, 0, 0};
    // V2_HUNT_KIND=<name> shoots only that animal (user 2026-09-30: "im clearly
    // hitting the camel with my bullet but its not registering"), and the aim
    // is the middle of its VOXELS -- a big animal's box middle can be air.
    static const std::string kind = std::getenv("V2_HUNT_KIND") ? std::getenv("V2_HUNT_KIND") : "";
    for (int i = 0; i < kFlyerInstances; ++i) {
        Vec3 mid{0, 0, 0};
        const LifeKind lk = lifeKindAt(i);
        if (!lk.alive() || !world_.flyerBox(i, &mid, nullptr)) continue;
        if (!kind.empty() && (!lk.name || kind != lk.name)) continue;
        world_.flyerBodyMid(i, &mid);
        const float d = length(mid - pos_);
        if (d < bestD) { bestD = d; best = i; at = mid; }
    }
    if (best < 0) { std::printf("v2: hunt test -- nothing alive within 80 m\n"); ++shots; return; }
    const Vec3 look = normalize(at - pos_);
    yaw_ = atan2f(look.x, -look.z) * 180.0f / PI;
    pitch_ = asinf(look.y) * 180.0f / PI;
    const bool fired = fireGun();
    ++shots;
    std::printf("v2: hunt test -- shot %d at the %s %.1f m off: %s, %d/%d left\n", shots, lifeKindAt(best).name,
                double(bestD), fired ? "FIRED" : "did not fire", gunAmmoOf(huntTool_), gunMagOf(huntTool_));
    std::fflush(stdout);
}

void ForestApp::tickShoreProbe() {
    static const char *e = std::getenv("V2_SHORE_PROBE");
    static int frame = 0;
    if (!e || ++frame != 5) return;
    float x = 0, z = 0, len = 20;
    if (std::sscanf(e, "%f,%f,%f", &x, &z, &len) < 2) return;
    const VoxelTerrain &t = world_.terrain;
    TerrainMemo memo;
    for (float d = 0.0f; d <= len; d += 0.5f) {
        const float px = x + d;
        const int i = int(std::floor(px / VOXEL_M)), j = int(std::floor(z / VOXEL_M));
        const int hv = t.heightVox(i, j, memo);
        const int wl = t.lakeLineAt(px, z, memo);
        std::printf("[shore] x %8.1f  height %7.2f  line %7.2f  water %d  sd %6.1f  raw %6.1f  top %u\n", double(px),
                    double(hv) * VOXEL_M, wl == VoxelTerrain::kNoWaterVox ? -1.0 : double(wl) * VOXEL_M,
                    int(t.mappedWater(px, z)), 0.0, 0.0, unsigned(t.topMaterial(i, j, hv, 0, memo)));
    }
    std::fflush(stdout);
}

void ForestApp::tickSpikeScan() {
    static const float half = std::getenv("V2_SPIKE_SCAN") ? float(std::atof(std::getenv("V2_SPIKE_SCAN"))) : 0.0f;
    static int frame = 0;
    if (half <= 0.0f || ++frame != 60) return;
    // V2_SPIKE_STEP (m, default one voxel) and V2_SPIKE_REACH (neighbours that
    // many steps away, default 1): a TAPERED spike several metres across climbs
    // under 3 m per voxel and passes the one-voxel test -- the tropics' sand
    // cones of 2026-10-04 did. Step 0.5, reach 4 asks "3 m over everything 2 m off".
    static const float step = std::getenv("V2_SPIKE_STEP") ? float(std::atof(std::getenv("V2_SPIKE_STEP"))) : VOXEL_M;
    static const int reach = std::getenv("V2_SPIKE_REACH") ? std::atoi(std::getenv("V2_SPIKE_REACH")) : 1;
    const float x0 = player_.pos.x - half, z0 = player_.pos.z - half;
    const int n = int(2.0f * half / step);
    std::vector<float> rows[3];
    auto row = [&](int j, std::vector<float> &out) {
        TerrainMemo memo;
        out.resize(size_t(n));
        for (int i = 0; i < n; ++i) out[size_t(i)] = world_.terrain.heightM(x0 + float(i) * step, z0 + float(j) * step, memo);
    };
    const int rr = maxi(1, reach), span = 2 * rr + 1;
    std::vector<std::vector<float>> rowsAt(static_cast<size_t>(span));
    for (int j = 0; j < span - 1; ++j) row(j, rowsAt[size_t(j)]);
    int found = 0;
    float hmin = 1e9f, hmax = -1e9f;
    for (int j = rr; j + rr < n; ++j) {
        row(j + rr, rowsAt[size_t((j + rr) % span)]);
        const std::vector<float> &rowUp = rowsAt[size_t((j - rr) % span)];
        const std::vector<float> &rowMid = rowsAt[size_t(j % span)];
        const std::vector<float> &rowDn = rowsAt[size_t((j + rr) % span)];
        for (int i = rr; i + rr < n; ++i) {
            const float v = rowMid[size_t(i)];
            hmin = minf(hmin, v), hmax = maxf(hmax, v);
            const float nb = maxf(maxf(rowMid[size_t(i - rr)], rowMid[size_t(i + rr)]), maxf(rowUp[size_t(i)], rowDn[size_t(i)]));
            if (!(v - nb <= 3.0f)) {
                if (found < 12) {
                    const float px = x0 + float(i) * step, pz = z0 + float(j) * step;
                    float p[8];
                    world_.terrain.heightParts(px, pz, p);
                    std::printf("v2: spike at %.1f %.1f -- %.2f m, neighbours up to %.2f | dem %.2f ground %.2f sdRaw %.1f "
                                "snow %.2f terrace %.2f rough %.2f inset %.2f ext %.2f\n",
                                double(px), double(pz), double(v), double(nb), double(p[0]), double(p[1]), double(p[2]),
                                double(p[3]), double(p[4]), double(p[5]), double(p[6]), double(p[7]));
                }
                ++found;
            }
        }
    }
    std::printf("v2: spike scan -- %d columns over %.0f m square at %.0f %.0f, heights %.1f..%.1f\n", found,
                double(2.0f * half), double(player_.pos.x), double(player_.pos.z), double(hmin), double(hmax));
    std::fflush(stdout);
}

void ForestApp::tickCinemaTest(Falcor::RenderContext *ctx) {
    static const std::string dir = [] {
        const char *e = std::getenv("V2_CINEMA_TEST");
        return std::string(e ? e : "");
    }();
    if (dir.empty()) return;
    // V2_CINEMA_AT=<frame>: start later than 200 (2026-10-01: to catch a monkey up a tree)
    static const int at0 = [] {
        const char *e = std::getenv("V2_CINEMA_AT");
        return e ? std::max(1, std::atoi(e)) : 200;
    }();
    const int f = ++cineTestFrame_;
    if (f == at0 && !cinema_) toggleCinema();
    if (f == at0 + 60) {
        // V2_CINEMA_KIND=<name> (as lifehit.h names it: bunny, skunk, fish...)
        // follows the nearest of that species instead of the nearest anything.
        static const std::string kind = [] {
            const char *e = std::getenv("V2_CINEMA_KIND");
            return std::string(e ? e : "");
        }();
        int best = -1;
        float bestD = kind.empty() ? 40.0f : 120.0f;
        Vec3 at{0, 0, 0};
        for (int i = 0; i < kFlyerInstances; ++i) {
            Vec3 mid{0, 0, 0};
            if (!cineFollowable(i) || !world_.flyerBox(i, &mid, nullptr)) continue;
            // (lifeKindAt, not lifeAtSlot: the marchers' run is named per animal
            //  there -- "squirrel", "skunk" -- and only "marcher" here; "vehicle" = the /car or /plane)
            if (!kind.empty() && kind != cineName(i) && !(kind == "vehicle" && i == kCarSlot0)) continue;
            const float d = length(mid - pos_);
            if (d < bestD) { bestD = d; best = i; at = mid; }
        }
        if (best < 0) {
            std::printf("v2: cinema test -- no creature within 40 m\n");
        } else {
            const Vec3 look = normalize(at - pos_);
            yaw_ = atan2f(look.x, -look.z) * 180.0f / PI;
            pitch_ = asinf(look.y) * 180.0f / PI;
            std::printf("v2: cinema test -- aimed at %s %.1f m off: %s\n", cineName(best).c_str(),
                        double(bestD), cinemaPick() ? "picked" : "MISSED");
        }
        std::fflush(stdout);
    }
    // THE SCHEDULE RUNS FROM ARRIVAL, not from the click: a creature 50 m off
    // is a swoop of a hundred-odd frames, and keys held during it measure the
    // swoop. From the frame the rig first sits on its mark (A):
    //   A..A+40 nothing -- the distance must not move on its own
    //   A+40..80 D, A+80..120 W, A+120 three notches out, A+170 back in,
    //   A+220 let go.
    if (cineArrived_ && cineTestArrive_ < 0) {
        cineTestArrive_ = f;
        std::printf("v2: cinema test -- arrived at f%d\n", f);
    }
    const int a = cineTestArrive_ < 0 ? -1 : f - cineTestArrive_;
    // V2_CINEMA_NAME=1: Right Shift on arrival, so every follow_A*.png wears
    // the name label (setCineName).
    static const bool kName = std::getenv("V2_CINEMA_NAME") != nullptr;
    if (kName && a == 0 && !cineNameOn_) toggleCineName();
    cineTestKeys_ = (a >= 40 && a < 80) ? 2u : (a >= 80 && a < 120) ? 4u : 0u;
    // V2_CINEMA_FAR=1 follows from the zoom's far stop (~20 m on a rabbit) and
    // holds it -- the creature ghost is worst at a distance (user 2026-09-24).
    static const bool kFar = std::getenv("V2_CINEMA_FAR") != nullptr;
    if (kFar) {
        if (a == 0) cineZoom_ = kCineZoomMax;
    } else if (a == 120)
        for (int k = 0; k < 3; ++k) cinemaZoom(-1.0f);
    if (!kFar && a == 170)
        for (int k = 0; k < 3; ++k) cinemaZoom(1.0f);
    if (a >= 0 && a <= 220 && a % 10 == 0 && cineSlot_ >= 0) {
        Vec3 mid{0, 0, 0};
        world_.flyerBox(cineSlot_, &mid, nullptr);
        const Vec3 off = cineCam_ - cineAnchor_;
        std::printf("v2: cinema test A+%d  to anchor %.2f m (wants %.2f), to it %.2f m, "
                    "az %+.0f, elev %.0f%s\n",
                    a, double(length(off)), double(cineBaseDist_ * cineZoomSm_),
                    double(length(cineCam_ - mid)), double(atan2f(off.x, off.z) * 180.0f / PI),
                    double(asinf(off.y / maxf(1e-3f, length(off))) * 180.0f / PI),
                    cineTestKeys_ == 2u ? "  [D]" : cineTestKeys_ == 4u ? "  [W]" : "");
        if (a % 40 == 0) {
            char name[512];
            std::snprintf(name, sizeof(name), "%s/follow_A%03d.png", dir.c_str(), a);
            tracer_.writePng(ctx, name);
            // V2_CINEMA_RAW=1: also what Ray Reconstruction was HANDED this
            // frame, at render resolution -- is a smear in the input or made
            // by the history?
            static const bool kRaw = std::getenv("V2_CINEMA_RAW") != nullptr;
            if (kRaw) {
                std::snprintf(name, sizeof(name), "%s/raw_A%03d.pfm", dir.c_str(), a);
                tracer_.writePfm(ctx, name);
            }
        }
    }
    // V2_CINEMA_SWAP=1: the backslash through the REAL onKeyEvent at A+20 and
    // A+100 (the followed animal's model 2 -- see Bunnies::toggleLook), so
    // follow_A000 wears the first look, A040 and A080 the other, A120 the first.
    static const bool kSwap = std::getenv("V2_CINEMA_SWAP") != nullptr;
    if (kSwap && (a == 20 || a == 100)) {
        KeyboardEvent e{};
        e.type = KeyboardEvent::Type::KeyPressed;
        e.key = Input::Key::Backslash;
        onKeyEvent(e);
    }
    if (a == 220) cinemaRelease();
    // V2_CINEMA_KIT: the whole kit before cinema and after it, to catch a
    // tool that comes back doubled (user 2026-09-23: "when going in cinema
    // mode then coming back to regular survival, my tools double").
    static const bool kitLog = std::getenv("V2_CINEMA_KIT") != nullptr;
    auto kit = [&](const char *when) {
        std::printf("v2: cinema kit %s -- hand %s, selected %d:", when,
                    held_.shown ? "shown" : "EMPTY", held_.selected());
        for (int i = 0; i < held_.count(); ++i)
            if (held_.tool(i).carried)
                std::printf("  %s x%d", held_.tool(i).name, held_.tool(i).stack);
        std::printf("\n");
    };
    if (kitLog && f == 150) {
        kit("before");
        std::printf("v2: cinema vitals before -- hp %d, food %d\n", vitals_.hp, vitals_.food);
    }
    // IN CINEMA: a pickup lands (the path that used to take the "empty" hand)
    // and a blow that would kill.
    if (kitLog && f == 210 && cinema_) {
        if (seedsTool_ >= 0) {
            const Tool &t = held_.tool(seedsTool_);
            drops_.spill(seedsTool_, t.models[0], t.sx, t.sy, t.sz, player_.pos, 0.0f);
        }
        vitals_.hurt(1000, "the cinema test");
        std::printf("v2: cinema vitals after a 1000 blow in cinema -- hp %d, food %d\n", vitals_.hp,
                    vitals_.food);
    }
    // C pressed MID-FOLLOW (A+100), not after the camera is home: the hand
    // comes back while the camera is still out by the animal.
    if (kitLog && a == 100 && cinema_) {
        toggleCinema();
        kit("just after");
    }
    if (kitLog && a == 318) {
        kit("after");
        std::printf("v2: cinema vitals after -- hp %d, food %d\n", vitals_.hp, vitals_.food);
    }
    if (kitLog && (a == 102 || a == 110 || a == 130 || a == 160)) {
        char name[512];
        std::snprintf(name, sizeof(name), "%s/hand_A%03d.png", dir.c_str(), a);
        tracer_.writePng(ctx, name);
    }
    if (a > 220 && a <= 300 && a % 20 == 0) {
        std::printf("v2: cinema test A+%d  returning: rig %s, %.2f m from the eye\n", a,
                    cineRig_ ? "still flying" : "HOME", double(length(cineCam_ - player_.eyePosition())));
    }
    if (a == 320) askShutdown(0);
    std::fflush(stdout);
}

extern float gCineSteerX, gCineSteerY;
extern bool gCineSteerOn, gCineBoost;

void ForestApp::drawCinemaLabel(Gui *pGui, float fbW, float fbH) {
    // THE STEERING CURSOR (user 2026-12-01 -- see gCineSteerX in platform/app_capture.cpp): a faint ring round the still
    // middle and a dot where the camera is turning to; off with the label in a clean recording
    if (gCineSteerOn) {
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        const ImVec2 mid(floorf(fbW * 0.5f), floorf(fbH * 0.5f));
        const float rad = maxf(40.0f, 0.3f * fbH);
        const ImVec2 at(floorf(mid.x + gCineSteerX * rad), floorf(mid.y - gCineSteerY * rad));
        const float dotR = maxf(3.0f, floorf(fbH * 0.005f));
        // (the ring lights while it is held -- the harder turn, gCineBoost)
        dl->AddCircle(mid, maxf(6.0f, 0.07f * rad), gCineBoost ? IM_COL32(255, 210, 80, 200) : IM_COL32(255, 255, 255, 60), 32,
                      gCineBoost ? 2.5f : 1.5f);
        dl->AddCircleFilled(ImVec2(at.x + 1.0f, at.y + 1.0f), dotR, IM_COL32(0, 0, 0, 150), 20);
        dl->AddCircleFilled(at, dotR, IM_COL32(255, 255, 255, 220), 20);
    }
    if (!px3_) return;
    styleV2 style(pGui, px3_, 0.0f, fbH);   // no panel behind it
    Gui::Window w(pGui, "v2cinema", {0, 0}, {0, 0},
                  Gui::WindowFlags::AutoResize | Gui::WindowFlags::NoResize);
    // THE MODERN FACE, ALL CAPITALS (user 2026-12-01: "also change the cinema text to the modern text. all caps"): [Y]'s Jost
    // Medium -- capitals, tracked (yFont_; its a..z point at A..Z, so "cinema" draws CINEMA) -- at the panels' own size; the
    // pixel face where Jost did not load
    px3Font face(yFont_ ? yFont_ : px3_);
    // A QUARTER SMALLER and CLOSER TO THE EDGE (user 2026-09-23: "make the
    // cinema text 25% smaller. and move it up higher on the screen") -- 2.0 to
    // 1.5 of the interface scale, the same lever the watermark's quarter took,
    // and its top 1.2% of the way down rather than 3%.
    // (...25% BIGGER in the modern face -- user 2026-12-01: "make the cinema text 25% bigger")
    ImGui::SetWindowFontScale(style.scale * (yFont_ ? 1.25f : 1.5f));
    const char *text = "cinema";
    const ImVec2 sz = ImGui::CalcTextSize(text);
    const ImVec2 pad = ImGui::GetStyle().WindowPadding;
    ImGui::SetWindowPos(ImVec2(floorf((fbW - sz.x) * 0.5f) - pad.x,
                               floorf(maxf(0.0f, fbH * 0.012f - pad.y))));
    // THE SHADOW EVERY OTHER OVERLAY LINE HAS: a 3x3 pixel face is thin
    // strokes, and thin red over a bright sky reads as pink without one.
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float off = maxf(1.0f, floorf(style.scale * 1.5f));
    ImGui::GetWindowDrawList()->AddText(ImVec2(at.x + off, at.y + off), IM_COL32(0, 0, 0, 170), text);
    ImGui::PushStyleColor(ImGuiCol_Text, ui::rgb(255, 26, 26));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    // -- THE RECORDING LIGHT (user 2026-09-29: "add a red circle that flashes
    //    next to the cinema text") ------------------------------------------
    // A red dot just left of the word, the label's own red, on for half a
    // second and dim for half -- a camera's tally light. On the FOREGROUND
    // list: the window is sized to the word and would clip anything beside it.
    {
        // 25% smaller (user 2026-09-30: "make the cinema circlr 25% smaller"):
        // 0.32 -> 0.24 of the text's height.
        const float r = maxf(2.0f, floorf(sz.y * 0.24f));
        // -- ...AND ON THE LETTERS, NOT THE LINE (user 2026-09-30: "align the
        //    red circle to the cinema text") -------------------------------------
        // sz is the LINE box, and this pixel face's lowercase ink sits low in
        // it, so a dot centred on the box floated above the word. Its centre is
        // the middle of the ink the glyphs actually cover, and its gap to the
        // first letter is measured from that letter's own left edge. Read from
        // the font's own tables (FindGlyph is not reliably exported from
        // Falcor.dll -- see the GImGui note).
        float inkTop = 1e9f, inkBot = -1e9f, inkLeft = 0.0f;
        {
            const ImFont *f = ImGui::GetFont();
            const float fs = f && f->FontSize > 0.0f ? ImGui::GetFontSize() / f->FontSize : 1.0f;
            bool first = true;
            for (const char *q = text; f && *q; ++q) {
                const unsigned ch = static_cast<unsigned char>(*q);
                if (ch >= unsigned(f->IndexLookup.Size)) continue;
                const ImWchar gi = f->IndexLookup.Data[ch];
                if (gi == static_cast<ImWchar>(-1) || int(gi) >= f->Glyphs.Size) continue;
                const ImFontGlyph &g = f->Glyphs.Data[gi];
                inkTop = minf(inkTop, g.Y0 * fs);
                inkBot = maxf(inkBot, g.Y1 * fs);
                if (first) inkLeft = g.X0 * fs, first = false;
            }
            if (inkTop > inkBot) inkTop = 0.0f, inkBot = sz.y;
        }
        const ImVec2 c(floorf(at.x + inkLeft - r * 2.2f), floorf(at.y + 0.5f * (inkTop + inkBot)));
        const double t = ImGui::GetTime();
        const float ph = float(t - std::floor(t));                 // 0..1 each second
        const float on = ph < 0.5f ? 1.0f : 0.18f;                 // lit, then a dim ember
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        dl->AddCircleFilled(ImVec2(c.x + off, c.y + off), r, IM_COL32(0, 0, 0, int(170.0f * on)), 24);
        dl->AddCircleFilled(c, r, IM_COL32(255, 26, 26, int(255.0f * on)), 24);
    }
}

}  // namespace v2
